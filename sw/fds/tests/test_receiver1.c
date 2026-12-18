/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 receiver. fallocate reserves the Metadata size, pwrite uses the
 * PDU offset, EOF checks the stored bytes, and a missing segment fails
 * with no reply on the UDP socket.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/filestore.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/transports/udp.h"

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

struct capture {
	struct cfdp_transport transport;
	size_t mtu_value;
	uint8_t pdu[8][256];
	size_t plen[8];
	unsigned npdu;
};

static int capture_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct capture *cap = (struct capture *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (cap->npdu >= 8 || n != 3) {
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (at + iov[i].iov_len > sizeof(cap->pdu[0])) {
			return -1;
		}
		if (iov[i].iov_len > 0) {
			memcpy(cap->pdu[cap->npdu] + at, iov[i].iov_base, iov[i].iov_len);
			at += iov[i].iov_len;
		}
	}
	cap->plen[cap->npdu++] = at;
	return 0;
}

static int capture_ready(const struct cfdp_transport *t)
{
	(void)t;
	return 1;
}

static size_t capture_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)dest;
	return ((const struct capture *)t)->mtu_value;
}

static const struct cfdp_transport_ops capture_ops = {
	.sendv = capture_sendv,
	.is_ready = capture_ready,
	.mtu = capture_mtu,
};

static int write_file(const char *path, const uint8_t *data, size_t len)
{
	int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
	ssize_t n;

	if (fd < 0) {
		return -1;
	}
	n = write(fd, data, len);
	close(fd);
	return n == (ssize_t)len ? 0 : -1;
}

static void capture_annex(struct capture *cap, const char *root)
{
	struct cfdp_filestore fs;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_tx tx;
	char path[512];
	char rel[256];
	int fd = -1;
	uint64_t size = 0;
	uint64_t now = 0;
	int i;

	memset(cap, 0, sizeof(*cap));
	cap->transport.ops = &capture_ops;
	cap->mtu_value = 17;
	snprintf(path, sizeof(path), "%s/annex", root);
	expect(write_file(path, annex, sizeof(annex)) == 0, "write annex");
	expect(cfdp_filestore_open(&fs, root) == 0, "open store");
	expect(cfdp_filestore_open_read(&fs, "annex", &fd, &size, rel, sizeof(rel)) == 0, "read annex");
	memset(&tx, 0, sizeof(tx));
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.crc = 1;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 1;
	tx.sequence = 7;
	tx.dest = 2;
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx = tx;
	cfg.transport = &cap->transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "sender");
	for (i = 0; i < 16; i++) {
		int rc = cfdp_sender1_step(sender, now++);

		if (rc == CFDP_STEP_DONE) {
			break;
		}
		expect(rc == CFDP_STEP_AGAIN, "capture step");
	}
	expect(strcmp(cfdp_sender1_state(sender), "finished") == 0, "sender finished");
	cfdp_sender1_free(sender);
	close(fd);
	cfdp_filestore_close(&fs);
}

static int feed(struct cfdp_receiver1 *receiver, const uint8_t *pdu, size_t len)
{
	struct cfdp_pdu decoded;

	expect(cfdp_decode_pdu(pdu, len, &decoded) == CFDP_OK, "decode");
	return cfdp_receiver1_input(receiver, &decoded);
}

static void test_reorder_and_hole(const char *root)
{
	struct capture cap;
	struct cfdp_filestore fs;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_pdu pdu;
	struct stat st;
	uint8_t got[15];
	int fd = -1;
	int file_index[4];
	int nfile = 0;
	int eof_at = -1;
	int i;
	ssize_t n;

	capture_annex(&cap, root);
	expect(cap.npdu >= 3, "captured pdus");
	expect(cfdp_filestore_open(&fs, root) == 0, "recv store");
	for (i = 0; i < (int)cap.npdu; i++) {
		expect(cfdp_decode_pdu(cap.pdu[i], cap.plen[i], &pdu) == CFDP_OK, "decode capture");
		if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA && nfile < 4) {
			file_index[nfile++] = i;
		}
		if (pdu.directive == CFDP_DIRECTIVE_EOF) {
			eof_at = i;
		}
		if (pdu.directive == CFDP_DIRECTIVE_METADATA) {
			expect(pdu.file_size == sizeof(annex), "metadata size");
		}
	}
	expect(nfile == 4 && eof_at >= 0, "four segments and eof");
	expect(cfdp_filestore_create(&fs, "b", sizeof(annex), &fd, NULL, 0) == 0, "create b");
	expect(fstat(fd, &st) == 0 && st.st_size == (off_t)sizeof(annex), "fallocate size");
	expect(cfdp_receiver1_new(&receiver, fd, 1, 7, sizeof(annex), CFDP_CHECKSUM_MODULAR) == 0, "receiver");
	for (i = nfile - 1; i >= 0; i--) {
		int at = file_index[i];

		expect(feed(receiver, cap.pdu[at], cap.plen[at]) == CFDP_RX_AGAIN, "pwrite segment");
	}
	expect(feed(receiver, cap.pdu[eof_at], cap.plen[eof_at]) == CFDP_RX_DONE, "eof ok");
	expect(strcmp(cfdp_receiver1_state(receiver), "finished") == 0, "finished");
	n = pread(fd, got, sizeof(got), 0);
	expect(n == (ssize_t)sizeof(got) && memcmp(got, annex, sizeof(annex)) == 0, "stored annex");
	cfdp_receiver1_free(receiver);
	close(fd);

	fd = -1;
	receiver = NULL;
	expect(cfdp_filestore_create(&fs, "hole", sizeof(annex), &fd, NULL, 0) == 0, "create hole");
	expect(cfdp_receiver1_new(&receiver, fd, 1, 7, sizeof(annex), CFDP_CHECKSUM_MODULAR) == 0,
	       "hole receiver");
	expect(feed(receiver, cap.pdu[file_index[0]], cap.plen[file_index[0]]) == CFDP_RX_AGAIN, "first only");
	expect(feed(receiver, cap.pdu[file_index[2]], cap.plen[file_index[2]]) == CFDP_RX_AGAIN, "third");
	expect(feed(receiver, cap.pdu[eof_at], cap.plen[eof_at]) == -1, "hole fails checksum");
	expect(strcmp(cfdp_receiver1_state(receiver), "failed") == 0, "failed");
	expect(fstat(fd, &st) == 0 && st.st_size == (off_t)sizeof(annex), "hole keeps the reserved size");
	cfdp_receiver1_free(receiver);
	close(fd);
	cfdp_filestore_close(&fs);
}

static void test_no_reply(const char *root)
{
	struct cfdp_filestore fs;
	struct cfdp_udp *local = NULL;
	struct cfdp_udp *peer = NULL;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_tx tx;
	struct cfdp_pdu pdu;
	char path[512];
	char rel[256];
	uint8_t buf[2048];
	uint8_t junk[8];
	int src = -1;
	int dst = -1;
	uint64_t size = 0;
	uint64_t now = 0;
	int dropped = 0;
	int i;

	snprintf(path, sizeof(path), "%s/udp.bin", root);
	expect(write_file(path, annex, sizeof(annex)) == 0, "udp file");
	expect(cfdp_filestore_open(&fs, root) == 0, "udp store");
	expect(cfdp_filestore_open_read(&fs, "udp.bin", &src, &size, rel, sizeof(rel)) == 0, "udp read");
	expect(cfdp_filestore_create(&fs, "out", size, &dst, NULL, 0) == 0, "udp create");
	expect(cfdp_receiver1_new(&receiver, dst, 1, 7, size, CFDP_CHECKSUM_MODULAR) == 0, "udp receiver");
	expect(cfdp_udp_open(&local, "127.0.0.1", 0) == 0, "sender socket");
	expect(cfdp_udp_open(&peer, "127.0.0.1", 0) == 0, "receiver socket");
	expect(cfdp_udp_add_peer(local, 2, "127.0.0.1", cfdp_udp_port(peer)) == 0, "peer");
	memset(&tx, 0, sizeof(tx));
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.crc = 1;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 1;
	tx.sequence = 7;
	tx.dest = 2;
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx = tx;
	cfg.transport = cfdp_udp_transport(local);
	cfg.dest_entity = 2;
	cfg.fd = src;
	cfg.file_size = size;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "a";
	cfg.dest_name = "out";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "udp sender");
	for (i = 0; i < 8; i++) {
		int rc = cfdp_sender1_step(sender, now++);
		size_t got = 0;

		while (cfdp_udp_recv(peer, buf, sizeof(buf), &got) == 0) {
			expect(cfdp_decode_pdu(buf, got, &pdu) == CFDP_OK, "udp decode");
			if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA && dropped == 0) {
				dropped = 1;
				continue;
			}
			if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA || pdu.directive == CFDP_DIRECTIVE_EOF) {
				cfdp_receiver1_input(receiver, &pdu);
			}
		}
		if (rc == CFDP_STEP_DONE) {
			break;
		}
	}
	expect(dropped == 1, "one segment dropped");
	expect(strcmp(cfdp_receiver1_state(receiver), "failed") == 0, "udp checksum failed");
	expect(recv(cfdp_udp_fd(local), junk, sizeof(junk), 0) < 0 && errno == EAGAIN, "no reply pdu");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	close(src);
	close(dst);
	cfdp_udp_close(local);
	cfdp_udp_close(peer);
	cfdp_filestore_close(&fs);
}

int main(void)
{
	char root[] = "/tmp/cfdp-recv-XXXXXX";

	if (mkdtemp(root) == NULL) {
		perror("mkdtemp");
		return 1;
	}
	test_reorder_and_hole(root);
	test_no_reply(root);
	if (failures != 0) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("cfdp receiver tests passed\n");
	return 0;
}
