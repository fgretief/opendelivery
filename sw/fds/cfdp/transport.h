/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Transport operation table. The CFDP machines ask the peer's transport
 * whether it can carry a PDU and how large that PDU may be. They do not
 * open sockets themselves.
 */

#ifndef CFDP_TRANSPORT_H
#define CFDP_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>
#include <sys/uio.h>

struct cfdp_transport;

struct cfdp_transport_ops {
	int (*start)(struct cfdp_transport *t);
	void (*stop)(struct cfdp_transport *t);
	/* 0 on success. -1 with errno set. EAGAIN means the caller keeps the PDU. */
	int (*sendv)(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n);
	int (*is_ready)(const struct cfdp_transport *t);
	/* PDU size limit for this destination. 0 when the peer is not usable. */
	size_t (*mtu)(const struct cfdp_transport *t, uint64_t dest_entity);
};

struct cfdp_transport {
	const struct cfdp_transport_ops *ops;
};

#endif
