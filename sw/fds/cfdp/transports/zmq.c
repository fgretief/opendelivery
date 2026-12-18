/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * ZeroMQ PAIR. Bind or connect, then one message per PDU. The vectors are
 * gathered here because the socket takes one buffer. The MTU is the
 * ceiling configured for the socket.
 */

#define _GNU_SOURCE

#include "zmq.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zmq.h>

struct cfdp_zmq {
	struct cfdp_transport transport;
	void *socket;
	size_t mtu;
	int ready;
};

static const struct cfdp_transport_ops zmq_ops;

static struct cfdp_zmq *zmq_of(const struct cfdp_transport *t)
{
	return (struct cfdp_zmq *)t;
}

int cfdp_zmq_open(struct cfdp_zmq **out, void *context, const char *endpoint, int bind, size_t mtu)
{
	struct cfdp_zmq *node;
	int linger = 0;

	if (out == NULL || context == NULL || endpoint == NULL || mtu < 16) {
		errno = EINVAL;
		return -1;
	}
	node = calloc(1, sizeof(*node));
	if (node == NULL) {
		return -1;
	}
	node->transport.ops = &zmq_ops;
	node->mtu = mtu;
	node->socket = zmq_socket(context, ZMQ_PAIR);
	if (node->socket == NULL) {
		free(node);
		return -1;
	}
	(void)zmq_setsockopt(node->socket, ZMQ_LINGER, &linger, sizeof(linger));
	if (bind) {
		if (zmq_bind(node->socket, endpoint) != 0) {
			zmq_close(node->socket);
			free(node);
			return -1;
		}
	} else if (zmq_connect(node->socket, endpoint) != 0) {
		zmq_close(node->socket);
		free(node);
		return -1;
	}
	node->ready = 1;
	*out = node;
	return 0;
}

void cfdp_zmq_close(struct cfdp_zmq *node)
{
	if (node == NULL) {
		return;
	}
	if (node->socket != NULL) {
		zmq_close(node->socket);
	}
	free(node);
}

struct cfdp_transport *cfdp_zmq_transport(struct cfdp_zmq *node)
{
	return node == NULL ? NULL : &node->transport;
}

int cfdp_zmq_recv(struct cfdp_zmq *node, uint8_t *buf, size_t cap, size_t *n)
{
	int got;

	if (node == NULL || buf == NULL || n == NULL) {
		errno = EINVAL;
		return -1;
	}
	got = zmq_recv(node->socket, buf, cap, ZMQ_DONTWAIT);
	if (got < 0) {
		if (errno == EAGAIN) {
			return -1;
		}
		return -1;
	}
	*n = (size_t)got;
	return 0;
}

static int zmq_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_zmq *node = zmq_of(t);
	uint8_t buf[2048];
	size_t at = 0;
	unsigned i;
	int sent;

	(void)entity;
	if (node == NULL || !node->ready) {
		errno = EAGAIN;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0) {
			continue;
		}
		if (at + iov[i].iov_len > node->mtu || at + iov[i].iov_len > sizeof(buf)) {
			errno = EMSGSIZE;
			return -1;
		}
		memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	sent = zmq_send(node->socket, buf, at, ZMQ_DONTWAIT);
	if (sent < 0) {
		return -1;
	}
	return 0;
}

static int zmq_ready(const struct cfdp_transport *t)
{
	const struct cfdp_zmq *node = zmq_of(t);

	return node != NULL && node->ready;
}

static size_t zmq_mtu_of(const struct cfdp_transport *t, uint64_t dest)
{
	const struct cfdp_zmq *node = zmq_of(t);

	(void)dest;
	if (!zmq_ready(t)) {
		return 0;
	}
	return node->mtu;
}

static const struct cfdp_transport_ops zmq_ops = {
	.sendv = zmq_sendv,
	.is_ready = zmq_ready,
	.mtu = zmq_mtu_of,
};
