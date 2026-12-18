/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 2 file receiver. Missing octets stay in an interval list.
 * The NAK is deferred until EOF. Finished is sent only when that list
 * is empty and the stored checksum matches. EOF and Finished are
 * acknowledged.
 */

#ifndef CFDP_RECEIVER2_H
#define CFDP_RECEIVER2_H

#include <stdint.h>

#include "sender1.h"

struct cfdp_receiver2;

struct cfdp_receiver2_cfg {
	struct cfdp_tx tx;
	struct cfdp_transport *transport;
	uint64_t peer_entity;
	int fd;
	uint64_t file_size;
	unsigned checksum;
	uint32_t inactivity_ms;
	uint32_t ack_ms;
	uint32_t nak_ms;
	unsigned ack_limit;
	unsigned nak_limit;
	struct cfdp_indications *indications; /* NULL leaves the step result unchanged */
	const char *local_path;
	const char *remote_path;
	int resume; /* 1 skips transaction and metadata-recv */
};

int cfdp_receiver2_new(struct cfdp_receiver2 **out, const struct cfdp_receiver2_cfg *cfg);
void cfdp_receiver2_free(struct cfdp_receiver2 *receiver);
int cfdp_receiver2_matches(const struct cfdp_receiver2 *receiver, uint64_t source, uint64_t sequence);
int cfdp_receiver2_input(struct cfdp_receiver2 *receiver, const struct cfdp_pdu *pdu, uint64_t now_ms);

/* Remembers a TLV to put on Finished. value is copied. */
int cfdp_receiver2_add_tlv(struct cfdp_receiver2 *receiver, uint8_t type, const uint8_t *value,
			   uint8_t len);
int cfdp_receiver2_step(struct cfdp_receiver2 *receiver, uint64_t now_ms);

/* phase is active, finished, or failed. gaps receives the missing extents. */
void cfdp_receiver2_progress(const struct cfdp_receiver2 *receiver, char *phase, size_t phase_cap,
			     struct cfdp_extent *gaps, size_t gap_cap, size_t *gap_n, int *eof_seen,
			     int *finished_sent, uint32_t *expected_sum);

/* Replaces the gap list created by cfdp_receiver2_new. An unseen EOF with
 * holes queues a NAK. Returns 0, or -1.
 */
int cfdp_receiver2_restore(struct cfdp_receiver2 *receiver, const struct cfdp_extent *gaps, size_t gap_n,
			   int eof_seen, int finished_sent, uint32_t expected_sum);
uint64_t cfdp_receiver2_deadline(const struct cfdp_receiver2 *receiver);
const char *cfdp_receiver2_state(const struct cfdp_receiver2 *receiver);

#endif
