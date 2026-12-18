/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One ZeroMQ message is one CFDP PDU. The caller owns the context so two
 * inproc sockets can share it.
 */

#ifndef CFDP_ZMQ_H
#define CFDP_ZMQ_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_zmq;

int cfdp_zmq_open(struct cfdp_zmq **out, void *context, const char *endpoint, int bind, size_t mtu);
void cfdp_zmq_close(struct cfdp_zmq *zmq);

struct cfdp_transport *cfdp_zmq_transport(struct cfdp_zmq *zmq);

/* One PDU. 0 and *n set, or -1 with EAGAIN. */
int cfdp_zmq_recv(struct cfdp_zmq *zmq, uint8_t *buf, size_t cap, size_t *n);

#endif
