/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 2 (acknowledged) file sender. Closure is requested.
 * The first pass matches Class 1. EOF is repeated until it is acknowledged.
 * A NAK extent is read with pread at that offset and sent again.
 * The transfer finishes when Finished is acknowledged.
 */

#ifndef CFDP_SENDER2_H
#define CFDP_SENDER2_H

#include <stdint.h>

#include "sender1.h"

struct cfdp_sender2;

struct cfdp_sender2_cfg {
	struct cfdp_tx tx;
	struct cfdp_transport *transport;
	uint64_t dest_entity;
	int fd; /* -1 is allowed when file_size is 0. No file is read. */
	uint64_t file_size;
	unsigned checksum;
	uint32_t inactivity_ms;
	uint32_t ack_ms;
	unsigned ack_limit;
	const char *source_name;
	const char *dest_name;
	/* Copied onto the Metadata PDU. NULL when tlv_count is 0. */
	const struct cfdp_tlv *tlvs;
	size_t tlv_count;
	struct cfdp_indications *indications; /* NULL leaves the step result unchanged */
};

int cfdp_sender2_new(struct cfdp_sender2 **out, const struct cfdp_sender2_cfg *cfg);
void cfdp_sender2_free(struct cfdp_sender2 *sender);
int cfdp_sender2_matches(const struct cfdp_sender2 *sender, uint64_t sequence);
int cfdp_sender2_step(struct cfdp_sender2 *sender, uint64_t now_ms);
int cfdp_sender2_input(struct cfdp_sender2 *sender, const struct cfdp_pdu *pdu, uint64_t now_ms);

/* Asks the receiver for a NAK or a Keep Alive. response is CFDP_PROMPT_NAK or
 * CFDP_PROMPT_KEEPALIVE. The PDU goes out on the next step.
 */
int cfdp_sender2_prompt(struct cfdp_sender2 *sender, uint8_t response);

/* Progress from the last Keep Alive, or 0 when none has arrived. */
uint64_t cfdp_sender2_progress(const struct cfdp_sender2 *sender);
/* phase is meta, data, eof, wait, finished, or failed. */
void cfdp_sender2_snapshot(const struct cfdp_sender2 *sender, char *phase, size_t phase_cap,
			   uint64_t *offset, int *eof_acked);

/* Rebuilds a sender. The checksum of [0, offset) is read from the file.
 * phase is meta, data, eof, or wait. Returns 0, or -1.
 */
int cfdp_sender2_resume(struct cfdp_sender2 **out, const struct cfdp_sender2_cfg *cfg,
			const char *phase, uint64_t offset, int eof_acked);

/* Absolute monotonic millisecond deadline, or UINT64_MAX when no timer is armed. */
uint64_t cfdp_sender2_deadline(const struct cfdp_sender2 *sender);
const char *cfdp_sender2_state(const struct cfdp_sender2 *sender);

#endif
