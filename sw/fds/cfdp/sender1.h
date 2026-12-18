/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 (unacknowledged) file sender. Closure is not requested.
 * One call of cfdp_sender1_step queues one PDU.
 */

#ifndef CFDP_SENDER1_H
#define CFDP_SENDER1_H

#include <stdint.h>

#include "pdu.h"
#include "transport.h"

struct cfdp_sender1;
struct cfdp_indications;

struct cfdp_sender1_cfg {
	struct cfdp_tx tx;
	struct cfdp_transport *transport;
	uint64_t dest_entity;
	int fd; /* -1 is allowed when file_size is 0. No file is read. */
	uint64_t file_size;
	unsigned checksum;
	uint32_t inactivity_ms; /* 0 disables the timer */
	const char *source_name;
	const char *dest_name;
	/* Copied onto the Metadata PDU. NULL when tlv_count is 0. */
	const struct cfdp_tlv *tlvs;
	size_t tlv_count;
	struct cfdp_indications *indications; /* NULL leaves the step result unchanged */
};

enum {
	CFDP_STEP_AGAIN = 0,   /* one PDU was queued, the transaction continues */
	CFDP_STEP_DONE = 1,    /* EOF was queued */
	CFDP_STEP_HELD = 2,    /* peer not ready, or mtu is 0 */
	CFDP_STEP_BLOCKED = 3, /* send would block; the same PDU is retried */
	CFDP_STEP_WAIT = 4     /* nothing to send; a timer is armed */
};

/* The caller keeps fd open until cfdp_sender1_free. Returns 0, or -1. */
int cfdp_sender1_new(struct cfdp_sender1 **out, const struct cfdp_sender1_cfg *cfg);

void cfdp_sender1_free(struct cfdp_sender1 *sender);

/* now_ms is CLOCK_MONOTONIC in milliseconds. The inactivity timer does not
 * advance while the peer is held. Returns a CFDP_STEP_* value, or -1 when
 * the transaction has failed.
 */
int cfdp_sender1_step(struct cfdp_sender1 *sender, uint64_t now_ms);

/* "active", "finished", or "failed". */
const char *cfdp_sender1_state(const struct cfdp_sender1 *sender);

/* phase is meta, data, eof, finished, or failed. offset is the next unsent octet. */
void cfdp_sender1_progress(const struct cfdp_sender1 *sender, char *phase, size_t phase_cap,
			   uint64_t *offset);

/* Rebuilds a sender at phase and offset. The checksum of [0, offset) is read
 * from the file. phase is meta, data, or eof. Returns 0, or -1.
 */
int cfdp_sender1_resume(struct cfdp_sender1 **out, const struct cfdp_sender1_cfg *cfg,
			const char *phase, uint64_t offset);

#endif
