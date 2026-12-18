/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * TCP session. No client means not ready. The config exchange sets the
 * MTU to the smaller maximum. Each PDU is one Encapsulation Packet.
 * Dropping the client holds the sender. A new session finishes the file.
 * A second client is refused while the first session is up.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/transports/tcp.h"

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
	char path[] = "/tmp/cfdp-tcpXXXXXX";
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

static void pump_both(struct cfdp_tcp *a, struct cfdp_tcp *b)
{
	(void)cfdp_tcp_pump(a);
	(void)cfdp_tcp_pump(b);
}

static int feed(struct cfdp_tcp *tcp, struct cfdp_receiver1 **receiver, int *dst, size_t mtu)
{
	uint8_t buf[256];
	size_t n = 0;
	struct cfdp_pdu pdu;
	uint8_t hdr[4];

	if (cfdp_tcp_recv(tcp, buf, sizeof(buf), &n) != 0) {
		return errno == EAGAIN || errno == ENOTCONN ? 0 : -1;
	}
	if (cfdp_tcp_last_header(tcp, hdr) != 0) {
		return -1;
	}
	if (((hdr[0] >> 5) & 7u) != 7u || (hdr[0] & 3u) != 2u) {
		return -1;
	}
	if (n > mtu || cfdp_decode_pdu(buf, n, &pdu) != CFDP_OK) {
		return -1;
	}
	if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA && n > mtu) {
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

int main(void)
{
	struct cfdp_tcp_cfg cfg;
	struct cfdp_tcp *listener = NULL;
	struct cfdp_tcp *client = NULL;
	struct cfdp_tcp *extra = NULL;
	struct cfdp_sender1_cfg scfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_transport *transport;
	uint8_t file[40];
	uint8_t got[40];
	int src;
	int dst = -1;
	int i;
	int fed = 0;
	unsigned packets = 0;
	uint64_t now = 5;
	size_t mtu;

	for (i = 0; i < (int)sizeof(file); i++) {
		file[i] = (uint8_t)(i + 1);
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.listen = 1;
	cfg.local_entity = 1;
	cfg.peer_entity = 2;
	cfg.entity_octets = 1;
	cfg.seq_octets = 1;
	cfg.cfdp_version = 2;
	cfg.max_pdu = 40;
	expect(cfdp_tcp_open(&listener, &cfg) == 0, "listen");
	transport = cfdp_tcp_transport(listener);
	expect(!transport->ops->is_ready(transport) && transport->ops->mtu(transport, 2) == 0,
	       "no client is not ready");
	cfg.listen = 0;
	cfg.port = cfdp_tcp_port(listener);
	cfg.local_entity = 2;
	cfg.peer_entity = 1;
	cfg.max_pdu = 24;
	expect(cfdp_tcp_open(&client, &cfg) == 0, "connect");
	expect(!transport->ops->is_ready(transport), "listener waits for both records");
	expect(!cfdp_tcp_transport(client)->ops->is_ready(cfdp_tcp_transport(client)),
	       "client waits for both records");
	for (i = 0; i < 40 && !transport->ops->is_ready(transport); i++) {
		pump_both(listener, client);
	}
	mtu = transport->ops->mtu(transport, 2);
	expect(transport->ops->is_ready(transport), "session ready");
	expect(mtu == 24, "mtu is the smaller maximum");
	expect(cfdp_tcp_version(listener) == 2, "version 2 kept");
	expect(cfdp_tcp_open(&extra, &cfg) == 0, "second client");
	for (i = 0; i < 10; i++) {
		(void)cfdp_tcp_pump(listener);
		(void)cfdp_tcp_pump(extra);
	}
	expect(!cfdp_tcp_transport(extra)->ops->is_ready(cfdp_tcp_transport(extra)), "second client refused");
	expect(transport->ops->is_ready(transport), "first session stays up");

	src = temp_fd(file, sizeof(file));
	memset(&scfg, 0, sizeof(scfg));
	scfg.tx.protocol = CFDP_PROTOCOL_V2;
	scfg.tx.direction = CFDP_DIR_TO_RECEIVER;
	scfg.tx.mode = CFDP_MODE_UNACK;
	scfg.tx.entity_octets = 1;
	scfg.tx.seq_octets = 1;
	scfg.tx.source = 1;
	scfg.tx.sequence = 3;
	scfg.tx.dest = 2;
	scfg.transport = transport;
	scfg.dest_entity = 2;
	scfg.fd = src;
	scfg.file_size = sizeof(file);
	scfg.checksum = CFDP_CHECKSUM_MODULAR;
	scfg.inactivity_ms = 40;
	scfg.source_name = "a";
	scfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &scfg) == 0, "sender");
	for (i = 0; i < 80 && fed < 2; i++) {
		(void)cfdp_sender1_step(sender, now);
		pump_both(listener, client);
		if (feed(client, &receiver, &dst, mtu) > 0) {
			fed++;
		}
	}
	expect(fed >= 2, "two pdus before the drop");
	packets = cfdp_tcp_packets(client);
	expect(packets >= 2, "one encapsulation packet per pdu");
	cfdp_tcp_drop(client);
	(void)cfdp_tcp_pump(listener);
	expect(cfdp_sender1_step(sender, now + 100000) == CFDP_STEP_HELD, "drop holds the sender");
	expect(strcmp(cfdp_sender1_state(sender), "active") == 0, "pause is not inactivity");
	for (i = 0; i < 40 && !transport->ops->is_ready(transport); i++) {
		pump_both(listener, client);
	}
	expect(transport->ops->is_ready(transport), "new session is ready");
	for (i = 0; i < 80; i++) {
		(void)cfdp_sender1_step(sender, now + 100000);
		pump_both(listener, client);
		(void)feed(client, &receiver, &dst, mtu);
		if (receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0) {
			break;
		}
	}
	expect(receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0, "file finished");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "file matches");
	expect(cfdp_tcp_packets(client) > packets, "new session carries more packets");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	cfdp_tcp_close(extra);
	cfdp_tcp_close(client);
	cfdp_tcp_close(listener);
	close(src);
	if (dst >= 0) {
		close(dst);
	}
	if (failures != 0) {
		fprintf(stderr, "%d tcp checks failed\n", failures);
		return 1;
	}
	printf("cfdp tcp tests passed\n");
	return 0;
}
