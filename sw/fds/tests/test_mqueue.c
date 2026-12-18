/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * POSIX queue loopback. One message is one CFDP PDU. A contact queue
 * holds the transfer and resumes it, the same way a lost radio pass does.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <mqueue.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/sender2.h"
#include "cfdp/transports/mqueue.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static int temp_fd(const uint8_t *bytes, size_t n)
{
	char path[] = "/tmp/cfdp-mqXXXXXX";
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

static void unlink_queues(const char *tx, const char *rx, const char *contact)
{
	mq_unlink(tx);
	mq_unlink(rx);
	mq_unlink(contact);
}

int main(void)
{
	char tx[32];
	char rx[32];
	char contact[32];
	struct cfdp_mqueue *queue = NULL;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_sender2 *held = NULL;
	struct cfdp_sender2_cfg hcfg;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_transport *transport;
	mqd_t contact_fd = (mqd_t)-1;
	mqd_t data_fd = (mqd_t)-1;
	uint8_t file[24];
	uint8_t got[24];
	uint8_t buf[256];
	int src;
	int hold_fd;
	int dst = -1;
	int i;
	int messages = 0;
	size_t mtu;
	uint64_t now = 10;

	snprintf(tx, sizeof(tx), "/cfdp-tx-%d", (int)getpid());
	snprintf(rx, sizeof(rx), "/cfdp-rx-%d", (int)getpid());
	snprintf(contact, sizeof(contact), "/cfdp-ct-%d", (int)getpid());
	unlink_queues(tx, rx, contact);
	for (i = 0; i < (int)sizeof(file); i++) {
		file[i] = (uint8_t)i;
	}
	expect(cfdp_mqueue_open(&queue, tx, rx, contact, 128) == 0, "open queues");
	transport = cfdp_mqueue_transport(queue);
	expect(!transport->ops->is_ready(transport) && transport->ops->mtu(transport, 2) == 0,
	       "contact starts down");
	contact_fd = mq_open(contact, O_WRONLY | O_NONBLOCK);
	data_fd = mq_open(tx, O_RDONLY | O_NONBLOCK);
	expect(contact_fd != (mqd_t)-1 && data_fd != (mqd_t)-1, "test ends");
	expect(mq_send(contact_fd, "1", 1, 0) == 0, "contact acquired");
	expect(transport->ops->is_ready(transport), "contact up");
	mtu = transport->ops->mtu(transport, 2);
	expect(mtu == 128, "mtu is mq_msgsize");

	hold_fd = temp_fd(file, sizeof(file));
	memset(&hcfg, 0, sizeof(hcfg));
	hcfg.tx.protocol = CFDP_PROTOCOL_V2;
	hcfg.tx.mode = CFDP_MODE_ACK;
	hcfg.tx.entity_octets = 1;
	hcfg.tx.seq_octets = 1;
	hcfg.tx.source = 1;
	hcfg.tx.sequence = 9;
	hcfg.tx.dest = 2;
	hcfg.transport = transport;
	hcfg.dest_entity = 2;
	hcfg.fd = hold_fd;
	hcfg.file_size = sizeof(file);
	hcfg.checksum = CFDP_CHECKSUM_MODULAR;
	hcfg.inactivity_ms = 20;
	hcfg.ack_ms = 5;
	hcfg.ack_limit = 4;
	hcfg.source_name = "a";
	hcfg.dest_name = "b";
	expect(cfdp_sender2_new(&held, &hcfg) == 0, "class 2 holder");
	for (i = 0; i < 8 && cfdp_sender2_step(held, now) == CFDP_STEP_AGAIN; i++) {
	}
	expect(mq_send(contact_fd, "0", 1, 0) == 0, "contact lost");
	expect(cfdp_sender2_step(held, now + 100000) == CFDP_STEP_HELD, "queue holds like the radio");
	expect(cfdp_sender2_deadline(held) == UINT64_MAX, "ack timer frozen");
	expect(strcmp(cfdp_sender2_state(held), "active") == 0, "inactivity frozen");
	cfdp_sender2_free(held);
	while (mq_receive(data_fd, (char *)buf, mtu, NULL) >= 0) {
	}

	expect(mq_send(contact_fd, "1", 1, 0) == 0, "contact again");
	src = temp_fd(file, sizeof(file));
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.protocol = CFDP_PROTOCOL_V2;
	cfg.tx.mode = CFDP_MODE_UNACK;
	cfg.tx.entity_octets = 1;
	cfg.tx.seq_octets = 1;
	cfg.tx.source = 1;
	cfg.tx.sequence = 11;
	cfg.tx.dest = 2;
	cfg.transport = transport;
	cfg.dest_entity = 2;
	cfg.fd = src;
	cfg.file_size = sizeof(file);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 20;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "class 1 sender");
	expect(cfdp_sender1_step(sender, now) == CFDP_STEP_AGAIN, "metadata queued");
	expect(mq_send(contact_fd, "0", 1, 0) == 0, "contact lost mid file");
	expect(cfdp_sender1_step(sender, now + 100000) == CFDP_STEP_HELD, "mid-file hold");
	expect(strcmp(cfdp_sender1_state(sender), "active") == 0, "still active");
	expect(mq_send(contact_fd, "1", 1, 0) == 0, "contact restored");
	for (i = 0; i < 16 && strcmp(cfdp_sender1_state(sender), "finished") != 0; i++) {
		(void)cfdp_sender1_step(sender, now + 100000);
	}
	expect(strcmp(cfdp_sender1_state(sender), "finished") == 0, "resumed to eof");
	for (;;) {
		ssize_t n = mq_receive(data_fd, (char *)buf, mtu, NULL);
		struct cfdp_pdu pdu;

		if (n < 0) {
			break;
		}
		messages++;
		expect((size_t)n <= mtu && cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "message fits mtu");
		if (pdu.directive == CFDP_DIRECTIVE_METADATA && receiver == NULL) {
			dst = temp_fd(NULL, 0);
			expect(cfdp_receiver1_new(&receiver, dst, pdu.header.source, pdu.header.sequence,
						  pdu.file_size, pdu.checksum_type) == 0,
			       "receiver");
		}
		if (receiver != NULL) {
			(void)cfdp_receiver1_input(receiver, &pdu);
		}
	}
	expect(messages >= 3, "one message per pdu");
	expect(receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0, "queue file finished");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "queue file matches");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	cfdp_mqueue_close(queue);
	if (contact_fd != (mqd_t)-1) {
		mq_close(contact_fd);
	}
	if (data_fd != (mqd_t)-1) {
		mq_close(data_fd);
	}
	unlink_queues(tx, rx, contact);
	close(src);
	close(hold_fd);
	if (dst >= 0) {
		close(dst);
	}
	if (failures != 0) {
		fprintf(stderr, "%d mqueue checks failed\n", failures);
		return 1;
	}
	printf("cfdp mqueue tests passed\n");
	return 0;
}
