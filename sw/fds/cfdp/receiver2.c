/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 2 receiver (CFDP 4.6.1). The missing-extent list starts as the
 * whole file. File Data removes what it covers. Deferred NAK means the
 * list is named only after EOF. Finished follows an empty list and a
 * checksum of the stored bytes. The NAK timer repeats that list. The
 * ACK timer repeats Finished until ACK(Finished).
 */

#define _GNU_SOURCE

#include "receiver2.h"

#include "checksum.h"
#include "indicate.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GAP_MAX 64

enum {
	PH_OPEN = 0,
	PH_DONE,
	PH_FAIL
};

enum {
	ACT_ACK_EOF = 1,
	ACT_NAK,
	ACT_KEEPALIVE,
	ACT_FINISHED
};

struct gap {
	uint64_t start;
	uint64_t end;
};

struct cfdp_receiver2 {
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
	unsigned ack_tries;
	unsigned nak_tries;
	int eof_seen;
	int finished_sent;
	uint8_t fin_condition;
	uint32_t expected_sum;
	int phase;
	int held;
	int clock_started;
	uint64_t held_since;
	uint64_t idle_origin;
	uint64_t nak_deadline;
	uint64_t ack_deadline;
	struct gap gaps[GAP_MAX];
	int gap_n;
	uint8_t act[8];
	int act_n;
	uint8_t extra[512];
	size_t extra_len;
	struct cfdp_indications *indications;
	char local_path[256];
	char remote_path[256];
	int fault_raised;
};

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

static void raise_rx(struct cfdp_receiver2 *receiver, int type, uint64_t offset, int condition, int success,
		     const char *carrier)
{
	cfdp_raise(receiver->indications, type, receiver->tx.source, receiver->tx.sequence, receiver->tx.dest,
		   offset, receiver->file_size, condition, success, CFDP_IND_TO_US, 2, receiver->local_path,
		   receiver->remote_path, carrier);
}

static uint64_t reception_progress(const struct cfdp_receiver2 *receiver);

int cfdp_receiver2_new(struct cfdp_receiver2 **out, const struct cfdp_receiver2_cfg *cfg)
{
	struct cfdp_receiver2 *receiver;

	if (out == NULL || cfg == NULL || cfg->transport == NULL || cfg->transport->ops == NULL ||
	    cfg->fd < 0) {
		return -1;
	}
	if (cfg->checksum != CFDP_CHECKSUM_MODULAR && cfg->checksum != CFDP_CHECKSUM_CRC32C &&
	    cfg->checksum != CFDP_CHECKSUM_NULL) {
		errno = EINVAL;
		return -1;
	}
	receiver = calloc(1, sizeof(*receiver));
	if (receiver == NULL) {
		return -1;
	}
	receiver->tx = cfg->tx;
	receiver->tx.mode = CFDP_MODE_ACK;
	receiver->transport = cfg->transport;
	receiver->peer_entity = cfg->peer_entity;
	receiver->fd = cfg->fd;
	receiver->file_size = cfg->file_size;
	receiver->checksum = cfg->checksum;
	receiver->inactivity_ms = cfg->inactivity_ms;
	receiver->ack_ms = cfg->ack_ms;
	receiver->nak_ms = cfg->nak_ms;
	receiver->ack_limit = cfg->ack_limit == 0 ? 1 : cfg->ack_limit;
	receiver->nak_limit = cfg->nak_limit == 0 ? 1 : cfg->nak_limit;
	receiver->phase = PH_OPEN;
	if (cfg->file_size > 0) {
		receiver->gaps[0].start = 0;
		receiver->gaps[0].end = cfg->file_size;
		receiver->gap_n = 1;
	}
	receiver->indications = cfg->indications;
	copy_path(receiver->local_path, cfg->local_path);
	copy_path(receiver->remote_path, cfg->remote_path);
	if (cfg->indications != NULL && !cfg->resume) {
		raise_rx(receiver, CFDP_IND_TRANSACTION, 0, CFDP_COND_NO_ERROR, 0, "");
		raise_rx(receiver, CFDP_IND_METADATA_RECV, 0, CFDP_COND_NO_ERROR, 0, CFDP_IND_CARRIER_METADATA);
	}
	*out = receiver;
	return 0;
}

void cfdp_receiver2_free(struct cfdp_receiver2 *receiver)
{
	free(receiver);
}

int cfdp_receiver2_add_tlv(struct cfdp_receiver2 *receiver, uint8_t type, const uint8_t *value, uint8_t len)
{
	if (receiver == NULL || (len > 0 && value == NULL)) {
		return -1;
	}
	if (receiver->extra_len + 2u + len > sizeof(receiver->extra)) {
		return -1;
	}
	receiver->extra[receiver->extra_len++] = type;
	receiver->extra[receiver->extra_len++] = len;
	if (len > 0) {
		memcpy(receiver->extra + receiver->extra_len, value, len);
		receiver->extra_len += len;
	}
	return 0;
}

int cfdp_receiver2_matches(const struct cfdp_receiver2 *receiver, uint64_t source, uint64_t sequence)
{
	return receiver != NULL && receiver->phase == PH_OPEN && receiver->tx.source == source &&
	       receiver->tx.sequence == sequence;
}

const char *cfdp_receiver2_state(const struct cfdp_receiver2 *receiver)
{
	if (receiver == NULL || receiver->phase == PH_FAIL) {
		return "failed";
	}
	if (receiver->phase == PH_DONE) {
		return "finished";
	}
	return "active";
}

uint64_t cfdp_receiver2_deadline(const struct cfdp_receiver2 *receiver)
{
	uint64_t soon = UINT64_MAX;

	if (receiver == NULL || receiver->held || receiver->phase != PH_OPEN) {
		return UINT64_MAX;
	}
	if (receiver->nak_deadline != 0 && receiver->nak_deadline < soon) {
		soon = receiver->nak_deadline;
	}
	if (receiver->ack_deadline != 0 && receiver->ack_deadline < soon) {
		soon = receiver->ack_deadline;
	}
	if (receiver->inactivity_ms != 0 && receiver->clock_started) {
		uint64_t idle = receiver->idle_origin + receiver->inactivity_ms;

		if (idle < soon) {
			soon = idle;
		}
	}
	return soon;
}

static int fail(struct cfdp_receiver2 *receiver)
{
	if (receiver->phase != PH_FAIL && receiver->phase != PH_DONE) {
		receiver->phase = PH_FAIL;
		receiver->nak_deadline = 0;
		receiver->ack_deadline = 0;
		raise_rx(receiver, CFDP_IND_TRANSACTION_FINISHED, reception_progress(receiver),
			 receiver->fin_condition, 0, "");
	}
	return -1;
}

static void declare_fault(struct cfdp_receiver2 *receiver, int condition)
{
	receiver->fin_condition = (uint8_t)condition;
	if (receiver->fault_raised) {
		return;
	}
	receiver->fault_raised = 1;
	raise_rx(receiver, CFDP_IND_FAULT, reception_progress(receiver), condition, 0, "");
}

static int fail_cond(struct cfdp_receiver2 *receiver, int timer, int condition)
{
	uint64_t offset;

	if (receiver->phase == PH_FAIL || receiver->phase == PH_DONE) {
		return -1;
	}
	receiver->fin_condition = (uint8_t)condition;
	receiver->phase = PH_FAIL;
	receiver->nak_deadline = 0;
	receiver->ack_deadline = 0;
	offset = reception_progress(receiver);
	if (timer != 0) {
		raise_rx(receiver, timer, offset, condition, 0, "");
	}
	if (!receiver->fault_raised) {
		receiver->fault_raised = 1;
		raise_rx(receiver, CFDP_IND_FAULT, offset, condition, 0, "");
	}
	raise_rx(receiver, CFDP_IND_TRANSACTION_FINISHED, offset, condition, 0, "");
	return -1;
}

static void push_act(struct cfdp_receiver2 *receiver, uint8_t act)
{
	if (receiver->act_n < (int)sizeof(receiver->act)) {
		receiver->act[receiver->act_n++] = act;
	}
}

static void cover(struct cfdp_receiver2 *receiver, uint64_t offset, uint64_t len)
{
	struct gap out[GAP_MAX];
	uint64_t end;
	int n = 0;
	int i;

	if (len == 0 || offset >= receiver->file_size) {
		return;
	}
	end = offset + len;
	if (end < offset || end > receiver->file_size) {
		end = receiver->file_size;
	}
	for (i = 0; i < receiver->gap_n; i++) {
		struct gap g = receiver->gaps[i];

		if (end <= g.start || offset >= g.end) {
			if (n < GAP_MAX) {
				out[n++] = g;
			}
			continue;
		}
		if (offset > g.start && n < GAP_MAX) {
			out[n].start = g.start;
			out[n].end = offset;
			n++;
		}
		if (end < g.end && n < GAP_MAX) {
			out[n].start = end;
			out[n].end = g.end;
			n++;
		}
	}
	memcpy(receiver->gaps, out, (size_t)n * sizeof(out[0]));
	receiver->gap_n = n;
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
			return -1;
		}
		wrote += (size_t)n;
	}
	if (len > 0 && fdatasync(fd) != 0) {
		return -1;
	}
	return 0;
}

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

static int send_one(struct cfdp_receiver2 *receiver, const uint8_t *buf, size_t n)
{
	struct iovec iov;
	int rc;

	iov.iov_base = (void *)buf;
	iov.iov_len = n;
	rc = receiver->transport->ops->sendv(receiver->transport, receiver->peer_entity, &iov, 1);
	if (rc != 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK) {
			return CFDP_STEP_BLOCKED;
		}
		return fail(receiver);
	}
	return CFDP_OK;
}

static int emit_ack_eof(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	uint8_t buf[64];
	int n;

	receiver->tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_ack(&receiver->tx, CFDP_DIRECTIVE_EOF, CFDP_ACK_SUBTYPE_EOF, CFDP_COND_NO_ERROR,
			    CFDP_TXN_ACTIVE, buf, sizeof(buf));
	if (n < 0) {
		return fail(receiver);
	}
	if (send_one(receiver, buf, (size_t)n) != CFDP_OK) {
		return receiver->phase == PH_FAIL ? -1 : CFDP_STEP_BLOCKED;
	}
	receiver->idle_origin = now_ms;
	return CFDP_OK;
}

static int emit_nak(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	struct cfdp_extent segs[CFDP_NAK_MAX];
	uint8_t buf[1024];
	int count = 0;
	int i;
	int n;

	for (i = 0; i < receiver->gap_n && count < (int)CFDP_NAK_MAX; i++) {
		segs[count].start = receiver->gaps[i].start;
		segs[count].end = receiver->gaps[i].end;
		count++;
	}
	receiver->tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_nak(&receiver->tx, 0, receiver->file_size, segs, (size_t)count, buf, sizeof(buf));
	if (n < 0) {
		return fail(receiver);
	}
	if (send_one(receiver, buf, (size_t)n) != CFDP_OK) {
		return receiver->phase == PH_FAIL ? -1 : CFDP_STEP_BLOCKED;
	}
	receiver->idle_origin = now_ms;
	if (receiver->nak_ms != 0) {
		receiver->nak_deadline = now_ms + receiver->nak_ms;
	}
	return CFDP_OK;
}

static uint64_t reception_progress(const struct cfdp_receiver2 *receiver)
{
	uint64_t progress = receiver->file_size;
	int i;

	for (i = 0; i < receiver->gap_n; i++) {
		if (receiver->gaps[i].start < progress) {
			progress = receiver->gaps[i].start;
		}
	}
	return progress;
}

static int emit_keepalive(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	uint8_t buf[64];
	int n;

	receiver->tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_keepalive(&receiver->tx, reception_progress(receiver), buf, sizeof(buf));
	if (n < 0) {
		return fail(receiver);
	}
	if (send_one(receiver, buf, (size_t)n) != CFDP_OK) {
		return receiver->phase == PH_FAIL ? -1 : CFDP_STEP_BLOCKED;
	}
	receiver->idle_origin = now_ms;
	return CFDP_OK;
}

static int emit_finished(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	struct cfdp_tlv tlvs[CFDP_TLV_MAX];
	uint8_t buf[1024];
	size_t at = 0;
	size_t count = 0;
	int fault = receiver->fin_condition != CFDP_COND_NO_ERROR;
	uint8_t delivery = fault ? CFDP_DELIVERY_INCOMPLETE : CFDP_DELIVERY_COMPLETE;
	int n;

	while (at + 2u <= receiver->extra_len && count < CFDP_TLV_MAX) {
		tlvs[count].type = receiver->extra[at++];
		tlvs[count].len = receiver->extra[at++];
		tlvs[count].value = receiver->extra + at;
		at += tlvs[count].len;
		count++;
	}
	receiver->tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_finished_tlvs(&receiver->tx, receiver->fin_condition, CFDP_END_SYSTEM, delivery,
				      CFDP_FILE_RETAINED, fault, receiver->tx.dest, tlvs, count, buf,
				      sizeof(buf));
	if (n < 0) {
		return fail(receiver);
	}
	if (send_one(receiver, buf, (size_t)n) != CFDP_OK) {
		return receiver->phase == PH_FAIL ? -1 : CFDP_STEP_BLOCKED;
	}
	receiver->finished_sent = 1;
	receiver->idle_origin = now_ms;
	if (receiver->ack_ms != 0) {
		receiver->ack_deadline = now_ms + receiver->ack_ms;
	}
	receiver->nak_deadline = 0;
	return CFDP_OK;
}

static int act_pending(const struct cfdp_receiver2 *receiver, uint8_t act)
{
	int i;

	for (i = 0; i < receiver->act_n; i++) {
		if (receiver->act[i] == act) {
			return 1;
		}
	}
	return 0;
}

static void pop_act(struct cfdp_receiver2 *receiver)
{
	if (receiver->act_n <= 0) {
		return;
	}
	memmove(receiver->act, receiver->act + 1, (size_t)(receiver->act_n - 1));
	receiver->act_n--;
}

/* Empty gap list plus EOF means the stored file can be checked. */
static void queue_finished(struct cfdp_receiver2 *receiver)
{
	uint32_t sum = 0;

	if (receiver->finished_sent || act_pending(receiver, ACT_FINISHED)) {
		return;
	}
	if (receiver->fin_condition == CFDP_COND_NO_ERROR && receiver->gap_n == 0) {
		if (stored_checksum(receiver->fd, receiver->file_size, receiver->checksum, &sum) != 0 ||
		    sum != receiver->expected_sum) {
			declare_fault(receiver, CFDP_COND_CHECKSUM);
		}
	}
	push_act(receiver, ACT_FINISHED);
}

static int ready_or_hold(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	const struct cfdp_transport_ops *ops = receiver->transport->ops;

	if (ops->is_ready == NULL || ops->sendv == NULL) {
		return fail(receiver);
	}
	if (!ops->is_ready(receiver->transport)) {
		if (!receiver->held) {
			receiver->held = 1;
			receiver->held_since = now_ms;
		}
		return CFDP_STEP_HELD;
	}
	if (receiver->held) {
		uint64_t pause = now_ms - receiver->held_since;

		receiver->idle_origin += pause;
		if (receiver->nak_deadline != 0) {
			receiver->nak_deadline += pause;
		}
		if (receiver->ack_deadline != 0) {
			receiver->ack_deadline += pause;
		}
		receiver->held = 0;
	} else if (!receiver->clock_started) {
		receiver->idle_origin = now_ms;
		receiver->clock_started = 1;
	}
	if (receiver->inactivity_ms != 0 && receiver->clock_started && now_ms >= receiver->idle_origin &&
	    now_ms - receiver->idle_origin > receiver->inactivity_ms) {
		return fail_cond(receiver, CFDP_IND_INACTIVITY_TIMER, CFDP_COND_INACTIVITY);
	}
	return CFDP_OK;
}

int cfdp_receiver2_input(struct cfdp_receiver2 *receiver, const struct cfdp_pdu *pdu, uint64_t now_ms)
{
	if (receiver == NULL || pdu == NULL) {
		return -1;
	}
	if (receiver->phase == PH_DONE) {
		return CFDP_STEP_DONE;
	}
	if (receiver->phase == PH_FAIL) {
		return -1;
	}
	if (pdu->header.sequence != receiver->tx.sequence || pdu->header.source != receiver->tx.source) {
		return CFDP_STEP_WAIT;
	}
	receiver->idle_origin = now_ms;
	receiver->clock_started = 1;
	if (pdu->header.pdu_type == CFDP_PDU_FILE_DATA) {
		if (pdu->file_data_len > 0 &&
		    (pdu->file_data == NULL || pdu->offset + pdu->file_data_len < pdu->offset)) {
			return fail(receiver);
		}
		if (pdu->file_data_len > 0 &&
		    write_at(receiver->fd, pdu->offset, pdu->file_data, pdu->file_data_len) != 0) {
			return fail(receiver);
		}
		cover(receiver, pdu->offset, pdu->file_data_len);
		if (pdu->file_data_len > 0) {
			raise_rx(receiver, CFDP_IND_FILE_SEGMENT_RECV, pdu->offset, CFDP_COND_NO_ERROR, 0, "");
		}
		if (receiver->eof_seen && receiver->gap_n == 0) {
			receiver->nak_deadline = 0;
			queue_finished(receiver);
			return CFDP_STEP_AGAIN;
		}
		return CFDP_STEP_WAIT;
	}
	if (pdu->directive == CFDP_DIRECTIVE_EOF && pdu->header.direction == CFDP_DIR_TO_RECEIVER) {
		int first_eof = !receiver->eof_seen;

		receiver->expected_sum = pdu->file_checksum;
		receiver->fin_condition =
			pdu->file_size == receiver->file_size ? CFDP_COND_NO_ERROR : CFDP_COND_FILESIZE;
		receiver->eof_seen = 1;
		if (first_eof) {
			raise_rx(receiver, CFDP_IND_EOF_RECV, reception_progress(receiver), receiver->fin_condition, 0,
				 CFDP_IND_CARRIER_EOF);
		}
		if (receiver->fin_condition != CFDP_COND_NO_ERROR) {
			declare_fault(receiver, receiver->fin_condition);
		}
		if (!act_pending(receiver, ACT_ACK_EOF)) {
			push_act(receiver, ACT_ACK_EOF);
		}
		if (receiver->fin_condition != CFDP_COND_NO_ERROR || receiver->gap_n == 0) {
			queue_finished(receiver);
		} else if (!act_pending(receiver, ACT_NAK)) {
			push_act(receiver, ACT_NAK);
		}
		return CFDP_STEP_AGAIN;
	}
	if (pdu->directive == CFDP_DIRECTIVE_PROMPT && pdu->header.direction == CFDP_DIR_TO_RECEIVER) {
		uint8_t act = pdu->prompt_response == CFDP_PROMPT_KEEPALIVE ? ACT_KEEPALIVE : ACT_NAK;

		if (!act_pending(receiver, act)) {
			push_act(receiver, act);
		}
		return CFDP_STEP_AGAIN;
	}
	if (pdu->directive == CFDP_DIRECTIVE_ACK && pdu->ack_directive == CFDP_DIRECTIVE_FINISHED &&
	    pdu->header.direction == CFDP_DIR_TO_RECEIVER) {
		receiver->ack_deadline = 0;
		if (receiver->fin_condition != CFDP_COND_NO_ERROR) {
			declare_fault(receiver, receiver->fin_condition);
		}
		receiver->phase = receiver->fin_condition == CFDP_COND_NO_ERROR ? PH_DONE : PH_FAIL;
		raise_rx(receiver, CFDP_IND_TRANSACTION_FINISHED, reception_progress(receiver), receiver->fin_condition,
			 receiver->phase == PH_DONE, "");
		return receiver->phase == PH_DONE ? CFDP_STEP_DONE : -1;
	}
	return CFDP_STEP_WAIT;
}

int cfdp_receiver2_step(struct cfdp_receiver2 *receiver, uint64_t now_ms)
{
	int rc;

	if (receiver == NULL) {
		return -1;
	}
	if (receiver->phase == PH_DONE) {
		return CFDP_STEP_DONE;
	}
	if (receiver->phase == PH_FAIL) {
		return -1;
	}
	rc = ready_or_hold(receiver, now_ms);
	if (rc != CFDP_OK) {
		return rc;
	}
	if (receiver->act_n > 0) {
		uint8_t act = receiver->act[0];

		if (act == ACT_ACK_EOF) {
			rc = emit_ack_eof(receiver, now_ms);
		} else if (act == ACT_NAK) {
			rc = emit_nak(receiver, now_ms);
		} else if (act == ACT_KEEPALIVE) {
			rc = emit_keepalive(receiver, now_ms);
		} else {
			rc = emit_finished(receiver, now_ms);
		}
		if (rc != CFDP_OK) {
			return rc;
		}
		pop_act(receiver);
		return receiver->act_n > 0 ? CFDP_STEP_AGAIN : CFDP_STEP_WAIT;
	}
	if (receiver->nak_deadline != 0 && now_ms >= receiver->nak_deadline && receiver->gap_n > 0 &&
	    !receiver->finished_sent) {
		raise_rx(receiver, CFDP_IND_NAK_TIMER, reception_progress(receiver), CFDP_COND_NO_ERROR, 0, "");
		if (receiver->nak_tries >= receiver->nak_limit) {
			return fail_cond(receiver, 0, CFDP_COND_NAK_LIMIT);
		}
		receiver->nak_tries++;
		rc = emit_nak(receiver, now_ms);
		return rc == CFDP_OK ? CFDP_STEP_AGAIN : rc;
	}
	if (receiver->ack_deadline != 0 && now_ms >= receiver->ack_deadline && receiver->finished_sent) {
		if (receiver->ack_tries >= receiver->ack_limit) {
			return fail_cond(receiver, 0, CFDP_COND_ACK_LIMIT);
		}
		receiver->ack_tries++;
		rc = emit_finished(receiver, now_ms);
		return rc == CFDP_OK ? CFDP_STEP_AGAIN : rc;
	}
	return CFDP_STEP_WAIT;
}

void cfdp_receiver2_progress(const struct cfdp_receiver2 *receiver, char *phase, size_t phase_cap,
			     struct cfdp_extent *gaps, size_t gap_cap, size_t *gap_n, int *eof_seen,
			     int *finished_sent, uint32_t *expected_sum)
{
	size_t n = 0;
	size_t i;

	if (phase != NULL && phase_cap > 0) {
		snprintf(phase, phase_cap, "%s", cfdp_receiver2_state(receiver));
	}
	if (receiver != NULL && gaps != NULL) {
		n = (size_t)receiver->gap_n;
		if (n > gap_cap) {
			n = gap_cap;
		}
		for (i = 0; i < n; i++) {
			gaps[i].start = receiver->gaps[i].start;
			gaps[i].end = receiver->gaps[i].end;
		}
	}
	if (gap_n != NULL) {
		*gap_n = receiver == NULL ? 0 : (size_t)receiver->gap_n;
	}
	if (eof_seen != NULL) {
		*eof_seen = receiver != NULL && receiver->eof_seen;
	}
	if (finished_sent != NULL) {
		*finished_sent = receiver != NULL && receiver->finished_sent;
	}
	if (expected_sum != NULL) {
		*expected_sum = receiver == NULL ? 0 : receiver->expected_sum;
	}
}

int cfdp_receiver2_restore(struct cfdp_receiver2 *receiver, const struct cfdp_extent *gaps, size_t gap_n,
			   int eof_seen, int finished_sent, uint32_t expected_sum)
{
	size_t i;

	if (receiver == NULL || gap_n > GAP_MAX || (gaps == NULL && gap_n > 0)) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < gap_n; i++) {
		if (gaps[i].end < gaps[i].start) {
			errno = EINVAL;
			return -1;
		}
		receiver->gaps[i].start = gaps[i].start;
		receiver->gaps[i].end = gaps[i].end;
	}
	receiver->gap_n = (int)gap_n;
	receiver->eof_seen = eof_seen;
	receiver->finished_sent = finished_sent;
	receiver->expected_sum = expected_sum;
	if (finished_sent) {
		receiver->ack_deadline = 1;
		return 0;
	}
	if (eof_seen && gap_n > 0) {
		push_act(receiver, ACT_NAK);
	} else if (eof_seen) {
		queue_finished(receiver);
	}
	return 0;
}
