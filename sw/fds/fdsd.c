/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * OpenDelivery CFDP service. Callers queue transfers over Varlink. Class 1
 * and Class 2 sends are read from the filestore and handed to the UDP
 * transport. The kernel device /dev/fds is opened once for GetStatus.
 *
 * FDSD_STORE          filestore root
 * FDSD_UDP_BIND       host:port, port 0 is ephemeral (127.0.0.1:0)
 * FDSD_PEER           entity@host:port (2@127.0.0.1:4002)
 * FDSD_ENTITY         local entity id (default 1)
 * FDSD_ENTITY_OCTETS  default 1
 * FDSD_SEQ_OCTETS     default 1
 * FDSD_PEER_VERSION   1 or 2, default 2
 * FDSD_PDU_CRC        1 enables the PDU CRC
 * FDSD_INACTIVITY_MS  default 30000, 0 disables
 * FDSD_ACK_MS         default 1000
 * FDSD_NAK_MS         default 1000
 * FDSD_ACK_LIMIT      default 5
 * FDSD_NAK_LIMIT      default 5
 * FDSD_YAMCS_LISTING  1 puts a directory listing on one transaction
 * FDSD_MTU            caps a UDP payload, in octets
 * FDSD_PACE_MS        milliseconds between PDUs, 0 runs as fast as the loop allows
 * FDSD_ADDRESS        varlink listen address
 * FDSD_CONF_ROOT      prefix for the config directories, empty means /
 * STATE_DIRECTORY     systemd state dir; sequence file and tx/<source>-<sequence>/state
 *
 * A Varlink caller must be in group fds. SO_PEERCRED and SO_PEERGROUPS are
 * the check. Logs go to the journal.
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#include <systemd/sd-daemon.h>
#include <systemd/sd-event.h>
#include <systemd/sd-journal.h>
#include <varlink.h>

#ifndef SO_PEERGROUPS
#define SO_PEERGROUPS 59
#endif

#include "fdsd.h"
#include "../linux/fds_ioctl.h"
#include "cfdp/checksum.h"
#include "cfdp/config.h"
#include "cfdp/features.h"
#include "cfdp/filestore.h"
#include "cfdp/pdu.h"
#include "cfdp/persist.h"
#include "cfdp/receiver1.h"
#include "cfdp/receiver2.h"
#include "cfdp/sender1.h"
#include "cfdp/sender2.h"
#include "cfdp/userop.h"
#include "cfdp/transports/udp.h"

#define FDSD_SLOTS 32
#define FDSD_PATH  4096

struct transfer {
	bool used;
	uint64_t id;
	char direction[16];
	char local_path[FDSD_PATH];
	char remote_path[FDSD_PATH];
	int64_t class;
	char checksum[16];
	char state[16];
	struct cfdp_sender1 *sender;
	struct cfdp_sender2 *sender2;
	struct cfdp_receiver1 *receiver;
	struct cfdp_receiver2 *receiver2;
	int file_fd;
	uint64_t dest_entity;
	int have_meta;
	int meta_valid;
	struct cfdp_persist meta;
};

static struct transfer queue[FDSD_SLOTS];
static uint64_t next_id = 1;
static uint64_t next_sequence = 1;
static int driver_fd = -1;
static struct cfdp_filestore store;
static int store_open;
#define FDSD_UDPS  4
#define FDSD_ROUTES 16

struct fdst_udp {
	struct cfdp_udp *udp;
	char name[64];
};

struct fdst_route {
	uint64_t entity;
	unsigned protocol;
	struct cfdp_transport *transport;
};

static struct fdst_udp udps[FDSD_UDPS];
static int udp_n;
static struct fdst_route routes[FDSD_ROUTES];
static int route_n;
static uint64_t entity_id = 1;
static uint8_t entity_octets = 1;
static uint8_t seq_octets = 1;
static int pdu_crc;
static uint32_t inactivity_ms = 30000;
static uint32_t ack_ms = 1000;
static uint32_t nak_ms = 1000;
static unsigned ack_limit = 5;
static unsigned nak_limit = 5;
static int yamcs_listing;
static int config_failed;
static char sequence_path[FDSD_PATH];
static char state_dir[FDSD_PATH];
static int sequence_store_warned;
static int persist_warned;
static gid_t auth_gid;
static int auth_gid_known;
static sd_event *event;
static sd_event_source *pump_source;
static sd_event_source *hold_source;
static sd_event_source *protocol_timer;
static VarlinkService *service;

static uint64_t take_sequence(void);

static void log_msg(int priority, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	sd_journal_printv(priority, fmt, ap);
	va_end(ap);
}

static char *read_interface(void)
{
	const char *path = getenv("FDSD_INTERFACE");
	FILE *file;
	long length;
	char *text;

	if (path == NULL) {
		path = FDSD_INTERFACE_FILE;
	}
	file = fopen(path, "r");
	if (file == NULL && strcmp(path, FDSD_INTERFACE_FILE) == 0) {
		path = "org.openspacehdl.fdsd.varlink";
		file = fopen(path, "r");
	}
	if (file == NULL) {
		log_msg(LOG_ERR, "fdsd: cannot read interface description");
		return NULL;
	}
	if (fseek(file, 0, SEEK_END) != 0) {
		fclose(file);
		return NULL;
	}
	length = ftell(file);
	if (length < 0) {
		fclose(file);
		return NULL;
	}
	rewind(file);
	text = calloc((size_t)length + 1, 1);
	if (text == NULL || fread(text, 1, (size_t)length, file) != (size_t)length) {
		free(text);
		fclose(file);
		return NULL;
	}
	fclose(file);
	return text;
}

static long reply_error(VarlinkCall *call, const char *name, const char *field, const char *reason)
{
	VarlinkObject *parameters = NULL;
	long rc;

	rc = varlink_object_new(&parameters);
	if (rc < 0) {
		return rc;
	}
	if (field != NULL) {
		varlink_object_set_string(parameters, "field", field);
	}
	if (strcmp(name, "NotFound") == 0) {
		varlink_object_set_string(parameters, "id", reason);
	} else if (strcmp(name, "NotImplemented") == 0) {
		varlink_object_set_string(parameters, "method", reason);
	} else {
		varlink_object_set_string(parameters, "reason", reason);
	}
	char qualified[160];

	snprintf(qualified, sizeof(qualified), "%s.%s", FDSD_INTERFACE, name);
	rc = varlink_call_reply_error(call, qualified, parameters);
	varlink_object_unref(parameters);
	return rc;
}

static int copy_field(char *dst, size_t dst_len, const char *src)
{
	size_t n;

	if (src == NULL || src[0] == '\0') {
		return -1;
	}
	n = strlen(src);
	if (n >= dst_len) {
		return -1;
	}
	memcpy(dst, src, n + 1);
	return 0;
}

static bool known_checksum(const char *checksum)
{
	return strcmp(checksum, "modular") == 0 || strcmp(checksum, "crc32c") == 0 ||
	       strcmp(checksum, "null") == 0;
}

static unsigned checksum_type(const char *checksum)
{
	if (strcmp(checksum, "modular") == 0) {
		return CFDP_CHECKSUM_MODULAR;
	}
	if (strcmp(checksum, "crc32c") == 0) {
		return CFDP_CHECKSUM_CRC32C;
	}
	return CFDP_CHECKSUM_NULL;
}

static uint64_t mono_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void clear_slot_io(struct transfer *slot)
{
	if (slot->sender != NULL) {
		cfdp_sender1_free(slot->sender);
		slot->sender = NULL;
	}
	if (slot->sender2 != NULL) {
		cfdp_sender2_free(slot->sender2);
		slot->sender2 = NULL;
	}
	if (slot->receiver != NULL) {
		cfdp_receiver1_free(slot->receiver);
		slot->receiver = NULL;
	}
	if (slot->receiver2 != NULL) {
		cfdp_receiver2_free(slot->receiver2);
		slot->receiver2 = NULL;
	}
	if (slot->file_fd >= 0) {
		close(slot->file_fd);
		slot->file_fd = -1;
	}
}

static void note_state(struct transfer *slot)
{
	snprintf(slot->state, sizeof(slot->state), "%s", cfdp_sender1_state(slot->sender));
}

static void stamp_slot(struct transfer *slot, const struct cfdp_tx *tx, uint64_t file_size,
		       unsigned checksum)
{
	if (strlen(slot->local_path) > 255 || strlen(slot->remote_path) > 255) {
		return;
	}
	memset(&slot->meta, 0, sizeof(slot->meta));
	slot->have_meta = 1;
	slot->meta_valid = 0;
	slot->meta.id = slot->id;
	slot->meta.class_id = (int)slot->class;
	slot->meta.source = tx->source;
	slot->meta.sequence = tx->sequence;
	slot->meta.dest = tx->dest;
	slot->meta.protocol = tx->protocol == 0 ? CFDP_PROTOCOL_V2 : tx->protocol;
	slot->meta.pdu_crc = tx->crc;
	slot->meta.entity_octets = tx->entity_octets;
	slot->meta.seq_octets = tx->seq_octets;
	slot->meta.file_size = file_size;
	slot->meta.checksum = checksum;
	slot->meta.inactivity_ms = inactivity_ms;
	slot->meta.ack_ms = ack_ms;
	slot->meta.nak_ms = nak_ms;
	slot->meta.ack_limit = ack_limit;
	slot->meta.nak_limit = nak_limit;
	memcpy(slot->meta.local_path, slot->local_path, strlen(slot->local_path) + 1);
	memcpy(slot->meta.remote_path, slot->remote_path, strlen(slot->remote_path) + 1);
}

static int save_slot(struct transfer *slot)
{
	struct cfdp_persist rec;
	char phase[16];
	int eof_acked = 0;

	if (state_dir[0] == '\0' || slot == NULL || !slot->have_meta) {
		return 0;
	}
	if (slot->sender == NULL && slot->sender2 == NULL && slot->receiver == NULL &&
	    slot->receiver2 == NULL) {
		return 0;
	}
	rec = slot->meta;
	phase[0] = '\0';
	rec.gap_n = 0;
	rec.eof_seen = 0;
	rec.eof_acked = 0;
	rec.finished_sent = 0;
	if (slot->sender != NULL) {
		memcpy(rec.role, "sender", sizeof("sender"));
		cfdp_sender1_progress(slot->sender, phase, sizeof(phase), &rec.offset);
	} else if (slot->sender2 != NULL) {
		memcpy(rec.role, "sender", sizeof("sender"));
		cfdp_sender2_snapshot(slot->sender2, phase, sizeof(phase), &rec.offset, &eof_acked);
		rec.eof_acked = eof_acked;
	} else if (slot->receiver2 != NULL) {
		memcpy(rec.role, "receiver", sizeof("receiver"));
		cfdp_receiver2_progress(slot->receiver2, phase, sizeof(phase), rec.gaps, CFDP_PERSIST_GAPS,
					&rec.gap_n, &rec.eof_seen, &rec.finished_sent, &rec.expected_sum);
	} else {
		memcpy(rec.role, "receiver", sizeof("receiver"));
		cfdp_receiver1_progress(slot->receiver, phase, sizeof(phase), &rec.offset);
	}
	snprintf(rec.phase, sizeof(rec.phase), "%s", phase);
	rec.id = slot->id;
	rec.class_id = (int)slot->class;
	if (slot->meta_valid && strcmp(rec.phase, slot->meta.phase) == 0 && rec.offset == slot->meta.offset &&
	    rec.eof_seen == slot->meta.eof_seen && rec.eof_acked == slot->meta.eof_acked &&
	    rec.finished_sent == slot->meta.finished_sent && rec.gap_n == slot->meta.gap_n &&
	    memcmp(rec.gaps, slot->meta.gaps, rec.gap_n * sizeof(rec.gaps[0])) == 0) {
		return 0;
	}
	if (cfdp_persist_save(state_dir, &rec) != 0) {
		if (!persist_warned) {
			log_msg(LOG_ERR, "fdsd: cannot store transaction %llu-%llu",
				(unsigned long long)rec.source, (unsigned long long)rec.sequence);
			persist_warned = 1;
		}
		return -1;
	}
	slot->meta = rec;
	slot->meta_valid = 1;
	return 0;
}

static void forget_record(struct transfer *slot)
{
	if (slot == NULL || !slot->have_meta || state_dir[0] == '\0') {
		return;
	}
	if (cfdp_persist_remove(state_dir, slot->meta.source, slot->meta.sequence) != 0 && !persist_warned) {
		log_msg(LOG_ERR, "fdsd: cannot remove transaction %llu-%llu",
			(unsigned long long)slot->meta.source, (unsigned long long)slot->meta.sequence);
		persist_warned = 1;
	}
	slot->meta_valid = 0;
}

static void settle(struct transfer *slot, int rc)
{
	int terminal = rc < 0 || rc == CFDP_STEP_DONE;

	if (terminal) {
		if (save_slot(slot) == 0) {
			forget_record(slot);
		}
		clear_slot_io(slot);
		return;
	}
	(void)save_slot(slot);
}

/* FDSD_PACE_MS spaces File Data PDUs so a test can observe the record.
 * 0 means the pump runs as soon as the loop is free.
 */
static unsigned pace_ms(void)
{
	const char *env = getenv("FDSD_PACE_MS");
	char *end = NULL;
	unsigned long value;

	if (env == NULL || env[0] == '\0') {
		return 0;
	}
	errno = 0;
	value = strtoul(env, &end, 10);
	if (end == env || *end != '\0' || errno != 0 || value > 1000ul) {
		return 0;
	}
	return (unsigned)value;
}

static void schedule(int rc)
{
	uint64_t usec;
	unsigned pace = pace_ms();

	if (rc == CFDP_STEP_AGAIN && pace > 0 && hold_source != NULL && event != NULL &&
	    sd_event_now(event, CLOCK_MONOTONIC, &usec) >= 0) {
		sd_event_source_set_time(hold_source, usec + (uint64_t)pace * 1000u);
		sd_event_source_set_enabled(hold_source, SD_EVENT_ONESHOT);
		if (pump_source != NULL) {
			sd_event_source_set_enabled(pump_source, SD_EVENT_OFF);
		}
		return;
	}
	if (rc == CFDP_STEP_AGAIN && pump_source != NULL) {
		sd_event_source_set_enabled(pump_source, SD_EVENT_ON);
		return;
	}
	if ((rc == CFDP_STEP_HELD || rc == CFDP_STEP_BLOCKED) && hold_source != NULL && event != NULL &&
	    sd_event_now(event, CLOCK_MONOTONIC, &usec) >= 0) {
		sd_event_source_set_time(hold_source, usec + (rc == CFDP_STEP_BLOCKED ? 10000u : 100000u));
		sd_event_source_set_enabled(hold_source, SD_EVENT_ONESHOT);
	}
}

static void arm_protocol_timer(void)
{
	uint64_t soon = UINT64_MAX;
	uint64_t now_usec = 0;
	uint64_t when;
	int i;

	if (protocol_timer == NULL || event == NULL) {
		return;
	}
	for (i = 0; i < FDSD_SLOTS; i++) {
		uint64_t deadline = UINT64_MAX;

		if (queue[i].sender2 != NULL) {
			deadline = cfdp_sender2_deadline(queue[i].sender2);
		} else if (queue[i].receiver2 != NULL) {
			deadline = cfdp_receiver2_deadline(queue[i].receiver2);
		}
		if (deadline < soon) {
			soon = deadline;
		}
	}
	if (soon == UINT64_MAX) {
		sd_event_source_set_enabled(protocol_timer, SD_EVENT_OFF);
		return;
	}
	if (sd_event_now(event, CLOCK_MONOTONIC, &now_usec) < 0) {
		return;
	}
	when = soon * 1000u;
	if (when < now_usec) {
		when = now_usec;
	}
	sd_event_source_set_time(protocol_timer, when);
	sd_event_source_set_enabled(protocol_timer, SD_EVENT_ONESHOT);
}

static int step_slot(struct transfer *slot)
{
	uint64_t now = mono_ms();
	int rc = 0;

	if (slot->sender != NULL) {
		rc = cfdp_sender1_step(slot->sender, now);
		note_state(slot);
	} else if (slot->sender2 != NULL) {
		rc = cfdp_sender2_step(slot->sender2, now);
		snprintf(slot->state, sizeof(slot->state), "%s", cfdp_sender2_state(slot->sender2));
	} else if (slot->receiver2 != NULL) {
		rc = cfdp_receiver2_step(slot->receiver2, now);
		snprintf(slot->state, sizeof(slot->state), "%s", cfdp_receiver2_state(slot->receiver2));
	} else {
		return 0;
	}
	settle(slot, rc);
	return rc;
}

static int pump_senders(void)
{
	int progress = 0;
	int waiting = 0;
	int i;

	for (i = 0; i < FDSD_SLOTS; i++) {
		int rc;

		if (queue[i].sender == NULL && queue[i].sender2 == NULL && queue[i].receiver2 == NULL) {
			continue;
		}
		rc = step_slot(&queue[i]);
		if (rc == CFDP_STEP_AGAIN) {
			progress = 1;
		} else if (rc == CFDP_STEP_HELD || rc == CFDP_STEP_BLOCKED) {
			waiting = 1;
		}
	}
	if (progress) {
		schedule(CFDP_STEP_AGAIN);
	} else if (waiting) {
		schedule(CFDP_STEP_HELD);
	}
	arm_protocol_timer();
	return progress || waiting;
}

static void store_sequence(void)
{
	char tmp[FDSD_PATH];
	char text[64];
	int fd;
	int n;

	if (sequence_path[0] == '\0') {
		return;
	}
	n = snprintf(tmp, sizeof(tmp), "%s.tmp", sequence_path);
	if (n < 0 || (size_t)n >= sizeof(tmp)) {
		return;
	}
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		if (!sequence_store_warned) {
			log_msg(LOG_ERR, "fdsd: cannot store the sequence number in %s", sequence_path);
			sequence_store_warned = 1;
		}
		return;
	}
	n = snprintf(text, sizeof(text), "%llu\n", (unsigned long long)next_sequence);
	if (n < 0 || write(fd, text, (size_t)n) != n || fsync(fd) != 0) {
		close(fd);
		unlink(tmp);
		return;
	}
	if (close(fd) != 0 || rename(tmp, sequence_path) != 0) {
		unlink(tmp);
	}
}

static uint64_t take_sequence(void)
{
	uint64_t sequence = next_sequence++;

	store_sequence();
	return sequence;
}

static int peer_in_fds(int fd)
{
	struct ucred cred;
	socklen_t len = sizeof(cred);
	gid_t groups[128];
	socklen_t glen = sizeof(groups);
	unsigned i;

	if (!auth_gid_known || fd < 0) {
		return 0;
	}
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 || len != sizeof(cred)) {
		return 0;
	}
	if (cred.gid == auth_gid) {
		return 1;
	}
	if (getsockopt(fd, SOL_SOCKET, SO_PEERGROUPS, groups, &glen) != 0) {
		return 0;
	}
	for (i = 0; i < glen / sizeof(groups[0]); i++) {
		if (groups[i] == auth_gid) {
			return 1;
		}
	}
	return 0;
}

static long refuse_peer(VarlinkCall *call)
{
	VarlinkObject *parameters = NULL;
	long rc;

	log_msg(LOG_WARNING, "fdsd: refused a connection that is not in group fds");
	rc = varlink_object_new(&parameters);
	if (rc < 0) {
		return rc;
	}
	rc = varlink_call_reply_error(call, "org.varlink.service.PermissionDenied", parameters);
	varlink_object_unref(parameters);
	return rc;
}

static struct fdst_route *route_by_entity(uint64_t entity)
{
	int i;

	for (i = 0; i < route_n; i++) {
		if (routes[i].entity == entity) {
			return &routes[i];
		}
	}
	return NULL;
}

static int arm_class1(struct transfer *slot, const char **reason)
{
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct fdst_route *route;
	char rel[256];
	int fd = -1;
	uint64_t size = 0;
	int spins;

	route = route_by_entity(slot->dest_entity);
	if (!store_open || route == NULL) {
		*reason = "filestore or udp peer is not configured";
		return -1;
	}
	if (strlen(slot->remote_path) > 255) {
		*reason = "remote name is too long";
		return -1;
	}
	if (cfdp_filestore_open_read(&store, slot->local_path, &fd, &size, rel, sizeof(rel)) != 0) {
		*reason = "cannot open file";
		return -1;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.direction = CFDP_DIR_TO_RECEIVER;
	cfg.tx.mode = CFDP_MODE_UNACK;
	cfg.tx.entity_octets = entity_octets;
	cfg.tx.seq_octets = seq_octets;
	cfg.tx.source = entity_id;
	cfg.tx.sequence = take_sequence();
	cfg.tx.dest = route->entity;
	cfdp_tx_set_peer(&cfg.tx, route->protocol);
	if (pdu_crc && cfg.tx.protocol != CFDP_PROTOCOL_V1) {
		cfg.tx.crc = 1;
	}
	cfg.transport = route->transport;
	cfg.dest_entity = route->entity;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = checksum_type(slot->checksum);
	cfg.inactivity_ms = inactivity_ms;
	cfg.source_name = rel;
	cfg.dest_name = slot->remote_path;
	if (cfdp_sender1_new(&sender, &cfg) != 0) {
		close(fd);
		*reason = "cannot start transfer";
		return -1;
	}
	slot->sender = sender;
	slot->file_fd = fd;
	snprintf(slot->state, sizeof(slot->state), "active");
	stamp_slot(slot, &cfg.tx, size, cfg.checksum);
	for (spins = 0; spins < 256 && slot->sender != NULL; spins++) {
		int rc = step_slot(slot);

		if (rc != CFDP_STEP_AGAIN) {
			schedule(rc);
			return 0;
		}
	}
	if (slot->sender != NULL) {
		schedule(CFDP_STEP_AGAIN);
	}
	return 0;
}

static int arm_class2(struct transfer *slot, const char **reason)
{
	struct cfdp_sender2_cfg cfg;
	struct cfdp_sender2 *sender = NULL;
	struct fdst_route *route;
	char rel[256];
	int fd = -1;
	uint64_t size = 0;
	int spins;

	route = route_by_entity(slot->dest_entity);
	if (!store_open || route == NULL) {
		*reason = "filestore or udp peer is not configured";
		return -1;
	}
	if (strlen(slot->remote_path) > 255) {
		*reason = "remote name is too long";
		return -1;
	}
	if (cfdp_filestore_open_read(&store, slot->local_path, &fd, &size, rel, sizeof(rel)) != 0) {
		*reason = "cannot open file";
		return -1;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.direction = CFDP_DIR_TO_RECEIVER;
	cfg.tx.mode = CFDP_MODE_ACK;
	cfg.tx.entity_octets = entity_octets;
	cfg.tx.seq_octets = seq_octets;
	cfg.tx.source = entity_id;
	cfg.tx.sequence = take_sequence();
	cfg.tx.dest = route->entity;
	cfdp_tx_set_peer(&cfg.tx, route->protocol);
	if (pdu_crc && cfg.tx.protocol != CFDP_PROTOCOL_V1) {
		cfg.tx.crc = 1;
	}
	cfg.transport = route->transport;
	cfg.dest_entity = route->entity;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = checksum_type(slot->checksum);
	cfg.inactivity_ms = inactivity_ms;
	cfg.ack_ms = ack_ms;
	cfg.ack_limit = ack_limit;
	cfg.source_name = rel;
	cfg.dest_name = slot->remote_path;
	if (cfdp_sender2_new(&sender, &cfg) != 0) {
		close(fd);
		*reason = "cannot start transfer";
		return -1;
	}
	slot->sender2 = sender;
	slot->file_fd = fd;
	snprintf(slot->state, sizeof(slot->state), "active");
	stamp_slot(slot, &cfg.tx, size, cfg.checksum);
	for (spins = 0; spins < 256 && slot->sender2 != NULL; spins++) {
		int rc = step_slot(slot);

		if (rc != CFDP_STEP_AGAIN) {
			schedule(rc);
			arm_protocol_timer();
			return 0;
		}
	}
	if (slot->sender2 != NULL) {
		schedule(CFDP_STEP_AGAIN);
	}
	arm_protocol_timer();
	return 0;
}

static long method_get_status(VarlinkService *service, VarlinkCall *call, VarlinkObject *parameters,
			      uint64_t flags, void *userdata)
{
	VarlinkObject *out = NULL;
	struct fds_version version;
	int queued = 0;
	int i;
	long rc;

	(void)service;
	(void)parameters;
	(void)flags;
	(void)userdata;
	if (!peer_in_fds(varlink_call_get_connection_fd(call))) {
		return refuse_peer(call);
	}

	for (i = 0; i < FDSD_SLOTS; i++) {
		if (queue[i].used && strcmp(queue[i].state, "queued") == 0) {
			queued++;
		}
	}

	rc = varlink_object_new(&out);
	if (rc < 0) {
		return rc;
	}
	if (driver_fd >= 0 && ioctl(driver_fd, FDS_IOC_GET_VERSION, &version) == 0) {
		varlink_object_set_bool(out, "driver_present", true);
		varlink_object_set_int(out, "driver_abi", version.abi);
	} else {
		varlink_object_set_bool(out, "driver_present", false);
		varlink_object_set_int(out, "driver_abi", 0);
	}
	varlink_object_set_int(out, "queued", queued);
	varlink_object_set_string(out, "features", cfdp_feature_line());
	rc = varlink_call_reply(call, out, 0);
	varlink_object_unref(out);
	return rc;
}

static long method_list(VarlinkService *service, VarlinkCall *call, VarlinkObject *parameters,
			uint64_t flags, void *userdata)
{
	VarlinkObject *out = NULL;
	VarlinkArray *transfers = NULL;
	int i;
	long rc;

	(void)service;
	(void)parameters;
	(void)flags;
	(void)userdata;
	if (!peer_in_fds(varlink_call_get_connection_fd(call))) {
		return refuse_peer(call);
	}

	rc = varlink_array_new(&transfers);
	if (rc < 0) {
		return rc;
	}
	for (i = 0; i < FDSD_SLOTS; i++) {
		VarlinkObject *item = NULL;
		char id[32];

		if (!queue[i].used) {
			continue;
		}
		snprintf(id, sizeof(id), "%llu", (unsigned long long)queue[i].id);
		rc = varlink_object_new(&item);
		if (rc < 0) {
			varlink_array_unref(transfers);
			return rc;
		}
		varlink_object_set_string(item, "id", id);
		varlink_object_set_string(item, "direction", queue[i].direction);
		varlink_object_set_string(item, "local_path", queue[i].local_path);
		varlink_object_set_string(item, "remote_path", queue[i].remote_path);
		varlink_object_set_int(item, "class", queue[i].class);
		varlink_object_set_string(item, "checksum", queue[i].checksum);
		varlink_object_set_string(item, "state", queue[i].state);
		varlink_array_append_object(transfers, item);
		varlink_object_unref(item);
	}

	rc = varlink_object_new(&out);
	if (rc < 0) {
		varlink_array_unref(transfers);
		return rc;
	}
	varlink_object_set_array(out, "transfers", transfers);
	varlink_array_unref(transfers);
	rc = varlink_call_reply(call, out, 0);
	varlink_object_unref(out);
	return rc;
}

static long method_start(VarlinkService *service, VarlinkCall *call, VarlinkObject *parameters,
			 uint64_t flags, void *userdata)
{
	const char *local_path = NULL;
	const char *remote_path = NULL;
	const char *direction = NULL;
	const char *checksum = NULL;
	int64_t class = 0;
	int64_t entity_arg = -1;
	struct transfer *slot = NULL;
	VarlinkObject *out = NULL;
	char id[32];
	int i;
	long rc;

	(void)service;
	(void)flags;
	(void)userdata;
	if (!peer_in_fds(varlink_call_get_connection_fd(call))) {
		return refuse_peer(call);
	}

	if (varlink_object_get_string(parameters, "local_path", &local_path) < 0 ||
	    varlink_object_get_string(parameters, "remote_path", &remote_path) < 0 ||
	    varlink_object_get_string(parameters, "direction", &direction) < 0 ||
	    varlink_object_get_string(parameters, "checksum", &checksum) < 0 ||
	    varlink_object_get_int(parameters, "class", &class) < 0 ||
	    varlink_object_get_int(parameters, "entity", &entity_arg) < 0) {
		return reply_error(call, "InvalidParameter", "parameters", "missing field");
	}
	if (strcmp(direction, "send") != 0 && strcmp(direction, "receive") != 0) {
		return reply_error(call, "InvalidParameter", "direction", "use send or receive");
	}
	if (class != 1 && class != 2) {
		return reply_error(call, "InvalidParameter", "class", "use 1 or 2");
	}
	if (!known_checksum(checksum)) {
		return reply_error(call, "InvalidParameter", "checksum", "use modular, crc32c or null");
	}
	if (strcmp(direction, "send") == 0) {
		if (entity_arg < 0) {
			if (route_n == 1) {
				entity_arg = (int64_t)routes[0].entity;
			} else if (route_n == 0) {
				return reply_error(call, "Io", NULL, "filestore or udp peer is not configured");
			} else {
				return reply_error(call, "InvalidParameter", "entity", "name the destination entity");
			}
		} else if (route_by_entity((uint64_t)entity_arg) == NULL) {
			return reply_error(call, "InvalidParameter", "entity", "unknown entity");
		}
	}

	for (i = 0; i < FDSD_SLOTS; i++) {
		if (!queue[i].used) {
			slot = &queue[i];
			break;
		}
	}
	if (slot == NULL) {
		return reply_error(call, "Busy", NULL, "transfer queue is full");
	}
	if (copy_field(slot->local_path, sizeof(slot->local_path), local_path) != 0) {
		return reply_error(call, "InvalidParameter", "local_path", "empty or too long");
	}
	if (copy_field(slot->remote_path, sizeof(slot->remote_path), remote_path) != 0) {
		return reply_error(call, "InvalidParameter", "remote_path", "empty or too long");
	}
	if (copy_field(slot->direction, sizeof(slot->direction), direction) != 0 ||
	    copy_field(slot->checksum, sizeof(slot->checksum), checksum) != 0) {
		return reply_error(call, "InvalidParameter", "parameters", "field does not fit");
	}

	slot->used = true;
	slot->id = next_id++;
	slot->class = class;
	slot->dest_entity = entity_arg < 0 ? 0 : (uint64_t)entity_arg;
	slot->sender = NULL;
	slot->file_fd = -1;
	memcpy(slot->state, "queued", sizeof("queued"));
	if (strcmp(direction, "send") == 0 && (class == 1 || class == 2)) {
		const char *reason = NULL;
		int armed = class == 1 ? arm_class1(slot, &reason) : arm_class2(slot, &reason);

		if (armed != 0) {
			slot->used = false;
			return reply_error(call, "Io", NULL, reason);
		}
	}

	snprintf(id, sizeof(id), "%llu", (unsigned long long)slot->id);
	rc = varlink_object_new(&out);
	if (rc < 0) {
		return rc;
	}
	varlink_object_set_string(out, "id", id);
	rc = varlink_call_reply(call, out, 0);
	varlink_object_unref(out);
	return rc;
}

static long method_cancel(VarlinkService *service, VarlinkCall *call, VarlinkObject *parameters,
			  uint64_t flags, void *userdata)
{
	const char *id_text = NULL;
	unsigned long long id = 0;
	int i;

	(void)service;
	(void)flags;
	(void)userdata;
	if (!peer_in_fds(varlink_call_get_connection_fd(call))) {
		return refuse_peer(call);
	}

	if (varlink_object_get_string(parameters, "id", &id_text) < 0) {
		return reply_error(call, "InvalidParameter", "id", "missing");
	}
	id = strtoull(id_text, NULL, 10);
	for (i = 0; i < FDSD_SLOTS; i++) {
		int queued = strcmp(queue[i].state, "queued") == 0;

		if (queue[i].used && queue[i].id == id &&
		    (queued || queue[i].sender != NULL || queue[i].sender2 != NULL ||
		     queue[i].receiver != NULL || queue[i].receiver2 != NULL)) {
			forget_record(&queue[i]);
			clear_slot_io(&queue[i]);
			memcpy(queue[i].state, "cancelled", sizeof("cancelled"));
			return varlink_call_reply(call, NULL, 0);
		}
	}
	return reply_error(call, "NotFound", NULL, id_text);
}

struct name_list {
	VarlinkArray *names;
	int failed;
};

static int collect_name(char kind, const char *name, void *user)
{
	struct name_list *list = user;

	(void)kind;
	if (varlink_array_append_string(list->names, name) < 0) {
		list->failed = 1;
		return -1;
	}
	return 0;
}

static long method_list_directory(VarlinkService *service, VarlinkCall *call, VarlinkObject *parameters,
				  uint64_t flags, void *userdata)
{
	const char *path = NULL;
	VarlinkObject *out = NULL;
	VarlinkArray *names = NULL;
	struct name_list list;

	(void)service;
	(void)flags;
	(void)userdata;
	if (!peer_in_fds(varlink_call_get_connection_fd(call))) {
		return refuse_peer(call);
	}
	if (!store_open) {
		return reply_error(call, "Io", NULL, "filestore is not configured");
	}
	if (varlink_object_get_string(parameters, "remote_path", &path) < 0 || path == NULL) {
		return reply_error(call, "InvalidParameter", "remote_path", "missing");
	}
	if (varlink_object_new(&out) < 0 || varlink_array_new(&names) < 0) {
		return reply_error(call, "Io", NULL, "out of memory");
	}
	list.names = names;
	list.failed = 0;
	if (cfdp_filestore_list(&store, path, collect_name, &list) != 0 || list.failed) {
		varlink_array_unref(names);
		varlink_object_unref(out);
		return reply_error(call, "Io", NULL, "cannot list directory");
	}
	varlink_object_set_array(out, "names", names);
	varlink_array_unref(names);
	{
		long rc = varlink_call_reply(call, out, 0);

		varlink_object_unref(out);
		return rc;
	}
}

static int on_varlink(sd_event_source *source, int fd, uint32_t revents, void *userdata)
{
	(void)source;
	(void)fd;
	(void)revents;
	(void)userdata;

	if (varlink_service_process_events(service) < 0) {
		sd_event_exit(event, 0);
	}
	return 0;
}

static const char *checksum_name(unsigned type)
{
	if (type == CFDP_CHECKSUM_MODULAR) {
		return "modular";
	}
	if (type == CFDP_CHECKSUM_CRC32C) {
		return "crc32c";
	}
	if (type == CFDP_CHECKSUM_NULL) {
		return "null";
	}
	return NULL;
}

static int same_name(const char *path, const struct cfdp_lv *name)
{
	size_t n;

	if (path == NULL || name == NULL || name->data == NULL) {
		return 0;
	}
	n = strlen(path);
	return n == name->len && memcmp(path, name->data, n) == 0;
}

static struct transfer *find_receiver(uint64_t source, uint64_t sequence)
{
	int i;

	for (i = 0; i < FDSD_SLOTS; i++) {
		if (cfdp_receiver2_matches(queue[i].receiver2, source, sequence) ||
		    cfdp_receiver1_matches(queue[i].receiver, source, sequence)) {
			return &queue[i];
		}
	}
	return NULL;
}

static struct transfer *find_sender2(uint64_t sequence)
{
	int i;

	for (i = 0; i < FDSD_SLOTS; i++) {
		if (cfdp_sender2_matches(queue[i].sender2, sequence)) {
			return &queue[i];
		}
	}
	return NULL;
}

static struct transfer *claim_receive(const struct cfdp_pdu *pdu, int class)
{
	const char *sum = checksum_name(pdu->checksum_type);
	char dest[256];
	char source[256];
	int i;

	if (sum == NULL || pdu->dest_name.data == NULL || pdu->dest_name.len == 0) {
		return NULL;
	}
	memcpy(dest, pdu->dest_name.data, pdu->dest_name.len);
	dest[pdu->dest_name.len] = '\0';
	source[0] = '\0';
	if (pdu->source_name.len > 0 && pdu->source_name.data != NULL) {
		memcpy(source, pdu->source_name.data, pdu->source_name.len);
		source[pdu->source_name.len] = '\0';
	}
	for (i = 0; i < FDSD_SLOTS; i++) {
		if (queue[i].used && queue[i].class == class && strcmp(queue[i].direction, "receive") == 0 &&
		    strcmp(queue[i].state, "queued") == 0 && same_name(queue[i].local_path, &pdu->dest_name)) {
			snprintf(queue[i].checksum, sizeof(queue[i].checksum), "%s", sum);
			return &queue[i];
		}
	}
	for (i = 0; i < FDSD_SLOTS; i++) {
		if (!queue[i].used) {
			memset(&queue[i], 0, sizeof(queue[i]));
			queue[i].file_fd = -1;
			queue[i].used = true;
			queue[i].id = next_id++;
			queue[i].class = class;
			snprintf(queue[i].direction, sizeof(queue[i].direction), "receive");
			snprintf(queue[i].local_path, sizeof(queue[i].local_path), "%s", dest);
			snprintf(queue[i].remote_path, sizeof(queue[i].remote_path), "%s", source);
			snprintf(queue[i].checksum, sizeof(queue[i].checksum), "%s", sum);
			snprintf(queue[i].state, sizeof(queue[i].state), "queued");
			return &queue[i];
		}
	}
	return NULL;
}

static void finish_machine(struct transfer *slot, int rc)
{
	if (slot->receiver2 != NULL) {
		snprintf(slot->state, sizeof(slot->state), "%s", cfdp_receiver2_state(slot->receiver2));
	} else if (slot->sender2 != NULL) {
		snprintf(slot->state, sizeof(slot->state), "%s", cfdp_sender2_state(slot->sender2));
	} else if (slot->receiver != NULL) {
		snprintf(slot->state, sizeof(slot->state), "%s", cfdp_receiver1_state(slot->receiver));
	}
	settle(slot, rc);
}

static int open_receiver2(struct transfer *slot, const struct cfdp_pdu *pdu)
{
	struct cfdp_receiver2_cfg cfg;
	struct cfdp_receiver2 *receiver = NULL;
	int fd = -1;

	struct fdst_route *route = route_by_entity(pdu->header.source);

	if (route == NULL || !store_open) {
		return -1;
	}
	if (cfdp_filestore_create(&store, slot->local_path, pdu->file_size, &fd, NULL, 0) != 0) {
		return -1;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.tx.protocol = pdu->header.version;
	cfg.tx.mode = CFDP_MODE_ACK;
	cfg.tx.crc = pdu->header.crc;
	cfg.tx.large_file = pdu->header.large_file;
	cfg.tx.entity_octets = pdu->header.entity_octets;
	cfg.tx.seq_octets = pdu->header.seq_octets;
	cfg.tx.source = pdu->header.source;
	cfg.tx.sequence = pdu->header.sequence;
	cfg.tx.dest = pdu->header.dest;
	cfg.transport = route->transport;
	cfg.peer_entity = pdu->header.source;
	cfg.fd = fd;
	cfg.file_size = pdu->file_size;
	cfg.checksum = pdu->checksum_type;
	cfg.inactivity_ms = inactivity_ms;
	cfg.ack_ms = ack_ms;
	cfg.nak_ms = nak_ms;
	cfg.ack_limit = ack_limit;
	cfg.nak_limit = nak_limit;
	if (cfdp_receiver2_new(&receiver, &cfg) != 0) {
		close(fd);
		return -1;
	}
	slot->file_fd = fd;
	slot->receiver2 = receiver;
	snprintf(slot->state, sizeof(slot->state), "active");
	stamp_slot(slot, &cfg.tx, pdu->file_size, pdu->checksum_type);
	(void)save_slot(slot);
	return 0;
}

/* Filestore requests on Metadata run here. Class 2 carries the response
 * TLVs on Finished. Class 1 has no Finished, so the action still runs.
 */
static void apply_store_requests(struct transfer *slot, const struct cfdp_pdu *pdu)
{
	size_t i;

	if (!store_open || slot == NULL || pdu == NULL) {
		return;
	}
	for (i = 0; i < pdu->tlv_count; i++) {
		struct cfdp_fs_result result;
		uint8_t value[256];
		int n;

		if (pdu->tlv[i].type != CFDP_TLV_FS_REQUEST || pdu->tlv[i].value == NULL) {
			continue;
		}
		if (cfdp_filestore_request(&store, pdu->tlv[i].value, pdu->tlv[i].len, &result) != 0) {
			continue;
		}
		if (slot->receiver2 == NULL) {
			continue;
		}
		n = cfdp_filestore_response(&result, value, sizeof(value));
		if (n > 0) {
			(void)cfdp_receiver2_add_tlv(slot->receiver2, CFDP_TLV_FS_RESPONSE, value, (uint8_t)n);
		}
	}
}

/* Metadata opens the destination file. Class 1 sends nothing. Class 2
 * answers ACK, NAK, and Finished. PDUs toward the sender update the sender.
 */
static void deliver_pdu(const uint8_t *buf, size_t n, uint64_t now_ms)
{
	struct cfdp_pdu pdu;
	struct transfer *slot;
	struct cfdp_receiver1 *receiver = NULL;
	int fd = -1;
	int rc;
	int class;

	if (cfdp_decode_pdu(buf, n, &pdu) != CFDP_OK) {
		return;
	}
	if (pdu.header.direction == CFDP_DIR_TO_SENDER && pdu.header.source == entity_id) {
		slot = find_sender2(pdu.header.sequence);
		if (slot == NULL) {
			return;
		}
		rc = cfdp_sender2_input(slot->sender2, &pdu, now_ms);
		finish_machine(slot, rc);
		return;
	}
	if (pdu.header.dest != entity_id || pdu.header.direction != CFDP_DIR_TO_RECEIVER) {
		return;
	}
	if (pdu.header.pdu_type == CFDP_PDU_FILE_DATA ||
	    (pdu.header.pdu_type == CFDP_PDU_DIRECTIVE &&
	     (pdu.directive == CFDP_DIRECTIVE_EOF || pdu.directive == CFDP_DIRECTIVE_ACK))) {
		slot = find_receiver(pdu.header.source, pdu.header.sequence);
		if (slot == NULL) {
			return;
		}
		if (slot->receiver2 != NULL) {
			rc = cfdp_receiver2_input(slot->receiver2, &pdu, now_ms);
			finish_machine(slot, rc);
			return;
		}
		if (pdu.directive == CFDP_DIRECTIVE_ACK) {
			return;
		}
		rc = cfdp_receiver1_input(slot->receiver, &pdu);
		finish_machine(slot, rc);
		return;
	}
	if (pdu.header.pdu_type != CFDP_PDU_DIRECTIVE || pdu.directive != CFDP_DIRECTIVE_METADATA) {
		return;
	}
	if (store_open) {
		struct cfdp_userop op;
		struct fdst_route *route = route_by_entity(pdu.header.source);
		uint64_t seq_before;
		int offered;

		if (route != NULL) {
		memset(&op, 0, sizeof(op));
		op.store = &store;
		op.transport = route->transport;
		op.sequence = &next_sequence;
		op.local_entity = entity_id;
		op.peer_entity = pdu.header.source;
		op.entity_octets = entity_octets;
		op.seq_octets = seq_octets;
		op.protocol = route->protocol;
		op.crc = pdu_crc;
		op.yamcs_listing = yamcs_listing;
		op.checksum = CFDP_CHECKSUM_MODULAR;
		seq_before = next_sequence;
		offered = cfdp_userop_offer(&op, &pdu, now_ms);
		if (next_sequence != seq_before) {
			store_sequence();
		}
		if (offered != 0) {
			return;
		}
		}
	}
	if (find_receiver(pdu.header.source, pdu.header.sequence) != NULL || !store_open) {
		return;
	}
	class = pdu.header.mode == CFDP_MODE_ACK ? 2 : 1;
	slot = claim_receive(&pdu, class);
	if (slot == NULL) {
		return;
	}
	if (class == 2) {
		if (open_receiver2(slot, &pdu) != 0) {
			snprintf(slot->state, sizeof(slot->state), "failed");
			return;
		}
		apply_store_requests(slot, &pdu);
		return;
	}
	if (cfdp_filestore_create(&store, slot->local_path, pdu.file_size, &fd, NULL, 0) != 0 ||
	    cfdp_receiver1_new(&receiver, fd, pdu.header.source, pdu.header.sequence, pdu.file_size,
			       pdu.checksum_type) != 0) {
		if (fd >= 0) {
			close(fd);
		}
		snprintf(slot->state, sizeof(slot->state), "failed");
		return;
	}
	slot->file_fd = fd;
	slot->receiver = receiver;
	snprintf(slot->state, sizeof(slot->state), "active");
	{
		struct cfdp_tx tx;

		memset(&tx, 0, sizeof(tx));
		tx.protocol = pdu.header.version;
		tx.crc = pdu.header.crc;
		tx.large_file = pdu.header.large_file;
		tx.entity_octets = pdu.header.entity_octets;
		tx.seq_octets = pdu.header.seq_octets;
		tx.source = pdu.header.source;
		tx.sequence = pdu.header.sequence;
		tx.dest = pdu.header.dest;
		stamp_slot(slot, &tx, pdu.file_size, pdu.checksum_type);
		(void)save_slot(slot);
	}
	apply_store_requests(slot, &pdu);
}

static int on_udp(sd_event_source *source, int fd, uint32_t revents, void *userdata)
{
	uint8_t buf[65536];
	size_t n;

	(void)source;
	(void)fd;
	(void)revents;
	while (cfdp_udp_recv(userdata, buf, sizeof(buf), &n) == 0) {
		deliver_pdu(buf, n, mono_ms());
	}
	pump_senders();
	return 0;
}

static int on_pump(sd_event_source *source, void *userdata)
{
	(void)source;
	(void)userdata;
	pump_senders();
	return 0;
}

static int on_protocol(sd_event_source *source, uint64_t usec, void *userdata)
{
	(void)source;
	(void)usec;
	(void)userdata;
	pump_senders();
	return 0;
}

static int on_hold(sd_event_source *source, uint64_t usec, void *userdata)
{
	(void)source;
	(void)usec;
	(void)userdata;
	if (pump_source != NULL) {
		sd_event_source_set_enabled(pump_source, SD_EVENT_ON);
	}
	return 0;
}

static int on_signal(sd_event_source *source, const struct signalfd_siginfo *info, void *userdata)
{
	(void)source;
	(void)info;
	sd_event_exit(userdata, 0);
	return 0;
}

static int parse_port(const char *text, char *host, size_t host_cap, uint16_t *port)
{
	const char *colon = strrchr(text, ':');
	char *end = NULL;
	unsigned long value;

	if (colon == NULL || colon == text || (size_t)(colon - text) >= host_cap) {
		return -1;
	}
	memcpy(host, text, (size_t)(colon - text));
	host[colon - text] = '\0';
	value = strtoul(colon + 1, &end, 10);
	if (end == colon + 1 || *end != '\0' || value > 65535ul) {
		return -1;
	}
	*port = (uint16_t)value;
	return 0;
}

static void load_sequence(void)
{
	const char *dir = getenv("STATE_DIRECTORY");
	char copy[FDSD_PATH];
	char *colon;
	FILE *file;
	unsigned long long value;

	if (dir == NULL || dir[0] == '\0') {
		dir = "/var/lib/fdsd";
	}
	snprintf(copy, sizeof(copy), "%s", dir);
	colon = strchr(copy, ':');
	if (colon != NULL) {
		*colon = '\0';
	}
	if (strlen(copy) >= sizeof(state_dir) || strlen(copy) + strlen("/sequence") >= sizeof(sequence_path)) {
		log_msg(LOG_ERR, "fdsd: state directory path is too long");
		return;
	}
	memcpy(state_dir, copy, strlen(copy) + 1);
	memcpy(sequence_path, copy, strlen(copy));
	memcpy(sequence_path + strlen(copy), "/sequence", sizeof("/sequence"));
	file = fopen(sequence_path, "r");
	if (file == NULL) {
		return;
	}
	if (fscanf(file, "%llu", &value) == 1 && value > 0) {
		next_sequence = value;
	}
	fclose(file);
}

static void load_auth_group(void)
{
	struct group *group = getgrnam("fds");

	if (group == NULL) {
		log_msg(LOG_ERR, "fdsd: group fds does not exist");
		return;
	}
	auth_gid = group->gr_gid;
	auth_gid_known = 1;
}

static struct cfdp_udp *udp_by_name(const char *name)
{
	int i;

	for (i = 0; i < udp_n; i++) {
		if (strcmp(udps[i].name, name) == 0) {
			return udps[i].udp;
		}
	}
	return NULL;
}

static int load_config(void)
{
	struct cfdp_conf conf;
	char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH];
	const char *dirs[CFDP_CONF_ROOTS];
	char host[64];
	int i;

	if (cfdp_conf_roots(storage, dirs) != 0) {
		log_msg(LOG_ERR, "fdsd: configuration root is too long");
		return -1;
	}
	if (cfdp_conf_load(&conf, dirs, CFDP_CONF_ROOTS) != 0 || cfdp_conf_apply_env(&conf) != 0) {
		log_msg(LOG_ERR, "fdsd: %s", conf.error[0] != '\0' ? conf.error : "cannot read configuration");
		return -1;
	}
	entity_id = conf.entity;
	entity_octets = conf.entity_octets;
	seq_octets = conf.seq_octets;
	pdu_crc = conf.pdu_crc;
	inactivity_ms = conf.inactivity_ms;
	ack_ms = conf.ack_ms;
	nak_ms = conf.nak_ms;
	ack_limit = conf.ack_limit;
	nak_limit = conf.nak_limit;
	yamcs_listing = conf.yamcs_listing;
	if (conf.store[0] != '\0' && cfdp_filestore_open(&store, conf.store) == 0) {
		store_open = 1;
	} else if (conf.store[0] != '\0') {
		log_msg(LOG_ERR, "fdsd: cannot open filestore %s", conf.store);
	}
	for (i = 0; i < conf.transport_n; i++) {
		uint16_t port = 0;

		if (strcmp(conf.transports[i].kind, "udp") != 0 &&
		    strcmp(conf.transports[i].kind, "tcp") != 0 &&
		    strcmp(conf.transports[i].kind, "openlink") != 0 &&
		    strcmp(conf.transports[i].kind, "mqtt") != 0 &&
		    strcmp(conf.transports[i].kind, "zmq") != 0 &&
		    strcmp(conf.transports[i].kind, "mqueue") != 0) {
			log_msg(LOG_ERR, "fdsd: transport %s kind %s is unknown",
				conf.transports[i].name, conf.transports[i].kind);
			config_failed = 1;
			continue;
		}
		if (!cfdp_transport_compiled(conf.transports[i].kind)) {
			log_msg(LOG_ERR, "fdsd: transport %s kind %s is not compiled in this daemon",
				conf.transports[i].name, conf.transports[i].kind);
			config_failed = 1;
			continue;
		}
		if (strcmp(conf.transports[i].kind, "udp") != 0) {
			log_msg(LOG_ERR, "fdsd: transport %s kind %s is not open in this daemon",
				conf.transports[i].name, conf.transports[i].kind);
			config_failed = 1;
			continue;
		}
		if (conf.transports[i].bind[0] == '\0' ||
		    parse_port(conf.transports[i].bind, host, sizeof(host), &port) != 0) {
			log_msg(LOG_ERR, "fdsd: transport %s has no udp bind", conf.transports[i].name);
			config_failed = 1;
			continue;
		}
		if (udp_n >= FDSD_UDPS) {
			log_msg(LOG_ERR, "fdsd: too many udp transports");
			config_failed = 1;
			break;
		}
		if (cfdp_udp_open(&udps[udp_n].udp, host, port) != 0) {
			log_msg(LOG_ERR, "fdsd: cannot bind udp %s", conf.transports[i].bind);
			config_failed = 1;
			continue;
		}
		snprintf(udps[udp_n].name, sizeof(udps[udp_n].name), "%s", conf.transports[i].name);
		udp_n++;
	}
	for (i = 0; i < conf.peer_n; i++) {
		struct cfdp_udp *udp;
		uint16_t port = 0;
		unsigned long long id;

		udp = udp_by_name(conf.peers[i].transport);
		if (udp == NULL) {
			log_msg(LOG_ERR, "fdsd: peer %llu names unknown transport %s",
				(unsigned long long)conf.peers[i].entity, conf.peers[i].transport);
			config_failed = 1;
			continue;
		}
		if (parse_port(conf.peers[i].address, host, sizeof(host), &port) != 0) {
			log_msg(LOG_ERR, "fdsd: peer %llu has a bad address",
				(unsigned long long)conf.peers[i].entity);
			config_failed = 1;
			continue;
		}
		id = conf.peers[i].entity;
		if (cfdp_udp_add_peer(udp, id, host, port) != 0 || route_n >= FDSD_ROUTES) {
			log_msg(LOG_ERR, "fdsd: cannot add peer %llu", id);
			config_failed = 1;
			continue;
		}
		routes[route_n].entity = id;
		routes[route_n].protocol = conf.peers[i].protocol == 1 ? CFDP_PROTOCOL_V1 : CFDP_PROTOCOL_V2;
		routes[route_n].transport = cfdp_udp_transport(udp);
		route_n++;
	}
	return config_failed ? -1 : 0;
}

static void shutdown_daemon(void)
{
	int i;

	for (i = 0; i < FDSD_SLOTS; i++) {
		clear_slot_io(&queue[i]);
	}
	for (i = 0; i < udp_n; i++) {
		cfdp_udp_close(udps[i].udp);
		udps[i].udp = NULL;
	}
	udp_n = 0;
	route_n = 0;
	if (store_open) {
		cfdp_filestore_close(&store);
		store_open = 0;
	}
	if (driver_fd >= 0) {
		close(driver_fd);
		driver_fd = -1;
	}
	if (event != NULL) {
		sd_event_unref(event);
		event = NULL;
	}
}

static struct transfer *claim_free(void)
{
	int i;

	for (i = 0; i < FDSD_SLOTS; i++) {
		if (!queue[i].used) {
			memset(&queue[i], 0, sizeof(queue[i]));
			queue[i].file_fd = -1;
			queue[i].used = true;
			return &queue[i];
		}
	}
	return NULL;
}

static int resume_sender(struct transfer *slot, const struct cfdp_persist *rec)
{
	struct fdst_route *route = route_by_entity(rec->dest);
	char rel[256];
	int fd = -1;
	uint64_t size = 0;

	if (route == NULL) {
		return -1;
	}
	if (cfdp_filestore_open_read(&store, rec->local_path, &fd, &size, rel, sizeof(rel)) != 0) {
		return -1;
	}
	if (size != rec->file_size) {
		close(fd);
		errno = EINVAL;
		return -1;
	}
	if (rec->class_id == 1) {
		struct cfdp_sender1_cfg cfg;
		struct cfdp_sender1 *sender = NULL;

		memset(&cfg, 0, sizeof(cfg));
		cfg.tx.direction = CFDP_DIR_TO_RECEIVER;
		cfg.tx.mode = CFDP_MODE_UNACK;
		cfg.tx.protocol = (uint8_t)rec->protocol;
		cfg.tx.crc = (uint8_t)rec->pdu_crc;
		cfg.tx.entity_octets = rec->entity_octets;
		cfg.tx.seq_octets = rec->seq_octets;
		cfg.tx.source = rec->source;
		cfg.tx.sequence = rec->sequence;
		cfg.tx.dest = rec->dest;
		cfg.transport = route->transport;
		cfg.dest_entity = rec->dest;
		cfg.fd = fd;
		cfg.file_size = rec->file_size;
		cfg.checksum = rec->checksum;
		cfg.inactivity_ms = rec->inactivity_ms;
		cfg.source_name = rel;
		cfg.dest_name = rec->remote_path;
		if (cfdp_sender1_resume(&sender, &cfg, rec->phase, rec->offset) != 0) {
			close(fd);
			return -1;
		}
		slot->sender = sender;
	} else {
		struct cfdp_sender2_cfg cfg;
		struct cfdp_sender2 *sender = NULL;

		memset(&cfg, 0, sizeof(cfg));
		cfg.tx.direction = CFDP_DIR_TO_RECEIVER;
		cfg.tx.mode = CFDP_MODE_ACK;
		cfg.tx.protocol = (uint8_t)rec->protocol;
		cfg.tx.crc = (uint8_t)rec->pdu_crc;
		cfg.tx.entity_octets = rec->entity_octets;
		cfg.tx.seq_octets = rec->seq_octets;
		cfg.tx.source = rec->source;
		cfg.tx.sequence = rec->sequence;
		cfg.tx.dest = rec->dest;
		cfg.transport = route->transport;
		cfg.dest_entity = rec->dest;
		cfg.fd = fd;
		cfg.file_size = rec->file_size;
		cfg.checksum = rec->checksum;
		cfg.inactivity_ms = rec->inactivity_ms;
		cfg.ack_ms = rec->ack_ms;
		cfg.ack_limit = rec->ack_limit;
		cfg.source_name = rel;
		cfg.dest_name = rec->remote_path;
		if (cfdp_sender2_resume(&sender, &cfg, rec->phase, rec->offset, rec->eof_acked) != 0) {
			close(fd);
			return -1;
		}
		slot->sender2 = sender;
	}
	slot->file_fd = fd;
	return 0;
}

static int resume_receiver(struct transfer *slot, const struct cfdp_persist *rec)
{
	int fd = -1;

	if (cfdp_filestore_open_modify(&store, rec->local_path, &fd) != 0) {
		return -1;
	}
	struct fdst_route *route = route_by_entity(rec->source);

	if (rec->class_id == 1) {
		struct cfdp_receiver1 *receiver = NULL;

		if (cfdp_receiver1_new(&receiver, fd, rec->source, rec->sequence, rec->file_size,
				       rec->checksum) != 0 ||
		    cfdp_receiver1_set_received(receiver, rec->offset) != 0) {
			cfdp_receiver1_free(receiver);
			close(fd);
			return -1;
		}
		slot->receiver = receiver;
	} else {
		struct cfdp_receiver2_cfg cfg;
		struct cfdp_receiver2 *receiver = NULL;

		memset(&cfg, 0, sizeof(cfg));
		cfg.tx.protocol = (uint8_t)rec->protocol;
		cfg.tx.mode = CFDP_MODE_ACK;
		cfg.tx.crc = (uint8_t)rec->pdu_crc;
		cfg.tx.entity_octets = rec->entity_octets;
		cfg.tx.seq_octets = rec->seq_octets;
		cfg.tx.source = rec->source;
		cfg.tx.sequence = rec->sequence;
		if (route == NULL) {
			close(fd);
			return -1;
		}
		cfg.tx.dest = rec->dest;
		cfg.transport = route->transport;
		cfg.peer_entity = rec->source;
		cfg.fd = fd;
		cfg.file_size = rec->file_size;
		cfg.checksum = rec->checksum;
		cfg.inactivity_ms = rec->inactivity_ms;
		cfg.ack_ms = rec->ack_ms;
		cfg.nak_ms = rec->nak_ms;
		cfg.ack_limit = rec->ack_limit;
		cfg.nak_limit = rec->nak_limit;
		if (cfdp_receiver2_new(&receiver, &cfg) != 0 ||
		    cfdp_receiver2_restore(receiver, rec->gaps, rec->gap_n, rec->eof_seen, rec->finished_sent,
					   rec->expected_sum) != 0) {
			cfdp_receiver2_free(receiver);
			close(fd);
			return -1;
		}
		slot->receiver2 = receiver;
	}
	slot->file_fd = fd;
	return 0;
}

static int resume_visit(const char *path, void *user)
{
	struct cfdp_persist rec;
	struct transfer *slot;
	const char *sum;
	int rc;

	(void)user;
	if (cfdp_persist_load(path, &rec) != 0) {
		log_msg(LOG_ERR, "fdsd: cannot read %s", path);
		return 0;
	}
	if (strcmp(rec.phase, "finished") == 0 || strcmp(rec.phase, "failed") == 0) {
		(void)cfdp_persist_remove(state_dir, rec.source, rec.sequence);
		return 0;
	}
	sum = checksum_name(rec.checksum);
	slot = claim_free();
	if (slot == NULL || sum == NULL) {
		log_msg(LOG_ERR, "fdsd: cannot resume transaction %llu-%llu", (unsigned long long)rec.source,
			(unsigned long long)rec.sequence);
		if (slot != NULL) {
			slot->used = false;
		}
		return slot == NULL ? 1 : 0;
	}
	if (rec.id == 0) {
		slot->id = next_id++;
	} else {
		slot->id = rec.id;
		if (rec.id >= next_id) {
			next_id = rec.id + 1;
		}
	}
	slot->class = rec.class_id;
	snprintf(slot->direction, sizeof(slot->direction), "%s",
		 strcmp(rec.role, "sender") == 0 ? "send" : "receive");
	snprintf(slot->local_path, sizeof(slot->local_path), "%s", rec.local_path);
	snprintf(slot->remote_path, sizeof(slot->remote_path), "%s", rec.remote_path);
	snprintf(slot->checksum, sizeof(slot->checksum), "%s", sum);
	snprintf(slot->state, sizeof(slot->state), "active");
	slot->meta = rec;
	slot->meta.id = slot->id;
	slot->have_meta = 1;
	slot->meta_valid = 1;
	if (strcmp(rec.role, "sender") == 0) {
		rc = resume_sender(slot, &rec);
	} else {
		rc = resume_receiver(slot, &rec);
	}
	if (rc != 0) {
		log_msg(LOG_ERR, "fdsd: cannot resume transaction %llu-%llu", (unsigned long long)rec.source,
			(unsigned long long)rec.sequence);
		clear_slot_io(slot);
		slot->used = false;
		return 0;
	}
	log_msg(LOG_INFO, "fdsd: resumed %s %llu-%llu at offset %llu", rec.role,
		(unsigned long long)rec.source, (unsigned long long)rec.sequence,
		(unsigned long long)rec.offset);
	if (slot->sender != NULL || slot->sender2 != NULL) {
		schedule(CFDP_STEP_AGAIN);
	}
	return 0;
}

static void resume_transfers(void)
{
	if (state_dir[0] == '\0' || !store_open || route_n == 0) {
		return;
	}
	if (cfdp_persist_list(state_dir, resume_visit, NULL) != 0) {
		log_msg(LOG_ERR, "fdsd: cannot list %s/tx", state_dir);
	}
	arm_protocol_timer();
}

int main(void)
{
	char *interface;
	const char *address;
	int listen_fd = -1;
	sigset_t mask;
	int i;
	long rc;

	for (i = 0; i < FDSD_SLOTS; i++) {
		queue[i].file_fd = -1;
	}
	interface = read_interface();
	if (interface == NULL) {
		return 1;
	}
	load_sequence();
	load_auth_group();
	if (load_config() != 0) {
		free(interface);
		shutdown_daemon();
		return 1;
	}
	driver_fd = open("/dev/fds", O_RDWR | O_CLOEXEC);

	if (getenv("LISTEN_FDS") != NULL && atoi(getenv("LISTEN_FDS")) > 0) {
		listen_fd = 3;
	}
	address = getenv("FDSD_ADDRESS");
	if (address == NULL || address[0] == '\0') {
		address = FDSD_ADDRESS;
	}

	rc = varlink_service_new(&service, "Open Space HDL", "File Delivery Service", "0.1",
				 "https://openspacehdl.org/", address, listen_fd);
	if (rc < 0) {
		log_msg(LOG_ERR, "fdsd: cannot listen on %s", address);
		free(interface);
		shutdown_daemon();
		return 1;
	}

	rc = varlink_service_add_interface(service, interface,
					   "GetStatus", method_get_status, NULL,
					   "ListTransfers", method_list, NULL,
					   "StartTransfer", method_start, NULL,
					   "Cancel", method_cancel, NULL,
					   "ListDirectory", method_list_directory, NULL,
					   NULL);
	free(interface);
	if (rc < 0) {
		log_msg(LOG_ERR, "fdsd: interface rejected");
		varlink_service_free(service);
		shutdown_daemon();
		return 1;
	}

	if (sd_event_default(&event) < 0) {
		log_msg(LOG_ERR, "fdsd: sd_event_default failed");
		varlink_service_free(service);
		shutdown_daemon();
		return 1;
	}
	sigemptyset(&mask);
	sigaddset(&mask, SIGTERM);
	sigaddset(&mask, SIGINT);
	sigprocmask(SIG_BLOCK, &mask, NULL);
	if (sd_event_add_signal(event, NULL, SIGTERM, on_signal, event) < 0 ||
	    sd_event_add_signal(event, NULL, SIGINT, on_signal, event) < 0 ||
	    sd_event_add_io(event, NULL, varlink_service_get_fd(service), EPOLLIN, on_varlink, NULL) < 0 ||
	    sd_event_add_defer(event, &pump_source, on_pump, NULL) < 0 ||
	    sd_event_add_time(event, &hold_source, CLOCK_MONOTONIC, UINT64_MAX, 0, on_hold, NULL) < 0 ||
	    sd_event_add_time(event, &protocol_timer, CLOCK_MONOTONIC, UINT64_MAX, 0, on_protocol, NULL) < 0) {
		log_msg(LOG_ERR, "fdsd: cannot arm event sources");
		varlink_service_free(service);
		shutdown_daemon();
		return 1;
	}
	sd_event_source_set_enabled(pump_source, SD_EVENT_OFF);
	sd_event_source_set_enabled(hold_source, SD_EVENT_OFF);
	sd_event_source_set_enabled(protocol_timer, SD_EVENT_OFF);
	for (i = 0; i < udp_n; i++) {
		if (sd_event_add_io(event, NULL, cfdp_udp_fd(udps[i].udp), EPOLLIN, on_udp, udps[i].udp) < 0) {
			log_msg(LOG_ERR, "fdsd: cannot watch udp");
			varlink_service_free(service);
			shutdown_daemon();
			return 1;
		}
	}

	if (sd_event_set_watchdog(event, true) < 0) {
		log_msg(LOG_ERR, "fdsd: cannot arm the watchdog");
		varlink_service_free(service);
		shutdown_daemon();
		return 1;
	}
	resume_transfers();
	sd_notify(0, "READY=1");
	log_msg(LOG_INFO, "fdsd: ready");
	sd_event_loop(event);
	varlink_service_free(service);
	shutdown_daemon();
	return 0;
}
