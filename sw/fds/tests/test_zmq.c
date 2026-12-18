/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * ZeroMQ loopback. One message is one CFDP PDU, and it fits the MTU.
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zmq.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/transports/zmq.h"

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
	char path[] = "/tmp/cfdp-zmqXXXXXX";
	int fd = mkstemp(path);

	if (fd < 0) {
		return -1;
	}
	unlink(path);
	if (n > 0 && write(fd, bytes, n) != (ssize_t)n) {
		close(fd);
		return -1;
	}
	return fd;
}

int main(void)
{
	void *ctx = zmq_ctx_new();
	struct cfdp_zmq *bound = NULL;
	struct cfdp_zmq *connected = NULL;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_transport *transport;
	uint8_t file[12];
	uint8_t got[12];
	uint8_t buf[128];
	int src;
	int dst = -1;
	int i;
	int messages = 0;
	size_t mtu;

	for (i = 0; i < (int)sizeof(file); i++) {
		file[i] = (uint8_t)(0x20 + i);
	}
	expect(ctx != NULL, "zmq context");
	expect(cfdp_zmq_open(&bound, ctx, "inproc://cfdp-loop", 1, 64) == 0, "zmq bind");
	expect(cfdp_zmq_open(&connected, ctx, "inproc://cfdp-loop", 0, 64) == 0, "zmq connect");
	transport = cfdp_zmq_transport(connected);
	expect(transport->ops->is_ready(transport), "zmq ready");
	mtu = transport->ops->mtu(transport, 1);
	expect(mtu == 64, "zmq mtu");
	src = temp_fd(file, sizeof(file));
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.protocol = CFDP_PROTOCOL_V2;
	cfg.tx.mode = CFDP_MODE_UNACK;
	cfg.tx.entity_octets = 1;
	cfg.tx.seq_octets = 1;
	cfg.tx.source = 2;
	cfg.tx.sequence = 8;
	cfg.tx.dest = 1;
	cfg.transport = transport;
	cfg.dest_entity = 1;
	cfg.fd = src;
	cfg.file_size = sizeof(file);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "sender");
	for (i = 0; i < 16; i++) {
		size_t n = 0;
		struct cfdp_pdu pdu;

		(void)cfdp_sender1_step(sender, 1);
		if (cfdp_zmq_recv(bound, buf, sizeof(buf), &n) != 0) {
			continue;
		}
		messages++;
		expect(n <= mtu && cfdp_decode_pdu(buf, n, &pdu) == CFDP_OK, "zmq message fits");
		if (pdu.directive == CFDP_DIRECTIVE_METADATA && receiver == NULL) {
			dst = temp_fd(NULL, 0);
			expect(cfdp_receiver1_new(&receiver, dst, pdu.header.source, pdu.header.sequence,
						  pdu.file_size, pdu.checksum_type) == 0,
			       "receiver");
		}
		if (receiver != NULL) {
			(void)cfdp_receiver1_input(receiver, &pdu);
		}
		if (receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0) {
			break;
		}
	}
	expect(messages >= 3, "one message per pdu");
	expect(receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0, "zmq file finished");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "zmq file matches");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	cfdp_zmq_close(connected);
	cfdp_zmq_close(bound);
	zmq_ctx_term(ctx);
	close(src);
	if (dst >= 0) {
		close(dst);
	}
	if (failures != 0) {
		fprintf(stderr, "%d zmq checks failed\n", failures);
		return 1;
	}
	printf("cfdp zmq tests passed\n");
	return 0;
}
