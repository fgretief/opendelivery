/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * A user message is a zero-length transaction. Metadata carries the
 * application TLV and, when answering, an originating transaction id.
 * No filestore descriptor is opened. Class 2 waits for Finished.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/uio.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/sender1.h"
#include "cfdp/sender2.h"
#include "cfdp/usermsg.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

struct fake {
	struct cfdp_transport transport;
	uint8_t pdu[8][512];
	size_t plen[8];
	unsigned npdu;
	unsigned file_data;
};

static int fake_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct fake *fake = (struct fake *)t;
	struct cfdp_pdu pdu;
	uint8_t buf[512];
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (n == 0 || n > 3 || fake->npdu >= 8) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (at + iov[i].iov_len > sizeof(buf)) {
			return -1;
		}
		if (iov[i].iov_len > 0) {
			memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
			at += iov[i].iov_len;
		}
	}
	if (cfdp_decode_pdu(buf, at, &pdu) == CFDP_OK && pdu.header.pdu_type == CFDP_PDU_FILE_DATA) {
		fake->file_data++;
	}
	memcpy(fake->pdu[fake->npdu], buf, at);
	fake->plen[fake->npdu++] = at;
	return 0;
}

static int fake_ready(const struct cfdp_transport *t)
{
	(void)t;
	return 1;
}

static size_t fake_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	(void)t;
	(void)dest;
	return 256;
}

static const struct cfdp_transport_ops fake_ops = {
	.sendv = fake_sendv,
	.is_ready = fake_ready,
	.mtu = fake_mtu,
};

static void fill_tx(struct cfdp_tx *tx, int ack)
{
	memset(tx, 0, sizeof(*tx));
	tx->protocol = CFDP_PROTOCOL_V2;
	tx->direction = CFDP_DIR_TO_RECEIVER;
	tx->mode = ack ? CFDP_MODE_ACK : CFDP_MODE_UNACK;
	tx->entity_octets = 1;
	tx->seq_octets = 1;
	tx->source = 1;
	tx->sequence = 11;
	tx->dest = 4;
}

static int find_tlv(const struct cfdp_pdu *pdu, uint8_t kind, const struct cfdp_tlv **out)
{
	size_t i;

	for (i = 0; i < pdu->tlv_count; i++) {
		if (pdu->tlv[i].type == CFDP_TLV_MESSAGE && pdu->tlv[i].len > 0 && pdu->tlv[i].value != NULL &&
		    pdu->tlv[i].value[0] == kind) {
			*out = &pdu->tlv[i];
			return 1;
		}
	}
	return 0;
}

static void test_needs_a_file_when_there_are_octets(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;

	memset(&link, 0, sizeof(link));
	link.transport.ops = &fake_ops;
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.fd = -1;
	cfg.file_size = 4;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = ".msg";
	cfg.dest_name = ".msg";
	expect(cfdp_sender1_new(&sender, &cfg) != 0, "a real file still needs a descriptor");
}

static void test_class1_reply(void)
{
	struct fake link;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_tlv tlvs[2];
	struct cfdp_user_messages box;
	struct cfdp_pdu pdu;
	const struct cfdp_tlv *app = NULL;
	const struct cfdp_tlv *origin = NULL;
	uint8_t application[2] = {'h', 'i'};
	uint8_t origin_bytes[4] = {CFDP_MSG_ORIGIN, 0x00, 0x04, 0x09};
	int i;
	int saw_meta = 0;
	int saw_eof = 0;
	int rc = -1;

	memset(&link, 0, sizeof(link));
	link.transport.ops = &fake_ops;
	tlvs[0].type = CFDP_TLV_MESSAGE;
	tlvs[0].len = 2;
	tlvs[0].value = application;
	tlvs[1].type = CFDP_TLV_MESSAGE;
	tlvs[1].len = 4;
	tlvs[1].value = origin_bytes;
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 0);
	cfg.transport = &link.transport;
	cfg.dest_entity = 4;
	cfg.fd = -1;
	cfg.file_size = 0;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = ".msg";
	cfg.dest_name = ".msg";
	cfg.tlvs = tlvs;
	cfg.tlv_count = 2;
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "message sender");
	for (i = 0; i < 8; i++) {
		rc = cfdp_sender1_step(sender, 100);
		if (rc != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(rc == CFDP_STEP_DONE, "class 1 message finishes at eof");
	expect(link.file_data == 0, "no file data and no filestore read");
	for (i = 0; i < (int)link.npdu; i++) {
		expect(cfdp_decode_pdu(link.pdu[i], link.plen[i], &pdu) == CFDP_OK, "decode");
		if (pdu.directive == CFDP_DIRECTIVE_METADATA) {
			saw_meta = 1;
			expect(pdu.file_size == 0, "metadata file size is 0");
			expect(pdu.dest_name.len == 4 && memcmp(pdu.dest_name.data, ".msg", 4) == 0, "message name");
			expect(find_tlv(&pdu, 'h', &app) == 1 && app->len == 2 && app->value[1] == 'i',
			       "application tlv");
			expect(find_tlv(&pdu, CFDP_MSG_ORIGIN, &origin) == 1 && origin->len == 4 &&
				       origin->value[2] == 4 && origin->value[3] == 9,
			       "originating transaction id");
			cfdp_user_messages_init(&box);
			expect(cfdp_usermsg_dispatch(NULL, &box, &pdu, CFDP_IND_TO_US, 1, "", "") == 1,
			       "peer delivers the application once");
		}
		if (pdu.directive == CFDP_DIRECTIVE_EOF) {
			saw_eof = 1;
			expect(pdu.file_size == 0 && pdu.condition == CFDP_COND_NO_ERROR, "empty eof");
		}
	}
	expect(saw_meta && saw_eof, "metadata then eof");
	cfdp_sender1_free(sender);
}

static void test_class2_waits(void)
{
	struct fake link;
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_tlv tlv;
	struct cfdp_pdu pdu;
	uint8_t application[2] = {'h', 'i'};
	int i;
	int rc = -1;
	int saw_origin = 0;

	memset(&link, 0, sizeof(link));
	link.transport.ops = &fake_ops;
	tlv.type = CFDP_TLV_MESSAGE;
	tlv.len = 2;
	tlv.value = application;
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(&cfg.tx, 1);
	cfg.transport = &link.transport;
	cfg.dest_entity = 4;
	cfg.fd = -1;
	cfg.file_size = 0;
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 60000;
	cfg.ack_ms = 1000;
	cfg.ack_limit = 5;
	cfg.source_name = ".msg";
	cfg.dest_name = ".msg";
	cfg.tlvs = &tlv;
	cfg.tlv_count = 1;
	expect(cfdp_sender2_new(&sender, &cfg) == 0, "class 2 message sender");
	for (i = 0; i < 8; i++) {
		rc = cfdp_sender2_step(sender, 50);
		if (rc != CFDP_STEP_AGAIN) {
			break;
		}
	}
	expect(rc == CFDP_STEP_WAIT, "class 2 waits for finished");
	expect(strcmp(cfdp_sender2_state(sender), "finished") != 0, "slot stays until finished");
	expect(link.file_data == 0, "class 2 reads no file");
	for (i = 0; i < (int)link.npdu; i++) {
		if (cfdp_decode_pdu(link.pdu[i], link.plen[i], &pdu) != CFDP_OK) {
			continue;
		}
		if (pdu.directive == CFDP_DIRECTIVE_METADATA) {
			const struct cfdp_tlv *origin = NULL;

			expect(pdu.file_size == 0, "class 2 file size is 0");
			saw_origin = find_tlv(&pdu, CFDP_MSG_ORIGIN, &origin);
		}
	}
	expect(!saw_origin, "no originating id when the call did not answer");
	cfdp_sender2_free(sender);
}

int main(void)
{
	test_needs_a_file_when_there_are_octets();
	test_class1_reply();
	test_class2_waits();
	if (failures != 0) {
		fprintf(stderr, "%d user-message send checks failed\n", failures);
		return 1;
	}
	printf("cfdp user message send tests passed\n");
	return 0;
}
