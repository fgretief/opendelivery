/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 2 sender (CFDP 4.6.1, acknowledged mode, closure requested).
 * File Data stays three vectors. A NAK end offset is the octet after the
 * extent, so pread starts at the NAK start and the length is end - start.
 * The ACK timer repeats EOF until ACK(EOF). Inactivity and that ACK timer
 * stay frozen while the transport is not ready.
 */

#define _GNU_SOURCE

#include "sender2.h"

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
	PH_WAIT,
	PH_DONE,
	PH_FAIL
};

struct cfdp_sender2 {
	struct cfdp_tx tx;
	struct cfdp_transport *transport;
	uint64_t dest_entity;
	int fd;
	uint64_t file_size;
	uint64_t offset;
	unsigned checksum;
	uint32_t inactivity_ms;
	uint32_t ack_ms;
	unsigned ack_limit;
	unsigned ack_tries;
	int eof_acked;
	int need_ack_fin;
	uint8_t fin_condition;
	uint32_t file_checksum;
	uint64_t idle_origin;
	uint64_t ack_deadline;
	int clock_started;
	int held;
	uint64_t held_since;
	int phase;
	struct cfdp_modular modular;
	struct cfdp_crc32c crc32c;
	uint8_t *slab;
	size_t slab_cap;
	struct cfdp_extent queue[CFDP_NAK_MAX];
	unsigned queue_n;
	uint8_t prompt;
	int have_progress;
	uint64_t peer_progress;
	uint8_t source_name[256];
	uint8_t dest_name[256];
	size_t source_len;
	size_t dest_len;
	struct cfdp_tlv tlvs[4];
	uint8_t tlv_mem[512];
	size_t tlv_count;
	struct cfdp_indications *indications;
	int need_transaction;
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

int cfdp_sender2_new(struct cfdp_sender2 **out, const struct cfdp_sender2_cfg *cfg)
{
	struct cfdp_sender2 *sender;

	if (out == NULL || cfg == NULL || cfg->transport == NULL || cfg->transport->ops == NULL ||
	    (cfg->fd < 0 && cfg->file_size != 0)) {
		return -1;
	}
	if (cfg->tx.protocol == CFDP_PROTOCOL_V1 && cfg->file_size > 0xffffffffu) {
		errno = EFBIG;
		return -1;
	}
	if (cfg->checksum != CFDP_CHECKSUM_MODULAR && cfg->checksum != CFDP_CHECKSUM_CRC32C &&
	    cfg->checksum != CFDP_CHECKSUM_NULL) {
		errno = EINVAL;
		return -1;
	}
	sender = calloc(1, sizeof(*sender));
	if (sender == NULL) {
		return -1;
	}
	sender->tx = cfg->tx;
	sender->tx.mode = CFDP_MODE_ACK;
	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	sender->transport = cfg->transport;
	sender->dest_entity = cfg->dest_entity;
	sender->fd = cfg->fd;
	sender->file_size = cfg->file_size;
	sender->checksum = cfg->checksum;
	sender->inactivity_ms = cfg->inactivity_ms;
	sender->ack_ms = cfg->ack_ms;
	sender->ack_limit = cfg->ack_limit == 0 ? 1 : cfg->ack_limit;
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
	{
		size_t at = 0;
		size_t i;

		for (i = 0; i < cfg->tlv_count; i++) {
			if (at + cfg->tlvs[i].len > sizeof(sender->tlv_mem) ||
			    (cfg->tlvs[i].len > 0 && cfg->tlvs[i].value == NULL)) {
				free(sender);
				errno = EINVAL;
				return -1;
			}
			sender->tlvs[i].type = cfg->tlvs[i].type;
			sender->tlvs[i].len = cfg->tlvs[i].len;
			sender->tlvs[i].value = sender->tlv_mem + at;
			if (cfg->tlvs[i].len > 0) {
				memcpy(sender->tlv_mem + at, cfg->tlvs[i].value, cfg->tlvs[i].len);
			}
			at += cfg->tlvs[i].len;
		}
		sender->tlv_count = cfg->tlv_count;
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

void cfdp_sender2_free(struct cfdp_sender2 *sender)
{
	if (sender == NULL) {
		return;
	}
	free(sender->slab);
	free(sender);
}

int cfdp_sender2_matches(const struct cfdp_sender2 *sender, uint64_t sequence)
{
	return sender != NULL && sender->phase != PH_DONE && sender->phase != PH_FAIL &&
	       sender->tx.sequence == sequence;
}

const char *cfdp_sender2_state(const struct cfdp_sender2 *sender)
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
	if (phase == PH_WAIT) {
		return "wait";
	}
	if (phase == PH_DONE) {
		return "finished";
	}
	return "failed";
}

void cfdp_sender2_snapshot(const struct cfdp_sender2 *sender, char *phase, size_t phase_cap,
			   uint64_t *offset, int *eof_acked)
{
	if (phase != NULL && phase_cap > 0) {
		snprintf(phase, phase_cap, "%s", sender == NULL ? "failed" : phase_name(sender->phase));
	}
	if (offset != NULL) {
		*offset = sender == NULL ? 0 : sender->offset;
	}
	if (eof_acked != NULL) {
		*eof_acked = sender != NULL && sender->eof_acked;
	}
}

uint64_t cfdp_sender2_deadline(const struct cfdp_sender2 *sender)
{
	uint64_t soon = UINT64_MAX;

	if (sender == NULL || sender->held || sender->phase == PH_DONE || sender->phase == PH_FAIL) {
		return UINT64_MAX;
	}
	if (sender->ack_deadline != 0 && sender->ack_deadline < soon) {
		soon = sender->ack_deadline;
	}
	if (sender->inactivity_ms != 0 && sender->clock_started) {
		uint64_t idle = sender->idle_origin + sender->inactivity_ms;

		if (idle < soon) {
			soon = idle;
		}
	}
	return soon;
}

static void raise2(struct cfdp_sender2 *sender, int type, uint64_t offset, int condition, int success,
		   const char *carrier)
{
	cfdp_raise(sender->indications, type, sender->tx.source, sender->tx.sequence, sender->tx.dest, offset,
		   sender->file_size, condition, success, CFDP_IND_TO_PEER, 2,
		   (const char *)sender->source_name, (const char *)sender->dest_name, carrier);
}

static int fail(struct cfdp_sender2 *sender)
{
	if (sender->phase != PH_FAIL && sender->phase != PH_DONE) {
		sender->phase = PH_FAIL;
		sender->ack_deadline = 0;
		raise2(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, CFDP_COND_NO_ERROR, 0, "");
	}
	return -1;
}

static int fail_cond(struct cfdp_sender2 *sender, int timer, int condition)
{
	if (sender->phase == PH_FAIL || sender->phase == PH_DONE) {
		return -1;
	}
	sender->phase = PH_FAIL;
	sender->ack_deadline = 0;
	if (timer != 0) {
		raise2(sender, timer, sender->offset, condition, 0, "");
	}
	raise2(sender, CFDP_IND_FAULT, sender->offset, condition, 0, "");
	raise2(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, condition, 0, "");
	return -1;
}

static int send3(struct cfdp_sender2 *sender, const void *a, size_t a_len, const void *b, size_t b_len,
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

static void note_bytes(struct cfdp_sender2 *sender, const uint8_t *data, size_t len)
{
	if (sender->checksum == CFDP_CHECKSUM_MODULAR) {
		cfdp_modular_update(&sender->modular, data, len);
	} else if (sender->checksum == CFDP_CHECKSUM_CRC32C) {
		cfdp_crc32c_update(&sender->crc32c, data, len);
	}
}

static uint32_t checksum_result(const struct cfdp_sender2 *sender)
{
	if (sender->checksum == CFDP_CHECKSUM_MODULAR) {
		return cfdp_modular_result(sender->modular);
	}
	if (sender->checksum == CFDP_CHECKSUM_CRC32C) {
		return cfdp_crc32c_result(sender->crc32c);
	}
	return 0;
}

static void touch(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	sender->idle_origin = now_ms;
}

static int send_eof(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	uint8_t buf[128];
	uint8_t pad[2];
	int n;
	int rc;

	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	n = cfdp_encode_eof(&sender->tx, CFDP_COND_NO_ERROR, sender->file_checksum, sender->file_size, 0, 0,
			    buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, pad, 0, pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	touch(sender, now_ms);
	if (sender->ack_ms != 0) {
		sender->ack_deadline = now_ms + sender->ack_ms;
	}
	return CFDP_OK;
}

static int send_file(struct cfdp_sender2 *sender, uint64_t offset, size_t n, int count_checksum, uint64_t now_ms)
{
	uint8_t hdr[64];
	uint8_t crc[2];
	size_t hdr_len = 0;
	size_t crc_octets;
	ssize_t got;
	int rc;

	if (sender->slab_cap < n) {
		uint8_t *grown = realloc(sender->slab, n);

		if (grown == NULL) {
			return fail(sender);
		}
		sender->slab = grown;
		sender->slab_cap = n;
	}
	got = pread(sender->fd, sender->slab, n, (off_t)offset);
	if (got != (ssize_t)n) {
		return fail(sender);
	}
	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	crc_octets = sender->tx.crc ? 2u : 0u;
	rc = cfdp_encode_file_header(&sender->tx, offset, sender->slab, n, hdr, sizeof(hdr), &hdr_len,
				     sender->tx.crc ? crc : NULL);
	if (rc != CFDP_OK) {
		return fail(sender);
	}
	rc = send3(sender, hdr, hdr_len, sender->slab, n, crc, crc_octets);
	if (rc != CFDP_OK) {
		return rc;
	}
	if (count_checksum) {
		note_bytes(sender, sender->slab, n);
	}
	touch(sender, now_ms);
	return CFDP_OK;
}

static int room_for(struct cfdp_sender2 *sender, size_t *room, uint64_t now_ms)
{
	size_t mtu;
	size_t head;
	size_t offset_octets;
	size_t crc_octets;

	mtu = sender->transport->ops->mtu(sender->transport, sender->dest_entity);
	if (mtu == 0) {
		if (!sender->held) {
			sender->held = 1;
			sender->held_since = now_ms;
		}
		return CFDP_STEP_HELD;
	}
	head = cfdp_header_len(sender->tx.entity_octets, sender->tx.seq_octets);
	offset_octets = sender->tx.large_file ? 8u : 4u;
	crc_octets = sender->tx.crc ? 2u : 0u;
	if (head == 0 || mtu <= head + offset_octets + crc_octets) {
		return fail(sender);
	}
	*room = mtu - head - offset_octets - crc_octets;
	if (*room > 65535u - offset_octets - crc_octets) {
		*room = 65535u - offset_octets - crc_octets;
	}
	return CFDP_OK;
}

static int step_meta(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	uint8_t buf[1280];
	uint8_t pad[2];
	int n;
	int rc;

	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	n = cfdp_encode_metadata_tlvs(&sender->tx, (uint8_t)sender->checksum, 1, sender->file_size,
				      sender->source_name, sender->source_len, sender->dest_name, sender->dest_len,
				      sender->tlv_count ? sender->tlvs : NULL, sender->tlv_count, buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, pad, 0, pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	touch(sender, now_ms);
	sender->phase = sender->file_size == 0 ? PH_EOF : PH_DATA;
	raise2(sender, CFDP_IND_METADATA_SENT, sender->offset, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_METADATA);
	return CFDP_STEP_AGAIN;
}

static int step_data(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	size_t room = 0;
	size_t n;
	int rc;

	if (sender->offset >= sender->file_size) {
		sender->phase = PH_EOF;
		return CFDP_STEP_AGAIN;
	}
	rc = room_for(sender, &room, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	n = sender->file_size - sender->offset;
	if (n > room) {
		n = room;
	}
	rc = send_file(sender, sender->offset, n, 1, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	{
		uint64_t at = sender->offset;

		sender->offset += n;
		raise2(sender, CFDP_IND_FILE_SEGMENT_SENT, at, CFDP_COND_NO_ERROR, 0, "");
	}
	if (sender->offset >= sender->file_size) {
		sender->phase = PH_EOF;
	}
	return CFDP_STEP_AGAIN;
}

static int step_eof(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	int rc;

	sender->file_checksum = checksum_result(sender);
	rc = send_eof(sender, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	sender->phase = PH_WAIT;
	raise2(sender, CFDP_IND_EOF_SENT, sender->offset, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_EOF);
	return CFDP_STEP_WAIT;
}

static int step_retransmit(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	struct cfdp_extent *ext;
	size_t room = 0;
	size_t n;
	int rc;

	ext = &sender->queue[0];
	if (ext->end <= ext->start) {
		memmove(sender->queue, sender->queue + 1, (sender->queue_n - 1) * sizeof(*sender->queue));
		sender->queue_n--;
		return CFDP_STEP_AGAIN;
	}
	rc = room_for(sender, &room, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	n = ext->end - ext->start;
	if (n > room) {
		n = room;
	}
	rc = send_file(sender, ext->start, n, 0, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	{
		uint64_t at = ext->start;

		ext->start += n;
		raise2(sender, CFDP_IND_FILE_SEGMENT_SENT, at, CFDP_COND_NO_ERROR, 0, "");
	}
	if (ext->start >= ext->end) {
		memmove(sender->queue, sender->queue + 1, (sender->queue_n - 1) * sizeof(*sender->queue));
		sender->queue_n--;
	}
	return CFDP_STEP_AGAIN;
}

static int step_ack_fin(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	uint8_t buf[64];
	uint8_t pad[2];
	int n;
	int rc;

	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	n = cfdp_encode_ack(&sender->tx, CFDP_DIRECTIVE_FINISHED, CFDP_ACK_SUBTYPE_FINISHED,
			    sender->fin_condition, CFDP_TXN_TERMINATED, buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, pad, 0, pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	sender->need_ack_fin = 0;
	sender->ack_deadline = 0;
	touch(sender, now_ms);
	sender->phase = sender->fin_condition == CFDP_COND_NO_ERROR ? PH_DONE : PH_FAIL;
	if (sender->phase != PH_DONE) {
		raise2(sender, CFDP_IND_FAULT, sender->offset, sender->fin_condition, 0, "");
	}
	raise2(sender, CFDP_IND_TRANSACTION_FINISHED, sender->offset, sender->fin_condition,
	       sender->phase == PH_DONE, "");
	return sender->phase == PH_DONE ? CFDP_STEP_DONE : -1;
}

static int step_wait(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	if (sender->need_ack_fin) {
		return step_ack_fin(sender, now_ms);
	}
	if (sender->queue_n > 0) {
		return step_retransmit(sender, now_ms);
	}
	if (!sender->eof_acked && sender->ack_deadline != 0 && now_ms >= sender->ack_deadline) {
		raise2(sender, CFDP_IND_ACK_TIMER, sender->offset, CFDP_COND_NO_ERROR, 0, "");
		if (sender->ack_tries >= sender->ack_limit) {
			return fail_cond(sender, 0, CFDP_COND_ACK_LIMIT);
		}
		sender->ack_tries++;
		if (send_eof(sender, now_ms) != CFDP_OK) {
			return sender->phase == PH_FAIL ? -1 : CFDP_STEP_BLOCKED;
		}
		return CFDP_STEP_AGAIN;
	}
	return CFDP_STEP_WAIT;
}

static int ready_or_hold(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	const struct cfdp_transport_ops *ops = sender->transport->ops;

	if (ops->is_ready == NULL || ops->sendv == NULL || ops->mtu == NULL) {
		return fail(sender);
	}
	if (!ops->is_ready(sender->transport)) {
		if (!sender->held) {
			sender->held = 1;
			sender->held_since = now_ms;
		}
		return CFDP_STEP_HELD;
	}
	if (sender->held) {
		uint64_t pause = now_ms - sender->held_since;

		sender->idle_origin += pause;
		if (sender->ack_deadline != 0) {
			sender->ack_deadline += pause;
		}
		sender->held = 0;
	} else if (!sender->clock_started) {
		sender->idle_origin = now_ms;
		sender->clock_started = 1;
	}
	if (sender->inactivity_ms != 0 && sender->clock_started && now_ms >= sender->idle_origin &&
	    now_ms - sender->idle_origin > sender->inactivity_ms) {
		return fail_cond(sender, CFDP_IND_INACTIVITY_TIMER, CFDP_COND_INACTIVITY);
	}
	return CFDP_OK;
}

int cfdp_sender2_prompt(struct cfdp_sender2 *sender, uint8_t response)
{
	if (sender == NULL || response > CFDP_PROMPT_KEEPALIVE) {
		return -1;
	}
	if (sender->phase == PH_DONE || sender->phase == PH_FAIL) {
		return -1;
	}
	sender->prompt = (uint8_t)(response + 1u);
	return 0;
}

uint64_t cfdp_sender2_progress(const struct cfdp_sender2 *sender)
{
	return sender != NULL && sender->have_progress ? sender->peer_progress : 0;
}

static int send_prompt(struct cfdp_sender2 *sender)
{
	uint8_t buf[64];
	uint8_t pad[2];
	int n;
	int rc;

	sender->tx.direction = CFDP_DIR_TO_RECEIVER;
	n = cfdp_encode_prompt(&sender->tx, (uint8_t)(sender->prompt - 1u), buf, sizeof(buf));
	if (n < 0) {
		return fail(sender);
	}
	rc = send3(sender, buf, (size_t)n, pad, 0, pad, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	sender->prompt = 0;
	return CFDP_STEP_AGAIN;
}

int cfdp_sender2_step(struct cfdp_sender2 *sender, uint64_t now_ms)
{
	int rc;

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
		raise2(sender, CFDP_IND_TRANSACTION, sender->offset, CFDP_COND_NO_ERROR, 0, "");
	}
	rc = ready_or_hold(sender, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	if (sender->prompt != 0) {
		return send_prompt(sender);
	}
	if (sender->phase == PH_META) {
		return step_meta(sender, now_ms);
	}
	if (sender->phase == PH_DATA) {
		return step_data(sender, now_ms);
	}
	if (sender->phase == PH_EOF) {
		return step_eof(sender, now_ms);
	}
	return step_wait(sender, now_ms);
}

int cfdp_sender2_input(struct cfdp_sender2 *sender, const struct cfdp_pdu *pdu, uint64_t now_ms)
{
	unsigned i;

	if (sender == NULL || pdu == NULL || sender->phase == PH_DONE || sender->phase == PH_FAIL) {
		return sender != NULL && sender->phase == PH_DONE ? CFDP_STEP_DONE : -1;
	}
	if (pdu->header.sequence != sender->tx.sequence || pdu->header.source != sender->tx.source) {
		return CFDP_STEP_WAIT;
	}
	touch(sender, now_ms);
	if (pdu->directive == CFDP_DIRECTIVE_ACK && pdu->ack_directive == CFDP_DIRECTIVE_EOF &&
	    pdu->ack_subtype == CFDP_ACK_SUBTYPE_EOF) {
		sender->eof_acked = 1;
		sender->ack_deadline = 0;
		return CFDP_STEP_WAIT;
	}
	if (pdu->directive == CFDP_DIRECTIVE_NAK) {
		sender->queue_n = 0;
		for (i = 0; i < pdu->segment_count && sender->queue_n < CFDP_NAK_MAX; i++) {
			if (pdu->segments[i].end > pdu->segments[i].start) {
				sender->queue[sender->queue_n++] = pdu->segments[i];
			}
		}
		return sender->queue_n > 0 ? CFDP_STEP_AGAIN : CFDP_STEP_WAIT;
	}
	if (pdu->directive == CFDP_DIRECTIVE_KEEPALIVE) {
		sender->have_progress = 1;
		sender->peer_progress = pdu->offset;
		return CFDP_STEP_WAIT;
	}
	if (pdu->directive == CFDP_DIRECTIVE_FINISHED) {
		sender->need_ack_fin = 1;
		sender->fin_condition = pdu->condition;
		return CFDP_STEP_AGAIN;
	}
	return CFDP_STEP_WAIT;
}

static int feed_prefix(struct cfdp_sender2 *sender, uint64_t len)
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

int cfdp_sender2_resume(struct cfdp_sender2 **out, const struct cfdp_sender2_cfg *cfg,
			const char *phase, uint64_t offset, int eof_acked)
{
	struct cfdp_sender2 *sender = NULL;

	if (phase == NULL || cfg == NULL || offset > cfg->file_size) {
		errno = EINVAL;
		return -1;
	}
	if (strcmp(phase, "meta") != 0 && strcmp(phase, "data") != 0 && strcmp(phase, "eof") != 0 &&
	    strcmp(phase, "wait") != 0) {
		errno = EINVAL;
		return -1;
	}
	if (cfdp_sender2_new(&sender, cfg) != 0) {
		return -1;
	}
	if (feed_prefix(sender, offset) != 0) {
		cfdp_sender2_free(sender);
		return -1;
	}
	sender->offset = offset;
	sender->need_transaction = 0;
	sender->eof_acked = eof_acked;
	if (strcmp(phase, "meta") == 0) {
		sender->phase = PH_META;
	} else if (strcmp(phase, "data") == 0 && offset < cfg->file_size) {
		sender->phase = PH_DATA;
	} else if (strcmp(phase, "wait") == 0) {
		sender->phase = PH_WAIT;
		if (!eof_acked) {
			sender->ack_deadline = 1;
		}
	} else {
		sender->phase = PH_EOF;
	}
	*out = sender;
	return 0;
}
