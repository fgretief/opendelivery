/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Indication list with no socket and no daemon. Two subscribers see one
 * raise. A raise with nobody registered returns. A second entity does
 * not see the first entity's list.
 */

#include <stdio.h>
#include <string.h>

#include "cfdp/indicate.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

struct seen {
	const struct cfdp_indication_info *info;
	int calls;
	int type;
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
	uint64_t offset;
	uint64_t file_size;
	int condition;
	int success;
	int direction;
	int class;
	const char *local_path;
	const char *remote_path;
	const char *carrier;
	const uint8_t *octets;
	size_t octets_len;
	void *user_echo;
};

static void on_seen(const struct cfdp_indication_info *info, void *user)
{
	struct seen *s = user;

	s->calls++;
	s->info = info;
	s->type = info->type;
	s->source = info->source;
	s->sequence = info->sequence;
	s->dest = info->dest;
	s->offset = info->offset;
	s->file_size = info->file_size;
	s->condition = info->condition;
	s->success = info->success;
	s->direction = info->direction;
	s->class = info->class;
	s->local_path = info->local_path;
	s->remote_path = info->remote_path;
	s->carrier = info->carrier;
	s->octets = info->octets;
	s->octets_len = info->octets_len;
	s->user_echo = user;
}

static void fill_info(struct cfdp_indication_info *info, const uint8_t *octets, size_t octets_len)
{
	memset(info, 0, sizeof(*info));
	info->type = CFDP_IND_EOF_SENT;
	info->source = 11;
	info->sequence = 22;
	info->dest = 33;
	info->offset = 44;
	info->file_size = 55;
	info->condition = 0;
	info->success = 0;
	info->direction = CFDP_IND_TO_PEER;
	info->class = 2;
	info->local_path = "downlink/image.bin";
	info->remote_path = "image.bin";
	info->carrier = CFDP_IND_CARRIER_EOF;
	info->octets = octets;
	info->octets_len = octets_len;
}

static void expect_same(const struct seen *s, const struct cfdp_indication_info *info, const char *who)
{
	char msg[80];

	snprintf(msg, sizeof(msg), "%s saw the caller's info", who);
	expect(s->calls == 1 && s->info == info, msg);
	snprintf(msg, sizeof(msg), "%s saw the transaction fields", who);
	expect(s->type == info->type && s->source == info->source && s->sequence == info->sequence &&
		       s->dest == info->dest && s->offset == info->offset && s->file_size == info->file_size,
	       msg);
	snprintf(msg, sizeof(msg), "%s saw the paths and octets", who);
	expect(s->condition == info->condition && s->success == info->success &&
		       s->direction == info->direction && s->class == info->class &&
		       s->local_path == info->local_path && s->remote_path == info->remote_path &&
		       s->carrier == info->carrier && s->octets == info->octets &&
		       s->octets_len == info->octets_len,
	       msg);
}

static void test_two_subscribers(void)
{
	struct cfdp_indications bus;
	struct cfdp_indication_info info;
	struct seen a;
	struct seen b;
	uint8_t octets[4] = {0x0a, 0x01, 0x02, 0x03};

	cfdp_indications_init(&bus);
	memset(&a, 0, sizeof(a));
	memset(&b, 0, sizeof(b));
	fill_info(&info, octets, sizeof(octets));
	expect(cfdp_indications_add(&bus, on_seen, &a) == 0, "first subscriber");
	expect(cfdp_indications_add(&bus, on_seen, &b) == 0, "second subscriber");
	expect(cfdp_indicate(&bus, &info) == 0, "raise with two subscribers");
	expect_same(&a, &info, "first");
	expect_same(&b, &info, "second");
	expect(a.info == b.info, "both saw the same info");
	expect(a.user_echo == &a && b.user_echo == &b, "each subscriber got its own user pointer");
	expect(a.octets == octets && memcmp(a.octets, octets, sizeof(octets)) == 0,
	       "octets alias the caller's buffer");
}

static void test_nobody(void)
{
	struct cfdp_indications bus;
	struct cfdp_indication_info info;
	struct seen a;

	memset(&bus, 0, sizeof(bus));
	memset(&a, 0, sizeof(a));
	fill_info(&info, NULL, 0);
	expect(cfdp_indicate(NULL, &info) == 0, "null bus returns");
	expect(cfdp_indicate(&bus, &info) == 0, "empty bus returns");
	expect(cfdp_indications_add(&bus, on_seen, &a) == 0, "add after empty raise");
	expect(cfdp_indications_remove(&bus, on_seen, &a) == 0, "remove the only subscriber");
	expect(cfdp_indicate(&bus, &info) == 0, "raise after the last remove");
	expect(a.calls == 0, "removed subscriber was not called");
	expect(cfdp_indications_remove(&bus, on_seen, &a) == -1, "second remove fails");
}

static void on_count(const struct cfdp_indication_info *info, void *user)
{
	int *n = user;

	(void)info;
	(*n)++;
}

static void test_cap_and_isolation(void)
{
	struct cfdp_indications bus;
	struct cfdp_indications other;
	struct cfdp_indication_info info;
	int hits[CFDP_IND_SUBSCRIBERS];
	int extra = 0;
	int other_hits = 0;
	int i;

	cfdp_indications_init(&bus);
	cfdp_indications_init(&other);
	fill_info(&info, NULL, 0);
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		hits[i] = 0;
		expect(cfdp_indications_add(&bus, on_count, &hits[i]) == 0, "fill the list");
	}
	expect(cfdp_indications_add(&bus, on_count, &extra) == -1, "ninth subscriber is refused");
	expect(cfdp_indications_add(&bus, on_count, &hits[0]) == -1, "duplicate pair is refused");
	expect(cfdp_indications_add(NULL, on_count, &extra) == -1, "null bus add fails");
	expect(cfdp_indications_add(&bus, NULL, &extra) == -1, "null function is refused");
	expect(cfdp_indicate(&bus, &info) == 0, "raise to a full list");
	for (i = 0; i < CFDP_IND_SUBSCRIBERS; i++) {
		expect(hits[i] == 1, "each of the eight was called once");
	}
	expect(extra == 0, "refused subscriber was not called");
	expect(cfdp_indications_remove(&bus, on_count, &hits[3]) == 0, "remove one of eight");
	expect(cfdp_indicate(&bus, &info) == 0, "raise after one removal");
	expect(hits[3] == 1, "removed slot stayed quiet");
	expect(hits[0] == 2 && hits[7] == 2, "the other slots were called again");
	expect(cfdp_indications_add(&other, on_count, &other_hits) == 0, "other entity");
	expect(cfdp_indicate(&bus, &info) == 0, "raise on the first entity");
	expect(other_hits == 0, "the other entity did not see the raise");
	expect(cfdp_indicate(&other, &info) == 0, "raise on the other entity");
	expect(other_hits == 1, "the other entity sees only its own list");
}

struct order {
	int *step;
	int mine;
};

static void on_order(const struct cfdp_indication_info *info, void *user)
{
	struct order *o = user;

	(void)info;
	o->mine = ++(*o->step);
}

static int g_step;
static struct cfdp_indications *g_bus;
static int g_added;

static void on_mutate(const struct cfdp_indication_info *info, void *user)
{
	int *calls = user;

	(void)info;
	(*calls)++;
	if (*calls == 1) {
		expect(cfdp_indications_add(g_bus, on_count, &g_added) == 0, "add during raise");
		expect(cfdp_indications_remove(g_bus, on_mutate, calls) == 0, "remove self during raise");
	}
}

static void test_snapshot(void)
{
	struct cfdp_indications bus;
	struct cfdp_indication_info info;
	struct order first;
	struct order second;
	int step = 0;
	int mutator = 0;

	cfdp_indications_init(&bus);
	fill_info(&info, NULL, 0);
	first.step = &step;
	second.step = &step;
	first.mine = 0;
	second.mine = 0;
	expect(cfdp_indications_add(&bus, on_order, &first) == 0, "order first");
	expect(cfdp_indications_add(&bus, on_order, &second) == 0, "order second");
	expect(cfdp_indicate(&bus, &info) == 0, "ordered raise");
	expect(first.mine == 1 && second.mine == 2, "registration order is delivery order");

	cfdp_indications_init(&bus);
	g_bus = &bus;
	g_added = 0;
	expect(cfdp_indications_add(&bus, on_mutate, &mutator) == 0, "mutator");
	expect(cfdp_indications_add(&bus, on_order, &second) == 0, "later subscriber");
	step = 0;
	second.mine = 0;
	expect(cfdp_indicate(&bus, &info) == 0, "raise while a subscriber edits the list");
	expect(mutator == 1 && second.mine == 1, "snapshot still delivered the later subscriber");
	expect(g_added == 0, "a subscriber added during the raise waits for the next one");
	expect(cfdp_indicate(&bus, &info) == 0, "next raise");
	expect(mutator == 1, "a subscriber that removed itself stayed removed");
	expect(g_added == 1 && second.mine == 2, "the next raise sees the edited list");
}

struct nested {
	struct cfdp_indications *bus;
	int calls;
	int nested_rc;
	int fault_calls;
};

static void on_nested(const struct cfdp_indication_info *info, void *user)
{
	struct nested *n = user;
	struct cfdp_indication_info inner;

	if (info->type == CFDP_IND_FAULT) {
		n->fault_calls++;
		return;
	}
	n->calls++;
	memset(&inner, 0, sizeof(inner));
	inner.type = CFDP_IND_FAULT;
	n->nested_rc = cfdp_indicate(n->bus, &inner);
}

static void on_copy(const struct cfdp_indication_info *info, void *user)
{
	int *step = user;

	(void)info;
	*step = ++g_step;
}

static void on_before_copy(const struct cfdp_indication_info *info, void *user)
{
	int *step = user;

	(void)info;
	*step = ++g_step;
}

static void test_reentry_and_copy(void)
{
	struct cfdp_indications bus;
	struct cfdp_indication_info info;
	struct nested first;
	struct nested second;
	int sub_step = 0;
	int copy_step = 0;

	cfdp_indications_init(&bus);
	fill_info(&info, NULL, 0);
	info.type = CFDP_IND_TRANSACTION;
	first.bus = &bus;
	second.bus = &bus;
	first.calls = 0;
	second.calls = 0;
	first.nested_rc = 0;
	second.nested_rc = 0;
	first.fault_calls = 0;
	second.fault_calls = 0;
	expect(cfdp_indications_add(&bus, on_nested, &first) == 0, "reentry first");
	expect(cfdp_indications_add(&bus, on_nested, &second) == 0, "reentry second");
	expect(cfdp_indicate(&bus, &info) == 0, "outer raise");
	expect(first.nested_rc == -1 && second.nested_rc == -1, "a nested raise is refused");
	expect(first.calls == 1 && second.calls == 1, "the outer raise still reached both");
	expect(first.fault_calls == 0 && second.fault_calls == 0, "the nested event was not delivered");

	cfdp_indications_init(&bus);
	g_step = 0;
	expect(cfdp_indications_add(&bus, on_before_copy, &sub_step) == 0, "subscriber before copy");
	expect(cfdp_indications_set_copy(NULL, on_copy, &copy_step) == -1, "null copy hook");
	expect(cfdp_indications_set_copy(&bus, on_copy, &copy_step) == 0, "copy hook");
	expect(cfdp_indicate(&bus, &info) == 0, "raise with a copy hook");
	expect(sub_step == 1 && copy_step == 2, "the copy runs after the subscribers");
	expect(cfdp_indications_set_copy(&bus, NULL, NULL) == 0, "clear the copy hook");
	g_step = 0;
	sub_step = 0;
	copy_step = 0;
	expect(cfdp_indicate(&bus, &info) == 0, "raise after the copy hook is cleared");
	expect(sub_step == 1 && copy_step == 0, "a cleared copy hook is not called");
}

static void test_reject(void)
{
	struct cfdp_indications bus;
	struct cfdp_indication_info info;
	struct seen a;
	uint8_t octets[CFDP_IND_OCTETS_MAX];

	cfdp_indications_init(&bus);
	memset(&a, 0, sizeof(a));
	memset(octets, 0x5a, sizeof(octets));
	expect(cfdp_indications_add(&bus, on_seen, &a) == 0, "reject subscriber");
	expect(cfdp_indicate(&bus, NULL) == -1, "null info is refused");
	fill_info(&info, NULL, 0);
	info.type = CFDP_IND_COUNT;
	expect(cfdp_indicate(&bus, &info) == -1, "type past the enum is refused");
	info.type = -1;
	expect(cfdp_indicate(&bus, &info) == -1, "negative type is refused");
	fill_info(&info, NULL, 1);
	expect(cfdp_indicate(&bus, &info) == -1, "octets length without a buffer is refused");
	fill_info(&info, octets, CFDP_IND_OCTETS_MAX + 1);
	expect(cfdp_indicate(&bus, &info) == -1, "octets longer than 255 are refused");
	expect(a.calls == 0, "a refused raise called nobody");
	fill_info(&info, octets, CFDP_IND_OCTETS_MAX);
	info.type = CFDP_IND_MESSAGE_TO_USER;
	expect(cfdp_indicate(&bus, &info) == 0, "255 octets are delivered");
	expect(a.calls == 1 && a.octets_len == CFDP_IND_OCTETS_MAX && a.octets == octets,
	       "the full message was visible");
}

static void test_names_and_classes(void)
{
	static const int defaults[] = {
		CFDP_IND_TRANSACTION,     CFDP_IND_METADATA_SENT, CFDP_IND_METADATA_RECV,
		CFDP_IND_EOF_SENT,        CFDP_IND_EOF_RECV,      CFDP_IND_TRANSACTION_FINISHED,
		CFDP_IND_FAULT,
	};
	int type;
	int i;
	int found;

	expect(cfdp_indication_name(-1) == NULL, "negative type has no name");
	expect(cfdp_indication_name(CFDP_IND_COUNT) == NULL, "count is not an indication");
	expect(cfdp_indication_parse(NULL) == -1, "null name");
	expect(cfdp_indication_parse("") == -1, "empty name");
	expect(cfdp_indication_parse("EOF-Sent") == -1, "display spelling is not the wire name");
	for (type = 0; type < CFDP_IND_COUNT; type++) {
		const char *name = cfdp_indication_name(type);

		expect(name != NULL && name[0] != '\0', "every indication has a name");
		expect(cfdp_indication_parse(name) == type, "name round trip");
		expect(cfdp_indication_drop_class(type) >= 0, "every indication has a drop class");
	}
	expect(strcmp(cfdp_indication_name(CFDP_IND_EOF_SENT), "eof-sent") == 0, "eof-sent spelling");
	expect(strcmp(cfdp_indication_name(CFDP_IND_MESSAGE_TO_USER), "message-to-user") == 0,
	       "message-to-user spelling");
	expect(cfdp_indication_drop_class(CFDP_IND_FILE_SEGMENT_SENT) == CFDP_IND_DROP_SEGMENT &&
		       cfdp_indication_drop_class(CFDP_IND_FILE_SEGMENT_RECV) == CFDP_IND_DROP_SEGMENT,
	       "segments drop first");
	expect(cfdp_indication_drop_class(CFDP_IND_ACK_TIMER) == CFDP_IND_DROP_TIMER &&
		       cfdp_indication_drop_class(CFDP_IND_NAK_TIMER) == CFDP_IND_DROP_TIMER &&
		       cfdp_indication_drop_class(CFDP_IND_INACTIVITY_TIMER) == CFDP_IND_DROP_TIMER,
	       "timers drop after segments");
	expect(cfdp_indication_drop_class(CFDP_IND_TRANSACTION) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_EOF_SENT) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_EOF_RECV) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_FAULT) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_TRANSACTION_FINISHED) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_METADATA_SENT) == CFDP_IND_DROP_KEEP &&
		       cfdp_indication_drop_class(CFDP_IND_MESSAGE_TO_USER) == CFDP_IND_DROP_KEEP,
	       "transaction, eof, fault, and finished are kept");
	expect(cfdp_indication_drop_class(-1) == -1 && cfdp_indication_drop_class(CFDP_IND_COUNT) == -1,
	       "a bad type has no drop class");
	for (type = 0; type < CFDP_IND_COUNT; type++) {
		found = 0;
		for (i = 0; i < (int)(sizeof(defaults) / sizeof(defaults[0])); i++) {
			if (defaults[i] == type) {
				found = 1;
			}
		}
		expect(cfdp_indication_is_default(type) == found, "default monitor set");
	}
	expect(!cfdp_indication_is_default(CFDP_IND_FILE_SEGMENT_SENT), "segments are not the default");
	expect(!cfdp_indication_is_default(CFDP_IND_ACK_TIMER), "timers are not the default");
	expect(!cfdp_indication_is_default(CFDP_IND_MESSAGE_TO_USER), "user messages are not the default");
	expect(!cfdp_indication_is_default(CFDP_IND_SUSPENDED), "unimplemented procedures are not the default");
}

static struct cfdp_monitors monitors;

static void raise_type(struct cfdp_indications *bus, int type)
{
	struct cfdp_indication_info info;

	memset(&info, 0, sizeof(info));
	info.type = type;
	info.direction = CFDP_IND_TO_PEER;
	info.class = 1;
	info.local_path = "downlink/image.bin";
	info.remote_path = "image.bin";
	info.carrier = CFDP_IND_CARRIER_NONE;
	expect(cfdp_indicate(bus, &info) == 0, "queued raise");
}

static void test_monitors(void)
{
	struct cfdp_indications bus;
	struct cfdp_ind_event ev;
	const char *segment = "file-segment-sent";
	const char *both[] = {"file-segment-sent", "transaction-finished"};
	const char *kept[] = {"transaction", "file-segment-sent"};
	int slots[CFDP_IND_MONITORS];
	int extra;
	int i;
	int overflow = 0;
	int drained = 0;
	int finished = 0;
	int segments = 0;

	cfdp_monitors_init(&monitors);
	cfdp_indications_init(&bus);
	cfdp_indications_attach_monitors(&bus, &monitors);
	expect(cfdp_monitor_open(&monitors, NULL, 0) == 0, "default monitor");
	raise_type(&bus, CFDP_IND_FILE_SEGMENT_SENT);
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 0, "default monitor skips segments");
	raise_type(&bus, CFDP_IND_TRANSACTION);
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 1, "default monitor keeps transaction");
	expect(ev.type == CFDP_IND_TRANSACTION && strcmp(ev.local_path, "downlink/image.bin") == 0 &&
		       strcmp(ev.remote_path, "image.bin") == 0,
	       "queued event copies the paths");
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 0, "one transaction was queued");
	cfdp_monitor_close(&monitors, 0);

	expect(cfdp_monitor_open(&monitors, &segment, 1) == 0, "segment monitor");
	raise_type(&bus, CFDP_IND_TRANSACTION);
	raise_type(&bus, CFDP_IND_FILE_SEGMENT_SENT);
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 1 && ev.type == CFDP_IND_FILE_SEGMENT_SENT,
	       "a listed segment is delivered");
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 0, "an unlisted transaction is not delivered");
	cfdp_monitor_close(&monitors, 0);

	expect(cfdp_monitor_open(&monitors, both, 2) == 0, "segment and finished monitor");
	for (i = 0; i < CFDP_IND_QUEUE; i++) {
		raise_type(&bus, CFDP_IND_FILE_SEGMENT_SENT);
	}
	raise_type(&bus, CFDP_IND_TRANSACTION_FINISHED);
	expect(cfdp_monitors_dropped(&monitors) == 1, "one segment was dropped to keep finished");
	expect(cfdp_monitor_take_note(&monitors, 0, &overflow, &drained) == 0 && overflow == 1 && drained == 0,
	       "the overflow is noted before the queue drains");
	for (i = 0; i < CFDP_IND_QUEUE; i++) {
		expect(cfdp_monitor_pop(&monitors, 0, &ev) == 1, "full queue still pops");
		if (ev.type == CFDP_IND_FILE_SEGMENT_SENT) {
			segments++;
		}
		if (ev.type == CFDP_IND_TRANSACTION_FINISHED) {
			finished++;
			expect(i == CFDP_IND_QUEUE - 1, "finished is kept behind the remaining segments");
		}
	}
	expect(segments == CFDP_IND_QUEUE - 1 && finished == 1, "the dropped event was a segment");
	expect(cfdp_monitor_pop(&monitors, 0, &ev) == 0, "the queue is empty");
	expect(cfdp_monitor_take_note(&monitors, 0, &overflow, &drained) == 0 && overflow == 0 && drained == 1,
	       "the drain is noted once the queue is empty");
	cfdp_monitor_close(&monitors, 0);

	expect(cfdp_monitor_open(&monitors, kept, 2) == 0, "keeper monitor");
	for (i = 0; i < CFDP_IND_QUEUE; i++) {
		raise_type(&bus, CFDP_IND_TRANSACTION);
	}
	raise_type(&bus, CFDP_IND_FILE_SEGMENT_SENT);
	expect(cfdp_monitors_dropped(&monitors) == 2, "a segment does not evict a transaction");
	cfdp_monitor_close(&monitors, 0);

	cfdp_monitors_init(&monitors);
	cfdp_indications_attach_monitors(&bus, &monitors);
	expect(cfdp_monitor_open(&monitors, (const char *const[]){"nope"}, 1) == CFDP_MONITOR_BAD_TYPE,
	       "unknown type is refused");
	expect(cfdp_monitors_count(&monitors) == 0, "a refused type takes no slot");
	for (i = 0; i < CFDP_IND_MONITORS; i++) {
		slots[i] = cfdp_monitor_open(&monitors, NULL, 0);
		expect(slots[i] == i, "monitors fill in order");
	}
	extra = cfdp_monitor_open(&monitors, NULL, 0);
	expect(extra == CFDP_MONITOR_FULL, "the ninth monitor is refused");
	expect(cfdp_monitors_count(&monitors) == CFDP_IND_MONITORS, "eight monitors stay open");
	cfdp_monitor_close(&monitors, 3);
	expect(cfdp_monitor_open(&monitors, NULL, 0) == 3, "a closed slot is reused");
}

int main(void)
{
	test_two_subscribers();
	test_nobody();
	test_cap_and_isolation();
	test_snapshot();
	test_reentry_and_copy();
	test_reject();
	test_names_and_classes();
	test_monitors();
	if (failures != 0) {
		fprintf(stderr, "%d indication checks failed\n", failures);
		return 1;
	}
	printf("cfdp indication tests passed\n");
	return 0;
}
