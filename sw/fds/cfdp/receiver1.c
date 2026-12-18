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

static int fail(struct cfdp_receiver1 *receiver)
{
	receiver->phase = PH_FAIL;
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
	if (pdu->offset <= receiver->received) {
		uint64_t end = pdu->offset + pdu->file_data_len;

		if (end > receiver->received) {
			receiver->received = end;
		}
	}
	return CFDP_RX_AGAIN;
}

static int take_eof(struct cfdp_receiver1 *receiver, const struct cfdp_pdu *pdu)
{
	struct stat st;
	uint32_t sum = 0;

	if (pdu->condition != CFDP_COND_NO_ERROR) {
		return fail(receiver);
	}
	if (fstat(receiver->fd, &st) != 0 || st.st_size < 0) {
		return fail(receiver);
	}
	if ((uint64_t)st.st_size != pdu->file_size || pdu->file_size != receiver->file_size) {
		return fail(receiver);
	}
	if (stored_checksum(receiver->fd, pdu->file_size, receiver->checksum, &sum) != 0) {
		return fail(receiver);
	}
	if (sum != pdu->file_checksum) {
		return fail(receiver);
	}
	receiver->phase = PH_DONE;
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
