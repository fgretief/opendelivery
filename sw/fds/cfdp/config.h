/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Key=value configuration. Directories are passed in ascending priority:
 * /usr/lib/fdsd, /usr/local/lib/fdsd, /run/fdsd, /etc/fdsd. A file of the
 * same name in a higher directory replaces the lower one. An empty file or
 * a symlink to /dev/null masks that name. Drop-ins in a sibling .conf.d
 * directory are applied afterwards, in lexical order.
 */

#ifndef CFDP_CONFIG_H
#define CFDP_CONFIG_H

#include <stdint.h>

#define CFDP_CONF_TRANSPORTS 8
#define CFDP_CONF_PEERS      16
#define CFDP_CONF_ROOTS      4
#define CFDP_CONF_PATH       4096

struct cfdp_conf_transport {
	char name[64];
	char kind[16];
	char bind[64];
	char source[CFDP_CONF_PATH];
};

struct cfdp_conf_peer {
	uint64_t entity;
	char transport[64];
	char address[128];
	unsigned protocol;
	char source[CFDP_CONF_PATH];
};

struct cfdp_conf {
	uint64_t entity;
	uint8_t entity_octets;
	uint8_t seq_octets;
	char store[4096];
	char checksum[16];
	int pdu_crc;
	int yamcs_listing;
	uint32_t inactivity_ms;
	uint32_t ack_ms;
	uint32_t nak_ms;
	unsigned ack_limit;
	unsigned nak_limit;
	struct cfdp_conf_transport transports[CFDP_CONF_TRANSPORTS];
	int transport_n;
	struct cfdp_conf_peer peers[CFDP_CONF_PEERS];
	int peer_n;
	char error[160];
};

/* dirs are ascending priority. NULL entries are skipped. Missing directories
 * are empty. Returns 0, or -1 with out->error set. */
int cfdp_conf_load(struct cfdp_conf *out, const char *const *dirs, int dir_n);

/* storage holds the text. dirs[0] is the image, dirs[3] is /etc. */
int cfdp_conf_roots(char storage[CFDP_CONF_ROOTS][CFDP_CONF_PATH], const char *dirs[CFDP_CONF_ROOTS]);

/* 1 when the deepest existing ancestor is a writable mount. */
int cfdp_conf_writable(const char *path);

/* A set FDSD_* variable replaces the same value from the files. */
int cfdp_conf_apply_env(struct cfdp_conf *conf);

#endif
