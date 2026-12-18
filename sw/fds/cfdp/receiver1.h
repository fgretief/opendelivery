/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 (unacknowledged) file receiver. It writes each File Data PDU
 * at the offset in the PDU and sends no reply. EOF checks the file that
 * was stored, holes included.
 */

#ifndef CFDP_RECEIVER1_H
#define CFDP_RECEIVER1_H

#include <stdint.h>

#include "pdu.h"

struct cfdp_receiver1;
struct cfdp_indications;

enum {
	CFDP_RX_AGAIN = 0, /* accepted, the transaction stays open */
	CFDP_RX_DONE = 1   /* EOF was checked */
};

/* fd is the file created for this transaction. The caller closes it.
 * file_size and checksum are the Metadata values. Returns 0, or -1.
 */
int cfdp_receiver1_new(struct cfdp_receiver1 **out, int fd, uint64_t source, uint64_t sequence,
		       uint64_t file_size, unsigned checksum);

/* claim 1 raises transaction and metadata-recv. Paths are copied. */
void cfdp_receiver1_attach(struct cfdp_receiver1 *receiver, struct cfdp_indications *bus, uint64_t dest,
			   const char *local_path, const char *remote_path, int claim);

void cfdp_receiver1_free(struct cfdp_receiver1 *receiver);

int cfdp_receiver1_matches(const struct cfdp_receiver1 *receiver, uint64_t source, uint64_t sequence);

/* File Data is pwrite at the PDU offset. EOF reads the stored file and
 * compares its size and checksum. Returns CFDP_RX_AGAIN, CFDP_RX_DONE,
 * or -1 when the transaction has failed. No PDU is produced.
 */
int cfdp_receiver1_input(struct cfdp_receiver1 *receiver, const struct cfdp_pdu *pdu);

/* "active", "finished", or "failed". */
const char *cfdp_receiver1_state(const struct cfdp_receiver1 *receiver);

/* received is the contiguous prefix that has been fsynced. */
void cfdp_receiver1_progress(const struct cfdp_receiver1 *receiver, char *phase, size_t phase_cap,
			     uint64_t *received);

/* Sets that prefix after a restart. Returns 0, or -1. */
int cfdp_receiver1_set_received(struct cfdp_receiver1 *receiver, uint64_t received);

#endif
