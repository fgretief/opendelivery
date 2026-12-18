/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One text record per CFDP transaction, under the daemon state directory.
 * The file bytes stay in the filestore. The record is replaced by writing
 * a temporary file in the same directory, fsyncing it, and renaming it.
 */

#ifndef CFDP_PERSIST_H
#define CFDP_PERSIST_H

#include <stddef.h>
#include <stdint.h>

#include "pdu.h"

#define CFDP_PERSIST_GAPS 64

struct cfdp_persist {
	uint64_t id;
	char role[16];
	int class_id;
	char phase[16];
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
	uint64_t file_size;
	uint64_t offset;
	unsigned checksum;
	uint32_t expected_sum;
	int eof_seen;
	int eof_acked;
	int finished_sent;
	int pdu_crc;
	unsigned protocol;
	uint8_t entity_octets;
	uint8_t seq_octets;
	uint32_t inactivity_ms;
	uint32_t ack_ms;
	uint32_t nak_ms;
	unsigned ack_limit;
	unsigned nak_limit;
	char local_path[256];
	char remote_path[256];
	size_t gap_n;
	struct cfdp_extent gaps[CFDP_PERSIST_GAPS];
};

/* state_dir is the directory that also holds the sequence file.
 * The record path is state_dir/tx/<source>-<sequence>/state.
 * Returns 0, or -1 with errno set.
 */
int cfdp_persist_save(const char *state_dir, const struct cfdp_persist *rec);
int cfdp_persist_load(const char *path, struct cfdp_persist *rec);
int cfdp_persist_remove(const char *state_dir, uint64_t source, uint64_t sequence);

/* Calls visit with the path of each state file. visit returning non-zero
 * stops the walk. A missing tx directory is an empty set. Returns 0, or -1.
 */
int cfdp_persist_list(const char *state_dir, int (*visit)(const char *path, void *user), void *user);

#endif
