/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Directory listing and proxy put. Strict listing is two transactions.
 * The Yamcs flag puts the response on the listing transaction. Proxy put
 * starts a sender. The compat flag is off unless the caller sets it.
 */

#define _GNU_SOURCE

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/filestore.h"
#include "cfdp/pdu.h"
#include "cfdp/userop.h"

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
	uint8_t pdu[16][1024];
	size_t plen[16];
	unsigned npdu;
};

static int cap_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct capture *cap = (struct capture *)t;
	uint8_t buf[1024];
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (cap->npdu >= 16) {
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0 || iov[i].iov_base == NULL) {
			continue;
		}
		if (at + iov[i].iov_len > sizeof(buf)) {
			return -1;
		}
		memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	memcpy(cap->pdu[cap->npdu], buf, at);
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
	return 1200;
}

static const struct cfdp_transport_ops cap_ops = {
	.sendv = cap_sendv,
	.is_ready = cap_ready,
	.mtu = cap_mtu,
};

static int msg_kind(const struct cfdp_pdu *pdu, uint8_t kind)
{
	size_t i;

	for (i = 0; i < pdu->tlv_count; i++) {
		if (pdu->tlv[i].type == CFDP_TLV_MESSAGE && pdu->tlv[i].len > 0 &&
		    pdu->tlv[i].value[0] == kind) {
			return 1;
		}
	}
	return 0;
}

static int build_request(uint8_t kind, const uint8_t *body, size_t body_len, uint8_t *dst, size_t cap)
{
	struct cfdp_tx tx;
	struct cfdp_tlv tlv;
	uint8_t msg[256];

	if (body_len + 1 > sizeof(msg)) {
		return -1;
	}
	msg[0] = kind;
	if (body_len > 0) {
		memcpy(msg + 1, body, body_len);
	}
	tlv.type = CFDP_TLV_MESSAGE;
	tlv.len = (uint8_t)(body_len + 1);
	tlv.value = msg;
	memset(&tx, 0, sizeof(tx));
	tx.protocol = CFDP_PROTOCOL_V2;
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 2;
	tx.sequence = 9;
	tx.dest = 1;
	return cfdp_encode_metadata_tlvs(&tx, CFDP_CHECKSUM_MODULAR, 0, 0, NULL, 0, NULL, 0, &tlv, 1, dst,
					 cap);
}

static void fill_op(struct cfdp_userop *op, struct cfdp_filestore *store, struct capture *cap,
		    uint64_t *sequence)
{
	memset(op, 0, sizeof(*op));
	op->store = store;
	op->transport = &cap->transport;
	op->sequence = sequence;
	op->local_entity = 1;
	op->peer_entity = 2;
	op->entity_octets = 1;
	op->seq_octets = 1;
	op->protocol = CFDP_PROTOCOL_V2;
	op->checksum = CFDP_CHECKSUM_MODULAR;
	expect(op->yamcs_listing == 0, "compat flag defaults off");
}

static void remove_tree(const char *root)
{
	int fd = open(root, O_RDONLY | O_DIRECTORY);

	if (fd >= 0) {
		unlinkat(fd, "alpha", 0);
		unlinkat(fd, "beta", 0);
		unlinkat(fd, "payload", 0);
		unlinkat(fd, "listing-7", 0);
		unlinkat(fd, "listing-20", 0);
		close(fd);
	}
	rmdir(root);
}

static int make_store(char *root, struct cfdp_filestore *store)
{
	int fd;
	int payload;

	strcpy(root, "/tmp/cfdp-listXXXXXX");
	if (mkdtemp(root) == NULL) {
		return -1;
	}
	fd = open(root, O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		return -1;
	}
	close(openat(fd, "alpha", O_CREAT | O_WRONLY | O_CLOEXEC, 0644));
	close(openat(fd, "beta", O_CREAT | O_WRONLY | O_CLOEXEC, 0644));
	payload = openat(fd, "payload", O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
	if (payload >= 0) {
		write(payload, "xyz", 3);
		close(payload);
	}
	close(fd);
	return cfdp_filestore_open(store, root);
}

static void test_strict_listing(void)
{
	char root[64];
	struct cfdp_filestore store;
	struct capture cap;
	struct cfdp_userop op;
	struct cfdp_pdu pdu;
	uint8_t request[256];
	uint8_t body[8];
	uint64_t sequence = 7;
	int n;
	int saw_file = 0;
	int saw_response = 0;
	unsigned i;

	expect(make_store(root, &store) == 0, "open store");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	body[0] = 1;
	body[1] = '.';
	body[2] = 4;
	memcpy(body + 3, "list", 4);
	n = build_request(CFDP_MSG_DIR_REQUEST, body, 7, request, sizeof(request));
	expect(n > 0 && cfdp_decode_pdu(request, (size_t)n, &pdu) == CFDP_OK, "directory request");
	fill_op(&op, &store, &cap, &sequence);
	expect(cfdp_userop_offer(&op, &pdu, 0) == 1, "listing handled");
	expect(sequence == 9, "file transaction then response transaction");
	for (i = 0; i < cap.npdu; i++) {
		struct cfdp_pdu got;

		expect(cfdp_decode_pdu(cap.pdu[i], cap.plen[i], &got) == CFDP_OK, "decode reply");
		if (got.header.pdu_type == CFDP_PDU_FILE_DATA) {
			expect(got.header.sequence == 7, "listing bytes use the first transaction");
			expect(memmem(got.file_data, got.file_data_len, "alpha", 5) != NULL, "listing names alpha");
			expect(memmem(got.file_data, got.file_data_len, "beta", 4) != NULL, "listing names beta");
			saw_file = 1;
			expect(!saw_response, "listing file precedes the response");
		}
		if (got.directive == CFDP_DIRECTIVE_METADATA && got.header.sequence == 8) {
			expect(msg_kind(&got, CFDP_MSG_DIR_RESPONSE), "DirectoryListingResponse present");
			expect(msg_kind(&got, CFDP_MSG_ORIGIN), "OriginatingTransactionId present");
			expect(got.file_size == 0, "response carries no file");
			saw_response = 1;
		}
		if (got.directive == CFDP_DIRECTIVE_METADATA && got.header.sequence == 7) {
			expect(got.dest_name.len == 4 && memcmp(got.dest_name.data, "list", 4) == 0,
			       "listing file name");
			expect(!msg_kind(&got, CFDP_MSG_DIR_RESPONSE), "strict file metadata has no response");
		}
	}
	expect(saw_file && saw_response, "strict listing is two transactions");
	cfdp_filestore_close(&store);
	remove_tree(root);
}

static void test_yamcs_listing(void)
{
	char root[64];
	struct cfdp_filestore store;
	struct capture cap;
	struct cfdp_userop op;
	struct cfdp_pdu pdu;
	uint8_t request[256];
	uint8_t body[8];
	uint64_t sequence = 20;
	int n;
	int responses = 0;
	unsigned i;

	expect(make_store(root, &store) == 0, "yamcs store");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	body[0] = 1;
	body[1] = '.';
	body[2] = 4;
	memcpy(body + 3, "list", 4);
	n = build_request(CFDP_MSG_DIR_REQUEST, body, 7, request, sizeof(request));
	expect(n > 0 && cfdp_decode_pdu(request, (size_t)n, &pdu) == CFDP_OK, "yamcs request");
	fill_op(&op, &store, &cap, &sequence);
	op.yamcs_listing = 1;
	expect(cfdp_userop_offer(&op, &pdu, 0) == 1, "yamcs listing handled");
	expect(sequence == 21, "one transaction");
	for (i = 0; i < cap.npdu; i++) {
		struct cfdp_pdu got;

		expect(cfdp_decode_pdu(cap.pdu[i], cap.plen[i], &got) == CFDP_OK, "decode yamcs reply");
		expect(got.header.sequence == 20, "yamcs pdus share one sequence");
		if (got.directive == CFDP_DIRECTIVE_METADATA) {
			expect(msg_kind(&got, CFDP_MSG_DIR_RESPONSE), "response on the file transaction");
			expect(msg_kind(&got, CFDP_MSG_ORIGIN), "origin on the file transaction");
			responses++;
		}
	}
	expect(responses == 1, "no second metadata transaction");
	cfdp_filestore_close(&store);
	remove_tree(root);
}

static void test_proxy_put(void)
{
	char root[64];
	struct cfdp_filestore store;
	struct capture cap;
	struct cfdp_userop op;
	struct cfdp_pdu pdu;
	uint8_t request[256];
	uint8_t body[32];
	uint64_t sequence = 3;
	size_t nbody = 0;
	int n;
	int saw_data = 0;
	unsigned i;

	expect(make_store(root, &store) == 0, "proxy store");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	body[nbody++] = 1;
	body[nbody++] = 2;
	body[nbody++] = 7;
	memcpy(body + nbody, "payload", 7);
	nbody += 7;
	body[nbody++] = 6;
	memcpy(body + nbody, "remote", 6);
	nbody += 6;
	n = build_request(CFDP_MSG_PROXY_PUT, body, nbody, request, sizeof(request));
	expect(n > 0 && cfdp_decode_pdu(request, (size_t)n, &pdu) == CFDP_OK, "proxy request");
	fill_op(&op, &store, &cap, &sequence);
	expect(cfdp_userop_offer(&op, &pdu, 0) == 1, "proxy put handled");
	expect(sequence == 4, "proxy starts one sender transaction");
	for (i = 0; i < cap.npdu; i++) {
		struct cfdp_pdu got;

		expect(cfdp_decode_pdu(cap.pdu[i], cap.plen[i], &got) == CFDP_OK, "decode proxy reply");
		expect(got.header.sequence == 3, "proxy transaction sequence");
		if (got.directive == CFDP_DIRECTIVE_METADATA) {
			expect(got.dest_name.len == 6 && memcmp(got.dest_name.data, "remote", 6) == 0,
			       "proxy destination name");
		}
		if (got.header.pdu_type == CFDP_PDU_FILE_DATA) {
			expect(got.file_data_len == 3 && memcmp(got.file_data, "xyz", 3) == 0, "proxy file bytes");
			saw_data = 1;
		}
	}
	expect(saw_data, "proxy put sent the file");
	cfdp_filestore_close(&store);
	remove_tree(root);
}

int main(void)
{
	test_strict_listing();
	test_yamcs_listing();
	test_proxy_put();
	if (failures != 0) {
		fprintf(stderr, "%d user operation checks failed\n", failures);
		return 1;
	}
	printf("cfdp user operation tests passed\n");
	return 0;
}
