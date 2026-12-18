/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Filestore requests (delete, rename, deny), Keep Alive, and Prompt.
 * A Finished PDU carries the filestore response.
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
#include "cfdp/filestore.h"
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

struct capture {
	struct cfdp_transport transport;
	uint8_t pdu[8][256];
	size_t plen[8];
	unsigned npdu;
};

static int cap_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct capture *cap = (struct capture *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (cap->npdu >= 8) {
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
	return 200;
}

static const struct cfdp_transport_ops cap_ops = {
	.sendv = cap_sendv,
	.is_ready = cap_ready,
	.mtu = cap_mtu,
};

static void arm_cap(struct capture *cap)
{
	memset(cap, 0, sizeof(*cap));
	cap->transport.ops = &cap_ops;
}

static int write_file(const char *path, const char *text)
{
	int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644);
	size_t n = strlen(text);

	if (fd < 0 || write(fd, text, n) != (ssize_t)n) {
		if (fd >= 0) {
			close(fd);
		}
		return -1;
	}
	close(fd);
	return 0;
}

static size_t put_request(uint8_t *dst, uint8_t action, const char *first, const char *second)
{
	size_t n1 = strlen(first);
	size_t at = 0;

	dst[at++] = (uint8_t)(action << 4);
	dst[at++] = (uint8_t)n1;
	memcpy(dst + at, first, n1);
	at += n1;
	if (second != NULL) {
		size_t n2 = strlen(second);

		dst[at++] = (uint8_t)n2;
		memcpy(dst + at, second, n2);
		at += n2;
	}
	return at;
}

static void test_filestore(void)
{
	char dir[] = "/tmp/cfdp-fs-XXXXXX";
	char path[256];
	struct cfdp_filestore fs;
	struct cfdp_fs_result result;
	struct cfdp_tlv tlv;
	struct cfdp_tx tx;
	struct cfdp_pdu got;
	uint8_t req[64];
	uint8_t value[64];
	uint8_t pdu[256];
	int n;
	int vn;

	expect(mkdtemp(dir) != NULL, "temp filestore");
	snprintf(path, sizeof(path), "%s/old", dir);
	expect(write_file(path, "abc") == 0, "seed file");
	expect(cfdp_filestore_open(&fs, dir) == 0, "open filestore");
	n = (int)put_request(req, CFDP_FS_DELETE_FILE, "old", NULL);
	expect(cfdp_filestore_request(&fs, req, (size_t)n, &result) == 0, "delete request");
	expect(result.status == 0, "delete succeeded");
	snprintf(path, sizeof(path), "%s/old", dir);
	expect(access(path, F_OK) != 0, "old file is gone");
	expect(cfdp_filestore_request(&fs, req, (size_t)n, &result) == 0, "delete again");
	expect(result.status == 1, "missing file status");

	snprintf(path, sizeof(path), "%s/a", dir);
	expect(write_file(path, "move") == 0, "rename source");
	n = (int)put_request(req, CFDP_FS_RENAME_FILE, "a", "b");
	expect(cfdp_filestore_request(&fs, req, (size_t)n, &result) == 0, "rename request");
	expect(result.status == 0, "rename succeeded");
	snprintf(path, sizeof(path), "%s/a", dir);
	expect(access(path, F_OK) != 0, "old name is gone");
	snprintf(path, sizeof(path), "%s/b", dir);
	expect(access(path, F_OK) == 0, "new name exists");

	n = (int)put_request(req, CFDP_FS_DENY_FILE, "missing", NULL);
	expect(cfdp_filestore_request(&fs, req, (size_t)n, &result) == 0, "deny request");
	expect(result.status == 0, "deny of a missing file succeeds");

	vn = cfdp_filestore_response(&result, value, sizeof(value));
	expect(vn > 0, "response value");
	tlv.type = CFDP_TLV_FS_RESPONSE;
	tlv.len = (uint8_t)vn;
	tlv.value = value;
	memset(&tx, 0, sizeof(tx));
	tx.protocol = CFDP_PROTOCOL_V2;
	tx.mode = CFDP_MODE_ACK;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 1;
	tx.sequence = 4;
	tx.dest = 2;
	tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_finished_tlvs(&tx, CFDP_COND_NO_ERROR, CFDP_END_SYSTEM, CFDP_DELIVERY_COMPLETE,
				      CFDP_FILE_RETAINED, 0, 0, &tlv, 1, pdu, sizeof(pdu));
	expect(n > 0 && cfdp_decode_pdu(pdu, (size_t)n, &got) == CFDP_OK, "finished with response");
	expect(got.tlv_count == 1 && got.tlv[0].type == CFDP_TLV_FS_RESPONSE, "response tlv");
	expect(got.tlv[0].len > 0 && (got.tlv[0].value[0] & 0x0fu) == 0, "response status successful");
	cfdp_filestore_close(&fs);
}

static void fill_tx(struct cfdp_tx *tx)
{
	memset(tx, 0, sizeof(*tx));
	tx->protocol = CFDP_PROTOCOL_V2;
	tx->mode = CFDP_MODE_ACK;
	tx->entity_octets = 1;
	tx->seq_octets = 1;
	tx->source = 1;
	tx->sequence = 7;
	tx->dest = 2;
}

static void test_keepalive(void)
{
	struct capture cap;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *live = NULL;
	struct cfdp_sender2 *quiet = NULL;
	struct cfdp_tx tx;
	struct cfdp_pdu pdu;
	uint8_t raw[64];
	char file[] = "/tmp/cfdp-ka-XXXXXX";
	int fd;
	int n;

	fd = mkstemp(file);
	expect(fd >= 0 && write(fd, "hi", 2) == 2, "sender file");
	unlink(file);
	arm_cap(&cap);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx);
	cfg.transport = &cap.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = 2;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 30;
	cfg.ack_ms = 1000;
	cfg.ack_limit = 5;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender2_new(&live, &cfg) == 0, "live sender");
	expect(cfdp_sender2_new(&quiet, &cfg) == 0, "quiet sender");
	expect(cfdp_sender2_step(live, 10) != -1, "live first step");
	expect(cfdp_sender2_step(quiet, 10) != -1, "quiet first step");
	fill_tx(&tx);
	tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_keepalive(&tx, 4, raw, sizeof(raw));
	expect(n > 0 && cfdp_decode_pdu(raw, (size_t)n, &pdu) == CFDP_OK, "keepalive pdu");
	expect(pdu.directive == CFDP_DIRECTIVE_KEEPALIVE && pdu.offset == 4, "keepalive progress");
	expect(cfdp_sender2_input(live, &pdu, 40) == CFDP_STEP_WAIT, "keepalive accepted");
	expect(cfdp_sender2_progress(live) == 4, "sender records progress");
	expect(cfdp_sender2_step(live, 70) != -1, "keepalive holds off inactivity");
	expect(strcmp(cfdp_sender2_state(live), "active") == 0, "sender still active");
	expect(cfdp_sender2_step(quiet, 41) == -1, "no keepalive lets inactivity fire");
	cfdp_sender2_free(live);
	cfdp_sender2_free(quiet);
	close(fd);
}

static void test_prompt(void)
{
	struct capture cap;
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	struct cfdp_tx tx;
	struct cfdp_pdu pdu;
	uint8_t raw[64];
	char file[] = "/tmp/cfdp-pr-XXXXXX";
	int fd;
	int n;

	fd = mkstemp(file);
	expect(fd >= 0, "receiver file");
	unlink(file);
	arm_cap(&cap);
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx);
	cfg.transport = &cap.transport;
	cfg.peer_entity = 1;
	cfg.fd = fd;
	cfg.file_size = 15;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 1000;
	cfg.ack_ms = 1000;
	cfg.nak_ms = 1000;
	cfg.ack_limit = 5;
	cfg.nak_limit = 5;
	expect(cfdp_receiver2_new(&receiver, &cfg) == 0, "receiver");
	fill_tx(&tx);
	tx.direction = CFDP_DIR_TO_RECEIVER;
	n = cfdp_encode_prompt(&tx, CFDP_PROMPT_NAK, raw, sizeof(raw));
	expect(n > 0 && cfdp_decode_pdu(raw, (size_t)n, &pdu) == CFDP_OK, "prompt nak");
	expect(cfdp_receiver2_input(receiver, &pdu, 5) == CFDP_STEP_AGAIN, "prompt queued");
	expect(cfdp_receiver2_step(receiver, 5) == CFDP_STEP_WAIT, "nak sent");
	expect(cap.npdu == 1 && cfdp_decode_pdu(cap.pdu[0], cap.plen[0], &pdu) == CFDP_OK, "nak pdu");
	expect(pdu.directive == CFDP_DIRECTIVE_NAK, "prompt asked for a nak");

	cap.npdu = 0;
	n = cfdp_encode_prompt(&tx, CFDP_PROMPT_KEEPALIVE, raw, sizeof(raw));
	expect(n > 0 && cfdp_decode_pdu(raw, (size_t)n, &pdu) == CFDP_OK, "prompt keepalive");
	expect(cfdp_receiver2_input(receiver, &pdu, 6) == CFDP_STEP_AGAIN, "keepalive queued");
	expect(cfdp_receiver2_step(receiver, 6) == CFDP_STEP_WAIT, "keepalive sent");
	expect(cap.npdu == 1 && cfdp_decode_pdu(cap.pdu[0], cap.plen[0], &pdu) == CFDP_OK, "keepalive reply");
	expect(pdu.directive == CFDP_DIRECTIVE_KEEPALIVE && pdu.offset == 0, "progress is the first gap");
	cfdp_receiver2_free(receiver);
	close(fd);
}

int main(void)
{
	test_filestore();
	test_keepalive();
	test_prompt();
	if (failures != 0) {
		fprintf(stderr, "%d extras checks failed\n", failures);
		return 1;
	}
	printf("cfdp extras tests passed\n");
	return 0;
}
