/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Directory listing and proxy put. A listing request produces a listing
 * file, then (unless the Yamcs flag is set) a second Metadata PDU carrying
 * DirectoryListingResponse and OriginatingTransactionId. Proxy put becomes
 * a Class 1 sender transaction toward the named entity.
 */

#ifndef CFDP_USEROP_H
#define CFDP_USEROP_H

#include <stdint.h>

#include "filestore.h"
#include "pdu.h"
#include "transport.h"

struct cfdp_userop {
	struct cfdp_filestore *store;
	struct cfdp_transport *transport;
	uint64_t *sequence;
	uint64_t local_entity;
	uint64_t peer_entity;
	uint8_t entity_octets;
	uint8_t seq_octets;
	unsigned protocol;
	int crc;
	int yamcs_listing; /* 0 is the default: two transactions */
	unsigned checksum;
};

/* 1 when the Metadata carried a listing or proxy message and was handled.
 * 0 when it is an ordinary file Metadata. -1 when a recognised message
 * could not be performed.
 */
int cfdp_userop_offer(struct cfdp_userop *op, const struct cfdp_pdu *pdu, uint64_t now_ms);

#endif
