/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 2. A dropped File Data datagram is named in a deferred NAK and
 * read back with pread. EOF is acknowledged. Finished follows a matching
 * checksum. ACK and NAK timers fire from the supplied clock.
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
#include "cfdp/pdu.h"
#include "cfdp/receiver2.h"
#include "cfdp/sender2.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static const uint8_t annex[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
				   0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};

struct link {
	struct cfdp_transport transport;
	int ready;
	size_t mtu_value;
	uint8_t pdu[24][256];
	size_t plen[24];
	unsigned npdu;
	int drop_second;
	unsigned file_data_seen;
	unsigned nak;
	unsigned ack_eof;
	unsigned finished;
	unsigned eof;
	uint64_t nak_start;
	uint64_t nak_end;
	int saw_retx;
};

static const struct cfdp_transport_ops link_ops;

static void link_init(struct link *link, size_t mtu)
{
	memset(link, 0, sizeof(*link));
	link->transport.ops = &link_ops;
	link->ready = 1;
	link->mtu_value = mtu;
}

static int link_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct link *link = (struct link *)t;
	struct cfdp_pdu pdu;
	uint8_t buf[256];
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (n == 0 || n > 3 || link->npdu >= 24) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (at + iov[i].iov_len > sizeof(buf)) {
			errno = EMSGSIZE;
			return -1;
		}
		if (iov[i].iov_len > 0 && iov[i].iov_base != NULL) {
			memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
			at += iov[i].iov_len;
		}
	}
	if (cfdp_decode_pdu(buf, at, &pdu) != CFDP_OK) {
		errno = EBADMSG;
		return -1;
	}
	if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA) {
		link->file_data_seen++;
		if (link->drop_second && link->file_data_seen == 2) {
			return 0;
		}
		if (link->file_data_seen >= 5 && pdu.offset == 4) {
			link->saw_retx = 1;
		}
	} else if (pdu.directive == CFDP_DIRECTIVE_NAK && pdu.segment_count > 0) {
		link->nak++;
		link->nak_start = pdu.segments[0].start;
		link->nak_end = pdu.segments[0].end;
	} else if (pdu.directive == CFDP_DIRECTIVE_ACK && pdu.ack_directive == CFDP_DIRECTIVE_EOF) {
		link->ack_eof++;
	} else if (pdu.directive == CFDP_DIRECTIVE_FINISHED) {
		link->finished++;
	} else if (pdu.directive == CFDP_DIRECTIVE_EOF) {
		link->eof++;
	}
	memcpy(link->pdu[link->npdu], buf, at);
	link->plen[link->npdu++] = at;
	return 0;
}

static int link_ready(const struct cfdp_transport *t)
{
	return ((const struct link *)t)->ready;
}

static size_t link_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)dest;
	return ((const struct link *)t)->mtu_value;
}

static const struct cfdp_transport_ops link_ops = {
	.sendv = link_sendv,
	.is_ready = link_ready,
	.mtu = link_mtu,
};

static void fill_tx(struct cfdp_tx *tx)
{
	memset(tx, 0, sizeof(*tx));
	tx->protocol = CFDP_PROTOCOL_V2;
	tx->direction = CFDP_DIR_TO_RECEIVER;
	tx->mode = CFDP_MODE_ACK;
	tx->crc = 1;
	tx->entity_octets = 1;
	tx->seq_octets = 1;
	tx->source = 1;
	tx->sequence = 7;
	tx->dest = 2;
}

static int step_quiet(struct cfdp_sender2 *sender, struct cfdp_receiver2 *receiver, uint64_t now)
{
	int i;

	for (i = 0; i < 16; i++) {
		int rc = 0;

		if (sender != NULL && strcmp(cfdp_sender2_state(sender), "finished") != 0 &&
		    strcmp(cfdp_sender2_state(sender), "failed") != 0) {
			rc = cfdp_sender2_step(sender, now);
		}
		if (receiver != NULL && strcmp(cfdp_receiver2_state(receiver), "finished") != 0 &&
		    strcmp(cfdp_receiver2_state(receiver), "failed") != 0) {
			int rx = cfdp_receiver2_step(receiver, now);

			if (rx == CFDP_STEP_AGAIN) {
				rc = rx;
			}
		}
		if (rc != CFDP_STEP_AGAIN) {
			return rc;
		}
	}
	return CFDP_STEP_AGAIN;
}

static void deliver(struct link *from, struct cfdp_sender2 *sender, struct cfdp_receiver2 *receiver,
		    int to_receiver, uint64_t now)
{
	unsigned i;

	for (i = 0; i < from->npdu; i++) {
		struct cfdp_pdu pdu;

		if (cfdp_decode_pdu(from->pdu[i], from->plen[i], &pdu) != CFDP_OK) {
			expect(0, "decode queued pdu");
			continue;
		}
		if (to_receiver) {
			cfdp_receiver2_input(receiver, &pdu, now);
		} else {
			cfdp_sender2_input(sender, &pdu, now);
		}
		step_quiet(to_receiver ? NULL : sender, to_receiver ? receiver : NULL, now);
	}
	from->npdu = 0;
}

static int temp_file(const uint8_t *bytes, size_t n)
{
	char path[] = "/tmp/cfdp2XXXXXX";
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

static void test_drop_recovers(void)
{
	struct link down;
	struct link up;
	struct cfdp_sender2_cfg scfg;
	struct cfdp_receiver2_cfg rcfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_receiver2 *receiver = NULL;
	uint8_t got[15];
	int src;
	int dst;
	int round;
	uint64_t now = 1000;

	link_init(&down, 17);
	link_init(&up, 256);
	down.drop_second = 1;
	src = temp_file(annex, sizeof(annex));
	dst = temp_file(NULL, 0);
	expect(src >= 0 && dst >= 0, "temp files");
	memset(&scfg, 0, sizeof(scfg));
	fill_tx(&scfg.tx);
	scfg.transport = &down.transport;
	scfg.dest_entity = 2;
	scfg.fd = src;
	scfg.file_size = sizeof(annex);
	scfg.checksum = CFDP_CHECKSUM_MODULAR;
	scfg.inactivity_ms = 60000;
	scfg.ack_ms = 1000;
	scfg.ack_limit = 5;
	scfg.source_name = "a";
	scfg.dest_name = "b";
	memset(&rcfg, 0, sizeof(rcfg));
	fill_tx(&rcfg.tx);
	rcfg.transport = &up.transport;
	rcfg.peer_entity = 1;
	rcfg.fd = dst;
	rcfg.file_size = sizeof(annex);
	rcfg.checksum = CFDP_CHECKSUM_MODULAR;
	rcfg.inactivity_ms = 60000;
	rcfg.ack_ms = 1000;
	rcfg.nak_ms = 1000;
	rcfg.ack_limit = 5;
	rcfg.nak_limit = 5;
	expect(cfdp_sender2_new(&sender, &scfg) == 0, "sender2");
	expect(cfdp_receiver2_new(&receiver, &rcfg) == 0, "receiver2");

	for (round = 0; round < 8; round++) {
		step_quiet(sender, NULL, now);
		deliver(&down, sender, receiver, 1, now);
		deliver(&up, sender, receiver, 0, now);
		if (strcmp(cfdp_sender2_state(sender), "finished") == 0 &&
		    strcmp(cfdp_receiver2_state(receiver), "finished") == 0) {
			break;
		}
		now += 10;
	}
	expect(up.nak == 1, "one deferred nak");
	expect(up.nak_start == 4 && up.nak_end == 8, "nak names the hole");
	expect(down.saw_retx == 1, "retransmit uses the nak offset");
	expect(up.ack_eof == 1, "eof is acknowledged");
	expect(up.finished == 1, "finished once the checksum matches");
	expect(strcmp(cfdp_sender2_state(sender), "finished") == 0, "sender finished");
	expect(strcmp(cfdp_receiver2_state(receiver), "finished") == 0, "receiver finished");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got), "read stored file");
	expect(memcmp(got, annex, sizeof(annex)) == 0, "stored file matches");

	cfdp_sender2_free(sender);
	cfdp_receiver2_free(receiver);
	close(src);
	close(dst);
}

static void test_ack_timer(void)
{
	struct link down;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	int fd;
	int i;
	uint64_t now = 50;

	link_init(&down, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx);
	cfg.transport = &down.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 5;
	cfg.ack_limit = 5;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender2_new(&sender, &cfg) == 0, "ack timer sender");
	for (i = 0; i < 8; i++) {
		if (cfdp_sender2_step(sender, now) != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(down.eof == 1, "first eof");
	expect(cfdp_sender2_deadline(sender) == now + 5, "ack deadline armed");
	expect(cfdp_sender2_step(sender, now + 6) == CFDP_STEP_AGAIN, "ack timer resends eof");
	expect(down.eof == 2, "ack timer resends eof");
	cfdp_sender2_free(sender);
	close(fd);
}

static void test_nak_timer(void)
{
	struct link down;
	struct link up;
	struct cfdp_sender2_cfg scfg;
	struct cfdp_receiver2_cfg rcfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_receiver2 *receiver = NULL;
	int src;
	int dst;
	int i;
	uint64_t now = 10;

	link_init(&down, 17);
	link_init(&up, 256);
	down.drop_second = 1;
	src = temp_file(annex, sizeof(annex));
	dst = temp_file(NULL, 0);
	memset(&scfg, 0, sizeof(scfg));
	fill_tx(&scfg.tx);
	scfg.transport = &down.transport;
	scfg.dest_entity = 2;
	scfg.fd = src;
	scfg.file_size = sizeof(annex);
	scfg.checksum = CFDP_CHECKSUM_MODULAR;
	scfg.inactivity_ms = 60000;
	scfg.ack_ms = 1000;
	scfg.ack_limit = 5;
	scfg.source_name = "a";
	scfg.dest_name = "b";
	memset(&rcfg, 0, sizeof(rcfg));
	fill_tx(&rcfg.tx);
	rcfg.transport = &up.transport;
	rcfg.peer_entity = 1;
	rcfg.fd = dst;
	rcfg.file_size = sizeof(annex);
	rcfg.checksum = CFDP_CHECKSUM_MODULAR;
	rcfg.inactivity_ms = 60000;
	rcfg.ack_ms = 1000;
	rcfg.nak_ms = 5;
	rcfg.ack_limit = 5;
	rcfg.nak_limit = 5;
	expect(cfdp_sender2_new(&sender, &scfg) == 0, "nak sender");
	expect(cfdp_receiver2_new(&receiver, &rcfg) == 0, "nak receiver");
	for (i = 0; i < 8; i++) {
		if (cfdp_sender2_step(sender, now) != CFDP_STEP_AGAIN) {
			break;
		}
	}
	deliver(&down, sender, receiver, 1, now);
	expect(up.nak == 1, "nak after eof");
	up.npdu = 0;
	expect(cfdp_receiver2_step(receiver, now + 6) == CFDP_STEP_AGAIN, "nak timer step");
	expect(up.nak == 2, "nak timer repeats the extent");
	cfdp_sender2_free(sender);
	cfdp_receiver2_free(receiver);
	close(src);
	close(dst);
}

static void test_hold_freezes(void)
{
	struct link down;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	int fd;
	int i;
	uint64_t now = 0;

	link_init(&down, 256);
	fd = temp_file(annex, sizeof(annex));
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx);
	cfg.transport = &down.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = sizeof(annex);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 50;
	cfg.ack_ms = 1000;
	cfg.ack_limit = 5;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender2_new(&sender, &cfg) == 0, "hold sender");
	for (i = 0; i < 8; i++) {
		if (cfdp_sender2_step(sender, now) != CFDP_STEP_AGAIN) {
			break;
		}
	}
	down.ready = 0;
	expect(cfdp_sender2_step(sender, now) == CFDP_STEP_HELD, "held while not ready");
	expect(cfdp_sender2_deadline(sender) == UINT64_MAX, "held timer is not armed");
	down.ready = 1;
	expect(cfdp_sender2_step(sender, 100000) == CFDP_STEP_WAIT, "resume does not expire");
	expect(strcmp(cfdp_sender2_state(sender), "active") == 0, "still active after the pause");
	cfdp_sender2_free(sender);
	close(fd);
}

int main(void)
{
	test_drop_recovers();
	test_ack_timer();
	test_nak_timer();
	test_hold_freezes();
	if (failures != 0) {
		fprintf(stderr, "%d class 2 checks failed\n", failures);
		return 1;
	}
	printf("cfdp class 2 tests passed\n");
	return 0;
}
