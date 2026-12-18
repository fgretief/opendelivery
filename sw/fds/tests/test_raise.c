/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Indication raise points on the class 1 and class 2 machines, including
 * the ACK, NAK, and inactivity timers. A null bus leaves the step result
 * unchanged.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/indicate.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/receiver2.h"
#include "cfdp/sender1.h"
#include "cfdp/sender2.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

struct log {
	int type[32];
	uint64_t offset[32];
	int condition[32];
	int success[32];
	int n;
};

static void on_ind(const struct cfdp_indication_info *info, void *user)
{
	struct log *log = user;

	if (log->n >= 32) {
		expect(0, "indication log fits");
		return;
	}
	log->type[log->n] = info->type;
	log->offset[log->n] = info->offset;
	log->condition[log->n] = info->condition;
	log->success[log->n] = info->success;
	log->n++;
}

static int count_type(const struct log *log, int type)
{
	int i;
	int n = 0;

	for (i = 0; i < log->n; i++) {
		if (log->type[i] == type) {
			n++;
		}
	}
	return n;
}

static int last_of(const struct log *log, int type)
{
	int i;

	for (i = log->n - 1; i >= 0; i--) {
		if (log->type[i] == type) {
			return i;
		}
	}
	return -1;
}

struct fake {
	struct cfdp_transport transport;
	int ready;
	size_t mtu_value;
	uint8_t pdu[16][512];
	size_t plen[16];
	unsigned npdu;
};

static int fake_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct fake *fake = (struct fake *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (!fake->ready || n == 0 || n > 3 || fake->npdu >= 16) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (at + iov[i].iov_len > sizeof(fake->pdu[0])) {
			return -1;
		}
		if (iov[i].iov_len > 0) {
			memcpy(fake->pdu[fake->npdu] + at, iov[i].iov_base, iov[i].iov_len);
			at += iov[i].iov_len;
		}
	}
	fake->plen[fake->npdu++] = at;
	return 0;
}

static int fake_ready(const struct cfdp_transport *t)
{
	return ((const struct fake *)t)->ready;
}

static size_t fake_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)dest;
	return ((const struct fake *)t)->mtu_value;
}

static const struct cfdp_transport_ops fake_ops = {
	.sendv = fake_sendv,
	.is_ready = fake_ready,
	.mtu = fake_mtu,
};

static void fake_init(struct fake *fake, size_t mtu)
{
	memset(fake, 0, sizeof(*fake));
	fake->transport.ops = &fake_ops;
	fake->ready = 1;
	fake->mtu_value = mtu;
}

static int temp_file(const uint8_t *bytes, size_t n)
{
	char path[] = "/tmp/cfdprXXXXXX";
	int fd = mkstemp(path);

	if (fd < 0) {
		return -1;
	}
	unlink(path);
	if (bytes != NULL && n > 0 && write(fd, bytes, n) != (ssize_t)n) {
		close(fd);
		return -1;
	}
	return fd;
}

static void fill_tx(struct cfdp_tx *tx, int ack)
{
	memset(tx, 0, sizeof(*tx));
	tx->protocol = CFDP_PROTOCOL_V2;
	tx->direction = CFDP_DIR_TO_RECEIVER;
	tx->mode = ack ? CFDP_MODE_ACK : CFDP_MODE_UNACK;
	tx->crc = 1;
	tx->entity_octets = 1;
	tx->seq_octets = 1;
	tx->source = 1;
	tx->sequence = 7;
	tx->dest = 2;
}

static const uint8_t annex[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
				   0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};

static void bind(struct cfdp_indications *bus, struct log *log)
{
	cfdp_indications_init(bus);
	expect(cfdp_indications_add(bus, on_ind, log) == 0, "subscribe");
}

static void test_class1_order(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_indications bus;
	struct log log;
	int fd;
	int rc = -1;
	int i;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&link, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	cfg.indications = &bus;
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "class 1 sender");
	for (i = 0; i < 8; i++) {
		rc = cfdp_sender1_step(sender, 1000);
		if (rc != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(rc == CFDP_STEP_DONE, "class 1 ends on eof");
	expect(log.n == 5, "class 1 five indications");
	expect(log.type[0] == CFDP_IND_TRANSACTION, "transaction first");
	expect(log.type[1] == CFDP_IND_METADATA_SENT, "metadata-sent");
	expect(log.type[2] == CFDP_IND_FILE_SEGMENT_SENT, "one segment");
	expect(log.offset[2] == 0, "segment starts at 0");
	expect(log.type[3] == CFDP_IND_EOF_SENT, "eof-sent");
	expect(log.type[4] == CFDP_IND_TRANSACTION_FINISHED, "finished");
	expect(log.success[4] == 1 && log.condition[4] == CFDP_COND_NO_ERROR, "class 1 success");
	cfdp_sender1_free(sender);
	close(fd);
}

static void test_null_bus(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	int fd;
	int rc = -1;
	int i;

	fake_init(&link, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "null bus sender");
	for (i = 0; i < 8; i++) {
		rc = cfdp_sender1_step(sender, 10);
		if (rc != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(rc == CFDP_STEP_DONE, "null bus still returns done");
	cfdp_sender1_free(sender);
	close(fd);
}

static void test_class2_finish(void)
{
	struct fake down;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_indications bus;
	struct log log;
	struct cfdp_tx back;
	struct cfdp_pdu finished;
	uint8_t raw[128];
	int n;
	int fd;
	int rc = -1;
	int i;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&down, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &down.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 1000;
	cfg.ack_limit = 5;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	cfg.indications = &bus;
	expect(cfdp_sender2_new(&sender, &cfg) == 0, "class 2 sender");
	for (i = 0; i < 8; i++) {
		rc = cfdp_sender2_step(sender, 1000);
		if (rc != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(rc == CFDP_STEP_WAIT, "class 2 waits after eof");
	expect(count_type(&log, CFDP_IND_EOF_SENT) == 1, "eof-sent at wait");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 0, "not finished while waiting");
	expect(count_type(&log, CFDP_IND_FILE_SEGMENT_SENT) == 1, "one class 2 segment");
	expect(log.offset[last_of(&log, CFDP_IND_FILE_SEGMENT_SENT)] == 0, "class 2 segment at 0");

	fill_tx(&back, 1);
	back.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_finished(&back, CFDP_COND_NO_ERROR, CFDP_END_SYSTEM, CFDP_DELIVERY_COMPLETE,
				 CFDP_FILE_RETAINED, 0, 0, raw, sizeof(raw));
	expect(n > 0 && cfdp_decode_pdu(raw, (size_t)n, &finished) == CFDP_OK, "finished pdu");
	expect(cfdp_sender2_input(sender, &finished, 1000) == CFDP_STEP_AGAIN, "finished accepted");
	expect(cfdp_sender2_step(sender, 1000) == CFDP_STEP_DONE, "ack releases the sender");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 1, "finished once released");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 1, "class 2 success");
	expect(count_type(&log, CFDP_IND_EOF_SENT) == 1, "eof-sent stays one");
	cfdp_sender2_free(sender);
	close(fd);
}

static void test_ack_limit(void)
{
	struct fake down;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_indications bus;
	struct log log;
	int fd;
	int i;
	uint64_t now = 50;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&down, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &down.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 5;
	cfg.ack_limit = 1;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	cfg.indications = &bus;
	expect(cfdp_sender2_new(&sender, &cfg) == 0, "ack limit sender");
	for (i = 0; i < 8; i++) {
		if (cfdp_sender2_step(sender, now) != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(count_type(&log, CFDP_IND_EOF_SENT) == 1, "eof before the timer");
	expect(cfdp_sender2_step(sender, now + 6) == CFDP_STEP_AGAIN, "first expiry resends");
	expect(cfdp_sender2_step(sender, now + 12) == -1, "second expiry abandons");
	expect(count_type(&log, CFDP_IND_ACK_TIMER) == 2, "ack-timer on each expiry");
	expect(count_type(&log, CFDP_IND_FAULT) == 1, "ack limit is a fault");
	expect(log.condition[last_of(&log, CFDP_IND_FAULT)] == CFDP_COND_ACK_LIMIT, "ack-limit");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 1, "finished after ack limit");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 0, "ack limit is not success");
	cfdp_sender2_free(sender);
	close(fd);
}

static void test_sender_inactivity(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_indications bus;
	struct log log;
	int fd;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&link, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 10;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	cfg.indications = &bus;
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "inactivity sender");
	expect(cfdp_sender1_step(sender, 100) == CFDP_STEP_AGAIN, "first step starts the clock");
	expect(cfdp_sender1_step(sender, 111) == -1, "inactivity abandons");
	expect(count_type(&log, CFDP_IND_INACTIVITY_TIMER) == 1, "inactivity timer");
	expect(log.condition[last_of(&log, CFDP_IND_FAULT)] == CFDP_COND_INACTIVITY, "inactivity fault");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 0, "inactivity is not success");
	cfdp_sender1_free(sender);
	close(fd);
}

static uint32_t modular_of(const uint8_t *bytes, size_t n)
{
	struct cfdp_modular sum;

	cfdp_modular_reset(&sum);
	cfdp_modular_update(&sum, bytes, n);
	return cfdp_modular_result(sum);
}

static int decode_input1(struct cfdp_receiver1 *receiver, const uint8_t *raw, size_t len)
{
	struct cfdp_pdu pdu;

	if (cfdp_decode_pdu(raw, len, &pdu) != CFDP_OK) {
		return -1;
	}
	return cfdp_receiver1_input(receiver, &pdu);
}

static void test_receiver1(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_indications bus;
	struct log log;
	int src;
	int dst;
	int i;
	int eof_at = -1;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&link, 256);
	src = temp_file(annex, sizeof(annex));
	dst = temp_file(NULL, 0);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.dest_entity = 2;
	cfg.fd = src;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "src";
	cfg.dest_name = "dst";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "receiver1 peer");
	expect(cfdp_receiver1_new(&receiver, dst, 1, 7, sizeof(annex), CFDP_CHECKSUM_MODULAR) == 0,
	       "receiver1");
	cfdp_receiver1_attach(receiver, &bus, 2, "local", "remote", 1);
	expect(log.type[0] == CFDP_IND_TRANSACTION, "receiver transaction");
	expect(log.type[1] == CFDP_IND_METADATA_RECV, "metadata-recv");
	for (i = 0; i < 8; i++) {
		int rc = cfdp_sender1_step(sender, 20);
		unsigned p;

		for (p = 0; p < link.npdu; p++) {
			int got = decode_input1(receiver, link.pdu[p], link.plen[p]);

			if (got == CFDP_RX_DONE) {
				eof_at = (int)p;
			}
		}
		link.npdu = 0;
		if (rc == CFDP_STEP_DONE) {
			break;
		}
	}
	expect(count_type(&log, CFDP_IND_FILE_SEGMENT_RECV) == 1, "one received extent");
	expect(log.offset[last_of(&log, CFDP_IND_FILE_SEGMENT_RECV)] == 0, "extent starts at 0");
	expect(count_type(&log, CFDP_IND_EOF_RECV) == 1, "eof-recv once");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 1, "receiver1 finished");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 1, "receiver1 success");
	expect(eof_at >= 0, "eof was delivered");
	if (eof_at >= 0) {
		/* The sender buffer was cleared. Rebuild the EOF from the file checksum. */
		struct cfdp_tx tx;
		uint8_t raw[128];
		int n;

		fill_tx(&tx, 0);
		n = cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, modular_of(annex, sizeof(annex)), sizeof(annex), 0,
				    0, raw, sizeof(raw));
		expect(n > 0 && decode_input1(receiver, raw, (size_t)n) == CFDP_RX_DONE, "duplicate eof");
		expect(count_type(&log, CFDP_IND_EOF_RECV) == 1, "duplicate eof stays quiet");
	}
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	close(src);
	close(dst);
}

static void test_receiver2(void)
{
	struct fake up;
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	struct cfdp_indications bus;
	struct log log;
	struct cfdp_tx tx;
	struct cfdp_pdu pdu;
	uint8_t file_pdu[256];
	uint8_t eof_pdu[128];
	uint8_t ack_pdu[128];
	int dst;
	int n;
	int i;
	int saw_finished = 0;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&up, 256);
	dst = temp_file(NULL, 0);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &up.transport;
	cfg.peer_entity = 1;
	cfg.fd = dst;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 1000;
	cfg.nak_ms = 1000;
	cfg.ack_limit = 5;
	cfg.nak_limit = 5;
	cfg.indications = &bus;
	cfg.local_path = "local";
	cfg.remote_path = "remote";
	expect(cfdp_receiver2_new(&receiver, &cfg) == 0, "receiver2");
	expect(log.n == 2, "claim raises two indications");
	expect(log.type[0] == CFDP_IND_TRANSACTION && log.type[1] == CFDP_IND_METADATA_RECV, "claim order");

	fill_tx(&tx, 1);
	n = cfdp_encode_file_data(&tx, 0, annex, sizeof(annex), file_pdu, sizeof(file_pdu));
	expect(n > 0 && cfdp_decode_pdu(file_pdu, (size_t)n, &pdu) == CFDP_OK, "file data pdu");
	expect(cfdp_receiver2_input(receiver, &pdu, 10) == CFDP_STEP_WAIT, "file data accepted");
	n = cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, modular_of(annex, sizeof(annex)), sizeof(annex), 0, 0, eof_pdu,
			    sizeof(eof_pdu));
	expect(n > 0 && cfdp_decode_pdu(eof_pdu, (size_t)n, &pdu) == CFDP_OK, "eof pdu");
	expect(cfdp_receiver2_input(receiver, &pdu, 10) == CFDP_STEP_AGAIN, "first eof");
	expect(cfdp_receiver2_input(receiver, &pdu, 10) == CFDP_STEP_AGAIN, "duplicate eof");
	expect(count_type(&log, CFDP_IND_EOF_RECV) == 1, "eof-recv once");
	expect(count_type(&log, CFDP_IND_FILE_SEGMENT_RECV) == 1, "one receiver2 extent");
	expect(log.offset[last_of(&log, CFDP_IND_FILE_SEGMENT_RECV)] == 0, "receiver2 extent at 0");
	for (i = 0; i < 8; i++) {
		unsigned p;

		(void)cfdp_receiver2_step(receiver, 10);
		for (p = 0; p < up.npdu; p++) {
			struct cfdp_pdu out;

			if (cfdp_decode_pdu(up.pdu[p], up.plen[p], &out) == CFDP_OK &&
			    out.directive == CFDP_DIRECTIVE_FINISHED) {
				saw_finished = 1;
			}
		}
		up.npdu = 0;
		if (saw_finished) {
			break;
		}
	}
	expect(saw_finished, "finished was queued");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 0, "not finished before ack");
	fill_tx(&tx, 1);
	n = cfdp_encode_ack(&tx, CFDP_DIRECTIVE_FINISHED, CFDP_ACK_SUBTYPE_FINISHED, CFDP_COND_NO_ERROR,
			    CFDP_TXN_TERMINATED, ack_pdu, sizeof(ack_pdu));
	expect(n > 0 && cfdp_decode_pdu(ack_pdu, (size_t)n, &pdu) == CFDP_OK, "ack finished");
	expect(cfdp_receiver2_input(receiver, &pdu, 11) == CFDP_STEP_DONE, "ack settles the receiver");
	expect(count_type(&log, CFDP_IND_TRANSACTION_FINISHED) == 1, "finished at settle");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 1, "receiver2 success");
	cfdp_receiver2_free(receiver);
	close(dst);
}

static void test_nak_limit(void)
{
	struct fake up;
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	struct cfdp_indications bus;
	struct log log;
	struct cfdp_tx tx;
	struct cfdp_pdu pdu;
	uint8_t file_pdu[256];
	uint8_t eof_pdu[128];
	int dst;
	int n;
	uint64_t now = 20;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&up, 256);
	dst = temp_file(NULL, 0);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &up.transport;
	cfg.peer_entity = 1;
	cfg.fd = dst;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 1000;
	cfg.nak_ms = 5;
	cfg.ack_limit = 5;
	cfg.nak_limit = 1;
	cfg.indications = &bus;
	expect(cfdp_receiver2_new(&receiver, &cfg) == 0, "nak receiver");
	fill_tx(&tx, 1);
	n = cfdp_encode_file_data(&tx, 0, annex, 4, file_pdu, sizeof(file_pdu));
	expect(n > 0 && cfdp_decode_pdu(file_pdu, (size_t)n, &pdu) == CFDP_OK, "partial file data");
	expect(cfdp_receiver2_input(receiver, &pdu, now) == CFDP_STEP_WAIT, "partial accepted");
	n = cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, 0, sizeof(annex), 0, 0, eof_pdu, sizeof(eof_pdu));
	expect(n > 0 && cfdp_decode_pdu(eof_pdu, (size_t)n, &pdu) == CFDP_OK, "eof with a hole");
	expect(cfdp_receiver2_input(receiver, &pdu, now) == CFDP_STEP_AGAIN, "eof queues a nak");
	for (n = 0; n < 4; n++) {
		(void)cfdp_receiver2_step(receiver, now);
	}
	up.npdu = 0;
	expect(cfdp_receiver2_step(receiver, now + 6) == CFDP_STEP_AGAIN, "nak timer resends");
	expect(cfdp_receiver2_step(receiver, now + 12) == -1, "nak limit abandons");
	expect(count_type(&log, CFDP_IND_NAK_TIMER) == 2, "nak-timer on each expiry");
	expect(log.condition[last_of(&log, CFDP_IND_FAULT)] == CFDP_COND_NAK_LIMIT, "nak-limit");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 0, "nak limit is not success");
	cfdp_receiver2_free(receiver);
	close(dst);
}

static void test_receiver_inactivity(void)
{
	struct fake up;
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	struct cfdp_indications bus;
	struct log log;
	int dst;

	memset(&log, 0, sizeof(log));
	bind(&bus, &log);
	fake_init(&up, 256);
	dst = temp_file(NULL, 0);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &up.transport;
	cfg.peer_entity = 1;
	cfg.fd = dst;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 10;
	cfg.ack_ms = 1000;
	cfg.nak_ms = 1000;
	cfg.ack_limit = 5;
	cfg.nak_limit = 5;
	cfg.indications = &bus;
	expect(cfdp_receiver2_new(&receiver, &cfg) == 0, "idle receiver");
	expect(cfdp_receiver2_step(receiver, 100) == CFDP_STEP_WAIT, "clock starts");
	expect(cfdp_receiver2_step(receiver, 111) == -1, "receiver inactivity");
	expect(count_type(&log, CFDP_IND_INACTIVITY_TIMER) == 1, "receiver inactivity timer");
	expect(log.condition[last_of(&log, CFDP_IND_FAULT)] == CFDP_COND_INACTIVITY, "receiver inactivity fault");
	expect(log.success[last_of(&log, CFDP_IND_TRANSACTION_FINISHED)] == 0, "receiver inactivity fails");
	cfdp_receiver2_free(receiver);
	close(dst);
}

int main(void)
{
	test_class1_order();
	test_null_bus();
	test_class2_finish();
	test_ack_limit();
	test_sender_inactivity();
	test_receiver1();
	test_receiver2();
	test_nak_limit();
	test_receiver_inactivity();
	if (failures != 0) {
		fprintf(stderr, "%d indication raise checks failed\n", failures);
		return 1;
	}
	printf("cfdp indication raise tests passed\n");
	return 0;
}
