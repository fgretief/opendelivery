/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * POSIX message queue. One message is one CFDP PDU. A contact queue, when
 * set, carries acquired (byte 1) and lost (byte 0).
 */

#ifndef CFDP_MQUEUE_H
#define CFDP_MQUEUE_H

#include <stddef.h>
#include <stdint.h>

#include "../transport.h"

struct cfdp_mqueue;

/* tx_name is this side's send queue. rx_name is the queue the peer writes.
 * contact_name NULL means the hop is ready as soon as the queues are open.
 * Otherwise ready follows acquired (byte 1) and lost (byte 0) on that queue.
 * msgsize is what mtu returns while the hop is ready.
 */
int cfdp_mqueue_open(struct cfdp_mqueue **out, const char *tx_name, const char *rx_name,
		     const char *contact_name, long msgsize);
void cfdp_mqueue_close(struct cfdp_mqueue *queue);

struct cfdp_transport *cfdp_mqueue_transport(struct cfdp_mqueue *queue);

/* One PDU. 0 and *n set, or -1 with EAGAIN. */
int cfdp_mqueue_recv(struct cfdp_mqueue *queue, uint8_t *buf, size_t cap, size_t *n);

#endif
