/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Message to User chain. Directory listing and proxy put stay with
 * userop. Other reserved types are counted and not given to an
 * application subscriber. What remains is raised as message-to-user.
 * A ring of 32 holds application messages while no subscriber is open.
 */

#ifndef CFDP_USERMSG_H
#define CFDP_USERMSG_H

#include <stddef.h>
#include <stdint.h>

#include "indicate.h"
#include "pdu.h"

enum {
	CFDP_USERMSG_SKIP = 0,
	CFDP_USERMSG_APPLICATION = 1,
	CFDP_USERMSG_RESERVED = 2
};

enum {
	CFDP_USER_FULL = -1,
	CFDP_USER_BAD = -2
};

struct cfdp_user_msg {
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
	int direction;
	int class;
	int reserved;
	char carrier[16];
	uint8_t octets[CFDP_IND_OCTETS_MAX];
	size_t octets_len;
};

struct cfdp_user_queue {
	struct cfdp_user_msg slot[CFDP_IND_USER_RING];
	unsigned head;
	unsigned len;
};

struct cfdp_user_sub {
	int used;
	int reserved;
	uint8_t prefix[CFDP_IND_OCTETS_MAX];
	size_t prefix_len;
	struct cfdp_user_queue q;
};

/* Eight subscriber queues plus the idle ring. Give this static or heap storage. */
struct cfdp_user_messages {
	struct cfdp_user_sub sub[CFDP_IND_SUBSCRIBERS];
	struct cfdp_user_queue ring;
	uint64_t dropped;
	uint64_t noted;
};

/* 1 when this TLV is a Message to User and the content type is one userop keeps. */
int cfdp_usermsg_classify(const struct cfdp_pdu *pdu, const struct cfdp_tlv *tlv);

void cfdp_user_messages_init(struct cfdp_user_messages *box);

/* 0 or a slot index. CFDP_USER_FULL when eight subscribers are open.
 * CFDP_USER_BAD when the prefix is longer than 255 octets. A matching
 * backlog is copied onto the new subscriber.
 */
int cfdp_user_sub_open(struct cfdp_user_messages *box, const uint8_t *prefix, size_t prefix_len, int reserved);

void cfdp_user_sub_close(struct cfdp_user_messages *box, int sub);

unsigned cfdp_user_subs_count(const struct cfdp_user_messages *box);

uint64_t cfdp_user_messages_dropped(const struct cfdp_user_messages *box);

/* Drops since the previous note. 0 when nothing new was dropped. */
uint64_t cfdp_user_messages_take_note(struct cfdp_user_messages *box);

/* 1 and copies the oldest queued message. 0 when that subscriber is empty.
 * -1 when the index is not open.
 */
int cfdp_user_sub_pop(struct cfdp_user_messages *box, int sub, struct cfdp_user_msg *out);

/* Raises one indication per application or reserved Message to User TLV on
 * Metadata, EOF, or Finished. File Data is ignored. Returns how many
 * application messages were raised. NULL bus still fills the ring.
 */
int cfdp_usermsg_dispatch(struct cfdp_indications *bus, struct cfdp_user_messages *box,
			  const struct cfdp_pdu *pdu, int direction, int class, const char *local_path,
			  const char *remote_path);

#endif
