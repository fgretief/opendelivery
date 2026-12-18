/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * OpenLink packet ports. One CFDP PDU is the data field of one Space
 * Packet or one Encapsulation Packet. This code does not build an AOS,
 * TM, or TC transfer frame.
 */

#ifndef CFDP_OPENLINK_H
#define CFDP_OPENLINK_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_openlink;

struct cfdp_openlink_cfg {
	int tx_fd; /* datagram socket: packets leaving this entity */
	int rx_fd; /* datagram socket: packets arriving */
	size_t tx_packet; /* virtual-channel packet size for sends */
	size_t rx_packet; /* virtual-channel packet size for receives */
	int tx_is_uplink; /* clamp the send packet size to 1024 */
	int rx_is_uplink; /* clamp the receive packet size to 1024 */
	int encapsulation; /* 0 Space Packet, 1 Encapsulation Packet */
	uint16_t apid;
	uint8_t epp_protocol; /* 0 selects CFDP protocol id 3 */
	int contact;
};

int cfdp_openlink_open(struct cfdp_openlink **out, const struct cfdp_openlink_cfg *cfg);
void cfdp_openlink_close(struct cfdp_openlink *link);

struct cfdp_transport *cfdp_openlink_transport(struct cfdp_openlink *link);

void cfdp_openlink_set_contact(struct cfdp_openlink *link, int contact);

/* PDU budgets for the two directions. 0 when that packet size cannot hold a header. */
size_t cfdp_openlink_tx_mtu(const struct cfdp_openlink *link);
size_t cfdp_openlink_rx_mtu(const struct cfdp_openlink *link);

/* One extracted CFDP PDU. 0 and *n set, or -1 with EAGAIN when none is waiting. */
int cfdp_openlink_recv(struct cfdp_openlink *link, uint8_t *buf, size_t cap, size_t *n);

/* 0 Space Packet, 1 Encapsulation Packet, -1 when the buffer is not one packet. */
int cfdp_openlink_packet_kind(const uint8_t *pkt, size_t n);

#endif
