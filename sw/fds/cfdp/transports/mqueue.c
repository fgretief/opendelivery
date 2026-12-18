/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * POSIX message queues. mq_send takes one buffer, so the vectors are
 * gathered here. mq_msgsize, fixed when the queue is created, is the MTU.
 * A contact queue is optional. While contact is lost, ready is false and
 * mtu returns 0, the same hold a radio applies.
 */

#define _GNU_SOURCE

#include "mqueue.h"

#include <errno.h>
#include <mqueue.h>
#include <stdlib.h>
#include <string.h>

struct cfdp_mqueue {
	struct cfdp_transport transport;
	mqd_t tx;
	mqd_t rx;
	mqd_t contact;
	int have_contact;
	int contact_up;
	long msgsize;
};

static const struct cfdp_transport_ops mqueue_ops;

static struct cfdp_mqueue *queue_of(const struct cfdp_transport *t)
{
	return (struct cfdp_mqueue *)t;
}

static mqd_t open_queue(const char *name, long msgsize)
{
	struct mq_attr attr;

	memset(&attr, 0, sizeof(attr));
	attr.mq_maxmsg = 8;
	attr.mq_msgsize = msgsize;
	return mq_open(name, O_CREAT | O_RDWR | O_NONBLOCK | O_CLOEXEC, 0600, &attr);
}

static void poll_contact(struct cfdp_mqueue *queue)
{
	char buf[8];

	if (!queue->have_contact) {
		return;
	}
	for (;;) {
		ssize_t n = mq_receive(queue->contact, buf, sizeof(buf), NULL);

		if (n < 0) {
			return;
		}
		if (n > 0) {
			queue->contact_up = buf[0] == '1';
		}
	}
}

int cfdp_mqueue_open(struct cfdp_mqueue **out, const char *tx_name, const char *rx_name,
		     const char *contact_name, long msgsize)
{
	struct cfdp_mqueue *queue;

	if (out == NULL || tx_name == NULL || rx_name == NULL || msgsize < 16) {
		errno = EINVAL;
		return -1;
	}
	queue = calloc(1, sizeof(*queue));
	if (queue == NULL) {
		return -1;
	}
	queue->transport.ops = &mqueue_ops;
	queue->tx = (mqd_t)-1;
	queue->rx = (mqd_t)-1;
	queue->contact = (mqd_t)-1;
	queue->msgsize = msgsize;
	queue->contact_up = contact_name == NULL;
	queue->tx = open_queue(tx_name, msgsize);
	queue->rx = open_queue(rx_name, msgsize);
	if (queue->tx == (mqd_t)-1 || queue->rx == (mqd_t)-1) {
		cfdp_mqueue_close(queue);
		return -1;
	}
	if (contact_name != NULL) {
		queue->have_contact = 1;
		queue->contact = open_queue(contact_name, 8);
		if (queue->contact == (mqd_t)-1) {
			cfdp_mqueue_close(queue);
			return -1;
		}
	}
	*out = queue;
	return 0;
}

void cfdp_mqueue_close(struct cfdp_mqueue *queue)
{
	if (queue == NULL) {
		return;
	}
	if (queue->tx != (mqd_t)-1) {
		mq_close(queue->tx);
	}
	if (queue->rx != (mqd_t)-1) {
		mq_close(queue->rx);
	}
	if (queue->contact != (mqd_t)-1) {
		mq_close(queue->contact);
	}
	free(queue);
}

struct cfdp_transport *cfdp_mqueue_transport(struct cfdp_mqueue *queue)
{
	return queue == NULL ? NULL : &queue->transport;
}

int cfdp_mqueue_recv(struct cfdp_mqueue *queue, uint8_t *buf, size_t cap, size_t *n)
{
	char scratch[4096];
	ssize_t got;

	if (queue == NULL || buf == NULL || n == NULL) {
		errno = EINVAL;
		return -1;
	}
	if ((size_t)queue->msgsize > sizeof(scratch)) {
		errno = EMSGSIZE;
		return -1;
	}
	got = mq_receive(queue->rx, scratch, (size_t)queue->msgsize, NULL);
	if (got < 0) {
		return -1;
	}
	if ((size_t)got > cap) {
		errno = EMSGSIZE;
		return -1;
	}
	memcpy(buf, scratch, (size_t)got);
	*n = (size_t)got;
	return 0;
}

static int mqueue_sendv(struct cfdp_transport *t, uint64_t entity, const struct iovec *iov, unsigned n)
{
	struct cfdp_mqueue *queue = queue_of(t);
	char buf[4096];
	size_t at = 0;
	unsigned i;

	(void)entity;
	if (queue == NULL || iov == NULL) {
		errno = EINVAL;
		return -1;
	}
	poll_contact(queue);
	if (!queue->contact_up) {
		errno = EAGAIN;
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (iov[i].iov_len == 0) {
			continue;
		}
		if (at + iov[i].iov_len > (size_t)queue->msgsize || at + iov[i].iov_len > sizeof(buf)) {
			errno = EMSGSIZE;
			return -1;
		}
		memcpy(buf + at, iov[i].iov_base, iov[i].iov_len);
		at += iov[i].iov_len;
	}
	if (mq_send(queue->tx, buf, at, 0) != 0) {
		return -1;
	}
	return 0;
}

static int mqueue_ready(const struct cfdp_transport *t)
{
	struct cfdp_mqueue *queue = queue_of(t);

	if (queue == NULL) {
		return 0;
	}
	poll_contact(queue);
	return queue->contact_up && queue->msgsize > 0;
}

static size_t mqueue_mtu(const struct cfdp_transport *t, uint64_t dest)
{
	struct cfdp_mqueue *queue = queue_of(t);

	(void)dest;
	if (!mqueue_ready(t)) {
		return 0;
	}
	return (size_t)queue->msgsize;
}

static const struct cfdp_transport_ops mqueue_ops = {
	.sendv = mqueue_sendv,
	.is_ready = mqueue_ready,
	.mtu = mqueue_mtu,
};
