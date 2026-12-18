/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * CFDP user indications (CCSDS 727.0-B-5 section 3). One list is embedded
 * on the entity. Subscribers are not the sender or the receiver. A raise
 * with no subscribers returns and does not change the caller's step result.
 */

#ifndef CFDP_INDICATE_H
#define CFDP_INDICATE_H

#include <stddef.h>
#include <stdint.h>

/* In-process watchers on one entity. Varlink monitors are a separate cap. */
#define CFDP_IND_SUBSCRIBERS 8
#define CFDP_IND_MONITORS    8
#define CFDP_IND_QUEUE       64
#define CFDP_IND_USER_RING   32
#define CFDP_IND_OCTETS_MAX  255u
#define CFDP_IND_PATH        256u

enum cfdp_indication {
	CFDP_IND_TRANSACTION = 0,
	CFDP_IND_METADATA_SENT,
	CFDP_IND_METADATA_RECV,
	CFDP_IND_FILE_SEGMENT_SENT,
	CFDP_IND_FILE_SEGMENT_RECV,
	CFDP_IND_EOF_SENT,
	CFDP_IND_EOF_RECV,
	CFDP_IND_TRANSACTION_FINISHED,
	CFDP_IND_SUSPENDED,
	CFDP_IND_RESUMED,
	CFDP_IND_FAULT,
	CFDP_IND_ABANDONED,
	CFDP_IND_REPORT,
	CFDP_IND_ACK_TIMER,
	CFDP_IND_NAK_TIMER,
	CFDP_IND_INACTIVITY_TIMER,
	CFDP_IND_MESSAGE_TO_USER,
	CFDP_IND_COUNT
};

/* Local role of the transaction. This is not the PDU direction bit. */
enum {
	CFDP_IND_TO_PEER = 0, /* sender. Varlink direction "send". */
	CFDP_IND_TO_US = 1    /* receiver. Varlink direction "receive". */
};

/* Full queues drop segments first, then timers, then the oldest kept event. */
enum {
	CFDP_IND_DROP_SEGMENT = 0,
	CFDP_IND_DROP_TIMER = 1,
	CFDP_IND_DROP_KEEP = 2
};

#define CFDP_IND_CARRIER_NONE      ""
#define CFDP_IND_CARRIER_METADATA  "metadata"
#define CFDP_IND_CARRIER_EOF       "eof"
#define CFDP_IND_CARRIER_FINISHED  "finished"

struct cfdp_indication_info {
	int type;
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
	uint64_t offset;
	uint64_t file_size;
	int condition;         /* CFDP_COND_* */
	int success;           /* 1 only for CFDP_COND_NO_ERROR at finish */
	int direction;         /* CFDP_IND_TO_PEER or CFDP_IND_TO_US */
	int class;             /* 1 or 2 */
	const char *local_path;
	const char *remote_path;
	const char *carrier;   /* metadata, eof, finished, or "" */
	const uint8_t *octets; /* Message to User value, or NULL */
	size_t octets_len;     /* 0 to CFDP_IND_OCTETS_MAX */
	int reserved;          /* 1 when a reserved Message to User is copied for operators */
};

struct cfdp_ind_sub {
	void (*fn)(const struct cfdp_indication_info *info, void *user);
	void *user;
};

/* A copied indication. Paths and octets outlive the raise that produced them. */
struct cfdp_ind_event {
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
	char local_path[CFDP_IND_PATH];
	char remote_path[CFDP_IND_PATH];
	char carrier[16];
	uint8_t octets[CFDP_IND_OCTETS_MAX];
	size_t octets_len;
	int reserved;
};

struct cfdp_monitor {
	int used;
	uint32_t mask;
	unsigned head;
	unsigned len;
	int overflow_latched;
	int note_overflow;
	int note_drained;
	int reserved; /* 1 also copies reserved Message to User events */
	struct cfdp_ind_event q[CFDP_IND_QUEUE];
};

/* Eight queues. Give this static or heap storage. It is too large for a small stack. */
struct cfdp_monitors {
	struct cfdp_monitor slot[CFDP_IND_MONITORS];
	uint64_t indications_dropped;
};

enum {
	CFDP_MONITOR_FULL = -1,
	CFDP_MONITOR_BAD_TYPE = -2
};

/* A zeroed struct is an empty bus. Two entities do not share a list. */
struct cfdp_indications {
	struct cfdp_ind_sub sub[CFDP_IND_SUBSCRIBERS];
	void (*copy)(const struct cfdp_indication_info *info, void *user);
	void *copy_user;
	struct cfdp_monitors *monitors;
	int raising;
};

/* NULL is ignored. A zeroed struct is already an empty bus. */
void cfdp_indications_init(struct cfdp_indications *bus);

/* 0 when registered. -1 when bus or fn is NULL, the pair is already
 * registered, or the list already holds CFDP_IND_SUBSCRIBERS.
 */
int cfdp_indications_add(struct cfdp_indications *bus,
			 void (*fn)(const struct cfdp_indication_info *info, void *user),
			 void *user);

/* 0 when that pair was registered. -1 when it was not. */
int cfdp_indications_remove(struct cfdp_indications *bus,
			    void (*fn)(const struct cfdp_indication_info *info, void *user),
			    void *user);

/* Runs after the in-process subscribers and the monitor queues, on the
 * same call. NULL clears it. -1 when bus is NULL.
 */
int cfdp_indications_set_copy(struct cfdp_indications *bus,
			      void (*fn)(const struct cfdp_indication_info *info, void *user),
			      void *user);

/* NULL detaches. The queues are not allocated here. */
void cfdp_indications_attach_monitors(struct cfdp_indications *bus, struct cfdp_monitors *monitors);

/* In-process callbacks only. Monitor calls are cfdp_monitors_count. */
unsigned cfdp_indications_count(const struct cfdp_indications *bus);

/* Offers info to the subscribers registered at this call, then copies it
 * onto each attached monitor queue that asked for the type, then runs the
 * copy hook. Pointers in info are valid only until cfdp_indicate returns.
 * A subscriber records state. It does not call cfdp_indicate, arm a put,
 * or cancel a slot. NULL bus returns 0. An empty bus returns 0. -1 when
 * info is rejected or the bus is already raising.
 */
int cfdp_indicate(struct cfdp_indications *bus, const struct cfdp_indication_info *info);

/* NULL bus returns without delivering. carrier NULL is stored as "". */
void cfdp_raise(struct cfdp_indications *bus, int type, uint64_t source, uint64_t sequence, uint64_t dest,
		uint64_t offset, uint64_t file_size, int condition, int success, int direction, int class,
		const char *local_path, const char *remote_path, const char *carrier);

/* types NULL or ntypes 0 is the default Monitor set. Returns a slot index,
 * CFDP_MONITOR_FULL, or CFDP_MONITOR_BAD_TYPE.
 */
int cfdp_monitor_open(struct cfdp_monitors *monitors, const char *const *types, size_t ntypes);

/* reserved 1 delivers reserved Message to User copies on this call. */
void cfdp_monitor_set_reserved(struct cfdp_monitors *monitors, int monitor, int reserved);

void cfdp_monitor_close(struct cfdp_monitors *monitors, int monitor);

void cfdp_monitors_init(struct cfdp_monitors *monitors);

unsigned cfdp_monitors_count(const struct cfdp_monitors *monitors);

uint64_t cfdp_monitors_dropped(const struct cfdp_monitors *monitors);

/* 1 and copies the oldest event out. 0 when the queue is empty. -1 when
 * the index is not an open monitor.
 */
int cfdp_monitor_pop(struct cfdp_monitors *monitors, int monitor, struct cfdp_ind_event *out);

/* Clears the one-shot notes. overflow is the first drop since the previous
 * note. drained is the queue reaching empty after such a drop.
 */
int cfdp_monitor_take_note(struct cfdp_monitors *monitors, int monitor, int *overflow, int *drained);

/* Varlink spelling, or NULL when type is not an indication. */
const char *cfdp_indication_name(int type);

/* -1 when name is NULL or not an indication spelling. */
int cfdp_indication_parse(const char *name);

/* 1 for the Monitor set delivered when the caller passes an empty type list. */
int cfdp_indication_is_default(int type);

/* CFDP_IND_DROP_* for a real indication, otherwise -1. */
int cfdp_indication_drop_class(int type);

/* "send", "receive", or "". */
const char *cfdp_indication_direction_name(int direction);

/* Short token for a CFDP_COND_* value. Unknown codes are "unknown". */
const char *cfdp_condition_name(int condition);

#endif
