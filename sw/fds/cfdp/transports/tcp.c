/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * TCP config record, 21 octets, then Encapsulation Packets (CCSDS
 * 133.1-B-3) with length-of-length 10. The record is magic "FDST",
 * record version 1, the entity id, the entity width, the sequence
 * width, the encapsulation protocol id, the highest CFDP version, and
 * the largest CFDP PDU this side will accept. The session version is
 * the lower of the two advertised versions. The MTU is the smaller of
 * the two advertised maxima. A second client is closed while a session
 * is up. No client, or a session that drops, leaves the hop not ready
 * and the MTU at 0.
 */

#define _GNU_SOURCE

#include "tcp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CFDP_TCP_CFG_LEN 21u
#define CFDP_TCP_MAGIC0 'F'
#define CFDP_TCP_MAGIC1 'D'
#define CFDP_TCP_MAGIC2 'S'
#define CFDP_TCP_MAGIC3 'T'
#define CFDP_EPP_PROTOCOL_CFDP 3u

struct cfdp_tcp {
	struct cfdp_transport transport;
	int listen_mode;
	int listen_fd;
	int fd;
	int ready;
	int connecting;
	uint16_t port;
	uint64_t local_entity;
	uint64_t peer_entity;
	uint8_t entity_octets;
	uint8_t seq_octets;
	uint8_t epp_protocol;
	uint8_t cfdp_version;
	uint32_t max_pdu;
	uint32_t peer_max;
	unsigned session_version;
	int cfg_sent;
	size_t cfg_got;
	uint8_t cfg_buf[CFDP_TCP_CFG_LEN];
	uint8_t in[65536];
	size_t in_len;
	unsigned packets;
	uint8_t last_hdr[4];
	int have_hdr;
};

static const struct cfdp_transport_ops tcp_ops;

static struct cfdp_tcp *tcp_of(const struct cfdp_transport *t)
{
	return (struct cfdp_tcp *)t;
}

static int set_nonblock(int fd)
{
	int flags = fcntl(fd, F_GETFL, 0);

	if (flags < 0) {
		return -1;
	}
	return fcntl(fd, F_SETFL, flags | O_NONBLOCK | O_CLOEXEC);
}

static void session_reset(struct cfdp_tcp *tcp, int close_fd)
{
	if (close_fd && tcp->fd >= 0) {
		close(tcp->fd);
	}
	tcp->fd = -1;
	tcp->ready = 0;
	tcp->connecting = 0;
	tcp->cfg_sent = 0;
	tcp->cfg_got = 0;
	tcp->in_len = 0;
	tcp->peer_max = 0;
	tcp->session_version = 0;
}

static void put_be32(uint8_t *dst, uint32_t value)
{
	dst[0] = (uint8_t)(value >> 24);
	dst[1] = (uint8_t)(value >> 16);
	dst[2] = (uint8_t)(value >> 8);
	dst[3] = (uint8_t)value;
}

static void put_be64(uint8_t *dst, uint64_t value)
{
	int i;

	for (i = 7; i >= 0; i--) {
		dst[i] = (uint8_t)value;
		value >>= 8;
	}
}

static uint32_t get_be32(const uint8_t *src)
{
	return ((uint32_t)src[0] << 24) | ((uint32_t)src[1] << 16) | ((uint32_t)src[2] << 8) | src[3];
}

static uint64_t get_be64(const uint8_t *src)
{
	uint64_t value = 0;
	int i;

	for (i = 0; i < 8; i++) {
		value = (value << 8) | src[i];
	}
	return value;
}

static int write_config(struct cfdp_tcp *tcp)
{
	uint8_t rec[CFDP_TCP_CFG_LEN];
	ssize_t n;

	if (tcp->cfg_sent || tcp->fd < 0) {
		return 0;
	}
	rec[0] = CFDP_TCP_MAGIC0;
	rec[1] = CFDP_TCP_MAGIC1;
	rec[2] = CFDP_TCP_MAGIC2;
	rec[3] = CFDP_TCP_MAGIC3;
	rec[4] = 1;
	put_be64(rec + 5, tcp->local_entity);
	rec[13] = tcp->entity_octets;
	rec[14] = tcp->seq_octets;
	rec[15] = tcp->epp_protocol;
	rec[16] = tcp->cfdp_version;
	put_be32(rec + 17, tcp->max_pdu);
	n = send(tcp->fd, rec, sizeof(rec), MSG_NOSIGNAL);
	if (n < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK) {
			return 0;
		}
		return -1;
	}
	if (n != (ssize_t)sizeof(rec)) {
		return -1;
	}
	tcp->cfg_sent = 1;
	return 0;
}

static int accept_config(struct cfdp_tcp *tcp)
{
	uint64_t entity;
	unsigned peer_version;
	uint32_t peer_max;

	if (tcp->cfg_buf[0] != CFDP_TCP_MAGIC0 || tcp->cfg_buf[1] != CFDP_TCP_MAGIC1 ||
	    tcp->cfg_buf[2] != CFDP_TCP_MAGIC2 || tcp->cfg_buf[3] != CFDP_TCP_MAGIC3 ||
	    tcp->cfg_buf[4] != 1) {
		return -1;
	}
	entity = get_be64(tcp->cfg_buf + 5);
	if (entity != tcp->peer_entity || tcp->cfg_buf[13] != tcp->entity_octets ||
	    tcp->cfg_buf[14] != tcp->seq_octets || tcp->cfg_buf[15] != tcp->epp_protocol) {
		return -1;
	}
	peer_version = tcp->cfg_buf[16];
	if (peer_version != 1 && peer_version != 2) {
		return -1;
	}
	peer_max = get_be32(tcp->cfg_buf + 17);
	if (peer_max == 0) {
		return -1;
	}
	tcp->peer_max = peer_max;
	tcp->session_version = peer_version < tcp->cfdp_version ? peer_version : tcp->cfdp_version;
	tcp->ready = 1;
	return 0;
}

static int read_config(struct cfdp_tcp *tcp)
{
	while (tcp->cfg_got < CFDP_TCP_CFG_LEN) {
		ssize_t n = recv(tcp->fd, tcp->cfg_buf + tcp->cfg_got, CFDP_TCP_CFG_LEN - tcp->cfg_got, 0);

		if (n == 0) {
			errno = ECONNRESET;
			return -1;
		}
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				return 0;
			}
			return -1;
		}
		tcp->cfg_got += (size_t)n;
	}
	return accept_config(tcp);
}

static void refuse_extra(struct cfdp_tcp *tcp)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int extra;

	if (tcp->listen_fd < 0 || tcp->fd < 0) {
		return;
	}
	extra = accept(tcp->listen_fd, (struct sockaddr *)&addr, &len);
	if (extra >= 0) {
		close(extra);
	}
}

static int begin_session(struct cfdp_tcp *tcp, int fd)
{
	int yes = 1;

	if (set_nonblock(fd) != 0) {
		close(fd);
		return -1;
	}
	(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
	tcp->fd = fd;
	tcp->connecting = 0;
	tcp->cfg_sent = 0;
	tcp->cfg_got = 0;
	tcp->in_len = 0;
	tcp->ready = 0;
	return 0;
}

static int try_connect(struct cfdp_tcp *tcp)
{
	struct sockaddr_in addr;
	int fd;
	int rc;

	if (tcp->fd >= 0 || tcp->listen_mode) {
		return 0;
	}
	fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		return -1;
	}
	if (set_nonblock(fd) != 0) {
		close(fd);
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(tcp->port);
	if (inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
		close(fd);
		errno = EINVAL;
		return -1;
	}
	rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
	if (rc != 0 && errno != EINPROGRESS) {
		close(fd);
		return 0;
	}
	tcp->fd = fd;
	tcp->connecting = rc != 0;
	return 0;
}

static int finish_connect(struct cfdp_tcp *tcp)
{
	int err = 0;
	socklen_t len = sizeof(err);
	int yes = 1;

	if (!tcp->connecting || tcp->fd < 0) {
		return 0;
	}
	if (getsockopt(tcp->fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) {
		return -1;
	}
	if (err == EINPROGRESS || err == EALREADY) {
		return 0;
	}
	if (err != 0) {
		session_reset(tcp, 1);
		return 0;
	}
	(void)setsockopt(tcp->fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
	tcp->connecting = 0;
	return 0;
}

static int read_packets(struct cfdp_tcp *tcp)
{
	if (!tcp->ready || tcp->fd < 0 || tcp->in_len >= sizeof(tcp->in)) {
		return 0;
	}
	for (;;) {
		ssize_t n = recv(tcp->fd, tcp->in + tcp->in_len, sizeof(tcp->in) - tcp->in_len, 0);

		if (n == 0) {
			session_reset(tcp, 1);
			return 0;
		}
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				return 0;
			}
			session_reset(tcp, 1);
			return 0;
		}
		tcp->in_len += (size_t)n;
		if (tcp->in_len >= sizeof(tcp->in)) {
			return 0;
		}
	}
}

int cfdp_tcp_open(struct cfdp_tcp **out, const struct cfdp_tcp_cfg *cfg)
{
	struct cfdp_tcp *tcp;
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int fd;
	int yes = 1;

	if (out == NULL || cfg == NULL || cfg->max_pdu < 16 || cfg->entity_octets < 1 ||
	    cfg->entity_octets > 8 || cfg->seq_octets < 1 || cfg->seq_octets > 8 ||
	    (cfg->cfdp_version != 1 && cfg->cfdp_version != 2)) {
		errno = EINVAL;
		return -1;
	}
	tcp = calloc(1, sizeof(*tcp));
	if (tcp == NULL) {
		return -1;
	}
	tcp->transport.ops = &tcp_ops;
	tcp->listen_fd = -1;
	tcp->fd = -1;
	tcp->listen_mode = cfg->listen ? 1 : 0;
	tcp->local_entity = cfg->local_entity;
	tcp->peer_entity = cfg->peer_entity;
	tcp->entity_octets = cfg->entity_octets;
	tcp->seq_octets = cfg->seq_octets;
	tcp->epp_protocol = cfg->epp_protocol ? cfg->epp_protocol : CFDP_EPP_PROTOCOL_CFDP;
	tcp->cfdp_version = cfg->cfdp_version;
	tcp->max_pdu = cfg->max_pdu;
	tcp->port = cfg->port;
	if (tcp->listen_mode) {
		fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0) {
			free(tcp);
			return -1;
		}
		(void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
		if (set_nonblock(fd) != 0) {
			close(fd);
			free(tcp);
			return -1;
		}
		memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port = htons(cfg->port);
		if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 1) != 0 ||
		    getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
			close(fd);
			free(tcp);
			return -1;
		}
		tcp->listen_fd = fd;
		tcp->port = ntohs(addr.sin_port);
	}
	*out = tcp;
	return 0;
}

void cfdp_tcp_close(struct cfdp_tcp *tcp)
{
	if (tcp == NULL) {
		return;
	}
	if (tcp->fd >= 0) {
		close(tcp->fd);
	}
	if (tcp->listen_fd >= 0) {
		close(tcp->listen_fd);
	}
	free(tcp);
}

struct cfdp_transport *cfdp_tcp_transport(struct cfdp_tcp *tcp)
{
	return tcp == NULL ? NULL : &tcp->transport;
}

int cfdp_tcp_pump(struct cfdp_tcp *tcp)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int fd;

	if (tcp == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (tcp->listen_mode && tcp->fd < 0 && tcp->listen_fd >= 0) {
		fd = accept(tcp->listen_fd, (struct sockaddr *)&addr, &len);
		if (fd >= 0 && begin_session(tcp, fd) != 0) {
			return -1;
		}
	}
	refuse_extra(tcp);
	if (!tcp->listen_mode && tcp->fd < 0) {
		if (try_connect(tcp) != 0) {
			return -1;
		}
	}
	if (finish_connect(tcp) != 0) {
		return -1;
	}
	if (tcp->fd < 0 || tcp->connecting) {
		return 0;
	}
	if (!tcp->ready) {
		if (write_config(tcp) != 0 || read_config(tcp) != 0) {
			session_reset(tcp, 1);
			return 0;
		}
	}
	if (tcp->ready) {
		read_packets(tcp);
	}
	return 0;
}

uint16_t cfdp_tcp_port(const struct cfdp_tcp *tcp)
{
	return tcp == NULL ? 0 : tcp->port;
}

unsigned cfdp_tcp_version(const struct cfdp_tcp *tcp)
{
	return tcp == NULL ? 0 : tcp->session_version;
}

unsigned cfdp_tcp_packets(const struct cfdp_tcp *tcp)
{
	return tcp == NULL ? 0 : tcp->packets;
}

int cfdp_tcp_last_header(const struct cfdp_tcp *tcp, uint8_t hdr[4])
{
	if (tcp == NULL || hdr == NULL || !tcp->have_hdr) {
		errno = EINVAL;
		return -1;
	}
	memcpy(hdr, tcp->last_hdr, 4);
	return 0;
}

void cfdp_tcp_drop(struct cfdp_tcp *tcp)
{
	if (tcp == NULL) {
		return;
	}
	session_reset(tcp, 1);
}

static int take_packet(struct cfdp_tcp *tcp, uint8_t *buf, size_t cap, size_t *n)
{
	size_t total;
	size_t data;

	if (tcp->in_len < 4) {
		errno = EAGAIN;
		return -1;
	}
	if (((tcp->in[0] >> 5) & 7u) != 7u || (tcp->in[0] & 0x03u) != 0x02u) {
		errno = EPROTO;
		return -1;
	}
	total = (size_t)((tcp->in[2] << 8) | tcp->in[3]);
	if (total < 4 || total > sizeof(tcp->in)) {
		errno = EPROTO;
		return -1;
	}
	if (tcp->in_len < total) {
		errno = EAGAIN;
		return -1;
	}
	data = total - 4u;
	if (data > cap || data > tcp->max_pdu) {
		errno = EMSGSIZE;
		return -1;
	}
	memcpy(tcp->last_hdr, tcp->in, 4);
	tcp->have_hdr = 1;
	if (data > 0) {
		memcpy(buf, tcp->in + 4, data);
	}
	memmove(tcp->in, tcp->in + total, tcp->in_len - total);
	tcp->in_len -= total;
	tcp->packets++;
	*n = data;
	return 0;
}

int cfdp_tcp_recv(struct cfdp_tcp *tcp, uint8_t *buf, size_t cap, size_t *n)
{
	if (tcp == NULL || buf == NULL || n == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (!tcp->ready) {
		errno = ENOTCONN;
		return -1;
	}
	return take_packet(tcp, buf, cap, n);
}

static int tcp_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_tcp *tcp = tcp_of(t);
	uint8_t pkt[65536];
	size_t at = 4;
	size_t mtu;
	unsigned i;
	ssize_t sent;

	(void)entity;
	if (tcp == NULL || iov == NULL) {
		errno = EINVAL;
		return -1;
	}
	mtu = tcp_ops.mtu(t, entity);
	if (mtu == 0 || tcp->fd < 0) {
		errno = EAGAIN;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0) {
			continue;
		}
		if (at + iov[i].iov_len > sizeof(pkt)) {
			errno = EMSGSIZE;
			return -1;
		}
		memcpy(pkt + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	if (at == 4 || at - 4u > mtu) {
		errno = EMSGSIZE;
		return -1;
	}
	pkt[0] = (uint8_t)(0xe0u | ((tcp->epp_protocol & 7u) << 2) | 0x02u);
	pkt[1] = 0;
	pkt[2] = (uint8_t)(at >> 8);
	pkt[3] = (uint8_t)at;
	sent = send(tcp->fd, pkt, at, MSG_NOSIGNAL);
	if (sent < 0) {
		return -1;
	}
	if ((size_t)sent != at) {
		errno = EIO;
		return -1;
	}
	return 0;
}

static int tcp_ready(const struct cfdp_transport *t)
{
	const struct cfdp_tcp *tcp = tcp_of(t);

	return tcp != NULL && tcp->ready && tcp->fd >= 0;
}

static size_t tcp_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	const struct cfdp_tcp *tcp = tcp_of(t);
	uint32_t mtu;

	(void)dest;
	if (!tcp_ready(t)) {
		return 0;
	}
	mtu = tcp->max_pdu < tcp->peer_max ? tcp->max_pdu : tcp->peer_max;
	return mtu;
}

static const struct cfdp_transport_ops tcp_ops = {
	.sendv = tcp_sendv,
	.is_ready = tcp_ready,
	.mtu = tcp_mtu,
};
