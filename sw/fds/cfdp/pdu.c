/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * PDU codec for CCSDS 727.0-B-5. Header layout is table 5-1. Metadata is
 * table 5-9, File Data is table 5-14, EOF is table 5-6, ACK is table 5-7,
 * Finished is table 5-7, NAK is table 5-10. The optional CRC is CFDP 4.1.
 */

#include "pdu.h"

#include "cfdp.h"
#include "checksum.h"

#include <string.h>

static int widths_ok(uint8_t entity_octets, uint8_t seq_octets)
{
	return entity_octets >= 1 && entity_octets <= 8 && seq_octets >= 1 && seq_octets <= 8;
}

static int value_fits(uint64_t value, uint8_t octets)
{
	if (octets >= 8) {
		return 1;
	}
	return (value >> (octets * 8)) == 0;
}

size_t cfdp_header_len(uint8_t entity_octets, uint8_t seq_octets)
{
	if (!widths_ok(entity_octets, seq_octets)) {
		return 0;
	}
	return (size_t)4u + (size_t)2u * entity_octets + seq_octets;
}

uint16_t cfdp_pdu_crc_init(void)
{
	return 0xffffu;
}

uint16_t cfdp_pdu_crc_feed(uint16_t crc, const uint8_t *data, size_t len)
{
	size_t i;
	int bit;

	if (data == NULL || len == 0) {
		return crc;
	}
	for (i = 0; i < len; i++) {
		crc ^= (uint16_t)data[i] << 8;
		for (bit = 0; bit < 8; bit++) {
			if (crc & 0x8000u) {
				crc = (uint16_t)((crc << 1) ^ 0x1021u);
			} else {
				crc = (uint16_t)(crc << 1);
			}
		}
	}
	return crc;
}

uint16_t cfdp_pdu_crc(const uint8_t *data, size_t len)
{
	return cfdp_pdu_crc_feed(cfdp_pdu_crc_init(), data, len);
}

static int put_int(uint8_t *dst, size_t cap, size_t *at, uint64_t value, uint8_t octets)
{
	uint8_t i;

	if (!value_fits(value, octets) || *at + octets > cap) {
		return CFDP_ERR_RANGE;
	}
	for (i = 0; i < octets; i++) {
		dst[(*at)++] = (uint8_t)(value >> (8 * (octets - 1 - i)));
	}
	return CFDP_OK;
}

static int get_int(const uint8_t *src, size_t len, size_t *at, uint8_t octets, uint64_t *out)
{
	uint64_t value = 0;
	uint8_t i;

	if (*at + octets > len) {
		return CFDP_ERR_RANGE;
	}
	for (i = 0; i < octets; i++) {
		value = (value << 8) | src[(*at)++];
	}
	*out = value;
	return CFDP_OK;
}

static uint8_t fss_octets(uint8_t large_file)
{
	return large_file ? 8u : 4u;
}

unsigned cfdp_protocol_for_peer(unsigned peer_protocol)
{
	return peer_protocol == CFDP_PROTOCOL_V1 ? CFDP_PROTOCOL_V1 : CFDP_PROTOCOL_V2;
}

void cfdp_tx_set_peer(struct cfdp_tx *tx, unsigned peer_protocol)
{
	tx->protocol = (uint8_t)cfdp_protocol_for_peer(peer_protocol);
	if (tx->protocol == CFDP_PROTOCOL_V1) {
		tx->crc = 0;
		tx->large_file = 0;
	}
}

static unsigned protocol_of(const struct cfdp_tx *tx)
{
	return cfdp_protocol_for_peer(tx->protocol);
}

/* fit_body requires the data field to fit in dst. File Data that keeps the
 * payload in a separate vector passes 0 and only the header must fit.
 */
static int begin_pdu(const struct cfdp_tx *tx, uint8_t pdu_type, size_t body_len, uint8_t *dst,
		      size_t cap, size_t *body_at, int fit_body)
{
	size_t head;
	size_t crc_len;
	size_t field;
	uint8_t byte0;
	uint8_t byte3;
	unsigned protocol;

	if (tx == NULL || dst == NULL) {
		return CFDP_ERR_RANGE;
	}
	if (!widths_ok(tx->entity_octets, tx->seq_octets)) {
		return CFDP_ERR_RANGE;
	}
	if (tx->direction > 1 || tx->mode > 1 || tx->crc > 1 || tx->large_file > 1) {
		return CFDP_ERR_RANGE;
	}
	protocol = protocol_of(tx);
	/* Version 1 has no large-file flag and no PDU CRC. Those bits stay spare. */
	if (protocol == CFDP_PROTOCOL_V1 && (tx->crc || tx->large_file)) {
		return CFDP_ERR_RANGE;
	}
	if (!value_fits(tx->source, tx->entity_octets) || !value_fits(tx->dest, tx->entity_octets) ||
	    !value_fits(tx->sequence, tx->seq_octets)) {
		return CFDP_ERR_RANGE;
	}
	head = cfdp_header_len(tx->entity_octets, tx->seq_octets);
	crc_len = tx->crc ? 2u : 0u;
	if (body_len > 65535u - crc_len) {
		return CFDP_ERR_RANGE;
	}
	field = body_len + crc_len;
	if (fit_body) {
		if (head + field > cap) {
			return CFDP_ERR_TRUNCATED;
		}
	} else if (head > cap) {
		return CFDP_ERR_TRUNCATED;
	}
	byte0 = (uint8_t)(((protocol == CFDP_PROTOCOL_V1 ? CFDP_WIRE_V1 : CFDP_WIRE_V2) << 5) |
			  ((pdu_type & 1u) << 4) | ((tx->direction & 1u) << 3) |
			  ((tx->mode & 1u) << 2) | ((tx->crc & 1u) << 1) | (tx->large_file & 1u));
	/* Segmentation control and the segment metadata flag stay 0 (CFDP 4.6.1.1.7). */
	byte3 = (uint8_t)(((tx->entity_octets - 1u) << 4) | (tx->seq_octets - 1u));
	dst[0] = byte0;
	dst[1] = (uint8_t)(field >> 8);
	dst[2] = (uint8_t)field;
	dst[3] = byte3;
	*body_at = 4;
	if (put_int(dst, cap, body_at, tx->source, tx->entity_octets) != CFDP_OK ||
	    put_int(dst, cap, body_at, tx->sequence, tx->seq_octets) != CFDP_OK ||
	    put_int(dst, cap, body_at, tx->dest, tx->entity_octets) != CFDP_OK) {
		return CFDP_ERR_RANGE;
	}
	if (*body_at != head) {
		return CFDP_ERR_RANGE;
	}
	return CFDP_OK;
}

static int finish_pdu(const struct cfdp_tx *tx, uint8_t *dst, size_t body_end)
{
	uint16_t crc;

	if (!tx->crc) {
		return (int)body_end;
	}
	crc = cfdp_pdu_crc(dst, body_end);
	dst[body_end] = (uint8_t)(crc >> 8);
	dst[body_end + 1] = (uint8_t)crc;
	return (int)(body_end + 2u);
}

static int put_lv(uint8_t *dst, size_t cap, size_t *at, const uint8_t *name, size_t len)
{
	size_t i;

	if (len > 255 || (len > 0 && name == NULL) || *at + 1u + len > cap) {
		return CFDP_ERR_RANGE;
	}
	dst[(*at)++] = (uint8_t)len;
	for (i = 0; i < len; i++) {
		dst[(*at)++] = name[i];
	}
	return CFDP_OK;
}

static int put_fault(uint8_t *dst, size_t cap, size_t *at, uint8_t entity_octets, uint64_t entity)
{
	if (*at + 2u > cap) {
		return CFDP_ERR_RANGE;
	}
	dst[(*at)++] = CFDP_TLV_ENTITY_ID;
	dst[(*at)++] = entity_octets;
	return put_int(dst, cap, at, entity, entity_octets);
}

int cfdp_encode_metadata(const struct cfdp_tx *tx, uint8_t checksum_type, uint8_t closure,
			 uint64_t file_size, const uint8_t *source_name, size_t source_len,
			 const uint8_t *dest_name, size_t dest_len, uint8_t *dst, size_t cap)
{
	return cfdp_encode_metadata_tlvs(tx, checksum_type, closure, file_size, source_name, source_len,
					 dest_name, dest_len, NULL, 0, dst, cap);
}

int cfdp_encode_metadata_tlvs(const struct cfdp_tx *tx, uint8_t checksum_type, uint8_t closure,
			      uint64_t file_size, const uint8_t *source_name, size_t source_len,
			      const uint8_t *dest_name, size_t dest_len, const struct cfdp_tlv *tlvs,
			      size_t tlv_count, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	size_t body;
	size_t i;
	int rc;

	if (tx == NULL || checksum_type > 15 || closure > 1 || source_len > 255 || dest_len > 255) {
		return CFDP_ERR_RANGE;
	}
	if (tlv_count > 0 && tlvs == NULL) {
		return CFDP_ERR_RANGE;
	}
	/* Version 1 Metadata has no checksum-type field. The sum is modular. */
	if (protocol_of(tx) == CFDP_PROTOCOL_V1 && checksum_type != CFDP_CHECKSUM_MODULAR) {
		return CFDP_ERR_RANGE;
	}
	if (!value_fits(file_size, fss_octets(tx->large_file))) {
		return CFDP_ERR_RANGE;
	}
	body = 2u + fss_octets(tx->large_file) + 1u + source_len + 1u + dest_len;
	for (i = 0; i < tlv_count; i++) {
		if (tlvs[i].len > 0 && tlvs[i].value == NULL) {
			return CFDP_ERR_RANGE;
		}
		body += 2u + tlvs[i].len;
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, body, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_METADATA;
	dst[at++] = (uint8_t)((closure ? 0x40u : 0u) | checksum_type);
	rc = put_int(dst, cap, &at, file_size, fss_octets(tx->large_file));
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = put_lv(dst, cap, &at, source_name, source_len);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = put_lv(dst, cap, &at, dest_name, dest_len);
	if (rc != CFDP_OK) {
		return rc;
	}
	for (i = 0; i < tlv_count; i++) {
		if (at + 2u + tlvs[i].len > cap) {
			return CFDP_ERR_TRUNCATED;
		}
		dst[at++] = tlvs[i].type;
		dst[at++] = tlvs[i].len;
		if (tlvs[i].len > 0) {
			memcpy(dst + at, tlvs[i].value, tlvs[i].len);
			at += tlvs[i].len;
		}
	}
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_file_data(const struct cfdp_tx *tx, uint64_t offset, const uint8_t *data,
			  size_t data_len, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	size_t i;
	int rc;

	if (tx == NULL || !value_fits(offset, fss_octets(tx->large_file))) {
		return CFDP_ERR_RANGE;
	}
	if (data_len > 0 && data == NULL) {
		return CFDP_ERR_RANGE;
	}
	rc = begin_pdu(tx, CFDP_PDU_FILE_DATA, fss_octets(tx->large_file) + data_len, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = put_int(dst, cap, &at, offset, fss_octets(tx->large_file));
	if (rc != CFDP_OK) {
		return rc;
	}
	for (i = 0; i < data_len; i++) {
		dst[at++] = data[i];
	}
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_file_header(const struct cfdp_tx *tx, uint64_t offset, const uint8_t *data,
			    size_t data_len, uint8_t *hdr, size_t hdr_cap, size_t *hdr_len,
			    uint8_t crc_out[2])
{
	size_t at = 0;
	uint8_t width;
	uint16_t crc;
	int rc;

	if (tx == NULL || hdr == NULL || hdr_len == NULL) {
		return CFDP_ERR_RANGE;
	}
	if (data_len > 0 && data == NULL) {
		return CFDP_ERR_RANGE;
	}
	if (tx->crc && crc_out == NULL) {
		return CFDP_ERR_RANGE;
	}
	width = fss_octets(tx->large_file);
	if (!value_fits(offset, width)) {
		return CFDP_ERR_RANGE;
	}
	rc = begin_pdu(tx, CFDP_PDU_FILE_DATA, (size_t)width + data_len, hdr, hdr_cap, &at, 0);
	if (rc != CFDP_OK) {
		return rc;
	}
	if (at + width > hdr_cap) {
		return CFDP_ERR_TRUNCATED;
	}
	rc = put_int(hdr, hdr_cap, &at, offset, width);
	if (rc != CFDP_OK) {
		return rc;
	}
	*hdr_len = at;
	if (tx->crc) {
		crc = cfdp_pdu_crc_feed(cfdp_pdu_crc_init(), hdr, at);
		crc = cfdp_pdu_crc_feed(crc, data, data_len);
		crc_out[0] = (uint8_t)(crc >> 8);
		crc_out[1] = (uint8_t)crc;
	}
	return CFDP_OK;
}

int cfdp_encode_eof(const struct cfdp_tx *tx, uint8_t condition, uint32_t checksum, uint64_t file_size,
		    int fault, uint64_t fault_entity, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	size_t body;
	int rc;

	if (tx == NULL || condition > 15) {
		return CFDP_ERR_RANGE;
	}
	if (!value_fits(file_size, fss_octets(tx->large_file))) {
		return CFDP_ERR_RANGE;
	}
	if (fault && !value_fits(fault_entity, tx->entity_octets)) {
		return CFDP_ERR_RANGE;
	}
	body = 2u + 4u + fss_octets(tx->large_file);
	if (fault) {
		body += 2u + tx->entity_octets;
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, body, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_EOF;
	dst[at++] = (uint8_t)(condition << 4);
	rc = put_int(dst, cap, &at, checksum, 4);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = put_int(dst, cap, &at, file_size, fss_octets(tx->large_file));
	if (rc != CFDP_OK) {
		return rc;
	}
	if (fault) {
		rc = put_fault(dst, cap, &at, tx->entity_octets, fault_entity);
		if (rc != CFDP_OK) {
			return rc;
		}
	}
	return finish_pdu(tx, dst, at);
}

static int append_tlvs(uint8_t *dst, size_t cap, size_t *at, const struct cfdp_tlv *tlvs, size_t tlv_count)
{
	size_t i;

	if (tlv_count > 0 && tlvs == NULL) {
		return CFDP_ERR_RANGE;
	}
	for (i = 0; i < tlv_count; i++) {
		if (*at + 2u + tlvs[i].len > cap || (tlvs[i].len > 0 && tlvs[i].value == NULL)) {
			return CFDP_ERR_TRUNCATED;
		}
		dst[(*at)++] = tlvs[i].type;
		dst[(*at)++] = tlvs[i].len;
		if (tlvs[i].len > 0) {
			memcpy(dst + *at, tlvs[i].value, tlvs[i].len);
			*at += tlvs[i].len;
		}
	}
	return CFDP_OK;
}

int cfdp_encode_finished(const struct cfdp_tx *tx, uint8_t condition, uint8_t end_system,
			 uint8_t delivery, uint8_t file_status, int fault, uint64_t fault_entity,
			 uint8_t *dst, size_t cap)
{
	return cfdp_encode_finished_tlvs(tx, condition, end_system, delivery, file_status, fault,
					 fault_entity, NULL, 0, dst, cap);
}

int cfdp_encode_finished_tlvs(const struct cfdp_tx *tx, uint8_t condition, uint8_t end_system,
			      uint8_t delivery, uint8_t file_status, int fault, uint64_t fault_entity,
			      const struct cfdp_tlv *tlvs, size_t tlv_count, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	size_t body;
	size_t i;
	int rc;

	if (tx == NULL || condition > 15 || end_system > 1 || delivery > 1 || file_status > 3) {
		return CFDP_ERR_RANGE;
	}
	if (fault && !value_fits(fault_entity, tx->entity_octets)) {
		return CFDP_ERR_RANGE;
	}
	body = 2u;
	if (fault) {
		body += 2u + tx->entity_octets;
	}
	for (i = 0; i < tlv_count; i++) {
		body += 2u + (tlvs != NULL ? tlvs[i].len : 0u);
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, body, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_FINISHED;
	dst[at++] = (uint8_t)((condition << 4) | (end_system << 3) | (delivery << 2) | file_status);
	if (fault) {
		rc = put_fault(dst, cap, &at, tx->entity_octets, fault_entity);
		if (rc != CFDP_OK) {
			return rc;
		}
	}
	rc = append_tlvs(dst, cap, &at, tlvs, tlv_count);
	if (rc != CFDP_OK) {
		return rc;
	}
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_prompt(const struct cfdp_tx *tx, uint8_t response, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	int rc;

	if (response > 1) {
		return CFDP_ERR_RANGE;
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, 2, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_PROMPT;
	dst[at++] = (uint8_t)(response << 7);
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_keepalive(const struct cfdp_tx *tx, uint64_t progress, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	uint8_t width;
	int rc;

	if (tx == NULL) {
		return CFDP_ERR_RANGE;
	}
	width = fss_octets(tx->large_file);
	if (!value_fits(progress, width)) {
		return CFDP_ERR_RANGE;
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, 1u + width, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_KEEPALIVE;
	rc = put_int(dst, cap, &at, progress, width);
	if (rc != CFDP_OK) {
		return rc;
	}
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_ack(const struct cfdp_tx *tx, uint8_t ack_directive, uint8_t ack_subtype,
		    uint8_t condition, uint8_t transaction_status, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	int rc;

	if (ack_directive > 15 || ack_subtype > 15 || condition > 15 || transaction_status > 3) {
		return CFDP_ERR_RANGE;
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, 3, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_ACK;
	dst[at++] = (uint8_t)((ack_directive << 4) | ack_subtype);
	dst[at++] = (uint8_t)((condition << 4) | transaction_status);
	return finish_pdu(tx, dst, at);
}

int cfdp_encode_nak(const struct cfdp_tx *tx, uint64_t scope_start, uint64_t scope_end,
		    const struct cfdp_extent *segments, size_t segment_count, uint8_t *dst, size_t cap)
{
	size_t at = 0;
	size_t i;
	uint8_t width;
	int rc;

	if (tx == NULL) {
		return CFDP_ERR_RANGE;
	}
	width = fss_octets(tx->large_file);
	if (!value_fits(scope_start, width) || !value_fits(scope_end, width)) {
		return CFDP_ERR_RANGE;
	}
	if (segment_count > CFDP_NAK_MAX || (segment_count > 0 && segments == NULL)) {
		return CFDP_ERR_RANGE;
	}
	for (i = 0; i < segment_count; i++) {
		if (!value_fits(segments[i].start, width) || !value_fits(segments[i].end, width)) {
			return CFDP_ERR_RANGE;
		}
	}
	rc = begin_pdu(tx, CFDP_PDU_DIRECTIVE, 1u + (2u + 2u * segment_count) * width, dst, cap, &at, 1);
	if (rc != CFDP_OK) {
		return rc;
	}
	dst[at++] = CFDP_DIRECTIVE_NAK;
	rc = put_int(dst, cap, &at, scope_start, width);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = put_int(dst, cap, &at, scope_end, width);
	if (rc != CFDP_OK) {
		return rc;
	}
	for (i = 0; i < segment_count; i++) {
		rc = put_int(dst, cap, &at, segments[i].start, width);
		if (rc != CFDP_OK) {
			return rc;
		}
		rc = put_int(dst, cap, &at, segments[i].end, width);
		if (rc != CFDP_OK) {
			return rc;
		}
	}
	return finish_pdu(tx, dst, at);
}

static int take_lv(const uint8_t *src, size_t end, size_t *at, struct cfdp_lv *lv)
{
	uint8_t n;

	if (*at >= end) {
		return CFDP_ERR_RANGE;
	}
	n = src[(*at)++];
	if (*at + n > end) {
		return CFDP_ERR_RANGE;
	}
	lv->len = n;
	lv->data = n ? src + *at : NULL;
	*at += n;
	return CFDP_OK;
}

static int take_fault(const uint8_t *src, size_t end, size_t *at, struct cfdp_pdu *out)
{
	uint8_t type;
	uint8_t n;
	uint64_t entity = 0;

	if (*at == end) {
		out->has_fault = 0;
		return CFDP_OK;
	}
	if (*at + 2 > end) {
		return CFDP_ERR_RANGE;
	}
	type = src[(*at)++];
	n = src[(*at)++];
	if (type != CFDP_TLV_ENTITY_ID) {
		*at -= 2;
		out->has_fault = 0;
		return CFDP_OK;
	}
	if (n < 1 || n > 8) {
		return CFDP_ERR_RANGE;
	}
	if (get_int(src, end, at, n, &entity) != CFDP_OK) {
		return CFDP_ERR_RANGE;
	}
	out->has_fault = 1;
	out->fault_entity = entity;
	return CFDP_OK;
}

static int take_tlvs(const uint8_t *pdu, size_t field_end, size_t *at, struct cfdp_pdu *out)
{
	while (*at < field_end) {
		struct cfdp_tlv *tlv;

		if (field_end - *at < 2) {
			return CFDP_ERR_RANGE;
		}
		if (out->tlv_count >= CFDP_TLV_MAX) {
			return CFDP_ERR_RANGE;
		}
		tlv = &out->tlv[out->tlv_count];
		tlv->type = pdu[(*at)++];
		tlv->len = pdu[(*at)++];
		if ((size_t)tlv->len > field_end - *at) {
			return CFDP_ERR_RANGE;
		}
		tlv->value = tlv->len ? pdu + *at : NULL;
		*at += tlv->len;
		out->tlv_count++;
	}
	return CFDP_OK;
}

int cfdp_decode_pdu(const uint8_t *pdu, size_t len, struct cfdp_pdu *out)
{
	size_t at;
	size_t end;
	size_t field_end;
	uint8_t byte0;
	uint8_t byte3;
	uint16_t field;
	uint8_t width;
	int rc;

	if (pdu == NULL || out == NULL || len < 4) {
		return CFDP_ERR_TRUNCATED;
	}
	memset(out, 0, sizeof(*out));
	byte0 = pdu[0];
	if ((byte0 >> 5) == CFDP_WIRE_V1) {
		out->header.version = CFDP_PROTOCOL_V1;
	} else if ((byte0 >> 5) == CFDP_WIRE_V2) {
		out->header.version = CFDP_PROTOCOL_V2;
	} else {
		return CFDP_ERR_RANGE;
	}
	out->header.pdu_type = (uint8_t)((byte0 >> 4) & 1u);
	out->header.direction = (uint8_t)((byte0 >> 3) & 1u);
	out->header.mode = (uint8_t)((byte0 >> 2) & 1u);
	out->header.crc = (uint8_t)((byte0 >> 1) & 1u);
	out->header.large_file = byte0 & 1u;
	field = (uint16_t)(((uint16_t)pdu[1] << 8) | pdu[2]);
	out->header.data_field_len = field;
	byte3 = pdu[3];
	if ((byte3 & 0x88u) != 0) {
		/* Segmentation control or segment metadata is outside this codec. */
		return CFDP_ERR_RANGE;
	}
	out->header.segment_meta = 0;
	out->header.entity_octets = (uint8_t)(((byte3 >> 4) & 7u) + 1u);
	out->header.seq_octets = (uint8_t)((byte3 & 7u) + 1u);
	if (out->header.version == CFDP_PROTOCOL_V1 && (out->header.crc || out->header.large_file)) {
		return CFDP_ERR_RANGE;
	}
	out->header.header_len = cfdp_header_len(out->header.entity_octets, out->header.seq_octets);
	if (out->header.crc && field < 2) {
		return CFDP_ERR_RANGE;
	}
	if (len < out->header.header_len + field) {
		return CFDP_ERR_TRUNCATED;
	}
	at = 4;
	rc = get_int(pdu, len, &at, out->header.entity_octets, &out->header.source);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = get_int(pdu, len, &at, out->header.seq_octets, &out->header.sequence);
	if (rc != CFDP_OK) {
		return rc;
	}
	rc = get_int(pdu, len, &at, out->header.entity_octets, &out->header.dest);
	if (rc != CFDP_OK) {
		return rc;
	}
	if (at != out->header.header_len) {
		return CFDP_ERR_RANGE;
	}
	end = out->header.header_len + field;
	if (out->header.crc) {
		if (cfdp_pdu_crc(pdu, end) != 0) {
			return CFDP_ERR_CRC;
		}
		field_end = end - 2u;
	} else {
		field_end = end;
	}
	width = fss_octets(out->header.large_file);
	if (out->header.pdu_type == CFDP_PDU_FILE_DATA) {
		rc = get_int(pdu, field_end, &at, width, &out->offset);
		if (rc != CFDP_OK) {
			return rc;
		}
		out->file_data_len = field_end - at;
		out->file_data = out->file_data_len ? pdu + at : NULL;
		return CFDP_OK;
	}
	if (at >= field_end) {
		return CFDP_ERR_RANGE;
	}
	out->directive = pdu[at++];
	if (out->directive == CFDP_DIRECTIVE_METADATA) {
		uint8_t flags;

		if (at >= field_end) {
			return CFDP_ERR_RANGE;
		}
		flags = pdu[at++];
		out->closure = (uint8_t)((flags >> 6) & 1u);
		if (out->header.version == CFDP_PROTOCOL_V1) {
			if ((flags & 0x0fu) != 0) {
				return CFDP_ERR_RANGE;
			}
			out->checksum_type = CFDP_CHECKSUM_MODULAR;
		} else {
			out->checksum_type = (uint8_t)(flags & 0x0fu);
		}
		rc = get_int(pdu, field_end, &at, width, &out->file_size);
		if (rc != CFDP_OK) {
			return rc;
		}
		rc = take_lv(pdu, field_end, &at, &out->source_name);
		if (rc != CFDP_OK) {
			return rc;
		}
		rc = take_lv(pdu, field_end, &at, &out->dest_name);
		if (rc != CFDP_OK) {
			return rc;
		}
		out->tlv_count = 0;
		while (at < field_end) {
			struct cfdp_tlv *tlv;

			if (field_end - at < 2) {
				return CFDP_ERR_RANGE;
			}
			if (out->tlv_count >= CFDP_TLV_MAX) {
				return CFDP_ERR_RANGE;
			}
			tlv = &out->tlv[out->tlv_count];
			tlv->type = pdu[at++];
			tlv->len = pdu[at++];
			if ((size_t)tlv->len > field_end - at) {
				return CFDP_ERR_RANGE;
			}
			tlv->value = pdu + at;
			at += tlv->len;
			out->tlv_count++;
		}
		return CFDP_OK;
	}
	if (out->directive == CFDP_DIRECTIVE_EOF) {
		uint64_t checksum = 0;

		if (at >= field_end) {
			return CFDP_ERR_RANGE;
		}
		out->condition = (uint8_t)(pdu[at++] >> 4);
		rc = get_int(pdu, field_end, &at, 4, &checksum);
		if (rc != CFDP_OK) {
			return rc;
		}
		out->file_checksum = (uint32_t)checksum;
		rc = get_int(pdu, field_end, &at, width, &out->file_size);
		if (rc != CFDP_OK) {
			return rc;
		}
		rc = take_fault(pdu, field_end, &at, out);
		if (rc != CFDP_OK) {
			return rc;
		}
		if (out->condition == CFDP_COND_NO_ERROR && out->has_fault) {
			return CFDP_ERR_RANGE;
		}
		if (out->condition != CFDP_COND_NO_ERROR && !out->has_fault) {
			return CFDP_ERR_RANGE;
		}
		return take_tlvs(pdu, field_end, &at, out);
	}
	if (out->directive == CFDP_DIRECTIVE_FINISHED) {
		uint8_t flags;

		if (at >= field_end) {
			return CFDP_ERR_RANGE;
		}
		flags = pdu[at++];
		out->condition = (uint8_t)(flags >> 4);
		out->end_system = (uint8_t)((flags >> 3) & 1u);
		out->delivery = (uint8_t)((flags >> 2) & 1u);
		out->file_status = (uint8_t)(flags & 3u);
		rc = take_fault(pdu, field_end, &at, out);
		if (rc != CFDP_OK) {
			return rc;
		}
		if (out->condition == CFDP_COND_NO_ERROR && out->has_fault) {
			return CFDP_ERR_RANGE;
		}
		if (out->condition != CFDP_COND_NO_ERROR && !out->has_fault) {
			return CFDP_ERR_RANGE;
		}
		return take_tlvs(pdu, field_end, &at, out);
	}
	if (out->directive == CFDP_DIRECTIVE_ACK) {
		if (at + 2 != field_end) {
			return CFDP_ERR_RANGE;
		}
		out->ack_directive = (uint8_t)(pdu[at] >> 4);
		out->ack_subtype = (uint8_t)(pdu[at] & 0x0fu);
		at++;
		out->condition = (uint8_t)(pdu[at] >> 4);
		out->transaction_status = (uint8_t)(pdu[at] & 0x03u);
		return CFDP_OK;
	}
	if (out->directive == CFDP_DIRECTIVE_NAK) {
		rc = get_int(pdu, field_end, &at, width, &out->scope_start);
		if (rc != CFDP_OK) {
			return rc;
		}
		rc = get_int(pdu, field_end, &at, width, &out->scope_end);
		if (rc != CFDP_OK) {
			return rc;
		}
		while (at < field_end) {
			if (out->segment_count >= CFDP_NAK_MAX) {
				return CFDP_ERR_RANGE;
			}
			rc = get_int(pdu, field_end, &at, width, &out->segments[out->segment_count].start);
			if (rc != CFDP_OK) {
				return rc;
			}
			rc = get_int(pdu, field_end, &at, width, &out->segments[out->segment_count].end);
			if (rc != CFDP_OK) {
				return rc;
			}
			out->segment_count++;
		}
		return CFDP_OK;
	}
	if (out->directive == CFDP_DIRECTIVE_PROMPT) {
		if (at + 1 != field_end) {
			return CFDP_ERR_RANGE;
		}
		out->prompt_response = (uint8_t)(pdu[at] >> 7);
		return CFDP_OK;
	}
	if (out->directive == CFDP_DIRECTIVE_KEEPALIVE) {
		rc = get_int(pdu, field_end, &at, width, &out->offset);
		if (rc != CFDP_OK) {
			return rc;
		}
		return at == field_end ? CFDP_OK : CFDP_ERR_RANGE;
	}
	return CFDP_ERR_DIRECTIVE;
}
