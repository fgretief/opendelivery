/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Text records for in-progress transactions. Readers only see a record
 * after rename, so a crash during the write leaves the previous record.
 */

#define _GNU_SOURCE

#include "persist.h"

#include "checksum.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int append_text(char *buf, size_t cap, size_t *at, const char *text)
{
	size_t n = strlen(text);

	if (*at + n >= cap) {
		errno = ENAMETOOLONG;
		return -1;
	}
	memcpy(buf + *at, text, n);
	*at += n;
	buf[*at] = '\0';
	return 0;
}

static int append_fmt(char *buf, size_t cap, size_t *at, const char *key, unsigned long long value)
{
	char line[96];
	int n = snprintf(line, sizeof(line), "%s %llu\n", key, value);

	if (n < 0 || (size_t)n >= sizeof(line)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return append_text(buf, cap, at, line);
}

static const char *checksum_token(unsigned type)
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

static int checksum_value(const char *text, unsigned *type)
{
	if (strcmp(text, "modular") == 0) {
		*type = CFDP_CHECKSUM_MODULAR;
		return 0;
	}
	if (strcmp(text, "crc32c") == 0) {
		*type = CFDP_CHECKSUM_CRC32C;
		return 0;
	}
	if (strcmp(text, "null") == 0) {
		*type = CFDP_CHECKSUM_NULL;
		return 0;
	}
	return -1;
}

static int path_ok(const char *path)
{
	if (path == NULL || path[0] == '\0' || strlen(path) > 255) {
		return 0;
	}
	return strchr(path, '\n') == NULL && strchr(path, '\r') == NULL;
}

static int txn_dir(const char *state_dir, uint64_t source, uint64_t sequence, char *dst, size_t cap)
{
	int n;

	if (state_dir == NULL || state_dir[0] == '\0') {
		errno = EINVAL;
		return -1;
	}
	n = snprintf(dst, cap, "%s/tx/%llu-%llu", state_dir, (unsigned long long)source,
		     (unsigned long long)sequence);
	if (n < 0 || (size_t)n >= cap) {
		errno = ENAMETOOLONG;
		return -1;
	}
	return 0;
}

static int fsync_dir(const char *path)
{
	int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	int rc;

	if (fd < 0) {
		return -1;
	}
	rc = fsync(fd);
	close(fd);
	return rc;
}

int cfdp_persist_save(const char *state_dir, const struct cfdp_persist *rec)
{
	char dir[4096];
	char tmp[4096];
	char final[4096];
	char body[8192];
	const char *sum;
	size_t at = 0;
	size_t i;
	ssize_t wrote;
	int fd;
	int n;

	if (rec == NULL || !path_ok(rec->local_path) || strlen(rec->remote_path) > 255 ||
	    strchr(rec->remote_path, '\n') != NULL) {
		errno = EINVAL;
		return -1;
	}
	if (strcmp(rec->role, "sender") != 0 && strcmp(rec->role, "receiver") != 0) {
		errno = EINVAL;
		return -1;
	}
	if (rec->phase[0] == '\0' || strchr(rec->phase, '\n') != NULL || rec->gap_n > CFDP_PERSIST_GAPS) {
		errno = EINVAL;
		return -1;
	}
	sum = checksum_token(rec->checksum);
	if (sum == NULL) {
		errno = EINVAL;
		return -1;
	}
	if (txn_dir(state_dir, rec->source, rec->sequence, dir, sizeof(dir)) != 0) {
		return -1;
	}
	n = snprintf(final, sizeof(final), "%s/state", dir);
	if (n < 0 || (size_t)n >= sizeof(final)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	n = snprintf(tmp, sizeof(tmp), "%s/state.tmp", dir);
	if (n < 0 || (size_t)n >= sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if (mkdir(state_dir, 0755) != 0 && errno != EEXIST) {
		return -1;
	}
	n = snprintf(body, sizeof(body), "%s/tx", state_dir);
	if (n < 0 || (size_t)n >= sizeof(body)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if (mkdir(body, 0755) != 0 && errno != EEXIST) {
		return -1;
	}
	if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
		return -1;
	}

	at = 0;
	body[0] = '\0';
	if (append_text(body, sizeof(body), &at, "role ") != 0 ||
	    append_text(body, sizeof(body), &at, rec->role) != 0 ||
	    append_text(body, sizeof(body), &at, "\nclass ") != 0) {
		return -1;
	}
	{
		char line[32];

		n = snprintf(line, sizeof(line), "%d\n", rec->class_id);
		if (n < 0 || (size_t)n >= sizeof(line) || append_text(body, sizeof(body), &at, line) != 0) {
			return -1;
		}
	}
	if (append_text(body, sizeof(body), &at, "phase ") != 0 ||
	    append_text(body, sizeof(body), &at, rec->phase) != 0 ||
	    append_text(body, sizeof(body), &at, "\n") != 0 ||
	    append_fmt(body, sizeof(body), &at, "id", rec->id) != 0 ||
	    append_fmt(body, sizeof(body), &at, "source", rec->source) != 0 ||
	    append_fmt(body, sizeof(body), &at, "sequence", rec->sequence) != 0 ||
	    append_fmt(body, sizeof(body), &at, "dest", rec->dest) != 0 ||
	    append_fmt(body, sizeof(body), &at, "file_size", rec->file_size) != 0 ||
	    append_fmt(body, sizeof(body), &at, "offset", rec->offset) != 0 ||
	    append_text(body, sizeof(body), &at, "checksum ") != 0 ||
	    append_text(body, sizeof(body), &at, sum) != 0 ||
	    append_text(body, sizeof(body), &at, "\n") != 0 ||
	    append_fmt(body, sizeof(body), &at, "expected_sum", rec->expected_sum) != 0 ||
	    append_fmt(body, sizeof(body), &at, "eof_seen", (unsigned long long)rec->eof_seen) != 0 ||
	    append_fmt(body, sizeof(body), &at, "eof_acked", (unsigned long long)rec->eof_acked) != 0 ||
	    append_fmt(body, sizeof(body), &at, "finished_sent", (unsigned long long)rec->finished_sent) != 0 ||
	    append_fmt(body, sizeof(body), &at, "pdu_crc", (unsigned long long)rec->pdu_crc) != 0 ||
	    append_fmt(body, sizeof(body), &at, "protocol", rec->protocol) != 0 ||
	    append_fmt(body, sizeof(body), &at, "entity_octets", rec->entity_octets) != 0 ||
	    append_fmt(body, sizeof(body), &at, "seq_octets", rec->seq_octets) != 0 ||
	    append_fmt(body, sizeof(body), &at, "inactivity_ms", rec->inactivity_ms) != 0 ||
	    append_fmt(body, sizeof(body), &at, "ack_ms", rec->ack_ms) != 0 ||
	    append_fmt(body, sizeof(body), &at, "nak_ms", rec->nak_ms) != 0 ||
	    append_fmt(body, sizeof(body), &at, "ack_limit", rec->ack_limit) != 0 ||
	    append_fmt(body, sizeof(body), &at, "nak_limit", rec->nak_limit) != 0 ||
	    append_text(body, sizeof(body), &at, "local ") != 0 ||
	    append_text(body, sizeof(body), &at, rec->local_path) != 0 ||
	    append_text(body, sizeof(body), &at, "\nremote ") != 0 ||
	    append_text(body, sizeof(body), &at, rec->remote_path) != 0 ||
	    append_text(body, sizeof(body), &at, "\n") != 0) {
		return -1;
	}
	for (i = 0; i < rec->gap_n; i++) {
		char line[96];

		n = snprintf(line, sizeof(line), "gap %llu %llu\n", (unsigned long long)rec->gaps[i].start,
			     (unsigned long long)rec->gaps[i].end);
		if (n < 0 || (size_t)n >= sizeof(line) || append_text(body, sizeof(body), &at, line) != 0) {
			return -1;
		}
	}

	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		return -1;
	}
	wrote = write(fd, body, at);
	if (wrote != (ssize_t)at || fsync(fd) != 0) {
		int saved = errno;

		close(fd);
		unlink(tmp);
		errno = saved != 0 ? saved : EIO;
		return -1;
	}
	if (close(fd) != 0) {
		unlink(tmp);
		return -1;
	}
	if (rename(tmp, final) != 0) {
		int saved = errno;

		unlink(tmp);
		errno = saved;
		return -1;
	}
	if (fsync_dir(dir) != 0) {
		return -1;
	}
	return 0;
}

static int take_u64(const char *text, uint64_t *out)
{
	char *end = NULL;
	unsigned long long value;

	if (text == NULL || text[0] == '\0') {
		return -1;
	}
	errno = 0;
	value = strtoull(text, &end, 10);
	if (end == text || *end != '\0' || errno != 0) {
		return -1;
	}
	*out = (uint64_t)value;
	return 0;
}

int cfdp_persist_load(const char *path, struct cfdp_persist *rec)
{
	FILE *file;
	char line[512];
	int saw_role = 0;
	int saw_phase = 0;
	int saw_local = 0;

	if (path == NULL || rec == NULL) {
		errno = EINVAL;
		return -1;
	}
	memset(rec, 0, sizeof(*rec));
	rec->class_id = 1;
	rec->protocol = 2;
	rec->entity_octets = 1;
	rec->seq_octets = 1;
	rec->inactivity_ms = 30000;
	rec->ack_ms = 1000;
	rec->nak_ms = 1000;
	rec->ack_limit = 5;
	rec->nak_limit = 5;
	file = fopen(path, "r");
	if (file == NULL) {
		return -1;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		char *value;
		size_t len = strlen(line);
		uint64_t number = 0;

		if (len == 0 || line[len - 1] != '\n') {
			fclose(file);
			errno = EINVAL;
			return -1;
		}
		line[len - 1] = '\0';
		if (line[0] == '\0' || line[0] == '#') {
			continue;
		}
		value = strchr(line, ' ');
		if (value == NULL) {
			fclose(file);
			errno = EINVAL;
			return -1;
		}
		*value++ = '\0';
		if (strcmp(line, "role") == 0) {
			if (strlen(value) >= sizeof(rec->role)) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			memcpy(rec->role, value, strlen(value) + 1);
			saw_role = 1;
		} else if (strcmp(line, "phase") == 0) {
			if (strlen(value) >= sizeof(rec->phase)) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			memcpy(rec->phase, value, strlen(value) + 1);
			saw_phase = 1;
		} else if (strcmp(line, "class") == 0) {
			if (take_u64(value, &number) != 0 || (number != 1 && number != 2)) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			rec->class_id = (int)number;
		} else if (strcmp(line, "checksum") == 0) {
			if (checksum_value(value, &rec->checksum) != 0) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
		} else if (strcmp(line, "local") == 0) {
			if (!path_ok(value)) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			memcpy(rec->local_path, value, strlen(value) + 1);
			saw_local = 1;
		} else if (strcmp(line, "remote") == 0) {
			if (strlen(value) > 255 || strchr(value, '\n') != NULL) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			memcpy(rec->remote_path, value, strlen(value) + 1);
		} else if (strcmp(line, "gap") == 0) {
			char *end = NULL;
			unsigned long long start;
			unsigned long long stop;

			if (rec->gap_n >= CFDP_PERSIST_GAPS) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			errno = 0;
			start = strtoull(value, &end, 10);
			if (end == value || *end != ' ' || errno != 0) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			stop = strtoull(end + 1, &end, 10);
			if (end == NULL || *end != '\0' || errno != 0 || stop < start) {
				fclose(file);
				errno = EINVAL;
				return -1;
			}
			rec->gaps[rec->gap_n].start = (uint64_t)start;
			rec->gaps[rec->gap_n].end = (uint64_t)stop;
			rec->gap_n++;
		} else if (take_u64(value, &number) != 0) {
			fclose(file);
			errno = EINVAL;
			return -1;
		} else if (strcmp(line, "id") == 0) {
			rec->id = number;
		} else if (strcmp(line, "source") == 0) {
			rec->source = number;
		} else if (strcmp(line, "sequence") == 0) {
			rec->sequence = number;
		} else if (strcmp(line, "dest") == 0) {
			rec->dest = number;
		} else if (strcmp(line, "file_size") == 0) {
			rec->file_size = number;
		} else if (strcmp(line, "offset") == 0) {
			rec->offset = number;
		} else if (strcmp(line, "expected_sum") == 0) {
			rec->expected_sum = (uint32_t)number;
		} else if (strcmp(line, "eof_seen") == 0) {
			rec->eof_seen = number != 0;
		} else if (strcmp(line, "eof_acked") == 0) {
			rec->eof_acked = number != 0;
		} else if (strcmp(line, "finished_sent") == 0) {
			rec->finished_sent = number != 0;
		} else if (strcmp(line, "pdu_crc") == 0) {
			rec->pdu_crc = number != 0;
		} else if (strcmp(line, "protocol") == 0) {
			rec->protocol = (unsigned)number;
		} else if (strcmp(line, "entity_octets") == 0) {
			rec->entity_octets = (uint8_t)number;
		} else if (strcmp(line, "seq_octets") == 0) {
			rec->seq_octets = (uint8_t)number;
		} else if (strcmp(line, "inactivity_ms") == 0) {
			rec->inactivity_ms = (uint32_t)number;
		} else if (strcmp(line, "ack_ms") == 0) {
			rec->ack_ms = (uint32_t)number;
		} else if (strcmp(line, "nak_ms") == 0) {
			rec->nak_ms = (uint32_t)number;
		} else if (strcmp(line, "ack_limit") == 0) {
			rec->ack_limit = (unsigned)number;
		} else if (strcmp(line, "nak_limit") == 0) {
			rec->nak_limit = (unsigned)number;
		}
	}
	fclose(file);
	if (!saw_role || !saw_phase || !saw_local) {
		errno = EINVAL;
		return -1;
	}
	if (strcmp(rec->role, "sender") != 0 && strcmp(rec->role, "receiver") != 0) {
		errno = EINVAL;
		return -1;
	}
	return 0;
}

int cfdp_persist_remove(const char *state_dir, uint64_t source, uint64_t sequence)
{
	char dir[4096];
	char path[4096];
	int n;

	if (txn_dir(state_dir, source, sequence, dir, sizeof(dir)) != 0) {
		return -1;
	}
	n = snprintf(path, sizeof(path), "%s/state", dir);
	if (n < 0 || (size_t)n >= sizeof(path)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if (unlink(path) != 0 && errno != ENOENT) {
		return -1;
	}
	if (rmdir(dir) != 0 && errno != ENOENT && errno != ENOTEMPTY) {
		return -1;
	}
	return 0;
}

int cfdp_persist_list(const char *state_dir, int (*visit)(const char *path, void *user), void *user)
{
	char tx[4096];
	DIR *dir;
	struct dirent *ent;
	int n;

	if (state_dir == NULL || visit == NULL) {
		errno = EINVAL;
		return -1;
	}
	n = snprintf(tx, sizeof(tx), "%s/tx", state_dir);
	if (n < 0 || (size_t)n >= sizeof(tx)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	dir = opendir(tx);
	if (dir == NULL) {
		if (errno == ENOENT) {
			return 0;
		}
		return -1;
	}
	while ((ent = readdir(dir)) != NULL) {
		char path[4096];
		struct stat st;

		if (ent->d_name[0] == '.') {
			continue;
		}
		n = snprintf(path, sizeof(path), "%s/%s/state", tx, ent->d_name);
		if (n < 0 || (size_t)n >= sizeof(path)) {
			closedir(dir);
			errno = ENAMETOOLONG;
			return -1;
		}
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
			continue;
		}
		if (visit(path, user) != 0) {
			break;
		}
	}
	closedir(dir);
	return 0;
}
