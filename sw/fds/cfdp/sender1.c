/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 sender (CFDP 4.6.1, unacknowledged mode, closure not requested).
 * Metadata, then File Data, then EOF. The sender finishes when the EOF is
 * queued. File Data is three vectors: header and offset, the pread buffer,
 * and the PDU CRC when that flag is set. The file checksum is updated from
 * those same octets. The inactivity timer stays frozen while the transport
 * reports the peer down or an MTU of 0.
 */

#define _GNU_SOURCE

#include "sender1.h"

#include "checksum.h"
#include "indicate.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
	PH_META = 0,
	PH_DATA,
	PH_EOF,
	PH_DONE,
	PH_FAIL
};

struct cfdp_sender1 {
	struct cfdp_tx tx;
	struct cfdp_transport *transport;
	uint64_t dest_entity;
	int fd;
	uint64_t file_size;
	uint64_t offset;
	unsigned checksum;
	uint32_t inactivity_ms;
	uint64_t idle_origin;
	int clock_started;
	int held;
	int phase;
	struct cfdp_modular modular;
	struct cfdp_crc32c crc32c;
	uint8_t *slab;
	size_t slab_cap;
	uint8_t source_name[256];
	uint8_t dest_name[256];
	size_t source_len;
	size_t dest_len;
	struct cfdp_indications *indications;
	int need_transaction;
	struct cfdp_tlv tlvs[4];
	uint8_t tlv_mem[512];
	size_t tlv_count;
};

static int copy_name(uint8_t *dst, size_t *len, const char *src)
{
	size_t n;

	if (src == NULL) {
		return -1;
	}
	n = strlen(src);
	if (n == 0 || n > 255) {
		return -1;
	}
	memcpy(dst, src, n);
	*len = n;
	return 0;
}

int cfdp_sender1_new(struct cfdp_sender1 **out, const struct cfdp_sender1_cfg *cfg)
{
	struct cfdp_sender1 *sender;

	if (out == NULL || cfg == NULL || cfg->transport == NULL || cfg->transport->ops == NULL ||
	    (cfg->fd < 0 && cfg->file_size != 0)) {
		return -1;
	}
	if (cfg->tx.protocol == CFDP_PROTOCOL_V1 && cfg->file_size > 0xffffffffu) {
		errno = EFBIG;
		return -1;
	}
	sender = calloc(1, sizeof(*sender));
	if (sender == NULL) {
		return -1;
	}
	sender->tx = cfg->tx;
	sender->transport = cfg->transport;
	sender->dest_entity = cfg->dest_entity;
	sender->fd = cfg->fd;
	sender->file_size = cfg->file_size;
	sender->checksum = cfg->checksum;
	sender->inactivity_ms = cfg->inactivity_ms;
	sender->phase = PH_META;
	if (cfg->file_size > 0xffffffffu) {
		sender->tx.large_file = 1;
	}
	if (copy_name(sender->source_name, &sender->source_len, cfg->source_name) != 0 ||
	    copy_name(sender->dest_name, &sender->dest_len, cfg->dest_name) != 0) {
		free(sender);
		errno = EINVAL;
		return -1;
	}
	if (cfg->tlv_count > 4 || (cfg->tlv_count > 0 && cfg->tlvs == NULL)) {
		free(sender);
		errno = EINVAL;
		return -1;
	}
	for (size_t i = 0; i < cfg->tlv_count; i++) {
		if (sender->tlv_count + cfg->tlvs[i].len > sizeof(sender->tlv_mem) ||
		    (cfg->tlvs[i].len > 0 && cfg->tlvs[i].value == NULL)) {
			free(sender);
			errno = EINVAL;
			return -1;
		}
		sender->tlvs[i].type = cfg->tlvs[i].type;
		sender->tlvs[i].len = cfg->tlvs[i].len;
		sender->tlvs[i].value = sender->tlv_mem + sender->tlv_count;
		if (cfg->tlvs[i].len > 0) {
			memcpy(sender->tlv_mem + sender->tlv_count, cfg->tlvs[i].value, cfg->tlvs[i].len);
		}
		sender->tlv_count += cfg->tlvs[i].len;
	}
	sender->tlv_count = cfg->tlv_count;
	if (cfg->checksum != CFDP_CHECKSUM_MODULAR && cfg->checksum != CFDP_CHECKSUM_CRC32C &&
	    cfg->checksum != CFDP_CHECKSUM_NULL) {
		free(sender);
		errno = EINVAL;
		return -1;
	}
	cfdp_modular_reset(&sender->modular);
	cfdp_crc32c_reset(&sender->crc32c);
	sender->indications = cfg->indications;
	sender->need_transaction = 1;
	if (cfg->fd >= 0) {
		(void)posix_fadvise(cfg->fd, 0, 0, POSIX_FADV_SEQUENTIAL);
	}
	*out = sender;
	return 0;
}

void cfdp_sender1_free(struct cfdp_sender1 *sender)
{
	if (sender == NULL) {
		return;
	}
	free(sender->slab);
	free(sender);
}

const char *cfdp_sender1_state(const struct cfdp_sender1 *sender)
{
	if (sender == NULL || sender->phase == PH_FAIL) {
		return "failed";
	}
	if (sender->phase == PH_DONE) {
		return "finished";
	}
	return "active";
}

static const char *phase_name(int phase)
{
	if (phase == PH_META) {
		return "meta";
	}
	if (phase == PH_DATA) {
		return "data";
	}
	if (phase == PH_EOF) {
		return "eof";
	}
	if (phase == PH_DONE) {
		return "finished";
	}
	return "failed";
}

void cfdp_sender1_progress(const struct cfdp_sender1 *sender, char *phase, size_t phase_cap,
			   uint64_t *offset)
{
	if (phase != NULL && phase_cap > 0) {
		snprintf(phase, phase_cap, "%s", sender == NULL ? "failed" : phase_name(sender->phase));
	}
	if (offset != NULL) {
		*offset = sender == NULL ? 0 : sender->offset;
	}
}

static void raise1(struct cfdp_sender1 *sender, int type, uint64_t offset, int condition, int success,
		   const char *carrier)
{
	cfdp_raise(sender->indications, type, sender->tx.source, sender->tx.sequence, sender->tx.dest, offset,
		   sender->file_size, condition, success, CFDP_IND_TO_PEER, 1,
		   (const char *)sender->source_name, (const char *)sender->dest_name, carrier);
}

static int fail(struct cfdp_sender1 *sender)
{
	if (sender->phase != PH_FAIL && sender->phase != PH_DONE) {
		sender->phase = PH_FAIL;
		raise1(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, CFDP_COND_NO_ERROR, 0, "");
	}
	return -1;
}

static int fail_timer(struct cfdp_sender1 *sender, int timer, int condition)
{
	if (sender->phase == PH_FAIL || sender->phase == PH_DONE) {
		return -1;
	}
	sender->phase = PH_FAIL;
	raise1(sender, timer, sender->offset, condition, 0, "");
	raise1(sender, CFDP_IND_FAULT, sender->offset, condition, 0, "");
	raise1(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, condition, 0, "");
	return -1;
}

static int send3(struct cfdp_sender1 *sender, const void *a, size_t a_len, const void *b, size_t b_len,
		 const void *c, size_t c_len)
{
	struct iovec iov[3];
	int rc;

	iov[0].iov_base = (void *)a;
	iov[0].iov_len = a_len;
	iov[1].iov_base = (void *)b;
	iov[1].iov_len = b_len;
	iov[2].iov_base = (void *)c;
	iov[2].iov_len = c_len;
	rc = sender->transport->ops->sendv(sender->transport, sender->dest_entity, iov, 3);
	if (rc != 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK) {
			return CFDP_STEP_BLOCKED;
		}
		return fail(sender);
	}
	return CFDP_OK;
}

static void note_bytes(struct cfdp_sender1 *sender, const uint8_t *data, size_t len)
{
	if (sender->checksum == CFDP_CHECKSUM_MODULAR) {
		cfdp_modular_update(&sender->modular, data, len);
	} else if (sender->checksum == CFDP_CHECKSUM_CRC32C) {
		cfdp_crc32c_update(&sender->crc32c, data, len);
	}
}

static uint32_t checksum_result(const struct cfdp_sender1 *sender)
{
	if (sender->checksum == CFDP_CHECKSUM_MODULAR) {
		return cfdp_modular_result(sender->modular);
	}
	if (sender->checksum == CFDP_CHECKSUM_CRC32C) {
		return cfdp_crc32c_result(sender->crc32c);
	}
	return 0;
}

static int step_meta(struct cfdp_sender1 *sender, uint64_t now_ms)
{
	uint8_t buf[1280];
	uint8_t crc_pad[2];
	int n;
	int rc;

	n = cfdp_encode_metadata_tlvs(&sender->tx, (uint8_t)sender->checksum, 0, sender->file_size,
				     sender->source_name, sender->source_len, sender->dest_name,
				     sender->dest_len, sender->tlv_count ? sender->tlvs : NULL,
				     sender->tlv_count, buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, crc_pad, 0, crc_pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	sender->idle_origin = now_ms;
	sender->phase = sender->file_size == 0 ? PH_EOF : PH_DATA;
	raise1(sender, CFDP_IND_METADATA_SENT, sender->offset, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_METADATA);
	return CFDP_STEP_AGAIN;
}

static int step_data(struct cfdp_sender1 *sender, uint64_t now_ms)
{
	size_t mtu;
	size_t head;
	size_t offset_octets;
	size_t crc_octets;
	size_t room;
	size_t n;
	uint8_t hdr[64];
	uint8_t crc[2];
	size_t hdr_len = 0;
	ssize_t got;
	int rc;

	if (sender->offset >= sender->file_size) {
		sender->phase = PH_EOF;
		return CFDP_STEP_AGAIN;
	}
	mtu = sender->transport->ops->mtu(sender->transport, sender->dest_entity);
	if (mtu == 0) {
		sender->held = 1;
		return CFDP_STEP_HELD;
	}
	head = cfdp_header_len(sender->tx.entity_octets, sender->tx.seq_octets);
	offset_octets = sender->tx.large_file ? 8u : 4u;
	crc_octets = sender->tx.crc ? 2u : 0u;
	if (head == 0 || mtu <= head + offset_octets + crc_octets) {
		return fail(sender);
	}
	room = mtu - head - offset_octets - crc_octets;
	if (room > 65535u - offset_octets - crc_octets) {
		room = 65535u - offset_octets - crc_octets;
	}
	n = sender->file_size - sender->offset;
	if (n > room) {
		n = room;
	}
	if (sender->slab_cap < n) {
		uint8_t *grown = realloc(sender->slab, n);

		if (grown == NULL) {
			return fail(sender);
		}
		sender->slab = grown;
		sender->slab_cap = n;
	}
	got = pread(sender->fd, sender->slab, n, (off_t)sender->offset);
	if (got != (ssize_t)n) {
		return fail(sender);
	}
	rc = cfdp_encode_file_header(&sender->tx, sender->offset, sender->slab, n, hdr, sizeof(hdr),
				     &hdr_len, sender->tx.crc ? crc : NULL);
	if (rc != CFDP_OK) {
		return fail(sender);
	}
	rc = send3(sender, hdr, hdr_len, sender->slab, n, crc, crc_octets);
	if (rc != CFDP_OK) {
		return rc;
	}
	note_bytes(sender, sender->slab, n);
	{
		uint64_t at = sender->offset;

		sender->offset += n;
		raise1(sender, CFDP_IND_FILE_SEGMENT_SENT, at, CFDP_COND_NO_ERROR, 0, "");
	}
	sender->idle_origin = now_ms;
	if (sender->offset >= sender->file_size) {
		sender->phase = PH_EOF;
	}
	return CFDP_STEP_AGAIN;
}

static int step_eof(struct cfdp_sender1 *sender, uint64_t now_ms)
{
	uint8_t buf[128];
	uint8_t pad[2];
	int n;
	int rc;

	n = cfdp_encode_eof(&sender->tx, CFDP_COND_NO_ERROR, checksum_result(sender), sender->file_size, 0,
			    0, buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, pad, 0, pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	sender->idle_origin = now_ms;
	sender->phase = PH_DONE;
	raise1(sender, CFDP_IND_EOF_SENT, sender->offset, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_EOF);
	raise1(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, CFDP_COND_NO_ERROR, 1, "");
	return CFDP_STEP_DONE;
}

int cfdp_sender1_step(struct cfdp_sender1 *sender, uint64_t now_ms)
{
	const struct cfdp_transport_ops *ops;

	if (sender == NULL) {
		return -1;
	}
	if (sender->phase == PH_DONE) {
		return CFDP_STEP_DONE;
	}
	if (sender->phase == PH_FAIL) {
		return -1;
	}
	if (sender->need_transaction) {
		sender->need_transaction = 0;
		raise1(sender, CFDP_IND_TRANSACTION, sender->offset, CFDP_COND_NO_ERROR, 0, "");
	}
	ops = sender->transport->ops;
	if (ops->is_ready == NULL || ops->sendv == NULL || ops->mtu == NULL) {
		return fail(sender);
	}
	if (!ops->is_ready(sender->transport)) {
		sender->held = 1;
		return CFDP_STEP_HELD;
	}
	if (sender->held || !sender->clock_started) {
		sender->idle_origin = now_ms;
		sender->held = 0;
		sender->clock_started = 1;
	}
	if (sender->inactivity_ms != 0 && now_ms >= sender->idle_origin &&
	    now_ms - sender->idle_origin > sender->inactivity_ms) {
		return fail_timer(sender, CFDP_IND_INACTIVITY_TIMER, CFDP_COND_INACTIVITY);
	}
	if (sender->phase == PH_META) {
		return step_meta(sender, now_ms);
	}
	if (sender->phase == PH_DATA) {
		return step_data(sender, now_ms);
	}
	return step_eof(sender, now_ms);
}

static int feed_prefix(struct cfdp_sender1 *sender, uint64_t len)
{
	uint8_t buf[8192];
	uint64_t at = 0;

	cfdp_modular_reset(&sender->modular);
	cfdp_crc32c_reset(&sender->crc32c);
	while (at < len) {
		size_t n = sizeof(buf);
		ssize_t got;

		if ((uint64_t)n > len - at) {
			n = (size_t)(len - at);
		}
		got = pread(sender->fd, buf, n, (off_t)at);
		if (got != (ssize_t)n) {
			return -1;
		}
		note_bytes(sender, buf, n);
		at += n;
	}
	return 0;
}

int cfdp_sender1_resume(struct cfdp_sender1 **out, const struct cfdp_sender1_cfg *cfg,
			const char *phase, uint64_t offset)
{
	struct cfdp_sender1 *sender = NULL;

	if (phase == NULL || cfg == NULL || offset > cfg->file_size) {
		errno = EINVAL;
		return -1;
	}
	if (strcmp(phase, "meta") != 0 && strcmp(phase, "data") != 0 && strcmp(phase, "eof") != 0) {
		errno = EINVAL;
		return -1;
	}
	if (cfdp_sender1_new(&sender, cfg) != 0) {
		return -1;
	}
	if (feed_prefix(sender, offset) != 0) {
		cfdp_sender1_free(sender);
		return -1;
	}
	sender->offset = offset;
	sender->need_transaction = 0;
	if (strcmp(phase, "meta") == 0) {
		sender->phase = PH_META;
	} else if (strcmp(phase, "eof") == 0 || offset >= cfg->file_size) {
		sender->phase = PH_EOF;
	} else {
		sender->phase = PH_DATA;
	}
	*out = sender;
	return 0;
}
