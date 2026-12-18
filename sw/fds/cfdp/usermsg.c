/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * One walk over the Message to User TLVs of an accepted PDU. The first
 * matching consumer keeps the TLV. userop keeps directory listing and
 * proxy put, including an originating transaction id on that reply.
 * Every other reserved type is offered only to subscribers that asked
 * for reserved messages. An application value is raised for everyone.
 */

#include "usermsg.h"

#include <string.h>

static int content_type(const struct cfdp_tlv *tlv, uint8_t *type)
{
	if (tlv == NULL || tlv->type != CFDP_TLV_MESSAGE || tlv->len == 0 || tlv->value == NULL) {
		return -1;
	}
	if (tlv->len >= 5 && memcmp(tlv->value, "cfdp", 4) == 0) {
		*type = tlv->value[4];
		return 0;
	}
	*type = tlv->value[0];
	return 0;
}

static int is_reserved(uint8_t type)
{
	if (type <= 0x0bu) {
		return 1;
	}
	if (type == 0x10u || type == 0x11u || type == 0x20u || type == 0x21u) {
		return 1;
	}
	if (type == 0x30u || type == 0x31u || type == 0x38u || type == 0x39u) {
		return 1;
	}
	if (type >= 0x40u && type <= 0x46u) {
		return 1;
	}
	return 0;
}

static int pdu_has(const struct cfdp_pdu *pdu, uint8_t kind)
{
	size_t i;

	if (pdu == NULL) {
		return 0;
	}
	for (i = 0; i < pdu->tlv_count && i < CFDP_TLV_MAX; i++) {
		uint8_t type = 0;

		if (content_type(&pdu->tlv[i], &type) == 0 && type == kind) {
			return 1;
		}
	}
	return 0;
}

int cfdp_usermsg_classify(const struct cfdp_pdu *pdu, const struct cfdp_tlv *tlv)
{
	uint8_t type = 0;

	if (content_type(tlv, &type) != 0) {
		return CFDP_USERMSG_SKIP;
	}
	if (type == CFDP_MSG_PROXY_PUT || type == CFDP_MSG_DIR_REQUEST || type == CFDP_MSG_DIR_RESPONSE) {
		return CFDP_USERMSG_SKIP;
	}
	if (type == CFDP_MSG_ORIGIN &&
	    (pdu_has(pdu, CFDP_MSG_PROXY_PUT) || pdu_has(pdu, CFDP_MSG_DIR_REQUEST) ||
	     pdu_has(pdu, CFDP_MSG_DIR_RESPONSE) || pdu_has(pdu, 0x07u))) {
		return CFDP_USERMSG_SKIP;
	}
	if (is_reserved(type)) {
		return CFDP_USERMSG_RESERVED;
	}
	return CFDP_USERMSG_APPLICATION;
}

static const char *carrier_of(const struct cfdp_pdu *pdu)
{
	if (pdu->directive == CFDP_DIRECTIVE_EOF) {
		return CFDP_IND_CARRIER_EOF;
	}
	if (pdu->directive == CFDP_DIRECTIVE_FINISHED) {
		return CFDP_IND_CARRIER_FINISHED;
	}
	if (pdu->directive == CFDP_DIRECTIVE_METADATA) {
		return CFDP_IND_CARRIER_METADATA;
	}
	return CFDP_IND_CARRIER_NONE;
}

static int carrier_ok(const struct cfdp_pdu *pdu)
{
	if (pdu == NULL || pdu->header.pdu_type == CFDP_PDU_FILE_DATA) {
		return 0;
	}
	return pdu->directive == CFDP_DIRECTIVE_METADATA || pdu->directive == CFDP_DIRECTIVE_EOF ||
	       pdu->directive == CFDP_DIRECTIVE_FINISHED;
}

void cfdp_user_messages_init(struct cfdp_user_messages *box)
{
	if (box == NULL) {
		return;
	}
	memset(box, 0, sizeof(*box));
}

static int any_sub(const struct cfdp_user_messages *box)
{
	int i;

	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (box->sub[i].used) {
			return 1;
		}
	}
	return 0;
}

static int prefix_match(const struct cfdp_user_sub *sub, const uint8_t *octets, size_t len)
{
	if (sub->prefix_len == 0) {
		return 1;
	}
	if (octets == NULL || sub->prefix_len > len) {
		return 0;
	}
	return memcmp(octets, sub->prefix, sub->prefix_len) == 0;
}

static struct cfdp_user_msg *queue_at(struct cfdp_user_queue *q, unsigned logical)
{
	return &q->slot[(q->head + logical) % CFDP_IND_USER_RING];
}

static void push_msg(struct cfdp_user_queue *q, const struct cfdp_user_msg *msg, int *dropped)
{
	if (q->len == CFDP_IND_USER_RING) {
		q->head = (q->head + 1u) % CFDP_IND_USER_RING;
		q->len--;
		if (dropped != NULL) {
			*dropped = 1;
		}
	}
	*queue_at(q, q->len) = *msg;
	q->len++;
}

static void fill_msg(struct cfdp_user_msg *msg, const struct cfdp_indication_info *info, int reserved)
{
	memset(msg, 0, sizeof(*msg));
	msg->source = info->source;
	msg->sequence = info->sequence;
	msg->dest = info->dest;
	msg->direction = info->direction;
	msg->class = info->class;
	msg->reserved = reserved;
	if (info->carrier != NULL) {
		size_t n = strlen(info->carrier);

		if (n >= sizeof(msg->carrier)) {
			n = sizeof(msg->carrier) - 1u;
		}
		memcpy(msg->carrier, info->carrier, n);
	}
	if (info->octets != NULL && info->octets_len > 0) {
		size_t n = info->octets_len;

		if (n > CFDP_IND_OCTETS_MAX) {
			n = CFDP_IND_OCTETS_MAX;
		}
		memcpy(msg->octets, info->octets, n);
		msg->octets_len = n;
	}
}

static int keep_for_sub(const struct cfdp_user_sub *sub, const struct cfdp_user_msg *msg)
{
	if (!sub->used) {
		return 0;
	}
	if (msg->reserved && !sub->reserved) {
		return 0;
	}
	return prefix_match(sub, msg->octets, msg->octets_len);
}

int cfdp_user_sub_open(struct cfdp_user_messages *box, const uint8_t *prefix, size_t prefix_len, int reserved)
{
	struct cfdp_user_queue kept;
	unsigned i;
	int slot = -1;

	if (box == NULL || prefix_len > CFDP_IND_OCTETS_MAX || (prefix_len > 0 && prefix == NULL)) {
		return CFDP_USER_BAD;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (!box->sub[i].used) {
			slot = (int)i;
			break;
		}
	}
	if (slot < 0) {
		return CFDP_USER_FULL;
	}
	memset(&box->sub[slot], 0, sizeof(box->sub[slot]));
	box->sub[slot].used = 1;
	box->sub[slot].reserved = reserved ? 1 : 0;
	box->sub[slot].prefix_len = prefix_len;
	if (prefix_len > 0) {
		memcpy(box->sub[slot].prefix, prefix, prefix_len);
	}
	memset(&kept, 0, sizeof(kept));
	for (i = 0; i < box->ring.len; i++) {
		struct cfdp_user_msg *msg = queue_at(&box->ring, i);

		if (keep_for_sub(&box->sub[slot], msg)) {
			push_msg(&box->sub[slot].q, msg, NULL);
		} else {
			push_msg(&kept, msg, NULL);
		}
	}
	box->ring = kept;
	return slot;
}

void cfdp_user_sub_close(struct cfdp_user_messages *box, int sub)
{
	if (box == NULL || sub < 0 || sub >= CFDP_IND_SUBSCRIBERS) {
		return;
	}
	memset(&box->sub[sub], 0, sizeof(box->sub[sub]));
}

unsigned cfdp_user_subs_count(const struct cfdp_user_messages *box)
{
	unsigned n = 0;
	int i;

	if (box == NULL) {
		return 0;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (box->sub[i].used) {
			n++;
		}
	}
	return n;
}

uint64_t cfdp_user_messages_dropped(const struct cfdp_user_messages *box)
{
	return box == NULL ? 0 : box->dropped;
}

uint64_t cfdp_user_messages_take_note(struct cfdp_user_messages *box)
{
	uint64_t n;

	if (box == NULL || box->dropped <= box->noted) {
		return 0;
	}
	n = box->dropped - box->noted;
	box->noted = box->dropped;
	return n;
}

int cfdp_user_sub_pop(struct cfdp_user_messages *box, int sub, struct cfdp_user_msg *out)
{
	struct cfdp_user_queue *q;

	if (box == NULL || out == NULL || sub < 0 || sub >= CFDP_IND_SUBSCRIBERS || !box->sub[sub].used) {
		return -1;
	}
	q = &box->sub[sub].q;
	if (q->len == 0) {
		return 0;
	}
	*out = *queue_at(q, 0);
	q->head = (q->head + 1u) % CFDP_IND_USER_RING;
	q->len--;
	return 1;
}

static void offer_one(struct cfdp_user_messages *box, const struct cfdp_indication_info *info, int reserved)
{
	struct cfdp_user_msg msg;
	int i;

	if (box == NULL) {
		return;
	}
	fill_msg(&msg, info, reserved);
	if (!any_sub(box)) {
		int dropped = 0;

		if (reserved) {
			return;
		}
		push_msg(&box->ring, &msg, &dropped);
		if (dropped) {
			box->dropped++;
		}
		return;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (keep_for_sub(&box->sub[i], &msg)) {
			push_msg(&box->sub[i].q, &msg, NULL);
		}
	}
}

int cfdp_usermsg_dispatch(struct cfdp_indications *bus, struct cfdp_user_messages *box, const struct cfdp_pdu *pdu,
			  int direction, int class, const char *local_path, const char *remote_path)
{
	size_t i;
	int applications = 0;

	if (!carrier_ok(pdu)) {
		return 0;
	}
	for (i = 0; i < pdu->tlv_count && i < CFDP_TLV_MAX; i++) {
		struct cfdp_indication_info info;
		int kind = cfdp_usermsg_classify(pdu, &pdu->tlv[i]);

		if (kind == CFDP_USERMSG_SKIP) {
			continue;
		}
		memset(&info, 0, sizeof(info));
		info.type = CFDP_IND_MESSAGE_TO_USER;
		info.source = pdu->header.source;
		info.sequence = pdu->header.sequence;
		info.dest = pdu->header.dest;
		info.file_size = pdu->file_size;
		info.direction = direction;
		info.class = class;
		info.local_path = local_path;
		info.remote_path = remote_path;
		info.carrier = carrier_of(pdu);
		info.octets = pdu->tlv[i].value;
		info.octets_len = pdu->tlv[i].len;
		info.reserved = kind == CFDP_USERMSG_RESERVED;
		(void)cfdp_indicate(bus, &info);
		offer_one(box, &info, info.reserved);
		if (kind == CFDP_USERMSG_APPLICATION) {
			applications++;
		}
	}
	return applications;
}
