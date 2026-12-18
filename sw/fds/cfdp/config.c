/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Reads fdsd.conf, the transport files, and the peer files. Later keys replace
 * earlier ones. A higher-priority directory replaces a file of the same name.
 * An empty file, or a symlink to /dev/null, drops that name.
 */

#define _GNU_SOURCE

#include "config.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define CONF_FILES 32

struct conf_file {
	char name[256];
	char path[4096];
};

static void fail(struct cfdp_conf *conf, const char *text)
{
	snprintf(conf->error, sizeof(conf->error), "%s", text);
}

static void defaults(struct cfdp_conf *conf)
{
	memset(conf, 0, sizeof(*conf));
	conf->entity = 1;
	conf->entity_octets = 1;
	conf->seq_octets = 1;
	memcpy(conf->checksum, "crc32c", sizeof("crc32c"));
	conf->inactivity_ms = 30000;
	conf->ack_ms = 1000;
	conf->nak_ms = 1000;
	conf->ack_limit = 5;
	conf->nak_limit = 5;
}

static char *trim(char *text)
{
	char *end;

	while (*text != '\0' && isspace((unsigned char)*text)) {
		text++;
	}
	end = text + strlen(text);
	while (end > text && isspace((unsigned char)end[-1])) {
		end--;
	}
	*end = '\0';
	return text;
}

static int copy_text(char *dst, size_t cap, const char *src)
{
	size_t n = strlen(src);

	if (n == 0 || n >= cap) {
		return -1;
	}
	memcpy(dst, src, n + 1);
	return 0;
}

static int take_u64(const char *text, uint64_t *out, uint64_t max)
{
	char *end = NULL;
	unsigned long long value;

	errno = 0;
	value = strtoull(text, &end, 10);
	if (end == text || *end != '\0' || errno != 0 || value > max) {
		return -1;
	}
	*out = (uint64_t)value;
	return 0;
}

static int take_bool(const char *text, int *out)
{
	if (strcmp(text, "yes") == 0 || strcmp(text, "1") == 0) {
		*out = 1;
		return 0;
	}
	if (strcmp(text, "no") == 0 || strcmp(text, "0") == 0) {
		*out = 0;
		return 0;
	}
	return -1;
}

static int assign_service(struct cfdp_conf *conf, const char *key, const char *value)
{
	uint64_t number = 0;

	if (strcmp(key, "Entity") == 0) {
		if (take_u64(value, &conf->entity, UINT64_MAX) != 0) {
			fail(conf, "Entity is not a number");
			return -1;
		}
	} else if (strcmp(key, "EntityOctets") == 0) {
		if (take_u64(value, &number, 8) != 0 || number < 1) {
			fail(conf, "EntityOctets must be 1..8");
			return -1;
		}
		conf->entity_octets = (uint8_t)number;
	} else if (strcmp(key, "SeqOctets") == 0) {
		if (take_u64(value, &number, 8) != 0 || number < 1) {
			fail(conf, "SeqOctets must be 1..8");
			return -1;
		}
		conf->seq_octets = (uint8_t)number;
	} else if (strcmp(key, "Store") == 0) {
		if (copy_text(conf->store, sizeof(conf->store), value) != 0) {
			fail(conf, "Store path is empty or too long");
			return -1;
		}
	} else if (strcmp(key, "Checksum") == 0) {
		if (strcmp(value, "crc32c") != 0 && strcmp(value, "modular") != 0 &&
		    strcmp(value, "null") != 0) {
			fail(conf, "Checksum must be crc32c, modular, or null");
			return -1;
		}
		memcpy(conf->checksum, value, strlen(value) + 1);
	} else if (strcmp(key, "PduCrc") == 0) {
		if (take_bool(value, &conf->pdu_crc) != 0) {
			fail(conf, "PduCrc must be yes or no");
			return -1;
		}
	} else if (strcmp(key, "YamcsListing") == 0) {
		if (take_bool(value, &conf->yamcs_listing) != 0) {
			fail(conf, "YamcsListing must be yes or no");
			return -1;
		}
	} else if (strcmp(key, "InactivityMs") == 0) {
		if (take_u64(value, &number, 0xffffffffu) != 0) {
			fail(conf, "InactivityMs is not a number");
			return -1;
		}
		conf->inactivity_ms = (uint32_t)number;
	} else if (strcmp(key, "AckMs") == 0) {
		if (take_u64(value, &number, 0xffffffffu) != 0) {
			fail(conf, "AckMs is not a number");
			return -1;
		}
		conf->ack_ms = (uint32_t)number;
	} else if (strcmp(key, "NakMs") == 0) {
		if (take_u64(value, &number, 0xffffffffu) != 0) {
			fail(conf, "NakMs is not a number");
			return -1;
		}
		conf->nak_ms = (uint32_t)number;
	} else if (strcmp(key, "AckLimit") == 0) {
		if (take_u64(value, &number, 1000) != 0 || number < 1) {
			fail(conf, "AckLimit must be 1..1000");
			return -1;
		}
		conf->ack_limit = (unsigned)number;
	} else if (strcmp(key, "NakLimit") == 0) {
		if (take_u64(value, &number, 1000) != 0 || number < 1) {
			fail(conf, "NakLimit must be 1..1000");
			return -1;
		}
		conf->nak_limit = (unsigned)number;
	} else {
		fail(conf, "unknown service key");
		return -1;
	}
	return 0;
}

static int assign_transport(struct cfdp_conf_transport *hop, struct cfdp_conf *conf, const char *key,
			    const char *value)
{
	if (strcmp(key, "Name") == 0) {
		if (copy_text(hop->name, sizeof(hop->name), value) != 0) {
			fail(conf, "transport Name is empty or too long");
			return -1;
		}
	} else if (strcmp(key, "Kind") == 0) {
		if (strcmp(value, "udp") != 0 && strcmp(value, "tcp") != 0 &&
		    strcmp(value, "openlink") != 0 && strcmp(value, "mqtt") != 0 &&
		    strcmp(value, "zmq") != 0 && strcmp(value, "mqueue") != 0) {
			fail(conf, "transport Kind is unknown");
			return -1;
		}
		memcpy(hop->kind, value, strlen(value) + 1);
	} else if (strcmp(key, "Bind") == 0) {
		if (copy_text(hop->bind, sizeof(hop->bind), value) != 0) {
			fail(conf, "transport Bind is empty or too long");
			return -1;
		}
	} else {
		fail(conf, "unknown transport key");
		return -1;
	}
	return 0;
}

static int assign_peer(struct cfdp_conf_peer *peer, struct cfdp_conf *conf, const char *key,
		       const char *value)
{
	uint64_t number = 0;

	if (strcmp(key, "Entity") == 0) {
		if (take_u64(value, &peer->entity, UINT64_MAX) != 0) {
			fail(conf, "peer Entity is not a number");
			return -1;
		}
	} else if (strcmp(key, "Transport") == 0) {
		if (copy_text(peer->transport, sizeof(peer->transport), value) != 0) {
			fail(conf, "peer Transport is empty or too long");
			return -1;
		}
	} else if (strcmp(key, "Address") == 0) {
		if (copy_text(peer->address, sizeof(peer->address), value) != 0) {
			fail(conf, "peer Address is empty or too long");
			return -1;
		}
	} else if (strcmp(key, "Protocol") == 0) {
		if (take_u64(value, &number, 2) != 0 || (number != 1 && number != 2)) {
			fail(conf, "Protocol must be 1 or 2");
			return -1;
		}
		peer->protocol = (unsigned)number;
	} else {
		fail(conf, "unknown peer key");
		return -1;
	}
	return 0;
}

static int apply_file(struct cfdp_conf *conf, const char *path, int section, void *item)
{
	FILE *file;
	char line[512];
	int saw_section = 0;

	file = fopen(path, "r");
	if (file == NULL) {
		fail(conf, "cannot read configuration file");
		return -1;
	}
	while (fgets(line, sizeof(line), file) != NULL) {
		char *text;
		char *value;
		size_t len = strlen(line);

		if (len == 0 || line[len - 1] != '\n') {
			fclose(file);
			fail(conf, "configuration line is too long");
			return -1;
		}
		text = trim(line);
		if (text[0] == '\0' || text[0] == '#') {
			continue;
		}
		if (text[0] == '[') {
			if (strcmp(text, "[Service]") == 0) {
				saw_section = 1;
			} else if (strcmp(text, "[Transport]") == 0) {
				saw_section = 2;
			} else if (strcmp(text, "[Peer]") == 0) {
				saw_section = 3;
			} else {
				fclose(file);
				fail(conf, "unknown configuration section");
				return -1;
			}
			if (saw_section != section) {
				fclose(file);
				fail(conf, "configuration section does not match the directory");
				return -1;
			}
			continue;
		}
		value = strchr(text, '=');
		if (value == NULL) {
			fclose(file);
			fail(conf, "configuration line has no =");
			return -1;
		}
		*value++ = '\0';
		text = trim(text);
		value = trim(value);
		if ((saw_section == 0 ? section : saw_section) == 1) {
			if (assign_service(conf, text, value) != 0) {
				fclose(file);
				return -1;
			}
		} else if ((saw_section == 0 ? section : saw_section) == 2) {
			if (assign_transport(item, conf, text, value) != 0) {
				fclose(file);
				return -1;
			}
		} else if (assign_peer(item, conf, text, value) != 0) {
			fclose(file);
			return -1;
		}
	}
	fclose(file);
	return 0;
}

static int ends_with_conf(const char *name)
{
	size_t n = strlen(name);

	return n > 5 && strcmp(name + n - 5, ".conf") == 0;
}

static int file_cmp(const void *a, const void *b)
{
	const struct conf_file *left = a;
	const struct conf_file *right = b;

	return strcmp(left->name, right->name);
}

static int find_name(struct conf_file *items, int n, const char *name)
{
	int i;

	for (i = 0; i < n; i++) {
		if (strcmp(items[i].name, name) == 0) {
			return i;
		}
	}
	return -1;
}

/* 1 is a real file, 2 masks the name, 0 is ignored. */
static int file_class(const char *path)
{
	struct stat st;
	char target[32];
	ssize_t n;

	if (lstat(path, &st) != 0) {
		return 0;
	}
	if (S_ISLNK(st.st_mode)) {
		n = readlink(path, target, sizeof(target) - 1);
		if (n == (ssize_t)strlen("/dev/null") && memcmp(target, "/dev/null", (size_t)n) == 0) {
			return 2;
		}
	}
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return 0;
	}
	if (st.st_size == 0) {
		return 2;
	}
	return 1;
}

static void remove_slot(struct conf_file *items, int *n, int slot)
{
	memmove(&items[slot], &items[slot + 1], (size_t)(*n - slot - 1) * sizeof(*items));
	(*n)--;
}

static int collect_dir(const char *dir, struct conf_file *items, int *n)
{
	DIR *handle;
	struct dirent *ent;

	if (dir == NULL || dir[0] == '\0') {
		return 0;
	}
	handle = opendir(dir);
	if (handle == NULL) {
		if (errno == ENOENT) {
			return 0;
		}
		return -1;
	}
	while ((ent = readdir(handle)) != NULL) {
		char path[4096];
		int slot;
		int written;
		int cls;

		if (ent->d_name[0] == '.' || !ends_with_conf(ent->d_name)) {
			continue;
		}
		written = snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
		if (written < 0 || (size_t)written >= sizeof(path)) {
			closedir(handle);
			errno = ENAMETOOLONG;
			return -1;
		}
		cls = file_class(path);
		if (cls == 0) {
			continue;
		}
		slot = find_name(items, *n, ent->d_name);
		if (cls == 2) {
			if (slot >= 0) {
				remove_slot(items, n, slot);
			}
			continue;
		}
		if (slot >= 0) {
			memcpy(items[slot].path, path, strlen(path) + 1);
			continue;
		}
		if (*n >= CONF_FILES || strlen(ent->d_name) >= sizeof(items[0].name)) {
			closedir(handle);
			errno = ENOSPC;
			return -1;
		}
		memcpy(items[*n].name, ent->d_name, strlen(ent->d_name) + 1);
		memcpy(items[*n].path, path, strlen(path) + 1);
		(*n)++;
	}
	closedir(handle);
	return 0;
}

static int collect_ranked(const char *const *dirs, int dir_n, const char *rel, struct conf_file *items,
			  int *n)
{
	int i;

	*n = 0;
	for (i = 0; i < dir_n; i++) {
		char dir[4096];
		int written;

		if (dirs == NULL || dirs[i] == NULL || dirs[i][0] == '\0') {
			continue;
		}
		written = snprintf(dir, sizeof(dir), "%s/%s", dirs[i], rel);
		if (written < 0 || (size_t)written >= sizeof(dir)) {
			errno = ENAMETOOLONG;
			return -1;
		}
		if (collect_dir(dir, items, n) != 0) {
			return -1;
		}
	}
	qsort(items, (size_t)*n, sizeof(items[0]), file_cmp);
	return 0;
}

/* The last real file wins. A mask clears a lower file of the same name. */
static int ranked_one(const char *const *dirs, int dir_n, const char *name, char *path, size_t cap)
{
	int i;

	path[0] = '\0';
	for (i = 0; i < dir_n; i++) {
		char full[4096];
		int written;
		int cls;

		if (dirs == NULL || dirs[i] == NULL || dirs[i][0] == '\0') {
			continue;
		}
		written = snprintf(full, sizeof(full), "%s/%s", dirs[i], name);
		if (written < 0 || (size_t)written >= sizeof(full)) {
			errno = ENAMETOOLONG;
			return -1;
		}
		cls = file_class(full);
		if (cls == 1) {
			if ((size_t)written >= cap) {
				errno = ENAMETOOLONG;
				return -1;
			}
			memcpy(path, full, (size_t)written + 1);
		} else if (cls == 2) {
			path[0] = '\0';
		}
	}
	return 0;
}

static int load_service(struct cfdp_conf *conf, const char *const *dirs, int dir_n)
{
	struct conf_file drops[CONF_FILES];
	char base[4096];
	int n = 0;
	int i;

	if (ranked_one(dirs, dir_n, "fdsd.conf", base, sizeof(base)) != 0) {
		fail(conf, "configuration path is too long");
		return -1;
	}
	if (base[0] != '\0' && apply_file(conf, base, 1, NULL) != 0) {
		return -1;
	}
	if (collect_ranked(dirs, dir_n, "fdsd.conf.d", drops, &n) != 0) {
		fail(conf, "cannot list fdsd.conf.d");
		return -1;
	}
	for (i = 0; i < n; i++) {
		if (apply_file(conf, drops[i].path, 1, NULL) != 0) {
			return -1;
		}
	}
	return 0;
}

static int find_transport(const struct cfdp_conf *conf, const char *name)
{
	int i;

	for (i = 0; i < conf->transport_n; i++) {
		if (strcmp(conf->transports[i].name, name) == 0) {
			return i;
		}
	}
	return -1;
}

static int find_peer(const struct cfdp_conf *conf, uint64_t entity)
{
	int i;

	for (i = 0; i < conf->peer_n; i++) {
		if (conf->peers[i].entity == entity) {
			return i;
		}
	}
	return -1;
}

static int remember_source(char *dst, size_t cap, const char *path)
{
	size_t n = strlen(path);

	if (n >= cap) {
		return -1;
	}
	memcpy(dst, path, n + 1);
	return 0;
}

static int load_numbered(struct cfdp_conf *conf, const char *const *dirs, int dir_n, const char *leaf,
			 int section)
{
	struct conf_file files[CONF_FILES];
	int n = 0;
	int i;

	if (collect_ranked(dirs, dir_n, leaf, files, &n) != 0) {
		fail(conf, "cannot list configuration directory");
		return -1;
	}
	for (i = 0; i < n; i++) {
		struct conf_file drops[CONF_FILES];
		char rel[512];
		int drops_n = 0;
		int d;
		int written;

		written = snprintf(rel, sizeof(rel), "%s/%s.d", leaf, files[i].name);
		if (written < 0 || (size_t)written >= sizeof(rel)) {
			fail(conf, "configuration name is too long");
			return -1;
		}
		if (section == 2) {
			struct cfdp_conf_transport hop;

			if (conf->transport_n >= CFDP_CONF_TRANSPORTS) {
				fail(conf, "too many transports");
				return -1;
			}
			memset(&hop, 0, sizeof(hop));
			if (apply_file(conf, files[i].path, 2, &hop) != 0) {
				return -1;
			}
			if (collect_ranked(dirs, dir_n, rel, drops, &drops_n) != 0) {
				fail(conf, "cannot list transport drop-ins");
				return -1;
			}
			for (d = 0; d < drops_n; d++) {
				if (apply_file(conf, drops[d].path, 2, &hop) != 0) {
					return -1;
				}
			}
			if (hop.name[0] == '\0' || hop.kind[0] == '\0') {
				fail(conf, "a transport needs Name and Kind");
				return -1;
			}
			if (find_transport(conf, hop.name) >= 0) {
				fail(conf, "duplicate transport name");
				return -1;
			}
			if (remember_source(hop.source, sizeof(hop.source), files[i].path) != 0) {
				fail(conf, "configuration path is too long");
				return -1;
			}
			conf->transports[conf->transport_n++] = hop;
		} else {
			struct cfdp_conf_peer peer;

			if (conf->peer_n >= CFDP_CONF_PEERS) {
				fail(conf, "too many peers");
				return -1;
			}
			memset(&peer, 0, sizeof(peer));
			peer.protocol = 2;
			if (apply_file(conf, files[i].path, 3, &peer) != 0) {
				return -1;
			}
			if (collect_ranked(dirs, dir_n, rel, drops, &drops_n) != 0) {
				fail(conf, "cannot list peer drop-ins");
				return -1;
			}
			for (d = 0; d < drops_n; d++) {
				if (apply_file(conf, drops[d].path, 3, &peer) != 0) {
					return -1;
				}
			}
			if (peer.transport[0] == '\0' || peer.address[0] == '\0') {
				fail(conf, "a peer needs Transport and Address");
				return -1;
			}
			if (find_peer(conf, peer.entity) >= 0) {
				fail(conf, "duplicate entity");
				return -1;
			}
			if (remember_source(peer.source, sizeof(peer.source), files[i].path) != 0) {
				fail(conf, "configuration path is too long");
				return -1;
			}
			conf->peers[conf->peer_n++] = peer;
		}
	}
	return 0;
}

int cfdp_conf_load(struct cfdp_conf *out, const char *const *dirs, int dir_n)
{
	if (out == NULL || dir_n < 0) {
		errno = EINVAL;
		return -1;
	}
	defaults(out);
	if (load_service(out, dirs, dir_n) != 0) {
		return -1;
	}
	if (load_numbered(out, dirs, dir_n, "transports", 2) != 0) {
		return -1;
	}
	if (load_numbered(out, dirs, dir_n, "peers", 3) != 0) {
		return -1;
	}
	return 0;
}

int cfdp_conf_roots(char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH], const char *dirs[CFDP_CONF_ROOTS])
{
	static const char *rel[CFDP_CONF_ROOTS] = {
		"usr/lib/fdsd",
		"usr/local/lib/fdsd",
		"run/fdsd",
		"etc/fdsd",
	};
	static const char *absolute[CFDP_CONF_ROOTS] = {
		"/usr/lib/fdsd",
		"/usr/local/lib/fdsd",
		"/run/fdsd",
		"/etc/fdsd",
	};
	const char *root = getenv("FDSD_CONF_ROOT");
	int i;

	if (storage == NULL || dirs == NULL) {
		errno = EINVAL;
		return -1;
	}
	for (i = 0; i < CFDP_CONF_ROOTS; i++) {
		int written;

		if (root != NULL && root[0] != '\0') {
			written = snprintf(storage[i], CFDP_CONF_PATH, "%s/%s", root, rel[i]);
		} else {
			written = snprintf(storage[i], CFDP_CONF_PATH, "%s", absolute[i]);
		}
		if (written < 0 || written >= CFDP_CONF_PATH) {
			errno = ENAMETOOLONG;
			return -1;
		}
		dirs[i] = storage[i];
	}
	return 0;
}

int cfdp_conf_writable(const char *path)
{
	char buf[CFDP_CONF_PATH];
	struct statvfs st;
	size_t n;

	if (path == NULL || path[0] == '\0') {
		return 0;
	}
	n = strlen(path);
	if (n >= sizeof(buf)) {
		return 0;
	}
	memcpy(buf, path, n + 1);
	for (;;) {
		char *slash;

		if (statvfs(buf, &st) == 0) {
			return (st.f_flag & ST_RDONLY) == 0;
		}
		if (errno != ENOENT) {
			return 0;
		}
		slash = strrchr(buf, '/');
		if (slash == NULL) {
			return 0;
		}
		if (slash == buf) {
			buf[1] = '\0';
			if (statvfs(buf, &st) != 0) {
				return 0;
			}
			return (st.f_flag & ST_RDONLY) == 0;
		}
		*slash = '\0';
	}
}

static struct cfdp_conf_transport *udp_transport(struct cfdp_conf *conf)
{
	int i;

	for (i = 0; i < conf->transport_n; i++) {
		if (strcmp(conf->transports[i].kind, "udp") == 0) {
			return &conf->transports[i];
		}
	}
	if (conf->transport_n >= CFDP_CONF_TRANSPORTS) {
		fail(conf, "too many transports");
		return NULL;
	}
	memset(&conf->transports[conf->transport_n], 0, sizeof(conf->transports[0]));
	memcpy(conf->transports[conf->transport_n].name, "udp", sizeof("udp"));
	memcpy(conf->transports[conf->transport_n].kind, "udp", sizeof("udp"));
	return &conf->transports[conf->transport_n++];
}

int cfdp_conf_apply_env(struct cfdp_conf *conf)
{
	const char *text;
	char *end = NULL;
	uint64_t number = 0;

	if (conf == NULL) {
		errno = EINVAL;
		return -1;
	}
	text = getenv("FDSD_ENTITY");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &conf->entity, UINT64_MAX) != 0) {
			fail(conf, "FDSD_ENTITY is not a number");
			return -1;
		}
	}
	text = getenv("FDSD_ENTITY_OCTETS");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 8) != 0 || number < 1) {
			fail(conf, "FDSD_ENTITY_OCTETS must be 1..8");
			return -1;
		}
		conf->entity_octets = (uint8_t)number;
	}
	text = getenv("FDSD_SEQ_OCTETS");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 8) != 0 || number < 1) {
			fail(conf, "FDSD_SEQ_OCTETS must be 1..8");
			return -1;
		}
		conf->seq_octets = (uint8_t)number;
	}
	text = getenv("FDSD_STORE");
	if (text != NULL && text[0] != '\0') {
		if (copy_text(conf->store, sizeof(conf->store), text) != 0) {
			fail(conf, "FDSD_STORE is too long");
			return -1;
		}
	}
	text = getenv("FDSD_PDU_CRC");
	if (text != NULL && text[0] != '\0') {
		conf->pdu_crc = strcmp(text, "0") != 0 && strcmp(text, "no") != 0;
	}
	text = getenv("FDSD_YAMCS_LISTING");
	if (text != NULL && text[0] != '\0') {
		conf->yamcs_listing = strcmp(text, "1") == 0 || strcmp(text, "yes") == 0;
	}
	text = getenv("FDSD_INACTIVITY_MS");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 0xffffffffu) != 0) {
			fail(conf, "FDSD_INACTIVITY_MS is not a number");
			return -1;
		}
		conf->inactivity_ms = (uint32_t)number;
	}
	text = getenv("FDSD_ACK_MS");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 0xffffffffu) != 0) {
			fail(conf, "FDSD_ACK_MS is not a number");
			return -1;
		}
		conf->ack_ms = (uint32_t)number;
	}
	text = getenv("FDSD_NAK_MS");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 0xffffffffu) != 0) {
			fail(conf, "FDSD_NAK_MS is not a number");
			return -1;
		}
		conf->nak_ms = (uint32_t)number;
	}
	text = getenv("FDSD_ACK_LIMIT");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 1000) != 0 || number < 1) {
			fail(conf, "FDSD_ACK_LIMIT must be 1..1000");
			return -1;
		}
		conf->ack_limit = (unsigned)number;
	}
	text = getenv("FDSD_NAK_LIMIT");
	if (text != NULL && text[0] != '\0') {
		if (take_u64(text, &number, 1000) != 0 || number < 1) {
			fail(conf, "FDSD_NAK_LIMIT must be 1..1000");
			return -1;
		}
		conf->nak_limit = (unsigned)number;
	}
	text = getenv("FDSD_UDP_BIND");
	if (text != NULL && text[0] != '\0') {
		struct cfdp_conf_transport *hop = udp_transport(conf);

		if (hop == NULL) {
			return -1;
		}
		if (copy_text(hop->bind, sizeof(hop->bind), text) != 0) {
			fail(conf, "FDSD_UDP_BIND is too long");
			return -1;
		}
	}
	text = getenv("FDSD_PEER");
	if (text != NULL && text[0] != '\0') {
		const char *at = strchr(text, '@');
		struct cfdp_conf_transport *hop;
		struct cfdp_conf_peer *peer;
		const char *version;
		int slot;

		if (at == NULL || at == text) {
			fail(conf, "FDSD_PEER must be entity@host:port");
			return -1;
		}
		errno = 0;
		number = strtoull(text, &end, 10);
		if (end != at || errno != 0) {
			fail(conf, "FDSD_PEER must be entity@host:port");
			return -1;
		}
		hop = udp_transport(conf);
		if (hop == NULL) {
			return -1;
		}
		slot = find_peer(conf, (uint64_t)number);
		if (slot < 0) {
			if (conf->peer_n >= CFDP_CONF_PEERS) {
				fail(conf, "too many peers");
				return -1;
			}
			slot = conf->peer_n++;
			memset(&conf->peers[slot], 0, sizeof(conf->peers[slot]));
		}
		peer = &conf->peers[slot];
		peer->entity = (uint64_t)number;
		peer->protocol = 2;
		memcpy(peer->transport, hop->name, strlen(hop->name) + 1);
		if (copy_text(peer->address, sizeof(peer->address), at + 1) != 0) {
			fail(conf, "FDSD_PEER address is too long");
			return -1;
		}
		memcpy(peer->source, "FDSD_PEER", sizeof("FDSD_PEER"));
		version = getenv("FDSD_PEER_VERSION");
		if (version != NULL && strcmp(version, "1") == 0) {
			peer->protocol = 1;
		}
	}
	return 0;
}
