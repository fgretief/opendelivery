/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Reserved CFDP messages ride in a Message to User TLV (type 0x02).
 * Directory listing request is 0x10, the response is 0x11, the
 * originating transaction id is 0x0A, and proxy put request is 0x00.
 * A message may start with the four octets "cfdp" before that type.
 * The originating transaction id then has one length octet, the same
 * layout as a PDU header, followed by the source entity and sequence.
 * Each file name is a length octet followed by that many octets.
 */

#define _GNU_SOURCE

#include "userop.h"

#include "checksum.h"
#include "sender1.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int has_cfdp_id(const struct cfdp_tlv *msg)
{
	return msg->len >= 5 && msg->value != NULL && memcmp(msg->value, "cfdp", 4) == 0;
}

static size_t msg_content(const struct cfdp_tlv *msg)
{
	return has_cfdp_id(msg) ? 5 : 1;
}

static int stamp_cfdp(uint8_t *dst, size_t cap, size_t *len)
{
	if (*len + 4 > cap || *len + 4 > 255) {
		return -1;
	}
	memmove(dst + 4, dst, *len);
	memcpy(dst, "cfdp", 4);
	*len += 4;
	return 0;
}

static const struct cfdp_tlv *find_msg(const struct cfdp_pdu *pdu, uint8_t kind)
{
	size_t i;

	for (i = 0; i < pdu->tlv_count; i++) {
		const struct cfdp_tlv *tlv = &pdu->tlv[i];
		uint8_t type;

		if (tlv->type != CFDP_TLV_MESSAGE || tlv->len == 0 || tlv->value == NULL) {
			continue;
		}
		type = has_cfdp_id(tlv) ? tlv->value[4] : tlv->value[0];
		if (type == kind) {
			return tlv;
		}
	}
	return NULL;
}

static int take_lv(const uint8_t *p, size_t n, size_t *at, struct cfdp_lv *out)
{
	uint8_t len;

	if (*at >= n) {
		return -1;
	}
	len = p[(*at)++];
	if (*at + len > n) {
		return -1;
	}
	out->len = len;
	out->data = p + *at;
	*at += len;
	return 0;
}

static void put_be(uint8_t *dst, uint64_t value, uint8_t width)
{
	uint8_t i;

	for (i = 0; i < width; i++) {
		dst[width - 1u - i] = (uint8_t)(value & 0xffu);
		value >>= 8;
	}
}

static int append_lv(uint8_t *dst, size_t cap, size_t *at, const struct cfdp_lv *name)
{
	if (*at + 1u + name->len > cap || (name->len > 0 && name->data == NULL)) {
		return -1;
	}
	dst[(*at)++] = name->len;
	if (name->len > 0) {
		memcpy(dst + *at, name->data, name->len);
		*at += name->len;
	}
	return 0;
}

static int lv_text(const struct cfdp_lv *name, char *dst, size_t cap)
{
	if (name->len == 0 || name->len >= cap || name->data == NULL) {
		return -1;
	}
	memcpy(dst, name->data, name->len);
	dst[name->len] = '\0';
	return 0;
}

struct listing_text {
	char text[8192];
	size_t len;
	int yamcs;
};

static int append_entry(char kind, const char *name, void *user)
{
	struct listing_text *text = user;
	int n;

	if (text->yamcs) {
		n = snprintf(text->text + text->len, sizeof(text->text) - text->len,
			     kind == 'd' ? "%s/\n" : "%s\n", name);
	} else {
		n = snprintf(text->text + text->len, sizeof(text->text) - text->len, "%c %s\n", kind, name);
	}
	if (n < 0 || (size_t)n >= sizeof(text->text) - text->len) {
		return -1;
	}
	text->len += (size_t)n;
	return 0;
}

static int send_bytes(struct cfdp_transport *transport, uint64_t entity, const uint8_t *buf, size_t n)
{
	struct iovec iov;

	iov.iov_base = (void *)buf;
	iov.iov_len = n;
	return transport->ops->sendv(transport, entity, &iov, 1);
}

static void fill_tx(struct cfdp_userop *op, struct cfdp_tx *tx, uint64_t dest)
{
	memset(tx, 0, sizeof(*tx));
	tx->direction = CFDP_DIR_TO_RECEIVER;
	tx->mode = CFDP_MODE_UNACK;
	tx->entity_octets = op->entity_octets ? op->entity_octets : 1;
	tx->seq_octets = op->seq_octets ? op->seq_octets : 1;
	tx->source = op->local_entity;
	tx->dest = dest;
	tx->sequence = (*op->sequence)++;
	tx->crc = op->crc ? 1 : 0;
	cfdp_tx_set_peer(tx, op->protocol);
}

static int run_sender(struct cfdp_sender1 *sender, uint64_t now_ms)
{
	int i;

	for (i = 0; i < 64 && sender != NULL; i++) {
		int rc = cfdp_sender1_step(sender, now_ms);

		if (rc == CFDP_STEP_DONE) {
			return 0;
		}
		if (rc != CFDP_STEP_AGAIN) {
			return -1;
		}
	}
	return -1;
}

static int build_origin(const struct cfdp_pdu *request, uint8_t *dst, size_t cap, size_t *len)
{
	uint8_t ew = request->header.entity_octets;
	uint8_t sw = request->header.seq_octets;

	if (ew < 1 || ew > 8 || sw < 1 || sw > 8 || 2u + ew + sw > cap) {
		return -1;
	}
	dst[0] = CFDP_MSG_ORIGIN;
	dst[1] = (uint8_t)(((ew - 1u) << 4) | (sw - 1u));
	put_be(dst + 2, request->header.source, ew);
	put_be(dst + 2u + ew, request->header.sequence, sw);
	*len = 2u + ew + sw;
	return 0;
}

static int build_dir_response(const struct cfdp_lv *dir, const struct cfdp_lv *file, uint8_t *dst,
			      size_t cap, size_t *len)
{
	size_t at = 0;

	if (cap < 2) {
		return -1;
	}
	dst[at++] = CFDP_MSG_DIR_RESPONSE;
	dst[at++] = 0;
	if (append_lv(dst, cap, &at, dir) != 0 || append_lv(dst, cap, &at, file) != 0) {
		return -1;
	}
	*len = at;
	return 0;
}

static int start_listing(struct cfdp_userop *op, const struct cfdp_pdu *pdu, const struct cfdp_tlv *msg,
			 uint64_t now_ms)
{
	struct cfdp_lv dir;
	struct cfdp_lv file;
	struct listing_text text;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	struct cfdp_tlv tlvs[2];
	uint8_t origin[24];
	uint8_t response[512];
	char dir_name[256];
	char file_name[256];
	char local_name[64];
	size_t origin_len = 0;
	size_t response_len = 0;
	size_t at = msg_content(msg);
	int fd = -1;
	uint64_t size = 0;
	struct stat st;

	memset(&dir, 0, sizeof(dir));
	memset(&file, 0, sizeof(file));
	if (take_lv(msg->value, msg->len, &at, &dir) != 0 || take_lv(msg->value, msg->len, &at, &file) != 0) {
		return -1;
	}
	if (dir.len == 0) {
		dir_name[0] = '\0';
	} else if (lv_text(&dir, dir_name, sizeof(dir_name)) != 0) {
		return -1;
	}
	if (lv_text(&file, file_name, sizeof(file_name)) != 0) {
		return -1;
	}
	memset(&text, 0, sizeof(text));
	text.yamcs = op->yamcs_listing;
	if (cfdp_filestore_list(op->store, dir_name, append_entry, &text) != 0) {
		return -1;
	}
	snprintf(local_name, sizeof(local_name), "listing-%llu", (unsigned long long)*op->sequence);
	if (cfdp_filestore_create(op->store, local_name, 0, &fd, NULL, 0) != 0) {
		return -1;
	}
	if (text.len > 0 && write(fd, text.text, text.len) != (ssize_t)text.len) {
		close(fd);
		return -1;
	}
	if (fstat(fd, &st) != 0) {
		close(fd);
		return -1;
	}
	size = (uint64_t)st.st_size;
	if (build_origin(pdu, origin, sizeof(origin), &origin_len) != 0 ||
	    build_dir_response(&dir, &file, response, sizeof(response), &response_len) != 0) {
		close(fd);
		return -1;
	}
	if (has_cfdp_id(msg) &&
	    (stamp_cfdp(origin, sizeof(origin), &origin_len) != 0 ||
	     stamp_cfdp(response, sizeof(response), &response_len) != 0)) {
		close(fd);
		return -1;
	}
	tlvs[0].type = CFDP_TLV_MESSAGE;
	tlvs[0].len = (uint8_t)response_len;
	tlvs[0].value = response;
	tlvs[1].type = CFDP_TLV_MESSAGE;
	tlvs[1].len = (uint8_t)origin_len;
	tlvs[1].value = origin;
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(op, &cfg.tx, pdu->header.source);
	cfg.transport = op->transport;
	cfg.dest_entity = pdu->header.source;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = op->checksum ? op->checksum : CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 0;
	cfg.source_name = local_name;
	cfg.dest_name = file_name;
	if (op->yamcs_listing) {
		cfg.tlvs = tlvs;
		cfg.tlv_count = 2;
	}
	if (cfdp_sender1_new(&sender, &cfg) != 0 || run_sender(sender, now_ms) != 0) {
		cfdp_sender1_free(sender);
		close(fd);
		return -1;
	}
	cfdp_sender1_free(sender);
	close(fd);
	if (!op->yamcs_listing) {
		struct cfdp_tx tx;
		uint8_t buf[1024];
		int n;

		fill_tx(op, &tx, pdu->header.source);
		n = cfdp_encode_metadata_tlvs(&tx, CFDP_CHECKSUM_MODULAR, 0, 0, NULL, 0, NULL, 0, tlvs, 2,
					      buf, sizeof(buf));
		if (n < 0 || send_bytes(op->transport, pdu->header.source, buf, (size_t)n) != 0) {
			return -1;
		}
	}
	return 1;
}

static int start_proxy(struct cfdp_userop *op, const struct cfdp_tlv *msg, uint64_t now_ms)
{
	struct cfdp_lv source;
	struct cfdp_lv dest;
	struct cfdp_sender1_cfg cfg;
	struct cfdp_sender1 *sender = NULL;
	char source_name[256];
	char dest_name[256];
	char rel[256];
	uint64_t entity = 0;
	uint8_t width;
	size_t at = msg_content(msg);
	size_t i;
	int fd = -1;
	uint64_t size = 0;

	memset(&source, 0, sizeof(source));
	memset(&dest, 0, sizeof(dest));
	if (at >= msg->len) {
		return -1;
	}
	width = msg->value[at++];
	if (width < 1 || width > 8 || at + width > msg->len) {
		return -1;
	}
	for (i = 0; i < width; i++) {
		entity = (entity << 8) | msg->value[at++];
	}
	if (take_lv(msg->value, msg->len, &at, &source) != 0 || take_lv(msg->value, msg->len, &at, &dest) != 0) {
		return -1;
	}
	if (lv_text(&source, source_name, sizeof(source_name)) != 0 ||
	    lv_text(&dest, dest_name, sizeof(dest_name)) != 0) {
		return -1;
	}
	if (cfdp_filestore_open_read(op->store, source_name, &fd, &size, rel, sizeof(rel)) != 0) {
		return -1;
	}
	memset(&cfg, 0, sizeof(cfg));
	fill_tx(op, &cfg.tx, entity);
	cfg.transport = op->transport;
	cfg.dest_entity = entity;
	cfg.fd = fd;
	cfg.file_size = size;
	cfg.checksum = op->checksum ? op->checksum : CFDP_CHECKSUM_MODULAR;
	cfg.inactivity_ms = 0;
	cfg.source_name = rel;
	cfg.dest_name = dest_name;
	if (cfdp_sender1_new(&sender, &cfg) != 0 || run_sender(sender, now_ms) != 0) {
		cfdp_sender1_free(sender);
		close(fd);
		return -1;
	}
	cfdp_sender1_free(sender);
	close(fd);
	return 1;
}

int cfdp_userop_offer(struct cfdp_userop *op, const struct cfdp_pdu *pdu, uint64_t now_ms)
{
	const struct cfdp_tlv *msg;

	if (op == NULL || pdu == NULL || op->store == NULL || op->transport == NULL ||
	    op->sequence == NULL || op->transport->ops == NULL || op->transport->ops->sendv == NULL) {
		return -1;
	}
	msg = find_msg(pdu, CFDP_MSG_DIR_REQUEST);
	if (msg != NULL) {
		return start_listing(op, pdu, msg, now_ms);
	}
	msg = find_msg(pdu, CFDP_MSG_PROXY_PUT);
	if (msg != NULL) {
		return start_proxy(op, msg, now_ms);
	}
	return 0;
}
