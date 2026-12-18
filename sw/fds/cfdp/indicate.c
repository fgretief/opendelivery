/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * In-process indication list for one CFDP entity. The machines call
 * cfdp_indicate at the end of the step that changed the event. Delivery
 * finishes before that step returns. No socket and no allocation.
 */

#include "indicate.h"

#include "pdu.h"

#include <string.h>

static void enqueue_monitors(struct cfdp_monitors *monitors, const struct cfdp_indication_info *info);

static const char *const indication_names[CFDP_IND_COUNT] = {
	[CFDP_IND_TRANSACTION] = "transaction",
	[CFDP_IND_METADATA_SENT] = "metadata-sent",
	[CFDP_IND_METADATA_RECV] = "metadata-recv",
	[CFDP_IND_FILE_SEGMENT_SENT] = "file-segment-sent",
	[CFDP_IND_FILE_SEGMENT_RECV] = "file-segment-recv",
	[CFDP_IND_EOF_SENT] = "eof-sent",
	[CFDP_IND_EOF_RECV] = "eof-recv",
	[CFDP_IND_TRANSACTION_FINISHED] = "transaction-finished",
	[CFDP_IND_SUSPENDED] = "suspended",
	[CFDP_IND_RESUMED] = "resumed",
	[CFDP_IND_FAULT] = "fault",
	[CFDP_IND_ABANDONED] = "abandoned",
	[CFDP_IND_REPORT] = "report",
	[CFDP_IND_ACK_TIMER] = "ack-timer",
	[CFDP_IND_NAK_TIMER] = "nak-timer",
	[CFDP_IND_INACTIVITY_TIMER] = "inactivity-timer",
	[CFDP_IND_MESSAGE_TO_USER] = "message-to-user",
};

static int info_ok(const struct cfdp_indication_info *info)
{
	if (info == NULL || info->type < 0 || info->type >= CFDP_IND_COUNT) {
		return 0;
	}
	if (info->octets_len > CFDP_IND_OCTETS_MAX) {
		return 0;
	}
	if (info->octets_len > 0 && info->octets == NULL) {
		return 0;
	}
	return 1;
}

static int find_sub(const struct cfdp_indications *bus,
		    void (*fn)(const struct cfdp_indication_info *info, void *user), void *user)
{
	int i;

	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (bus->sub[i].fn == fn && bus->sub[i].user == user) {
			return i;
		}
	}
	return -1;
}

void cfdp_indications_init(struct cfdp_indications *bus)
{
	if (bus == NULL) {
		return;
	}
	memset(bus, 0, sizeof(*bus));
}

int cfdp_indications_add(struct cfdp_indications *bus,
			 void (*fn)(const struct cfdp_indication_info *info, void *user), void *user)
{
	int i;

	if (bus == NULL || fn == NULL || find_sub(bus, fn, user) >= 0) {
		return -1;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (bus->sub[i].fn == NULL) {
			bus->sub[i].fn = fn;
			bus->sub[i].user = user;
			return 0;
		}
	}
	return -1;
}

int cfdp_indications_remove(struct cfdp_indications *bus,
			    void (*fn)(const struct cfdp_indication_info *info, void *user),
			    void *user)
{
	int slot;

	if (bus == NULL || fn == NULL) {
		return -1;
	}
	slot = find_sub(bus, fn, user);
	if (slot < 0) {
		return -1;
	}
	bus->sub[slot].fn = NULL;
	bus->sub[slot].user = NULL;
	return 0;
}

int cfdp_indications_set_copy(struct cfdp_indications *bus,
			      void (*fn)(const struct cfdp_indication_info *info, void *user),
			      void *user)
{
	if (bus == NULL) {
		return -1;
	}
	bus->copy = fn;
	bus->copy_user = user;
	return 0;
}

int cfdp_indicate(struct cfdp_indications *bus, const struct cfdp_indication_info *info)
{
	struct cfdp_ind_sub snap[CFDP_IND_SUBSCRIBERS];
	void (*copy)(const struct cfdp_indication_info *info, void *user);
	void *copy_user;
	int n = 0;
	int i;

	if (bus == NULL) {
		return 0;
	}
	if (!info_ok(info)) {
		return -1;
	}
	if (bus->raising) {
		return -1;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (bus->sub[i].fn == NULL) {
			continue;
		}
		snap[n] = bus->sub[i];
		n++;
	}
	copy = bus->copy;
	copy_user = bus->copy_user;
	if (n == 0 && copy == NULL && bus->monitors == NULL) {
		return 0;
	}
	bus->raising = 1;
	for (i = 0; i < n; i++) {
		snap[i].fn(info, snap[i].user);
	}
	enqueue_monitors(bus->monitors, info);
	if (copy != NULL) {
		copy(info, copy_user);
	}
	bus->raising = 0;
	return 0;
}

void cfdp_raise(struct cfdp_indications *bus, int type, uint64_t source, uint64_t sequence, uint64_t dest,
		uint64_t offset, uint64_t file_size, int condition, int success, int direction, int class,
		const char *local_path, const char *remote_path, const char *carrier)
{
	struct cfdp_indication_info info;

	if (bus == NULL) {
		return;
	}
	memset(&info, 0, sizeof(info));
	info.type = type;
	info.source = source;
	info.sequence = sequence;
	info.dest = dest;
	info.offset = offset;
	info.file_size = file_size;
	info.condition = condition;
	info.success = success;
	info.direction = direction;
	info.class = class;
	info.local_path = local_path;
	info.remote_path = remote_path;
	info.carrier = carrier != NULL ? carrier : "";
	(void)cfdp_indicate(bus, &info);
}

const char *cfdp_indication_name(int type)
{
	if (type < 0 || type >= CFDP_IND_COUNT) {
		return NULL;
	}
	return indication_names[type];
}

int cfdp_indication_parse(const char *name)
{
	int type;

	if (name == NULL || name[0] == '\0') {
		return -1;
	}
	for (type = 0; type < CFDP_IND_COUNT; type++) {
		if (strcmp(name, indication_names[type]) == 0) {
			return type;
		}
	}
	return -1;
}

int cfdp_indication_is_default(int type)
{
	switch (type) {
	case CFDP_IND_TRANSACTION:
	case CFDP_IND_METADATA_SENT:
	case CFDP_IND_METADATA_RECV:
	case CFDP_IND_EOF_SENT:
	case CFDP_IND_EOF_RECV:
	case CFDP_IND_TRANSACTION_FINISHED:
	case CFDP_IND_FAULT:
		return 1;
	default:
		return 0;
	}
}

int cfdp_indication_drop_class(int type)
{
	if (type < 0 || type >= CFDP_IND_COUNT) {
		return -1;
	}
	switch (type) {
	case CFDP_IND_FILE_SEGMENT_SENT:
	case CFDP_IND_FILE_SEGMENT_RECV:
		return CFDP_IND_DROP_SEGMENT;
	case CFDP_IND_ACK_TIMER:
	case CFDP_IND_NAK_TIMER:
	case CFDP_IND_INACTIVITY_TIMER:
		return CFDP_IND_DROP_TIMER;
	default:
		return CFDP_IND_DROP_KEEP;
	}
}

const char *cfdp_indication_direction_name(int direction)
{
	if (direction == CFDP_IND_TO_PEER) {
		return "send";
	}
	if (direction == CFDP_IND_TO_US) {
		return "receive";
	}
	return "";
}

const char *cfdp_condition_name(int condition)
{
	switch (condition) {
	case CFDP_COND_NO_ERROR:
		return "no-error";
	case CFDP_COND_ACK_LIMIT:
		return "ack-limit";
	case CFDP_COND_CHECKSUM:
		return "checksum";
	case CFDP_COND_FILESIZE:
		return "filesize";
	case CFDP_COND_NAK_LIMIT:
		return "nak-limit";
	case CFDP_COND_INACTIVITY:
		return "inactivity";
	case CFDP_COND_CANCEL:
		return "cancel";
	default:
		return "unknown";
	}
}

void cfdp_indications_attach_monitors(struct cfdp_indications *bus, struct cfdp_monitors *monitors)
{
	if (bus == NULL) {
		return;
	}
	bus->monitors = monitors;
}

unsigned cfdp_indications_count(const struct cfdp_indications *bus)
{
	unsigned n = 0;
	int i;

	if (bus == NULL) {
		return 0;
	}
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		if (bus->sub[i].fn != NULL) {
			n++;
		}
	}
	return n;
}

void cfdp_monitors_init(struct cfdp_monitors *monitors)
{
	if (monitors == NULL) {
		return;
	}
	memset(monitors, 0, sizeof(*monitors));
}

static void copy_text(char *dst, size_t cap, const char *src)
{
	size_t n = 0;

	if (cap == 0) {
		return;
	}
	if (src != NULL) {
		n = strlen(src);
		if (n >= cap) {
			n = cap - 1;
		}
		memcpy(dst, src, n);
	}
	dst[n] = '\0';
}

static void copy_event(struct cfdp_ind_event *dst, const struct cfdp_indication_info *info)
{
	memset(dst, 0, sizeof(*dst));
	dst->type = info->type;
	dst->source = info->source;
	dst->sequence = info->sequence;
	dst->dest = info->dest;
	dst->offset = info->offset;
	dst->file_size = info->file_size;
	dst->condition = info->condition;
	dst->success = info->success;
	dst->direction = info->direction;
	dst->class = info->class;
	copy_text(dst->local_path, sizeof(dst->local_path), info->local_path);
	copy_text(dst->remote_path, sizeof(dst->remote_path), info->remote_path);
	copy_text(dst->carrier, sizeof(dst->carrier), info->carrier);
	if (info->octets != NULL && info->octets_len > 0) {
		memcpy(dst->octets, info->octets, info->octets_len);
		dst->octets_len = info->octets_len;
	}
	dst->reserved = info->reserved;
}

static struct cfdp_ind_event *queue_at(struct cfdp_monitor *slot, unsigned logical)
{
	return &slot->q[(slot->head + logical) % CFDP_IND_QUEUE];
}

static void note_drop(struct cfdp_monitors *monitors, struct cfdp_monitor *slot)
{
	monitors->indications_dropped++;
	if (!slot->overflow_latched) {
		slot->note_overflow = 1;
		slot->overflow_latched = 1;
	}
}

static void note_empty(struct cfdp_monitor *slot)
{
	if (slot->len == 0 && slot->overflow_latched) {
		slot->note_drained = 1;
		slot->overflow_latched = 0;
	}
}

static void pop_front(struct cfdp_monitor *slot)
{
	slot->head = (slot->head + 1u) % CFDP_IND_QUEUE;
	slot->len--;
	note_empty(slot);
}

static void remove_logical(struct cfdp_monitor *slot, unsigned logical)
{
	unsigned i;

	for (i = logical; i + 1u < slot->len; i++) {
		*queue_at(slot, i) = *queue_at(slot, i + 1u);
	}
	slot->len--;
	note_empty(slot);
}

static void push_event(struct cfdp_monitor *slot, const struct cfdp_indication_info *info)
{
	struct cfdp_ind_event *dst;

	dst = queue_at(slot, slot->len);
	copy_event(dst, info);
	slot->len++;
}

/* Oldest queued event of this drop class, or -1. */
static int find_class(struct cfdp_monitor *slot, int drop)
{
	unsigned i;

	for (i = 0; i < slot->len; i++) {
		if (cfdp_indication_drop_class(queue_at(slot, i)->type) == drop) {
			return (int)i;
		}
	}
	return -1;
}

static void offer_event(struct cfdp_monitors *monitors, struct cfdp_monitor *slot,
			const struct cfdp_indication_info *info)
{
	int incoming;
	int victim;

	if (slot->len < CFDP_IND_QUEUE) {
		push_event(slot, info);
		return;
	}
	incoming = cfdp_indication_drop_class(info->type);
	if (incoming == CFDP_IND_DROP_SEGMENT) {
		note_drop(monitors, slot);
		return;
	}
	if (incoming == CFDP_IND_DROP_TIMER) {
		victim = find_class(slot, CFDP_IND_DROP_SEGMENT);
		if (victim < 0) {
			note_drop(monitors, slot);
			return;
		}
		remove_logical(slot, (unsigned)victim);
		note_drop(monitors, slot);
		push_event(slot, info);
		return;
	}
	victim = find_class(slot, CFDP_IND_DROP_SEGMENT);
	if (victim < 0) {
		victim = find_class(slot, CFDP_IND_DROP_TIMER);
	}
	if (victim < 0) {
		pop_front(slot);
	} else {
		remove_logical(slot, (unsigned)victim);
	}
	note_drop(monitors, slot);
	push_event(slot, info);
}

static void enqueue_monitors(struct cfdp_monitors *monitors, const struct cfdp_indication_info *info)
{
	int i;

	if (monitors == NULL || info->type < 0 || info->type >= CFDP_IND_COUNT) {
		return;
	}
	for (i = 0; i < CFDP_IND_MONITORS; i++) {
		struct cfdp_monitor *slot = &monitors->slot[i];

		if (!slot->used || (slot->mask & (1u << info->type)) == 0) {
			continue;
		}
		if (info->reserved && !slot->reserved) {
			continue;
		}
		offer_event(monitors, slot, info);
	}
}

void cfdp_monitor_set_reserved(struct cfdp_monitors *monitors, int monitor, int reserved)
{
	if (monitors == NULL || monitor < 0 || monitor >= CFDP_IND_MONITORS || !monitors->slot[monitor].used) {
		return;
	}
	monitors->slot[monitor].reserved = reserved ? 1 : 0;
}

int cfdp_monitor_open(struct cfdp_monitors *monitors, const char *const *types, size_t ntypes)
{
	int slot = -1;
	int i;
	uint32_t mask = 0;

	if (monitors == NULL) {
		return CFDP_MONITOR_FULL;
	}
	for (i = 0; i < CFDP_IND_MONITORS; i++) {
		if (!monitors->slot[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		return CFDP_MONITOR_FULL;
	}
	if (types == NULL || ntypes == 0) {
		for (i = 0; i < CFDP_IND_COUNT; i++) {
			if (cfdp_indication_is_default(i)) {
				mask |= (1u << i);
			}
		}
	} else {
		size_t n;

		for (n = 0; n < ntypes; n++) {
			int type = cfdp_indication_parse(types[n]);

			if (type < 0) {
				return CFDP_MONITOR_BAD_TYPE;
			}
			mask |= (1u << type);
		}
	}
	memset(&monitors->slot[slot], 0, sizeof(monitors->slot[slot]));
	monitors->slot[slot].used = 1;
	monitors->slot[slot].mask = mask;
	return slot;
}

void cfdp_monitor_close(struct cfdp_monitors *monitors, int monitor)
{
	if (monitors == NULL || monitor < 0 || monitor >= CFDP_IND_MONITORS) {
		return;
	}
	memset(&monitors->slot[monitor], 0, sizeof(monitors->slot[monitor]));
}

unsigned cfdp_monitors_count(const struct cfdp_monitors *monitors)
{
	unsigned n = 0;
	int i;

	if (monitors == NULL) {
		return 0;
	}
	for (i = 0; i < CFDP_IND_MONITORS; i++) {
		if (monitors->slot[i].used) {
			n++;
		}
	}
	return n;
}

uint64_t cfdp_monitors_dropped(const struct cfdp_monitors *monitors)
{
	if (monitors == NULL) {
		return 0;
	}
	return monitors->indications_dropped;
}

int cfdp_monitor_pop(struct cfdp_monitors *monitors, int monitor, struct cfdp_ind_event *out)
{
	struct cfdp_monitor *slot;

	if (monitors == NULL || out == NULL || monitor < 0 || monitor >= CFDP_IND_MONITORS) {
		return -1;
	}
	slot = &monitors->slot[monitor];
	if (!slot->used) {
		return -1;
	}
	if (slot->len == 0) {
		return 0;
	}
	*out = *queue_at(slot, 0);
	pop_front(slot);
	return 1;
}

int cfdp_monitor_take_note(struct cfdp_monitors *monitors, int monitor, int *overflow, int *drained)
{
	struct cfdp_monitor *slot;

	if (monitors == NULL || overflow == NULL || drained == NULL || monitor < 0 ||
	    monitor >= CFDP_IND_MONITORS || !monitors->slot[monitor].used) {
		return -1;
	}
	slot = &monitors->slot[monitor];
	*overflow = slot->note_overflow;
	*drained = slot->note_drained;
	slot->note_overflow = 0;
	slot->note_drained = 0;
	return 0;
}
