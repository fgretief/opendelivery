/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 receiver (CFDP 4.6.1, unacknowledged mode). A missing segment
 * stays a hole and reads back as zero, so the EOF checksum fails
 * (CFDP 2.3.1). This machine sends no NAK and no Finished.
 */

#define _GNU_SOURCE

#include "receiver1.h"

#include "checksum.h"
#include "indicate.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
	PH_OPEN = 0,
	PH_DONE,
	PH_FAIL
};

struct cfdp_receiver1 {
	int fd;
	uint64_t source;
	uint64_t sequence;
	uint64_t file_size;
	unsigned checksum;
	uint64_t received;
	int phase;
	struct cfdp_indications *indications;
	uint64_t dest;
	char local_path[256];
	char remote_path[256];
	int eof_raised;
	int fault_raised;
	int finished_raised;
};

int cfdp_receiver1_new(struct cfdp_receiver1 **out, int fd, uint64_t source, uint64_t sequence,
		       uint64_t file_size, unsigned checksum)
{
	struct cfdp_receiver1 *receiver;

	if (out == NULL || fd < 0) {
		return -1;
	}
	if (checksum != CFDP_CHECKSUM_MODULAR && checksum != CFDP_CHECKSUM_CRC32C &&
	    checksum != CFDP_CHECKSUM_NULL) {
		errno = EINVAL;
		return -1;
	}
	receiver = calloc(1, sizeof(*receiver));
	if (receiver == NULL) {
		return -1;
	}
	receiver->fd = fd;
	receiver->source = source;
	receiver->sequence = sequence;
	receiver->file_size = file_size;
	receiver->checksum = checksum;
	receiver->phase = PH_OPEN;
	*out = receiver;
	return 0;
}

static void copy_path(char *dst, const char *src)
{
	size_t n = 0;

	if (src != NULL) {
		n = strlen(src);
		if (n > 255) {
			n = 255;
		}
		memcpy(dst, src, n);
	}
	dst[n] = '\0';
}

static void raise_r1(struct cfdp_receiver1 *receiver, int type, uint64_t offset, int condition, int success,
		     const char *carrier)
{
	cfdp_raise(receiver->indications, type, receiver->source, receiver->sequence, receiver->dest, offset,
		   receiver->file_size, condition, success, CFDP_IND_TO_US, 1, receiver->local_path,
		   receiver->remote_path, carrier);
}

void cfdp_receiver1_attach(struct cfdp_receiver1 *receiver, struct cfdp_indications *bus, uint64_t dest,
			   const char *local_path, const char *remote_path, int claim)
{
	if (receiver == NULL) {
		return;
	}
	receiver->indications = bus;
	receiver->dest = dest;
	copy_path(receiver->local_path, local_path);
	copy_path(receiver->remote_path, remote_path);
	if (bus == NULL || !claim || receiver->finished_raised) {
		return;
	}
	raise_r1(receiver, CFDP_IND_TRANSACTION, 0, CFDP_COND_NO_ERROR, 0, "");
	raise_r1(receiver, CFDP_IND_METADATA_RECV, 0, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_METADATA);
}

void cfdp_receiver1_free(struct cfdp_receiver1 *receiver)
{
	free(receiver);
}

int cfdp_receiver1_matches(const struct cfdp_receiver1 *receiver, uint64_t source, uint64_t sequence)
{
	if (receiver == NULL || receiver->phase != PH_OPEN) {
		return 0;
	}
	return receiver->source == source && receiver->sequence == sequence;
}

const char *cfdp_receiver1_state(const struct cfdp_receiver1 *receiver)
{
	if (receiver == NULL || receiver->phase == PH_FAIL) {
		return "failed";
	}
	if (receiver->phase == PH_DONE) {
		return "finished";
	}
	return "active";
}

void cfdp_receiver1_progress(const struct cfdp_receiver1 *receiver, char *phase, size_t phase_cap,
			     uint64_t *received)
{
	if (phase != NULL && phase_cap > 0) {
		snprintf(phase, phase_cap, "%s", cfdp_receiver1_state(receiver));
	}
	if (received != NULL) {
		*received = receiver == NULL ? 0 : receiver->received;
	}
}

int cfdp_receiver1_set_received(struct cfdp_receiver1 *receiver, uint64_t received)
{
	if (receiver == NULL || received > receiver->file_size) {
		errno = EINVAL;
		return -1;
	}
	receiver->received = received;
	return 0;
}

static void finish_r1(struct cfdp_receiver1 *receiver, int condition, int success)
{
	if (receiver->finished_raised) {
		return;
	}
	receiver->finished_raised = 1;
	if (condition != CFDP_COND_NO_ERROR && !receiver->fault_raised) {
		receiver->fault_raised = 1;
		raise_r1(receiver, CFDP_IND_FAULT, receiver->received, condition, 0, "");
	}
	raise_r1(receiver, CFDP_IND_TRANSACTION_FINISHED, receiver->received, condition, success, "");
}

static int fail(struct cfdp_receiver1 *receiver)
{
	if (receiver->phase != PH_FAIL && receiver->phase != PH_DONE) {
		receiver->phase = PH_FAIL;
		finish_r1(receiver, CFDP_COND_NO_ERROR, 0);
	}
	return -1;
}

static int fail_cond(struct cfdp_receiver1 *receiver, int condition)
{
	if (receiver->phase == PH_FAIL || receiver->phase == PH_DONE) {
		return receiver->phase == PH_DONE ? CFDP_RX_DONE : -1;
	}
	receiver->phase = PH_FAIL;
	finish_r1(receiver, condition, 0);
	return -1;
}

static int write_at(int fd, uint64_t offset, const uint8_t *data, size_t len)
{
	size_t wrote = 0;

	while (wrote < len) {
		ssize_t n = pwrite(fd, data + wrote, len - wrote, (off_t)(offset + wrote));

		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}
		if (n == 0) {
			errno = EIO;
			return -1;
		}
		wrote += (size_t)n;
	}
	if (len > 0 && fdatasync(fd) != 0) {
		return -1;
	}
	return 0;
}

/* The checksum is of the bytes stored, not of the PDUs that arrived.
 * A hole reserved by fallocate contributes zero octets.
 */
static int stored_checksum(int fd, uint64_t size, unsigned type, uint32_t *out)
{
	struct cfdp_modular modular;
	struct cfdp_crc32c crc;
	uint8_t buf[8192];
	uint64_t at = 0;

	cfdp_modular_reset(&modular);
	cfdp_crc32c_reset(&crc);
	while (at < size) {
		size_t n = sizeof(buf);
		ssize_t got;

		if ((uint64_t)n > size - at) {
			n = (size_t)(size - at);
		}
		got = pread(fd, buf, n, (off_t)at);
		if (got != (ssize_t)n) {
			return -1;
		}
		if (type == CFDP_CHECKSUM_MODULAR) {
			cfdp_modular_update(&modular, buf, n);
		} else if (type == CFDP_CHECKSUM_CRC32C) {
			cfdp_crc32c_update(&crc, buf, n);
		}
		at += n;
	}
	if (type == CFDP_CHECKSUM_MODULAR) {
		*out = cfdp_modular_result(modular);
	} else if (type == CFDP_CHECKSUM_CRC32C) {
		*out = cfdp_crc32c_result(crc);
	} else {
		*out = 0;
	}
	return 0;
}

static int take_file_data(struct cfdp_receiver1 *receiver, const struct cfdp_pdu *pdu)
{
	if (pdu->file_data_len > 0 && pdu->file_data == NULL) {
		return fail(receiver);
	}
	if (pdu->file_data_len > 0 && pdu->offset + pdu->file_data_len < pdu->offset) {
		return fail(receiver);
	}
	if (write_at(receiver->fd, pdu->offset, pdu->file_data, pdu->file_data_len) != 0) {
		return fail(receiver);
	}
	if (pdu->file_data_len > 0) {
		raise_r1(receiver, CFDP_IND_FILE_SEGMENT_RECV, pdu->offset, CFDP_COND_NO_ERROR, 0, "");
	}
	if (pdu->offset <= receiver->received) {
		uint64_t end = pdu->offset + pdu->file_data_len;

		if (end > receiver->received) {
			receiver->received = end;
		}
	}
	return CFDP_RX_AGAIN;
}

static void note_eof(struct cfdp_receiver1 *receiver, int condition)
{
	if (receiver->eof_raised) {
		return;
	}
	receiver->eof_raised = 1;
	raise_r1(receiver, CFDP_IND_EOF_RECV, receiver->received, condition, 0, CFDP_IND_CARRIER_EOF);
}

static int take_eof(struct cfdp_receiver1 *receiver, const struct cfdp_pdu *pdu)
{
	struct stat st;
	uint32_t sum = 0;

	if (pdu->condition != CFDP_COND_NO_ERROR) {
		note_eof(receiver, pdu->condition);
		return fail_cond(receiver, pdu->condition);
	}
	if (fstat(receiver->fd, &st) != 0 || st.st_size < 0) {
		note_eof(receiver, CFDP_COND_NO_ERROR);
		return fail(receiver);
	}
	if ((uint64_t)st.st_size != pdu->file_size || pdu->file_size != receiver->file_size) {
		note_eof(receiver, CFDP_COND_FILESIZE);
		return fail_cond(receiver, CFDP_COND_FILESIZE);
	}
	if (stored_checksum(receiver->fd, pdu->file_size, receiver->checksum, &sum) != 0) {
		note_eof(receiver, CFDP_COND_CHECKSUM);
		return fail_cond(receiver, CFDP_COND_CHECKSUM);
	}
	if (sum != pdu->file_checksum) {
		note_eof(receiver, CFDP_COND_CHECKSUM);
		return fail_cond(receiver, CFDP_COND_CHECKSUM);
	}
	note_eof(receiver, CFDP_COND_NO_ERROR);
	receiver->phase = PH_DONE;
	finish_r1(receiver, CFDP_COND_NO_ERROR, 1);
	return CFDP_RX_DONE;
}

int cfdp_receiver1_input(struct cfdp_receiver1 *receiver, const struct cfdp_pdu *pdu)
{
	if (receiver == NULL || pdu == NULL) {
		return -1;
	}
	if (receiver->phase == PH_DONE) {
		return CFDP_RX_DONE;
	}
	if (receiver->phase == PH_FAIL) {
		return -1;
	}
	if (pdu->header.source != receiver->source || pdu->header.sequence != receiver->sequence) {
		return CFDP_RX_AGAIN;
	}
	if (pdu->header.pdu_type == CFDP_PDU_FILE_DATA) {
		return take_file_data(receiver, pdu);
	}
	if (pdu->header.pdu_type == CFDP_PDU_DIRECTIVE && pdu->directive == CFDP_DIRECTIVE_EOF) {
		return take_eof(receiver, pdu);
	}
	return CFDP_RX_AGAIN;
}
