/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Packet user of OpenLink. A downlink send is one Space Packet or one
 * Encapsulation Packet on the AOS or TM packet port. An uplink receive
 * is one packet from the TC packet port, and its data field is one CFDP
 * PDU. Transfer frames and COP-1 stay in OpenLink.
 *
 * Encapsulation uses a 4-octet header, length-of-length 10. The 16-bit
 * length in octets 2 and 3 counts the header. Protocol id 3 is CFDP.
 * A TC packet size above 1024 is clamped before the PDU budget is computed.
 */

#define _GNU_SOURCE

#include "openlink.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CFDP_TC_PACKET_MAX 1024u
#define CFDP_EPP_PROTOCOL_CFDP 3u
#define CFDP_SPP_HEADER 6u
#define CFDP_EPP_HEADER 4u

struct cfdp_openlink {
	struct cfdp_transport transport;
	int tx_fd;
	int rx_fd;
	size_t tx_mtu;
	size_t rx_mtu;
	int encapsulation;
	uint16_t apid;
	uint8_t epp_protocol;
	int contact;
	uint16_t seq;
};

static const struct cfdp_transport_ops openlink_ops;

static struct cfdp_openlink *link_of(const struct cfdp_transport *t)
{
	return (struct cfdp_openlink *)t;
}

static size_t header_len(int encapsulation)
{
	return encapsulation ? CFDP_EPP_HEADER : CFDP_SPP_HEADER;
}

static size_t pdu_budget(size_t packet, int uplink, int encapsulation)
{
	size_t head = header_len(encapsulation);

	if (uplink && packet > CFDP_TC_PACKET_MAX) {
		packet = CFDP_TC_PACKET_MAX;
	}
	if (packet <= head) {
		return 0;
	}
	return packet - head;
}

static int wrap_space(const struct cfdp_openlink *link, const uint8_t *pdu, size_t n, uint8_t *dst,
		      size_t cap)
{
	uint16_t apid = (uint16_t)(link->apid & 0x7ffu);

	if (n > 65536u || cap < CFDP_SPP_HEADER + n) {
		errno = EMSGSIZE;
		return -1;
	}
	dst[0] = (uint8_t)((apid >> 8) & 0x07u);
	dst[1] = (uint8_t)apid;
	dst[2] = (uint8_t)(0xc0u | ((link->seq >> 8) & 0x3fu));
	dst[3] = (uint8_t)link->seq;
	dst[4] = (uint8_t)((n - 1u) >> 8);
	dst[5] = (uint8_t)(n - 1u);
	memcpy(dst + CFDP_SPP_HEADER, pdu, n);
	return (int)(CFDP_SPP_HEADER + n);
}

static int wrap_epp(const struct cfdp_openlink *link, const uint8_t *pdu, size_t n, uint8_t *dst,
		     size_t cap)
{
	size_t total = CFDP_EPP_HEADER + n;
	uint8_t protocol = link->epp_protocol;

	if (total > 65535u || cap < total) {
		errno = EMSGSIZE;
		return -1;
	}
	dst[0] = (uint8_t)(0xe0u | ((protocol & 7u) << 2) | 0x02u);
	dst[1] = 0;
	dst[2] = (uint8_t)(total >> 8);
	dst[3] = (uint8_t)total;
	memcpy(dst + CFDP_EPP_HEADER, pdu, n);
	return (int)total;
}

int cfdp_openlink_packet_kind(const uint8_t *pkt, size_t n)
{
	unsigned version;
	size_t total;

	if (pkt == NULL || n == 0) {
		return -1;
	}
	version = (unsigned)pkt[0] >> 5;
	if (version == 0) {
		if (n < CFDP_SPP_HEADER) {
			return -1;
		}
		total = CFDP_SPP_HEADER + (size_t)((pkt[4] << 8) | pkt[5]) + 1u;
		return total == n ? 0 : -1;
	}
	if (version == 7 && (pkt[0] & 0x03u) == 0x02u) {
		if (n < CFDP_EPP_HEADER) {
			return -1;
		}
		total = (size_t)((pkt[2] << 8) | pkt[3]);
		return total == n && total >= CFDP_EPP_HEADER ? 1 : -1;
	}
	return -1;
}

static int unwrap(const uint8_t *pkt, size_t n, uint8_t *dst, size_t cap, size_t *out)
{
	int kind = cfdp_openlink_packet_kind(pkt, n);
	size_t head;
	size_t data;

	if (kind < 0) {
		errno = EPROTO;
		return -1;
	}
	head = kind == 0 ? CFDP_SPP_HEADER : CFDP_EPP_HEADER;
	data = n - head;
	if (data > cap) {
		errno = EMSGSIZE;
		return -1;
	}
	if (data > 0) {
		memcpy(dst, pkt + head, data);
	}
	*out = data;
	return 0;
}

int cfdp_openlink_open(struct cfdp_openlink **out, const struct cfdp_openlink_cfg *cfg)
{
	struct cfdp_openlink *link;

	if (out == NULL || cfg == NULL || cfg->tx_fd < 0 || cfg->rx_fd < 0) {
		errno = EINVAL;
		return -1;
	}
	link = calloc(1, sizeof(*link));
	if (link == NULL) {
		return -1;
	}
	link->transport.ops = &openlink_ops;
	link->tx_fd = cfg->tx_fd;
	link->rx_fd = cfg->rx_fd;
	link->encapsulation = cfg->encapsulation ? 1 : 0;
	link->apid = cfg->apid;
	link->epp_protocol = cfg->epp_protocol ? cfg->epp_protocol : CFDP_EPP_PROTOCOL_CFDP;
	link->contact = cfg->contact ? 1 : 0;
	link->tx_mtu = pdu_budget(cfg->tx_packet, cfg->tx_is_uplink, link->encapsulation);
	link->rx_mtu = pdu_budget(cfg->rx_packet, cfg->rx_is_uplink, link->encapsulation);
	*out = link;
	return 0;
}

void cfdp_openlink_close(struct cfdp_openlink *link)
{
	free(link);
}

struct cfdp_transport *cfdp_openlink_transport(struct cfdp_openlink *link)
{
	return link == NULL ? NULL : &link->transport;
}

void cfdp_openlink_set_contact(struct cfdp_openlink *link, int contact)
{
	if (link != NULL) {
		link->contact = contact ? 1 : 0;
	}
}

size_t cfdp_openlink_tx_mtu(const struct cfdp_openlink *link)
{
	return link == NULL ? 0 : link->tx_mtu;
}

size_t cfdp_openlink_rx_mtu(const struct cfdp_openlink *link)
{
	return link == NULL ? 0 : link->rx_mtu;
}

static int openlink_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_openlink *link = link_of(t);
	uint8_t pdu[2048];
	uint8_t pkt[2048 + 8];
	size_t at = 0;
	unsigned i;
	int wrapped;
	ssize_t sent;

	(void)entity;
	if (link == NULL || iov == NULL || n == 0) {
		errno = EINVAL;
		return -1;
	}
	if (!link->contact || link->tx_mtu == 0) {
		errno = ENOTCONN;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0) {
			continue;
		}
		if (at + iov[i].iov_len > sizeof(pdu) || at + iov[i].iov_len > link->tx_mtu) {
			errno = EMSGSIZE;
			return -1;
		}
		memcpy(pdu + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	if (at == 0 || at > link->tx_mtu) {
		errno = EMSGSIZE;
		return -1;
	}
	if (link->encapsulation) {
		wrapped = wrap_epp(link, pdu, at, pkt, sizeof(pkt));
	} else {
		wrapped = wrap_space(link, pdu, at, pkt, sizeof(pkt));
	}
	if (wrapped < 0) {
		return -1;
	}
	sent = send(link->tx_fd, pkt, (size_t)wrapped, MSG_NOSIGNAL);
	if (sent < 0) {
		return -1;
	}
	if (sent != wrapped) {
		errno = EIO;
		return -1;
	}
	link->seq = (uint16_t)((link->seq + 1u) & 0x3fffu);
	return 0;
}

static int openlink_ready(const struct cfdp_transport *t)
{
	const struct cfdp_openlink *link = link_of(t);

	return link != NULL && link->contact && link->tx_mtu > 0;
}

static size_t openlink_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	const struct cfdp_openlink *link = link_of(t);

	(void)dest;
	if (!openlink_ready(t)) {
		return 0;
	}
	return link->tx_mtu;
}

static const struct cfdp_transport_ops openlink_ops = {
	.sendv = openlink_sendv,
	.is_ready = openlink_ready,
	.mtu = openlink_mtu,
};

int cfdp_openlink_recv(struct cfdp_openlink *link, uint8_t *buf, size_t cap, size_t *n)
{
	uint8_t pkt[4096];
	ssize_t got;

	if (link == NULL || buf == NULL || n == NULL) {
		errno = EINVAL;
		return -1;
	}
	got = recv(link->rx_fd, pkt, sizeof(pkt), 0);
	if (got < 0) {
		return -1;
	}
	return unwrap(pkt, (size_t)got, buf, cap, n);
}
