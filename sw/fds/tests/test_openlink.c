/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * OpenLink packet ports. Downlink writes one Space Packet or one
 * Encapsulation Packet per PDU. Uplink returns that data field. Contact
 * loss holds Class 2 timers. The file finishes on the next contact.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/receiver2.h"
#include "cfdp/sender2.h"
#include "cfdp/transports/openlink.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static int nonblock_pair(int sv[2])
{
	int i;

	if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0, sv) != 0) {
		return -1;
	}
	for (i = 0; i < 2; i++) {
		int flags = fcntl(sv[i], F_GETFL, 0);

		if (flags < 0 || fcntl(sv[i], F_SETFL, flags | O_NONBLOCK) != 0) {
			return -1;
		}
	}
	return 0;
}

static int temp_fd(const uint8_t *bytes, size_t n)
{
	char path[] = "/tmp/cfdp-olkXXXXXX";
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

static void test_one_packet(int encapsulation)
{
	struct cfdp_openlink_cfg cfg;
	struct cfdp_openlink *link = NULL;
	struct iovec iov;
	uint8_t pdu[4] = {1, 2, 3, 4};
	uint8_t pkt[64];
	uint8_t got[16];
	size_t n = 0;
	int pair[2];
	ssize_t took;

	expect(nonblock_pair(pair) == 0, "packet pair");
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx_fd = pair[0];
	cfg.rx_fd = pair[0];
	cfg.tx_packet = 64;
	cfg.rx_packet = 64;
	cfg.encapsulation = encapsulation;
	cfg.apid = 7;
	cfg.contact = 1;
	expect(cfdp_openlink_open(&link, &cfg) == 0, "openlink open");
	iov.iov_base = pdu;
	iov.iov_len = sizeof(pdu);
	expect(cfdp_openlink_transport(link)->ops->sendv(cfdp_openlink_transport(link), 2, &iov, 1) == 0,
	       "send one pdu");
	took = recv(pair[1], pkt, sizeof(pkt), 0);
	expect(took > 0, "downlink packet");
	expect(cfdp_openlink_packet_kind(pkt, (size_t)took) == (encapsulation ? 1 : 0),
	       encapsulation ? "encapsulation packet" : "space packet");
	expect(send(pair[1], pkt, (size_t)took, 0) == took, "uplink packet");
	expect(cfdp_openlink_recv(link, got, sizeof(got), &n) == 0, "uplink pdu");
	expect(n == sizeof(pdu) && memcmp(got, pdu, sizeof(pdu)) == 0, "uplink data field is the pdu");
	cfdp_openlink_close(link);
	close(pair[0]);
	close(pair[1]);
}

static void test_mtus(void)
{
	struct cfdp_openlink_cfg cfg;
	struct cfdp_openlink *link = NULL;
	struct cfdp_transport *transport;
	int pair[2];

	expect(nonblock_pair(pair) == 0, "mtu pair");
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx_fd = pair[0];
	cfg.rx_fd = pair[1];
	cfg.tx_packet = 64;
	cfg.rx_packet = 2000;
	cfg.rx_is_uplink = 1;
	cfg.contact = 1;
	expect(cfdp_openlink_open(&link, &cfg) == 0, "mtu open");
	transport = cfdp_openlink_transport(link);
	expect(cfdp_openlink_tx_mtu(link) == 64u - 6u, "downlink pdu budget");
	expect(cfdp_openlink_rx_mtu(link) == 1024u - 6u, "uplink clamped to 1024");
	expect(transport->ops->mtu(transport, 2) == cfdp_openlink_tx_mtu(link), "mtu is the send direction");
	expect(cfdp_openlink_tx_mtu(link) != cfdp_openlink_rx_mtu(link), "directions differ");
	cfdp_openlink_set_contact(link, 0);
	expect(!transport->ops->is_ready(transport), "no contact");
	expect(transport->ops->mtu(transport, 2) == 0, "mtu is 0 without contact");
	cfdp_openlink_close(link);
	close(pair[0]);
	close(pair[1]);
}

static void fill_tx(struct cfdp_tx *tx)
{
	memset(tx, 0, sizeof(*tx));
	tx->protocol = CFDP_PROTOCOL_V2;
	tx->direction = CFDP_DIR_TO_RECEIVER;
	tx->mode = CFDP_MODE_UNACK;
	tx->entity_octets = 1;
	tx->seq_octets = 1;
	tx->source = 1;
	tx->sequence = 4;
	tx->dest = 2;
}

static int feed_class1(struct cfdp_openlink *ground, struct cfdp_receiver1 **receiver, int *dst)
{
	uint8_t buf[256];
	size_t n = 0;
	struct cfdp_pdu pdu;

	if (cfdp_openlink_recv(ground, buf, sizeof(buf), &n) != 0) {
		return errno == EAGAIN ? 0 : -1;
	}
	if (cfdp_decode_pdu(buf, n, &pdu) != CFDP_OK) {
		return -1;
	}
	if (pdu.directive == CFDP_DIRECTIVE_METADATA && *receiver == NULL) {
		*dst = temp_fd(NULL, 0);
		if (*dst < 0 || cfdp_receiver1_new(receiver, *dst, pdu.header.source, pdu.header.sequence,
						    pdu.file_size, pdu.checksum_type) != 0) {
			return -1;
		}
	}
	if (*receiver == NULL) {
		return -1;
	}
	return cfdp_receiver1_input(*receiver, &pdu) < 0 ? -1 : 1;
}

static void test_contact_resumes(void)
{
	struct cfdp_openlink_cfg cfg;
	struct cfdp_openlink *flight = NULL;
	struct cfdp_openlink *ground = NULL;
	struct cfdp_sender1_cfg scfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	uint8_t file[40];
	uint8_t got[40];
	int down[2];
	int src;
	int dst = -1;
	int i;
	uint64_t now = 10;

	for (i = 0; i < (int)sizeof(file); i++) {
		file[i] = (uint8_t)i;
	}
	expect(nonblock_pair(down) == 0, "resume pair");
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx_fd = down[0];
	cfg.rx_fd = down[0];
	cfg.tx_packet = 23;
	cfg.rx_packet = 256;
	cfg.contact = 1;
	expect(cfdp_openlink_open(&flight, &cfg) == 0, "flight open");
	cfg.tx_fd = down[1];
	cfg.rx_fd = down[1];
	cfg.tx_packet = 256;
	cfg.rx_packet = 23;
	expect(cfdp_openlink_open(&ground, &cfg) == 0, "ground open");
	src = temp_fd(file, sizeof(file));
	memset(&scfg, 0, sizeof(scfg));
	fill_tx(&scfg.tx);
	scfg.transport = cfdp_openlink_transport(flight);
	scfg.dest_entity = 2;
	scfg.fd = src;
	scfg.file_size = sizeof(file);
	scfg.checksum = CFDP_CHECKSUM_MODULAR;
	scfg.inactivity_ms = 50;
	scfg.source_name = "a";
	scfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &scfg) == 0, "class 1 sender");
	for (i = 0; i < 2; i++) {
		expect(cfdp_sender1_step(sender, now) == CFDP_STEP_AGAIN, "first pdus");
	}
	cfdp_openlink_set_contact(flight, 0);
	expect(cfdp_sender1_step(sender, now + 100000) == CFDP_STEP_HELD, "held without contact");
	expect(strcmp(cfdp_sender1_state(sender), "active") == 0, "inactivity stays frozen");
	cfdp_openlink_set_contact(flight, 1);
	for (i = 0; i < 24; i++) {
		int fed;

		(void)cfdp_sender1_step(sender, now + 100000);
		fed = feed_class1(ground, &receiver, &dst);
		expect(fed >= 0, "feed stored pdu");
		if (receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0) {
			break;
		}
	}
	expect(receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0,
	       "file completes after contact returns");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "class 1 file matches");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	cfdp_openlink_close(flight);
	cfdp_openlink_close(ground);
	close(src);
	if (dst >= 0) {
		close(dst);
	}
	close(down[0]);
	close(down[1]);
}

static void test_timers_freeze(void)
{
	struct cfdp_openlink_cfg cfg;
	struct cfdp_openlink *flight = NULL;
	struct cfdp_openlink *ground = NULL;
	struct cfdp_sender2_cfg scfg;
	struct cfdp_receiver2_cfg rcfg;
	struct cfdp_sender2 *sender = NULL;
	struct cfdp_receiver2 *receiver = NULL;
	uint8_t file[15] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
	uint8_t got[15];
	uint8_t buf[256];
	size_t n = 0;
	int down[2];
	int up[2];
	int src;
	int dst;
	int round;
	int dropped = 0;
	uint64_t now = 20;

	expect(nonblock_pair(down) == 0 && nonblock_pair(up) == 0, "class2 pairs");
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx_fd = down[0];
	cfg.rx_fd = up[1];
	cfg.tx_packet = 23;
	cfg.rx_packet = 256;
	cfg.rx_is_uplink = 1;
	cfg.contact = 1;
	expect(cfdp_openlink_open(&flight, &cfg) == 0, "flight");
	cfg.tx_fd = up[0];
	cfg.rx_fd = down[1];
	cfg.tx_packet = 256;
	cfg.rx_packet = 23;
	cfg.tx_is_uplink = 1;
	cfg.rx_is_uplink = 0;
	cfg.contact = 1;
	expect(cfdp_openlink_open(&ground, &cfg) == 0, "ground");
	src = temp_fd(file, sizeof(file));
	dst = temp_fd(NULL, 0);
	memset(&scfg, 0, sizeof(scfg));
	fill_tx(&scfg.tx);
	scfg.tx.mode = CFDP_MODE_ACK;
	scfg.transport = cfdp_openlink_transport(flight);
	scfg.dest_entity = 2;
	scfg.fd = src;
	scfg.file_size = sizeof(file);
	scfg.checksum = CFDP_CHECKSUM_MODULAR;
	scfg.inactivity_ms = 30;
	scfg.ack_ms = 5;
	scfg.ack_limit = 5;
	scfg.source_name = "a";
	scfg.dest_name = "b";
	memset(&rcfg, 0, sizeof(rcfg));
	fill_tx(&rcfg.tx);
	rcfg.tx.mode = CFDP_MODE_ACK;
	rcfg.transport = cfdp_openlink_transport(ground);
	rcfg.peer_entity = 1;
	rcfg.fd = dst;
	rcfg.file_size = sizeof(file);
	rcfg.checksum = CFDP_CHECKSUM_MODULAR;
	rcfg.inactivity_ms = 30;
	rcfg.ack_ms = 1000;
	rcfg.nak_ms = 5;
	rcfg.ack_limit = 5;
	rcfg.nak_limit = 5;
	expect(cfdp_sender2_new(&sender, &scfg) == 0, "sender2");
	expect(cfdp_receiver2_new(&receiver, &rcfg) == 0, "receiver2");

	for (round = 0; round < 6; round++) {
		struct cfdp_pdu pdu;

		(void)cfdp_sender2_step(sender, now);
		if (cfdp_openlink_recv(ground, buf, sizeof(buf), &n) != 0) {
			continue;
		}
		expect(cfdp_decode_pdu(buf, n, &pdu) == CFDP_OK, "downlink pdu");
		if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA && !dropped) {
			dropped = 1;
			continue;
		}
		cfdp_receiver2_input(receiver, &pdu, now);
		if (pdu.directive == CFDP_DIRECTIVE_EOF) {
			break;
		}
	}
	expect(dropped, "one file data pdu was not delivered");
	cfdp_openlink_set_contact(flight, 0);
	cfdp_openlink_set_contact(ground, 0);
	expect(cfdp_sender2_step(sender, now) == CFDP_STEP_HELD, "sender held");
	expect(cfdp_receiver2_step(receiver, now) == CFDP_STEP_HELD, "nak stays queued");
	expect(cfdp_sender2_deadline(sender) == UINT64_MAX, "ack timer not armed while held");
	expect(cfdp_openlink_recv(flight, buf, sizeof(buf), &n) != 0, "no nak while contact is lost");
	cfdp_openlink_set_contact(flight, 1);
	cfdp_openlink_set_contact(ground, 1);
	expect(cfdp_sender2_step(sender, now + 100000) != -1, "sender survives the pause");
	expect(strcmp(cfdp_sender2_state(sender), "failed") != 0, "sender still active");
	for (round = 0; round < 20; round++) {
		struct cfdp_pdu pdu;
		int guard;

		for (guard = 0; guard < 8; guard++) {
			if (cfdp_sender2_step(sender, now + 100000) != CFDP_STEP_AGAIN) {
				break;
			}
		}
		while (cfdp_openlink_recv(ground, buf, sizeof(buf), &n) == 0) {
			if (cfdp_decode_pdu(buf, n, &pdu) != CFDP_OK) {
				expect(0, "decode downlink");
				break;
			}
			cfdp_receiver2_input(receiver, &pdu, now + 100000);
			(void)cfdp_receiver2_step(receiver, now + 100000);
		}
		for (guard = 0; guard < 4; guard++) {
			(void)cfdp_receiver2_step(receiver, now + 100000);
		}
		while (cfdp_openlink_recv(flight, buf, sizeof(buf), &n) == 0) {
			if (cfdp_decode_pdu(buf, n, &pdu) != CFDP_OK) {
				expect(0, "decode uplink");
				break;
			}
			cfdp_sender2_input(sender, &pdu, now + 100000);
		}
		if (strcmp(cfdp_sender2_state(sender), "finished") == 0 &&
		    strcmp(cfdp_receiver2_state(receiver), "finished") == 0) {
			break;
		}
	}
	expect(strcmp(cfdp_receiver2_state(receiver), "finished") == 0, "file completes after contact");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "stored file matches");
	cfdp_sender2_free(sender);
	cfdp_receiver2_free(receiver);
	cfdp_openlink_close(flight);
	cfdp_openlink_close(ground);
	close(src);
	close(dst);
	close(down[0]);
	close(down[1]);
	close(up[0]);
	close(up[1]);
}

int main(void)
{
	test_one_packet(0);
	test_one_packet(1);
	test_mtus();
	test_contact_resumes();
	test_timers_freeze();
	if (failures != 0) {
		fprintf(stderr, "%d openlink checks failed\n", failures);
		return 1;
	}
	printf("cfdp openlink tests passed\n");
	return 0;
}
