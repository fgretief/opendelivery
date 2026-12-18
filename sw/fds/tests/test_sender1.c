/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Class 1 sender. Filestore escape, three-vector File Data, inactivity
 * frozen while the peer is down, and one put between two local UDP ports.
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/filestore.h"
#include "cfdp/pdu.h"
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

static struct cfdp_tx test_tx(void)
{
	struct cfdp_tx tx;

	memset(&tx, 0, sizeof(tx));
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.crc = 1;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 1;
	tx.sequence = 7;
	tx.dest = 2;
	return tx;
}

struct fake {
	struct cfdp_transport transport;
	int ready;
	size_t mtu_value;
	unsigned mtu_calls;
	unsigned sends;
	unsigned file_sends;
	unsigned crc_vectors;
	uint8_t pdu[8][256];
	size_t plen[8];
	unsigned npdu;
};

static int fake_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct fake *fake = (struct fake *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (!fake->ready) {
		errno = ENETDOWN;
		return -1;
	}
	fake->sends++;
	expect(n == 3, "sendv iovcnt");
	if (n == 3 && iov[1].iov_len > 0) {
		fake->file_sends++;
		if (iov[2].iov_len == 2) {
			fake->crc_vectors++;
		}
	}
	if (fake->npdu >= 8) {
		return 0;
	}
	for (i = 0; i < n; i++) {
		if (at + iov[i].iov_len > sizeof(fake->pdu[0])) {
			expect(0, "pdu fits");
			return -1;
		}
		if (iov[i].iov_len > 0) {
			memcpy(fake->pdu[fake->npdu] + at, iov[i].iov_base, iov[i].iov_len);
			at += iov[i].iov_len;
		}
	}
	fake->plen[fake->npdu] = at;
	fake->npdu++;
	return 0;
}

static int fake_ready(const struct cfdp_transport *t)
{
	return ((const struct fake *)t)->ready;
}

static size_t fake_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	struct fake *fake = (struct fake *)t;

	(void)dest;
	fake->mtu_calls++;
	return fake->ready ? fake->mtu_value : 0;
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

static int run_until_done(struct cfdp_sender1 *sender, uint64_t *now)
{
	int i;

	for (i = 0; i < 32; i++) {
		int rc = cfdp_sender1_step(sender, *now);

		*now += 1;
		if (rc == CFDP_STEP_DONE) {
			return 0;
		}
		if (rc < 0 || rc == CFDP_STEP_HELD || rc == CFDP_STEP_BLOCKED) {
			return -1;
		}
	}
	return -1;
}

static void test_filestore(const char *root)
{
	struct cfdp_filestore fs;
	char inside[512];
	char outside[64];
	char linkpath[512];
	char rel[256];
	int fd = -1;
	uint64_t size = 0;
	static const uint8_t one = 0x11;

	snprintf(inside, sizeof(inside), "%s/annex", root);
	snprintf(outside, sizeof(outside), "/tmp/cfdp-outside-%d", getpid());
	snprintf(linkpath, sizeof(linkpath), "%s/escape", root);
	expect(write_file(inside, &one, 1) == 0, "write inside");
	expect(write_file(outside, &one, 1) == 0, "write outside");
	unlink(linkpath);
	expect(symlink(outside, linkpath) == 0, "symlink");
	expect(cfdp_filestore_open(&fs, root) == 0, "open root");
	expect(cfdp_filestore_open_read(&fs, "annex", &fd, &size, rel, sizeof(rel)) == 0, "open annex");
	expect(fd >= 0 && size == 1 && strcmp(rel, "annex") == 0, "annex name");
	if (fd >= 0) {
		close(fd);
	}
	expect(cfdp_filestore_open_read(&fs, inside, &fd, &size, rel, sizeof(rel)) == 0, "absolute inside");
	expect(strcmp(rel, "annex") == 0, "stripped prefix");
	if (fd >= 0) {
		close(fd);
		fd = -1;
	}
	expect(cfdp_filestore_open_read(&fs, "../outside", &fd, &size, rel, sizeof(rel)) != 0,
	       "dotdot rejected");
	expect(cfdp_filestore_open_read(&fs, outside, &fd, &size, rel, sizeof(rel)) != 0,
	       "absolute outside rejected");
	expect(cfdp_filestore_open_read(&fs, "escape", &fd, &size, rel, sizeof(rel)) != 0,
	       "symlink rejected");
	cfdp_filestore_close(&fs);
	unlink(outside);
}

static void test_vectors_and_hold(const char *root)
{
	static const uint8_t file[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
					 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};
	struct cfdp_filestore fs;
	struct fake fake;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_pdu pdu;
	char path[512];
	char rel[256];
	int fd = -1;
	uint64_t size = 0;
	uint64_t now = 0;
	unsigned i;
	size_t covered = 0;

	snprintf(path, sizeof(path), "%s/annex", root);
	expect(write_file(path, file, sizeof(file)) == 0, "write annex");
	expect(cfdp_filestore_open(&fs, root) == 0, "store");
	expect(cfdp_filestore_open_read(&fs, "annex", &fd, &size, rel, sizeof(rel)) == 0, "read annex");
	fake_init(&fake, 17);
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx = test_tx();
	cfg.transport = &fake.transport;
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 5;
	cfg.source_name = rel;
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "sender");
	expect(run_until_done(sender, &now) == 0, "annex finishes");
	expect(strcmp(cfdp_sender1_state(sender), "finished") == 0, "finished");
	expect(fake.file_sends == 4 && fake.crc_vectors == 4, "four file pdus, crc vector");
	expect(fake.mtu_calls >= fake.file_sends, "mtu before file data");
	for (i = 0; i < fake.npdu; i++) {
		expect(cfdp_decode_pdu(fake.pdu[i], fake.plen[i], &pdu) == CFDP_OK, "decode gathered");
		if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA) {
			covered += pdu.file_data_len;
		}
	}
	expect(covered == sizeof(file), "all file octets queued");
	expect(fake.npdu > 0 && cfdp_decode_pdu(fake.pdu[fake.npdu - 1], fake.plen[fake.npdu - 1], &pdu) ==
					CFDP_OK,
	       "decode eof");
	expect(pdu.directive == CFDP_DIRECTIVE_EOF && pdu.file_checksum == 0x181c2015u, "annex checksum");
	cfdp_sender1_free(sender);
	close(fd);

	fd = -1;
	sender = NULL;
	expect(cfdp_filestore_open_read(&fs, "annex", &fd, &size, rel, sizeof(rel)) == 0, "reopen");
	fake_init(&fake, 17);
	fake.ready = 0;
	cfg.fd = fd;
	cfg.file_size = size;
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "held sender");
	expect(cfdp_sender1_step(sender, 0) == CFDP_STEP_HELD, "held at 0");
	expect(cfdp_sender1_step(sender, 10000) == CFDP_STEP_HELD, "still held");
	expect(strcmp(cfdp_sender1_state(sender), "active") == 0, "hold is not a timeout");
	expect(fake.sends == 0, "no pdu while held");
	fake.ready = 1;
	now = 10000;
	expect(run_until_done(sender, &now) == 0, "resumes");
	expect(strcmp(cfdp_sender1_state(sender), "finished") == 0, "finished after resume");
	cfdp_sender1_free(sender);
	close(fd);
	cfdp_filestore_close(&fs);
}

static void test_udp(const char *root)
{
	static const uint8_t file[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
					 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};
	struct cfdp_filestore fs;
	struct cfdp_udp *local = NULL;
	struct cfdp_udp *peer = NULL;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_pdu pdu;
	char path[512];
	char rel[256];
	uint8_t buf[2048];
	int fd = -1;
	int discover = -1;
	socklen_t optlen = sizeof(discover);
	uint64_t size = 0;
	uint64_t now = 0;
	unsigned meta = 0;
	unsigned data = 0;
	unsigned eof = 0;
	size_t covered = 0;
	int i;

	snprintf(path, sizeof(path), "%s/udp.bin", root);
	expect(write_file(path, file, sizeof(file)) == 0, "udp file");
	expect(cfdp_filestore_open(&fs, root) == 0, "udp store");
	expect(cfdp_filestore_open_read(&fs, "udp.bin", &fd, &size, rel, sizeof(rel)) == 0, "udp open");
	expect(cfdp_udp_open(&local, "127.0.0.1", 0) == 0, "bind local");
	expect(cfdp_udp_open(&peer, "127.0.0.1", 0) == 0, "bind peer");
	expect(cfdp_udp_add_peer(local, 2, "127.0.0.1", cfdp_udp_port(peer)) == 0, "peer");
	expect(getsockopt(cfdp_udp_fd(local), IPPROTO_IP, IP_MTU_DISCOVER, &discover, &optlen) == 0,
	       "getsockopt mtu discover");
	expect(discover == IP_PMTUDISC_DO, "path mtu discovery");
	expect(cfdp_udp_transport(local)->ops->mtu(cfdp_udp_transport(local), 2) >= 1472, "udp mtu");
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx = test_tx();
	cfg.transport = cfdp_udp_transport(local);
	cfg.dest_entity = 2;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = rel;
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "udp sender");
	for (i = 0; i < 8; i++) {
		int rc = cfdp_sender1_step(sender, now);
		size_t n = 0;

		now += 1;
		while (cfdp_udp_recv(peer, buf, sizeof(buf), &n) == 0) {
			expect(cfdp_decode_pdu(buf, n, &pdu) == CFDP_OK, "udp decode");
			if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA) {
				data++;
				covered += pdu.file_data_len;
			} else if (pdu.directive == CFDP_DIRECTIVE_METADATA) {
				meta++;
			} else if (pdu.directive == CFDP_DIRECTIVE_EOF) {
				eof++;
				expect(pdu.file_checksum == 0x181c2015u, "udp eof checksum");
			}
		}
		if (rc == CFDP_STEP_DONE) {
			break;
		}
		expect(rc == CFDP_STEP_AGAIN, "udp step");
	}
	expect(meta == 1 && data >= 1 && eof == 1 && covered == sizeof(file), "udp put");
	expect(strcmp(cfdp_sender1_state(sender), "finished") == 0, "udp finished");
	cfdp_sender1_free(sender);
	close(fd);
	cfdp_udp_close(local);
	cfdp_udp_close(peer);
	cfdp_filestore_close(&fs);
}

int main(void)
{
	char root[] = "/tmp/cfdp-store-XXXXXX";

	if (mkdtemp(root) == NULL) {
		perror("mkdtemp");
		return 1;
	}
	test_filestore(root);
	test_vectors_and_hold(root);
	test_udp(root);
	if (failures != 0) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("cfdp sender tests passed\n");
	return 0;
}
