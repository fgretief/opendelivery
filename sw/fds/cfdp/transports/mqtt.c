/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * A small MQTT 3.1.1 client. QoS 0 is the default so a lost publish stays
 * visible to CFDP. Readiness is the broker session, after CONNACK and
 * SUBACK. The publish topic names the destination entity.
 */

#define _GNU_SOURCE

#include "mqtt.h"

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

#define CFDP_MQTT_QUEUE 8

struct cfdp_mqtt {
	struct cfdp_transport transport;
	int fd;
	int connecting;
	int connack;
	int suback;
	uint16_t port;
	uint64_t local_entity;
	uint64_t peer_entity;
	size_t max_packet;
	size_t mtu;
	char host[64];
	char sub_topic[32];
	char pub_topic[32];
	char client_id[32];
	uint8_t in[4096];
	size_t in_len;
	uint8_t queue[CFDP_MQTT_QUEUE][1500];
	size_t qlen[CFDP_MQTT_QUEUE];
	unsigned qhead;
	unsigned qcount;
};

static const struct cfdp_transport_ops mqtt_ops;

static struct cfdp_mqtt *mqtt_of(const struct cfdp_transport *t)
{
	return (struct cfdp_mqtt *)t;
}

static int set_nonblock(int fd)
{
	int flags = fcntl(fd, F_GETFL, 0);

	if (flags < 0) {
		return -1;
	}
	return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int send_all(int fd, const uint8_t *buf, size_t n)
{
	size_t at = 0;

	while (at < n) {
		ssize_t wrote = send(fd, buf + at, n - at, MSG_NOSIGNAL);

		if (wrote < 0) {
			if (errno == EINTR) {
				continue;
			}
			return -1;
		}
		at += (size_t)wrote;
	}
	return 0;
}

static size_t topic_overhead(const char *topic)
{
	return 2u + strlen(topic);
}

static int send_connect(struct cfdp_mqtt *mqtt)
{
	uint8_t pkt[128];
	size_t id_len = strlen(mqtt->client_id);
	size_t rem = 10u + 2u + id_len;
	size_t at = 0;

	pkt[at++] = 0x10;
	pkt[at++] = (uint8_t)rem;
	pkt[at++] = 0x00;
	pkt[at++] = 0x04;
	memcpy(pkt + at, "MQTT", 4);
	at += 4;
	pkt[at++] = 0x04;
	pkt[at++] = 0x02;
	pkt[at++] = 0x00;
	pkt[at++] = 60;
	pkt[at++] = (uint8_t)(id_len >> 8);
	pkt[at++] = (uint8_t)id_len;
	memcpy(pkt + at, mqtt->client_id, id_len);
	at += id_len;
	return send_all(mqtt->fd, pkt, at);
}

static int send_subscribe(struct cfdp_mqtt *mqtt)
{
	uint8_t pkt[96];
	size_t topic_len = strlen(mqtt->sub_topic);
	size_t rem = 2u + 2u + topic_len + 1u;
	size_t at = 0;

	pkt[at++] = 0x82;
	pkt[at++] = (uint8_t)rem;
	pkt[at++] = 0x00;
	pkt[at++] = 0x01;
	pkt[at++] = (uint8_t)(topic_len >> 8);
	pkt[at++] = (uint8_t)topic_len;
	memcpy(pkt + at, mqtt->sub_topic, topic_len);
	at += topic_len;
	pkt[at++] = 0x00;
	return send_all(mqtt->fd, pkt, at);
}

static int packet_size(const uint8_t *buf, size_t len, size_t *total)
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
		mult *= 128u;
		if ((byte & 0x80u) == 0) {
			*total = i + rem;
			return 1;
		}
	}
	return -1;
}

static void queue_pdu(struct cfdp_mqtt *mqtt, const uint8_t *pdu, size_t n)
{
	unsigned slot;

	if (n > sizeof(mqtt->queue[0]) || mqtt->qcount >= CFDP_MQTT_QUEUE) {
		return;
	}
	slot = (mqtt->qhead + mqtt->qcount) % CFDP_MQTT_QUEUE;
	memcpy(mqtt->queue[slot], pdu, n);
	mqtt->qlen[slot] = n;
	mqtt->qcount++;
}

static void handle_packet(struct cfdp_mqtt *mqtt, const uint8_t *pkt, size_t n)
{
	uint8_t type = (uint8_t)(pkt[0] >> 4);
	size_t at;
	size_t topic_len;
	size_t rem_bytes = 1;

	while (rem_bytes < n && (pkt[rem_bytes] & 0x80u) != 0) {
		rem_bytes++;
	}
	at = rem_bytes + 1u;
	if (type == 2 && n >= 4) {
		mqtt->connack = 1;
		return;
	}
	if (type == 9) {
		mqtt->suback = 1;
		return;
	}
	if (type != 3 || at + 2 > n) {
		return;
	}
	topic_len = ((size_t)pkt[at] << 8) | pkt[at + 1];
	at += 2u + topic_len;
	if (at > n) {
		return;
	}
	queue_pdu(mqtt, pkt + at, n - at);
}

static int drain_input(struct cfdp_mqtt *mqtt)
{
	for (;;) {
		ssize_t n;
		size_t total = 0;
		int have;

		if (mqtt->in_len >= sizeof(mqtt->in)) {
			return -1;
		}
		n = recv(mqtt->fd, mqtt->in + mqtt->in_len, sizeof(mqtt->in) - mqtt->in_len, 0);
		if (n == 0) {
			errno = ECONNRESET;
			return -1;
		}
		if (n < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				break;
			}
			return -1;
		}
		mqtt->in_len += (size_t)n;
		for (;;) {
			have = packet_size(mqtt->in, mqtt->in_len, &total);
			if (have == 0) {
				break;
			}
			if (have < 0 || total > mqtt->in_len) {
				if (have < 0) {
					return -1;
				}
				break;
			}
			handle_packet(mqtt, mqtt->in, total);
			memmove(mqtt->in, mqtt->in + total, mqtt->in_len - total);
			mqtt->in_len -= total;
		}
	}
	return 0;
}

int cfdp_mqtt_open(struct cfdp_mqtt **out, const char *host, uint16_t port, uint64_t local_entity,
		   uint64_t peer_entity, size_t max_packet)
{
	struct cfdp_mqtt *mqtt;
	size_t overhead;

	if (out == NULL || port == 0 || max_packet < 32) {
		errno = EINVAL;
		return -1;
	}
	mqtt = calloc(1, sizeof(*mqtt));
	if (mqtt == NULL) {
		return -1;
	}
	mqtt->transport.ops = &mqtt_ops;
	mqtt->fd = -1;
	mqtt->port = port;
	mqtt->local_entity = local_entity;
	mqtt->peer_entity = peer_entity;
	mqtt->max_packet = max_packet;
	snprintf(mqtt->host, sizeof(mqtt->host), "%s", host != NULL ? host : "127.0.0.1");
	snprintf(mqtt->sub_topic, sizeof(mqtt->sub_topic), "cfdp/%llu", (unsigned long long)local_entity);
	snprintf(mqtt->pub_topic, sizeof(mqtt->pub_topic), "cfdp/%llu", (unsigned long long)peer_entity);
	snprintf(mqtt->client_id, sizeof(mqtt->client_id), "fdsd-%llu", (unsigned long long)local_entity);
	overhead = topic_overhead(mqtt->pub_topic);
	if (max_packet <= overhead) {
		free(mqtt);
		errno = EINVAL;
		return -1;
	}
	mqtt->mtu = max_packet - overhead;
	*out = mqtt;
	return 0;
}

void cfdp_mqtt_close(struct cfdp_mqtt *mqtt)
{
	if (mqtt == NULL) {
		return;
	}
	if (mqtt->fd >= 0) {
		close(mqtt->fd);
	}
	free(mqtt);
}

struct cfdp_transport *cfdp_mqtt_transport(struct cfdp_mqtt *mqtt)
{
	return mqtt == NULL ? NULL : &mqtt->transport;
}

static int ensure_connected(struct cfdp_mqtt *mqtt)
{
	struct sockaddr_in addr;
	int fd;
	int rc;
	int yes = 1;
	int err = 0;
	socklen_t len = sizeof(err);

	if (mqtt->fd >= 0 && !mqtt->connecting) {
		return 0;
	}
	if (mqtt->fd < 0) {
		fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0 || set_nonblock(fd) != 0) {
			if (fd >= 0) {
				close(fd);
			}
			return -1;
		}
		(void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
		memset(&addr, 0, sizeof(addr));
		addr.sin_family = AF_INET;
		addr.sin_port = htons(mqtt->port);
		if (inet_pton(AF_INET, mqtt->host, &addr.sin_addr) != 1) {
			close(fd);
			errno = EINVAL;
			return -1;
		}
		rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
		if (rc != 0 && errno != EINPROGRESS) {
			close(fd);
			return 0;
		}
		mqtt->fd = fd;
		mqtt->connecting = rc != 0;
		if (mqtt->connecting) {
			return 0;
		}
	}
	if (getsockopt(mqtt->fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) {
		return -1;
	}
	if (err != 0) {
		close(mqtt->fd);
		mqtt->fd = -1;
		mqtt->connecting = 0;
		return 0;
	}
	mqtt->connecting = 0;
	return send_connect(mqtt);
}

int cfdp_mqtt_pump(struct cfdp_mqtt *mqtt)
{
	if (mqtt == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (ensure_connected(mqtt) != 0) {
		return -1;
	}
	if (mqtt->fd < 0 || mqtt->connecting) {
		return 0;
	}
	if (drain_input(mqtt) != 0) {
		close(mqtt->fd);
		mqtt->fd = -1;
		mqtt->connack = 0;
		mqtt->suback = 0;
		return 0;
	}
	if (mqtt->connack && !mqtt->suback) {
		if (send_subscribe(mqtt) != 0) {
			return -1;
		}
		mqtt->suback = -1; /* subscribe is in flight; a real SUBACK sets 1 */
	}
	return 0;
}

int cfdp_mqtt_recv(struct cfdp_mqtt *mqtt, uint8_t *buf, size_t cap, size_t *n)
{
	if (mqtt == NULL || buf == NULL || n == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (mqtt->qcount == 0) {
		errno = EAGAIN;
		return -1;
	}
	if (mqtt->qlen[mqtt->qhead] > cap) {
		errno = EMSGSIZE;
		return -1;
	}
	memcpy(buf, mqtt->queue[mqtt->qhead], mqtt->qlen[mqtt->qhead]);
	*n = mqtt->qlen[mqtt->qhead];
	mqtt->qhead = (mqtt->qhead + 1u) % CFDP_MQTT_QUEUE;
	mqtt->qcount--;
	return 0;
}

static int mqtt_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_mqtt *mqtt = mqtt_of(t);
	uint8_t pdu[1500];
	uint8_t pkt[1600];
	size_t at = 0;
	size_t topic_len;
	size_t rem;
	size_t pos = 0;
	unsigned i;

	(void)entity;
	if (mqtt == NULL || !mqtt_ops.is_ready(t)) {
		errno = EAGAIN;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0) {
			continue;
		}
		if (at + iov[i].iov_len > mqtt->mtu || at + iov[i].iov_len > sizeof(pdu)) {
			errno = EMSGSIZE;
			return -1;
		}
		memcpy(pdu + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	topic_len = strlen(mqtt->pub_topic);
	rem = 2u + topic_len + at;
	if (rem > 127u || 2u + rem > sizeof(pkt)) {
		errno = EMSGSIZE;
		return -1;
	}
	pkt[pos++] = 0x30;
	pkt[pos++] = (uint8_t)rem;
	pkt[pos++] = (uint8_t)(topic_len >> 8);
	pkt[pos++] = (uint8_t)topic_len;
	memcpy(pkt + pos, mqtt->pub_topic, topic_len);
	pos += topic_len;
	memcpy(pkt + pos, pdu, at);
	pos += at;
	return send_all(mqtt->fd, pkt, pos);
}

static int mqtt_ready(const struct cfdp_transport *t)
{
	const struct cfdp_mqtt *mqtt = mqtt_of(t);

	return mqtt != NULL && mqtt->fd >= 0 && mqtt->suback == 1;
}

static size_t mqtt_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	const struct cfdp_mqtt *mqtt = mqtt_of(t);

	(void)dest;
	if (!mqtt_ready(t)) {
		return 0;
	}
	return mqtt->mtu;
}

static const struct cfdp_transport_ops mqtt_ops = {
	.sendv = mqtt_sendv,
	.is_ready = mqtt_ready,
	.mtu = mqtt_mtu,
};
