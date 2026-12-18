/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One IPv4 UDP socket. One datagram carries one CFDP PDU.
 */

#ifndef CFDP_UDP_H
#define CFDP_UDP_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_udp;

/* Binds host:port. port 0 asks the kernel for a port. host NULL is 0.0.0.0.
 * Returns 0, or -1 with errno set.
 */
int cfdp_udp_open(struct cfdp_udp **out, const char *host, uint16_t port);

void cfdp_udp_close(struct cfdp_udp *udp);

/* Records where entity is reached and probes that path's MTU. */
int cfdp_udp_add_peer(struct cfdp_udp *udp, uint64_t entity, const char *host, uint16_t port);

struct cfdp_transport *cfdp_udp_transport(struct cfdp_udp *udp);

int cfdp_udp_fd(const struct cfdp_udp *udp);

/* Bound port, host order. */
uint16_t cfdp_udp_port(const struct cfdp_udp *udp);

/* One datagram. 0 and *n set, or -1 with EAGAIN when nothing is waiting. */
int cfdp_udp_recv(struct cfdp_udp *udp, uint8_t *buf, size_t cap, size_t *n);

/* ready 0 holds every send. The socket stays open. */
void cfdp_udp_set_ready(struct cfdp_udp *udp, int ready);

#endif
