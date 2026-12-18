/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One TCP session. The peers exchange a config record, then each CFDP PDU
 * is the data field of one Encapsulation Packet.
 */

#ifndef CFDP_TCP_H
#define CFDP_TCP_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_tcp;

struct cfdp_tcp_cfg {
	int listen; /* 1 bind, 0 connect */
	const char *host; /* NULL is 127.0.0.1 */
	uint16_t port; /* 0 on a listener asks for a port */
	uint64_t local_entity;
	uint64_t peer_entity;
	uint8_t entity_octets;
	uint8_t seq_octets;
	uint8_t epp_protocol; /* 0 selects CFDP protocol id 3 */
	uint8_t cfdp_version; /* 1 or 2 */
	uint32_t max_pdu;
};

int cfdp_tcp_open(struct cfdp_tcp **out, const struct cfdp_tcp_cfg *cfg);
void cfdp_tcp_close(struct cfdp_tcp *tcp);

struct cfdp_transport *cfdp_tcp_transport(struct cfdp_tcp *tcp);

/* Accept, connect, finish the config exchange, and read packets. */
int cfdp_tcp_pump(struct cfdp_tcp *tcp);

uint16_t cfdp_tcp_port(const struct cfdp_tcp *tcp);

/* Lower of the two advertised CFDP versions, or 0 before the exchange. */
unsigned cfdp_tcp_version(const struct cfdp_tcp *tcp);

unsigned cfdp_tcp_packets(const struct cfdp_tcp *tcp);

/* 4-octet Encapsulation header of the last packet taken by cfdp_tcp_recv. */
int cfdp_tcp_last_header(const struct cfdp_tcp *tcp, uint8_t hdr[4]);

/* Drop the session. A client tries again on the next pump. A listener waits. */
void cfdp_tcp_drop(struct cfdp_tcp *tcp);

/* One CFDP PDU. 0 and *n set, or -1 with EAGAIN when none is waiting. */
int cfdp_tcp_recv(struct cfdp_tcp *tcp, uint8_t *buf, size_t cap, size_t *n);

#endif
