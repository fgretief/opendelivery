/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * QoS 0 loopback through a tiny MQTT broker. One publish is one CFDP PDU,
 * and that PDU fits the MTU the transport reported.
 */

#define _GNU_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"
#include "cfdp/receiver1.h"
#include "cfdp/sender1.h"
#include "cfdp/transports/mqtt.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

struct broker_conn {
	int fd;
	uint8_t buf[2048];
	size_t len;
	char topic[64];
	int subscribed;
};

static int set_nonblock(int fd)
{
	int flags = fcntl(fd, F_GETFL, 0);

	return flags < 0 ? -1 : fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int packet_total(const uint8_t *buf, size_t len, size_t *total)
{
	size_t rem = 0;
	size_t mult = 1;
	size_t i = 1;
	unsigned shift;

	if (len < 2) {
		return 0;
	}
	for (shift = 0; shift < 4; shift++) {
		uint8_t byte;

		if (i >= len) {
			return 0;
		}
		byte = buf[i++];
		rem += (size_t)(byte & 0x7fu) * mult;
		if ((byte & 0x80u) == 0) {
			*total = i + rem;
			return 1;
		}
		mult *= 128u;
	}
	return -1;
}

static void broker_handle(struct broker_conn *conns, int nconns, int idx, const uint8_t *pkt, size_t n)
{
	uint8_t type = (uint8_t)(pkt[0] >> 4);
	uint8_t ack[4];
	size_t at = 2;
	size_t topic_len;
	char topic[64];
	int i;

	if (type == 1) {
		ack[0] = 0x20;
		ack[1] = 0x02;
		ack[2] = 0x00;
		ack[3] = 0x00;
		(void)send(conns[idx].fd, ack, 4, MSG_NOSIGNAL);
		return;
	}
	if (type == 8 && n >= 6) {
		at = 4;
		topic_len = ((size_t)pkt[at] << 8) | pkt[at + 1];
		if (at + 2 + topic_len < sizeof(topic) && at + 2 + topic_len <= n) {
			memcpy(conns[idx].topic, pkt + at + 2, topic_len);
			conns[idx].topic[topic_len] = '\0';
			conns[idx].subscribed = 1;
		}
		{
			uint8_t suback[5];

			suback[0] = 0x90;
			suback[1] = 0x03;
			suback[2] = pkt[2];
			suback[3] = pkt[3];
			suback[4] = 0x00;
			(void)send(conns[idx].fd, suback, sizeof(suback), MSG_NOSIGNAL);
		}
		return;
	}
	if (type != 3 || n < 4) {
		return;
	}
	topic_len = ((size_t)pkt[2] << 8) | pkt[3];
	if (4u + topic_len > n || topic_len >= sizeof(topic)) {
		return;
	}
	memcpy(topic, pkt + 4, topic_len);
	topic[topic_len] = '\0';
	for (i = 0; i < nconns; i++) {
		if (i != idx && conns[i].subscribed && strcmp(conns[i].topic, topic) == 0) {
			(void)send(conns[i].fd, pkt, n, MSG_NOSIGNAL);
		}
	}
}

static void broker_pump(int listen_fd, struct broker_conn *conns, int *nconns)
{
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	int fd;
	int i;

	if (*nconns < 2) {
		fd = accept(listen_fd, (struct sockaddr *)&addr, &len);
		if (fd >= 0) {
			int yes = 1;

			(void)set_nonblock(fd);
			/* Nagle holds the next small publish behind an unacked SUBACK. */
			(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
			conns[*nconns].fd = fd;
			conns[*nconns].len = 0;
			conns[*nconns].subscribed = 0;
			(*nconns)++;
		}
	}
	for (i = 0; i < *nconns; i++) {
		ssize_t n = recv(conns[i].fd, conns[i].buf + conns[i].len,
				 sizeof(conns[i].buf) - conns[i].len, 0);
		size_t total = 0;

		if (n > 0) {
			conns[i].len += (size_t)n;
		}
		while (packet_total(conns[i].buf, conns[i].len, &total) == 1 && total <= conns[i].len) {
			broker_handle(conns, *nconns, i, conns[i].buf, total);
			memmove(conns[i].buf, conns[i].buf + total, conns[i].len - total);
			conns[i].len -= total;
		}
	}
}

static int temp_fd(const uint8_t *bytes, size_t n)
{
	char path[] = "/tmp/cfdp-mqttXXXXXX";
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
	struct sockaddr_in addr;
	socklen_t len = sizeof(addr);
	struct broker_conn conns[2];
	struct cfdp_mqtt *pub = NULL;
	struct cfdp_mqtt *sub = NULL;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_receiver1 *receiver = NULL;
	struct cfdp_transport *transport;
	uint8_t file[20];
	uint8_t got[20];
	uint8_t buf[256];
	int listen_fd;
	int nconns = 0;
	int src;
	int dst = -1;
	int i;
	int publishes = 0;
	int yes = 1;
	size_t mtu = 0;

	for (i = 0; i < (int)sizeof(file); i++) {
		file[i] = (uint8_t)i;
	}
	memset(conns, 0, sizeof(conns));
	listen_fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	expect(listen_fd >= 0, "broker socket");
	(void)setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	(void)set_nonblock(listen_fd);
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	expect(bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0, "broker bind");
	expect(listen(listen_fd, 2) == 0, "broker listen");
	expect(getsockname(listen_fd, (struct sockaddr *)&addr, &len) == 0, "broker port");
	expect(cfdp_mqtt_open(&pub, "127.0.0.1", ntohs(addr.sin_port), 1, 2, 80) == 0, "publisher");
	expect(cfdp_mqtt_open(&sub, "127.0.0.1", ntohs(addr.sin_port), 2, 1, 80) == 0, "subscriber");
	transport = cfdp_mqtt_transport(pub);
	for (i = 0; i < 40 && !transport->ops->is_ready(transport); i++) {
		broker_pump(listen_fd, conns, &nconns);
		(void)cfdp_mqtt_pump(pub);
		(void)cfdp_mqtt_pump(sub);
	}
	expect(transport->ops->is_ready(transport), "mqtt session");
	mtu = transport->ops->mtu(transport, 2);
	expect(mtu > 0 && mtu < 80, "mtu subtracts the topic");
	src = temp_fd(file, sizeof(file));
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.protocol = CFDP_PROTOCOL_V2;
	cfg.tx.mode = CFDP_MODE_UNACK;
	cfg.tx.entity_octets = 1;
	cfg.tx.seq_octets = 1;
	cfg.tx.source = 1;
	cfg.tx.sequence = 6;
	cfg.tx.dest = 2;
	cfg.transport = transport;
	cfg.dest_entity = 2;
	cfg.fd = src;
	cfg.file_size = sizeof(file);
	cfg.checksum = CFDP_CHECKSUM_MODULAR;
	cfg.source_name = "a";
	cfg.dest_name = "b";
	expect(cfdp_sender1_new(&sender, &cfg) == 0, "sender");
	for (i = 0; i < 40; i++) {
		size_t n = 0;
		struct cfdp_pdu pdu;

		(void)cfdp_sender1_step(sender, 1);
		broker_pump(listen_fd, conns, &nconns);
		(void)cfdp_mqtt_pump(pub);
		(void)cfdp_mqtt_pump(sub);
		if (cfdp_mqtt_recv(sub, buf, sizeof(buf), &n) != 0) {
			continue;
		}
		publishes++;
		expect(n <= mtu && cfdp_decode_pdu(buf, n, &pdu) == CFDP_OK, "publish fits the mtu");
		if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA) {
			expect(n <= mtu, "file data fits the mtu");
		}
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
	expect(publishes >= 3, "one publish per pdu");
	expect(receiver != NULL && strcmp(cfdp_receiver1_state(receiver), "finished") == 0, "mqtt file finished");
	expect(pread(dst, got, sizeof(got), 0) == (ssize_t)sizeof(got) && memcmp(got, file, sizeof(file)) == 0,
	       "mqtt file matches");
	cfdp_sender1_free(sender);
	cfdp_receiver1_free(receiver);
	cfdp_mqtt_close(pub);
	cfdp_mqtt_close(sub);
	for (i = 0; i < nconns; i++) {
		close(conns[i].fd);
	}
	close(listen_fd);
	close(src);
	if (dst >= 0) {
		close(dst);
	}
	if (failures != 0) {
		fprintf(stderr, "%d mqtt checks failed\n", failures);
		return 1;
	}
	printf("cfdp mqtt tests passed\n");
	return 0;
}
