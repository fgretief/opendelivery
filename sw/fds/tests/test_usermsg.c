/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Message to User. An application TLV is delivered once. A directory
 * listing on the same Metadata still runs. Proxy put and other reserved
 * types are not application messages. The ring keeps a message until a
 * subscriber connects, and a full ring counts the drop.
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
#include "cfdp/filestore.h"
#include "cfdp/pdu.h"
#include "cfdp/usermsg.h"
#include "cfdp/userop.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static struct cfdp_user_messages box;
static struct cfdp_indications bus;
static struct cfdp_monitors monitors;

static void reset_box(void)
{
	cfdp_indications_init(&bus);
	cfdp_monitors_init(&monitors);
	cfdp_indications_attach_monitors(&bus, &monitors);
	cfdp_user_messages_init(&box);
}

static int metadata_with(struct cfdp_pdu *pdu, const struct cfdp_tlv *tlvs, size_t ntlvs, uint8_t *raw, size_t cap)
{
	struct cfdp_tx tx;
	int n;

	memset(&tx, 0, sizeof(tx));
	tx.protocol = CFDP_PROTOCOL_V2;
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 2;
	tx.sequence = 9;
	tx.dest = 1;
	n = cfdp_encode_metadata_tlvs(&tx, CFDP_CHECKSUM_MODULAR, 0, 0, NULL, 0, NULL, 0, tlvs, ntlvs, raw, cap);
	if (n < 0 || cfdp_decode_pdu(raw, (size_t)n, pdu) != CFDP_OK) {
		return -1;
	}
	return n;
}

static void test_application_and_listing(void)
{
	struct cfdp_pdu pdu;
	struct cfdp_tlv tlvs[2];
	struct cfdp_user_msg msg;
	uint8_t listing[8];
	uint8_t app[4] = {'p', 'i', 'n', 'g'};
	uint8_t raw[512];
	int slot;

	reset_box();
	listing[0] = CFDP_MSG_DIR_REQUEST;
	listing[1] = 1;
	listing[2] = '.';
	listing[3] = 4;
	memcpy(listing + 4, "list", 4);
	tlvs[0].type = CFDP_TLV_MESSAGE;
	tlvs[0].len = 8;
	tlvs[0].value = listing;
	tlvs[1].type = CFDP_TLV_MESSAGE;
	tlvs[1].len = 4;
	tlvs[1].value = app;
	expect(metadata_with(&pdu, tlvs, 2, raw, sizeof(raw)) > 0, "metadata with two tlvs");
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "local", "remote") == 1,
	       "application delivered once");
	expect(cfdp_usermsg_classify(&pdu, &pdu.tlv[0]) == CFDP_USERMSG_SKIP, "listing stays with userop");
	slot = cfdp_user_sub_open(&box, NULL, 0, 0);
	expect(slot >= 0 && cfdp_user_sub_pop(&box, slot, &msg) == 1, "ring held the application");
	expect(msg.octets_len == 4 && memcmp(msg.octets, "ping", 4) == 0, "application octets");
	expect(strcmp(msg.carrier, "metadata") == 0, "metadata carrier");
	expect(cfdp_user_sub_pop(&box, slot, &msg) == 0, "listing was not delivered");
}

struct capture {
	struct cfdp_transport transport;
	uint8_t pdu[8][512];
	size_t plen[8];
	unsigned npdu;
};

static int cap_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct capture *cap = (struct capture *)t;
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (n == 0 || cap->npdu >= 8) {
		errno = EINVAL;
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

static int cap_ready(const struct cfdp_transport *t)
{
	(void)t;
	return 1;
}

static size_t cap_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)t;
	(void)dest;
	return 256;
}

static const struct cfdp_transport_ops cap_ops = {
	.sendv = cap_sendv,
	.is_ready = cap_ready,
	.mtu = cap_mtu,
};

static void test_listing_still_runs(void)
{
	char root[] = "/tmp/cfdp-msgXXXXXX";
	struct cfdp_filestore store;
	struct capture cap;
	struct cfdp_userop op;
	struct cfdp_pdu pdu;
	struct cfdp_tlv tlvs[2];
	uint8_t listing[8];
	uint8_t app[4] = {'p', 'i', 'n', 'g'};
	uint8_t raw[512];
	uint64_t sequence = 7;
	int fd;
	int slot;
	struct cfdp_user_msg msg;

	reset_box();
	expect(mkdtemp(root) != NULL, "store directory");
	fd = open(root, O_RDONLY | O_DIRECTORY);
	expect(fd >= 0, "store fd");
	if (fd >= 0) {
		close(openat(fd, "alpha", O_CREAT | O_WRONLY | O_CLOEXEC, 0644));
		close(fd);
	}
	expect(cfdp_filestore_open(&store, root) == 0, "store");
	listing[0] = CFDP_MSG_DIR_REQUEST;
	listing[1] = 1;
	listing[2] = '.';
	listing[3] = 4;
	memcpy(listing + 4, "list", 4);
	tlvs[0].type = CFDP_TLV_MESSAGE;
	tlvs[0].len = 8;
	tlvs[0].value = listing;
	tlvs[1].type = CFDP_TLV_MESSAGE;
	tlvs[1].len = 4;
	tlvs[1].value = app;
	expect(metadata_with(&pdu, tlvs, 2, raw, sizeof(raw)) > 0, "combined metadata");
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 1, "one application");
	memset(&cap, 0, sizeof(cap));
	cap.transport.ops = &cap_ops;
	memset(&op, 0, sizeof(op));
	op.store = &store;
	op.transport = &cap.transport;
	op.sequence = &sequence;
	op.local_entity = 1;
	op.peer_entity = 2;
	op.entity_octets = 1;
	op.seq_octets = 1;
	op.protocol = CFDP_PROTOCOL_V2;
	op.checksum = CFDP_CHECKSUM_MODULAR;
	expect(cfdp_userop_offer(&op, &pdu, 0) == 1, "listing still runs");
	expect(sequence != 7, "listing allocated a transaction");
	slot = cfdp_user_sub_open(&box, NULL, 0, 0);
	expect(slot >= 0 && cfdp_user_sub_pop(&box, slot, &msg) == 1, "subscriber receives the ring");
	expect(msg.octets_len == 4 && memcmp(msg.octets, "ping", 4) == 0, "ring octets");
	expect(cfdp_user_sub_pop(&box, slot, &msg) == 0, "no second application");
	cfdp_filestore_close(&store);
	fd = open(root, O_RDONLY | O_DIRECTORY);
	if (fd >= 0) {
		unlinkat(fd, "alpha", 0);
		unlinkat(fd, "listing-7", 0);
		close(fd);
	}
	rmdir(root);
}

static void test_proxy_and_reserved(void)
{
	struct cfdp_pdu pdu;
	struct cfdp_tlv tlv;
	struct cfdp_user_msg msg;
	uint8_t proxy[1] = {CFDP_MSG_PROXY_PUT};
	uint8_t reserved[1] = {0x40};
	uint8_t raw[256];
	const char *types[] = {"message-to-user"};
	int plain;
	int ops;
	int mon;
	struct cfdp_ind_event ev;

	reset_box();
	tlv.type = CFDP_TLV_MESSAGE;
	tlv.len = 1;
	tlv.value = proxy;
	expect(metadata_with(&pdu, &tlv, 1, raw, sizeof(raw)) > 0, "proxy metadata");
	expect(cfdp_usermsg_classify(&pdu, &pdu.tlv[0]) == CFDP_USERMSG_SKIP, "proxy is not an application");
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 0, "proxy is not delivered");

	tlv.value = reserved;
	expect(metadata_with(&pdu, &tlv, 1, raw, sizeof(raw)) > 0, "reserved metadata");
	expect(cfdp_usermsg_classify(&pdu, &pdu.tlv[0]) == CFDP_USERMSG_RESERVED, "sfo request is reserved");
	plain = cfdp_user_sub_open(&box, NULL, 0, 0);
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 0, "reserved is not an application");
	expect(cfdp_user_sub_pop(&box, plain, &msg) == 0, "application subscriber skips reserved");
	ops = cfdp_user_sub_open(&box, NULL, 0, 1);
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 0, "reserved copy");
	expect(cfdp_user_sub_pop(&box, ops, &msg) == 1 && msg.reserved && msg.octets[0] == 0x40,
	       "reserved subscriber receives it");
	expect(cfdp_user_sub_pop(&box, plain, &msg) == 0, "plain subscriber still quiet");

	mon = cfdp_monitor_open(&monitors, types, 1);
	expect(mon >= 0, "monitor");
	cfdp_monitor_set_reserved(&monitors, mon, 0);
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 0, "monitor without reserved");
	expect(cfdp_monitor_pop(&monitors, mon, &ev) == 0, "default monitor hides reserved");
	cfdp_monitor_set_reserved(&monitors, mon, 1);
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 0, "monitor with reserved");
	expect(cfdp_monitor_pop(&monitors, mon, &ev) == 1 && ev.octets_len == 1 && ev.octets[0] == 0x40,
	       "monitor reserved copy");
}

static void test_two_applications(void)
{
	struct cfdp_pdu pdu;
	struct cfdp_tlv tlvs[2];
	struct cfdp_user_msg msg;
	uint8_t raw[256];
	uint8_t first[4] = {'p', 'i', 'n', 'g'};
	uint8_t second[4] = {'p', 'o', 'n', 'g'};
	int slot;

	reset_box();
	tlvs[0].type = CFDP_TLV_MESSAGE;
	tlvs[0].len = 4;
	tlvs[0].value = first;
	tlvs[1].type = CFDP_TLV_MESSAGE;
	tlvs[1].len = 4;
	tlvs[1].value = second;
	expect(metadata_with(&pdu, tlvs, 2, raw, sizeof(raw)) > 0, "two applications");
	expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 2, "both delivered");
	slot = cfdp_user_sub_open(&box, (const uint8_t *)"pi", 2, 0);
	expect(slot >= 0 && cfdp_user_sub_pop(&box, slot, &msg) == 1, "prefix keeps ping");
	expect(msg.octets_len == 4 && memcmp(msg.octets, "ping", 4) == 0, "ping octets");
	expect(cfdp_user_sub_pop(&box, slot, &msg) == 0, "pong stayed for another prefix");
}

static void test_ring_drop(void)
{
	struct cfdp_pdu pdu;
	struct cfdp_tlv tlv;
	struct cfdp_user_msg msg;
	uint8_t raw[256];
	uint8_t body[2] = {'p', 0};
	int i;
	int slot;

	reset_box();
	tlv.type = CFDP_TLV_MESSAGE;
	tlv.len = 2;
	tlv.value = body;
	for (i = 0; i < CFDP_IND_USER_RING + 1; i++) {
		body[1] = (uint8_t)(i + 1);
		expect(metadata_with(&pdu, &tlv, 1, raw, sizeof(raw)) > 0, "ring metadata");
		expect(cfdp_usermsg_dispatch(&bus, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 1, "ring offer");
	}
	expect(cfdp_user_messages_dropped(&box) == 1, "full ring increments the drop count");
	expect(cfdp_user_messages_take_note(&box) == 1, "one journal note");
	expect(cfdp_user_messages_take_note(&box) == 0, "the note is one shot");
	slot = cfdp_user_sub_open(&box, NULL, 0, 0);
	expect(slot >= 0 && cfdp_user_sub_pop(&box, slot, &msg) == 1, "subscriber takes the ring");
	expect(msg.octets_len == 2 && msg.octets[1] == 2, "oldest surviving message");
}

int main(void)
{
	test_application_and_listing();
	test_listing_still_runs();
	test_proxy_and_reserved();
	test_two_applications();
	test_ring_drop();
	if (failures != 0) {
		fprintf(stderr, "%d user message checks failed\n", failures);
		return 1;
	}
	printf("cfdp user message tests passed\n");
	return 0;
}
