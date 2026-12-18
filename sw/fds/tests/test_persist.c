/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Transaction records round-trip. A Class 1 sender rebuilt at an offset
 * sends only the tail, and a Class 2 receiver rebuilt with a hole still
 * names that hole.
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/persist.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver2.h"
#include "cfdp/sender1.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

struct capture {
	struct cfdp_transport transport;
	uint8_t pdu[4][256];
	size_t plen[4];
	unsigned npdu;
};

static int cap_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct capture *cap = (struct capture *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (cap->npdu >= 4) {
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0 || iov[i].iov_base == NULL) {
			continue;
		}
		if (at + iov[i].iov_len > sizeof(cap->pdu[0])) {
			return -1;
		}
		memcpy(cap->pdu[cap->npdu] + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	cap->plen[cap->npdu++] = at;
	return 0;
}

static int cap_ready(const struct cfdp_transport *t)
{
	(void)t;
	return 1;
}

static size_t cap_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)t;
	(void)dest;
	return 64;
}

static const struct cfdp_transport_ops cap_ops = {
	.sendv = cap_sendv,
	.is_ready = cap_ready,
	.mtu = cap_mtu,
};

static uint32_t modular_of(const uint8_t *data, size_t len)
{
	struct cfdp_modular sum;

	cfdp_modular_reset(&sum);
	cfdp_modular_update(&sum, data, len);
	return cfdp_modular_result(sum);
}

static void test_round_trip(const char *dir)
{
	struct cfdp_persist rec;
	struct cfdp_persist loaded;
	char path[512];

	memset(&rec, 0, sizeof(rec));
	memcpy(rec.role, "receiver", sizeof("receiver"));
	rec.class_id = 2;
	memcpy(rec.phase, "active", sizeof("active"));
	rec.source = 4;
	rec.sequence = 9;
	rec.dest = 1;
	rec.file_size = 30;
	rec.offset = 0;
	rec.checksum = CFDP_CHECKSUM_MODULAR;
	rec.eof_seen = 1;
	rec.expected_sum = 0x181c2015u;
	rec.protocol = CFDP_PROTOCOL_V2;
	rec.entity_octets = 1;
	rec.seq_octets = 1;
	memcpy(rec.local_path, "got.bin", sizeof("got.bin"));
	memcpy(rec.remote_path, "a", sizeof("a"));
	rec.gap_n = 2;
	rec.gaps[0].start = 4;
	rec.gaps[0].end = 8;
	rec.gaps[1].start = 20;
	rec.gaps[1].end = 30;
	expect(cfdp_persist_save(dir, &rec) == 0, "save record");
	snprintf(path, sizeof(path), "%s/tx/4-9/state", dir);
	expect(cfdp_persist_load(path, &loaded) == 0, "load record");
	expect(strcmp(loaded.role, "receiver") == 0, "role");
	expect(loaded.class_id == 2, "class");
	expect(loaded.source == 4 && loaded.sequence == 9, "identity");
	expect(loaded.eof_seen == 1, "eof seen");
	expect(loaded.expected_sum == 0x181c2015u, "expected checksum");
	expect(loaded.gap_n == 2, "gap count");
	expect(loaded.gaps[0].start == 4 && loaded.gaps[0].end == 8, "first hole");
	expect(loaded.gaps[1].start == 20 && loaded.gaps[1].end == 30, "second hole");
	expect(strcmp(loaded.local_path, "got.bin") == 0, "local name");
	expect(access(path, F_OK) == 0, "renamed record");
	snprintf(path, sizeof(path), "%s/tx/4-9/state.tmp", dir);
	expect(access(path, F_OK) != 0, "temporary file is not left behind");
}

static void test_sender_tail(const char *dir)
{
	struct capture cap;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_pdu pdu;
	const char *text = "abcdefgh";
	char path[512];
	int fd;
	uint32_t sum;

	snprintf(path, sizeof(path), "%s/abcdefgh", dir);
	fd = open(path, O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0644);
	expect(fd >= 0 && write(fd, text, 8) == 8, "write source file");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.direction = CFDP_DIR_TO_RECEIVER;
	cfg.tx.mode = CFDP_MODE_UNACK;
	cfg.tx.protocol = CFDP_PROTOCOL_V2;
	cfg.tx.entity_octets = 1;
	cfg.tx.seq_octets = 1;
	cfg.tx.source = 1;
	cfg.tx.sequence = 7;
	cfg.tx.dest = 2;
	cfg.transport = &cap.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = 8;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "abcdefgh";
	cfg.dest_name = "b";
	expect(cfdp_sender1_resume(&sender, &cfg, "data", 4) == 0, "resume sender");
	expect(cfdp_sender1_step(sender, 0) == CFDP_STEP_AGAIN, "tail data");
	expect(cfdp_sender1_step(sender, 0) == CFDP_STEP_DONE, "eof after tail");
	expect(cap.npdu == 2, "two pdus");
	expect(cfdp_decode_pdu(cap.pdu[0], cap.plen[0], &pdu) == CFDP_OK, "decode file data");
	expect(pdu.header.pdu_type == CFDP_PDU_FILE_DATA, "file data, not metadata");
	expect(pdu.offset == 4 && pdu.file_data_len == 4, "offset 4 length 4");
	expect(pdu.file_data != NULL && memcmp(pdu.file_data, "efgh", 4) == 0, "tail bytes");
	expect(pdu.header.sequence == 7, "same sequence");
	expect(cfdp_decode_pdu(cap.pdu[1], cap.plen[1], &pdu) == CFDP_OK, "decode eof");
	sum = modular_of((const uint8_t *)text, 8);
	expect(pdu.directive == CFDP_DIRECTIVE_EOF && pdu.file_checksum == sum, "checksum of the whole file");
	cfdp_sender1_free(sender);
	close(fd);
}

static void test_receiver_hole(void)
{
	struct capture cap;
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	struct cfdp_extent hole;
	struct cfdp_pdu pdu;
	int fd;

	fd = open("/tmp", O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
	if (fd < 0) {
		char path[] = "/tmp/cfdp-persist-holeXXXXXX";

		fd = mkstemp(path);
		if (fd >= 0) {
			unlink(path);
		}
	}
	expect(fd >= 0, "hole file");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.mode = CFDP_MODE_ACK;
	cfg.tx.protocol = CFDP_PROTOCOL_V2;
	cfg.tx.entity_octets = 1;
	cfg.tx.seq_octets = 1;
	cfg.tx.source = 4;
	cfg.tx.sequence = 9;
	cfg.tx.dest = 1;
	cfg.transport = &cap.transport;
	cfg.peer_entity = 4;
	cfg.fd = fd;
	cfg.file_size = 30;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	expect(cfdp_receiver2_new(&receiver, &cfg) == 0, "new receiver");
	hole.start = 4;
	hole.end = 8;
	expect(cfdp_receiver2_restore(receiver, &hole, 1, 1, 0, 0) == 0, "restore hole");
	expect(cfdp_receiver2_step(receiver, 10) == CFDP_STEP_WAIT, "nak step");
	expect(cap.npdu == 1, "one nak");
	expect(cfdp_decode_pdu(cap.pdu[0], cap.plen[0], &pdu) == CFDP_OK, "decode nak");
	expect(pdu.directive == CFDP_DIRECTIVE_NAK, "nak directive");
	expect(pdu.segment_count == 1 && pdu.segments[0].start == 4 && pdu.segments[0].end == 8, "named hole");
	cfdp_receiver2_free(receiver);
	close(fd);
}

int main(void)
{
	char dir[] = "/tmp/cfdp-persistXXXXXX";

	if (mkdtemp(dir) == NULL) {
		perror("mkdtemp");
		return 1;
	}
	test_round_trip(dir);
	test_sender_tail(dir);
	test_receiver_hole();
	if (failures != 0) {
		fprintf(stderr, "%d persist checks failed\n", failures);
		return 1;
	}
	printf("cfdp persist tests passed\n");
	return 0;
}
