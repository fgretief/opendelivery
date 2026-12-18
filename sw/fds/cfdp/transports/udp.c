/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * IPv4 UDP binding. sendmsg keeps the caller's vectors. The path MTU is
 * read with IP_MTU after a short connect, then the socket is unconnected
 * so later sends still name their destination. IP_PMTUDISC_DO is set so
 * the kernel does not fragment a PDU that no longer fits.
 */

#define _GNU_SOURCE

#include "udp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CFDP_UDP_PEERS 8
#define CFDP_UDP_FALLBACK_MTU 1472u /* 1500 - 20 - 8 */

struct cfdp_udp_peer {
	int used;
	uint64_t entity;
	struct sockaddr_in addr;
	size_t mtu;
};

struct cfdp_udp {
	struct cfdp_transport transport;
	int fd;
	int ready;
	uint16_t port;
	struct cfdp_udp_peer peers[CFDP_UDP_PEERS];
};

static struct cfdp_udp *udp_of(const struct cfdp_transport *t)
{
	return (struct cfdp_udp *)t;
}

static struct cfdp_udp_peer *find_peer(struct cfdp_udp *udp, uint64_t entity)
{
	int i;

	for (i = 0; i < CFDP_UDP_PEERS; i++) {
		if (udp->peers[i].used && udp->peers[i].entity == entity) {
			return &udp->peers[i];
		}
	}
	return NULL;
}

static size_t cap_mtu(size_t mtu);

/* IP_MTU is the path MTU, including the IP header. The UDP payload is 28
 * octets smaller. connect(AF_UNSPEC) dissolves the association and returns
 * an error; that error is expected.
 */
static size_t probe_mtu(int fd, const struct sockaddr_in *peer)
{
	struct sockaddr_in gone;
	int mtu = 0;
	socklen_t len = sizeof(mtu);

	if (connect(fd, (const struct sockaddr *)peer, sizeof(*peer)) != 0) {
		return cap_mtu(CFDP_UDP_FALLBACK_MTU);
	}
	if (getsockopt(fd, IPPROTO_IP, IP_MTU, &mtu, &len) != 0 || mtu < 28) {
		mtu = 1500;
	}
	memset(&gone, 0, sizeof(gone));
	gone.sin_family = AF_UNSPEC;
	(void)connect(fd, (const struct sockaddr *)&gone, sizeof(gone));
	return cap_mtu((size_t)mtu - 28u);
}

/* FDSD_MTU caps the UDP payload. The loopback path MTU is otherwise large
 * enough that a small file is one datagram.
 */
static size_t cap_mtu(size_t mtu)
{
	const char *env = getenv("FDSD_MTU");
	char *end = NULL;
	unsigned long cap;

	if (env == NULL || env[0] == '\0') {
		return mtu;
	}
	errno = 0;
	cap = strtoul(env, &end, 10);
	if (end == env || *end != '\0' || errno != 0 || cap < 32ul) {
		return mtu;
	}
	if (mtu > cap) {
		return (size_t)cap;
	}
	return mtu;
}

static int udp_start(struct cfdp_transport *t)
{
	struct cfdp_udp *udp = udp_of(t);

	return udp->fd >= 0 ? 0 : -1;
}

static void udp_stop(struct cfdp_transport *t)
{
	struct cfdp_udp *udp = udp_of(t);

	if (udp->fd >= 0) {
		close(udp->fd);
		udp->fd = -1;
	}
	udp->ready = 0;
}

static int udp_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_udp *udp = udp_of(t);
	struct cfdp_udp_peer *peer;
	struct msghdr msg;
	ssize_t sent;

	if (!udp->ready || udp->fd < 0) {
		errno = ENETDOWN;
		return -1;
	}
	if (iov == NULL || n == 0) {
		errno = EINVAL;
		return -1;
	}
	peer = find_peer(udp, entity);
	if (peer == NULL) {
		errno = EHOSTUNREACH;
		return -1;
	}
	memset(&msg, 0, sizeof(msg));
	msg.msg_name = &peer->addr;
	msg.msg_namelen = sizeof(peer->addr);
	msg.msg_iov = (struct iovec *)iov;
	msg.msg_iovlen = n;
	sent = sendmsg(udp->fd, &msg, 0);
	if (sent < 0) {
		return -1;
	}
	return 0;
}

static int udp_is_ready(const struct cfdp_transport *t)
{
	const struct cfdp_udp *udp = udp_of(t);

	return udp->ready && udp->fd >= 0;
}

static size_t udp_mtu(const struct cfdp_transport *t, uint64_t dest_entity)
{
	struct cfdp_udp *udp = udp_of(t);
	struct cfdp_udp_peer *peer;

	if (!udp->ready || udp->fd < 0) {
		return 0;
	}
	peer = find_peer(udp, dest_entity);
	if (peer == NULL) {
		return 0;
	}
	return peer->mtu;
}

static const struct cfdp_transport_ops udp_ops = {
	.start = udp_start,
	.stop = udp_stop,
	.sendv = udp_sendv,
	.is_ready = udp_is_ready,
	.mtu = udp_mtu,
};

int cfdp_udp_open(struct cfdp_udp **out, const char *host, uint16_t port)
{
	struct cfdp_udp *udp;
	struct sockaddr_in addr;
	int fd;
	int discover = IP_PMTUDISC_DO;
	socklen_t len;

	if (out == NULL) {
		errno = EINVAL;
		return -1;
	}
	*out = NULL;
	udp = calloc(1, sizeof(*udp));
	if (udp == NULL) {
		return -1;
	}
	udp->fd = -1;
	udp->transport.ops = &udp_ops;
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		free(udp);
		return -1;
	}
	if (setsockopt(fd, IPPROTO_IP, IP_MTU_DISCOVER, &discover, sizeof(discover)) != 0) {
		close(fd);
		free(udp);
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	if (host == NULL || host[0] == '\0') {
		addr.sin_addr.s_addr = htonl(INADDR_ANY);
	} else if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
		close(fd);
		free(udp);
		errno = EINVAL;
		return -1;
	}
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
		close(fd);
		free(udp);
		return -1;
	}
	len = sizeof(addr);
	if (getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
		close(fd);
		free(udp);
		return -1;
	}
	udp->fd = fd;
	udp->port = ntohs(addr.sin_port);
	udp->ready = 1;
	*out = udp;
	return 0;
}

void cfdp_udp_close(struct cfdp_udp *udp)
{
	if (udp == NULL) {
		return;
	}
	udp_stop(&udp->transport);
	free(udp);
}

int cfdp_udp_add_peer(struct cfdp_udp *udp, uint64_t entity, const char *host, uint16_t port)
{
	struct cfdp_udp_peer *peer;
	struct sockaddr_in addr;
	int i;

	if (udp == NULL || udp->fd < 0 || host == NULL) {
		errno = EINVAL;
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(port);
	if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
		errno = EINVAL;
		return -1;
	}
	peer = find_peer(udp, entity);
	if (peer == NULL) {
		for (i = 0; i < CFDP_UDP_PEERS; i++) {
			if (!udp->peers[i].used) {
				peer = &udp->peers[i];
				break;
			}
		}
	}
	if (peer == NULL) {
		errno = ENOSPC;
		return -1;
	}
	peer->used = 1;
	peer->entity = entity;
	peer->addr = addr;
	peer->mtu = probe_mtu(udp->fd, &addr);
	return 0;
}

struct cfdp_transport *cfdp_udp_transport(struct cfdp_udp *udp)
{
	return udp == NULL ? NULL : &udp->transport;
}

int cfdp_udp_fd(const struct cfdp_udp *udp)
{
	return udp == NULL ? -1 : udp->fd;
}

uint16_t cfdp_udp_port(const struct cfdp_udp *udp)
{
	return udp == NULL ? 0 : udp->port;
}

int cfdp_udp_recv(struct cfdp_udp *udp, uint8_t *buf, size_t cap, size_t *n)
{
	ssize_t got;

	if (udp == NULL || udp->fd < 0 || buf == NULL || n == NULL || cap == 0) {
		errno = EINVAL;
		return -1;
	}
	got = recv(udp->fd, buf, cap, 0);
	if (got < 0) {
		return -1;
	}
	*n = (size_t)got;
	return 0;
}

void cfdp_udp_set_ready(struct cfdp_udp *udp, int ready)
{
	if (udp == NULL) {
		return;
	}
	udp->ready = ready ? 1 : 0;
}
