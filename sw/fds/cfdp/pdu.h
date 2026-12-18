/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Encode and decode one CFDP PDU (CCSDS 727.0-B-5 table 5-1 and the
 * directive tables). The caller owns every buffer. Decode pointers alias
 * the input. No socket and no allocation.
 */

#ifndef CFDP_PDU_H
#define CFDP_PDU_H

#include <stddef.h>
#include <stdint.h>

#include "cfdp.h"

#define CFDP_PROTOCOL_V1      1u /* header bits 000. Issue 4 and earlier */
#define CFDP_PROTOCOL_V2      2u /* header bits 001. 727.0-B-5. This is the preferred version */
#define CFDP_WIRE_V1          0u
#define CFDP_WIRE_V2          1u
#define CFDP_PDU_DIRECTIVE    0u
#define CFDP_PDU_FILE_DATA    1u
#define CFDP_DIR_TO_RECEIVER  0u
#define CFDP_DIR_TO_SENDER    1u
#define CFDP_MODE_ACK         0u /* Class 2 */
#define CFDP_MODE_UNACK       1u /* Class 1 */
#define CFDP_DIRECTIVE_EOF       0x04u
#define CFDP_DIRECTIVE_FINISHED  0x05u
#define CFDP_DIRECTIVE_ACK       0x06u
#define CFDP_DIRECTIVE_METADATA  0x07u
#define CFDP_DIRECTIVE_NAK       0x08u
#define CFDP_DIRECTIVE_PROMPT    0x09u
#define CFDP_DIRECTIVE_KEEPALIVE 0x0cu
#define CFDP_PROMPT_NAK          0u
#define CFDP_PROMPT_KEEPALIVE    1u
#define CFDP_COND_NO_ERROR    0x0u
#define CFDP_COND_ACK_LIMIT   0x1u
#define CFDP_COND_CHECKSUM    0x5u
#define CFDP_COND_FILESIZE    0x6u
#define CFDP_COND_NAK_LIMIT   0x7u
#define CFDP_COND_INACTIVITY  0x8u
#define CFDP_COND_CANCEL      0xfu
#define CFDP_TLV_ENTITY_ID    0x06u
#define CFDP_FILE_RETAINED    2u
#define CFDP_DELIVERY_COMPLETE   0u
#define CFDP_DELIVERY_INCOMPLETE 1u
#define CFDP_END_SYSTEM       1u
#define CFDP_TXN_ACTIVE       1u
#define CFDP_TXN_TERMINATED   2u
#define CFDP_ACK_SUBTYPE_EOF      0u
#define CFDP_ACK_SUBTYPE_FINISHED 1u
#define CFDP_NAK_MAX          32u
#define CFDP_HEADER_MAX       28u /* 4 + 8 + 8 + 8 */

/* Fields that are the same on every PDU of one transaction.
 * protocol 0 and 2 generate version 2. protocol 1 generates version 1.
 */
struct cfdp_tx {
	uint8_t protocol;
	uint8_t direction;
	uint8_t mode;
	uint8_t crc;
	uint8_t large_file;
	uint8_t entity_octets; /* 1 to 8 */
	uint8_t seq_octets;    /* 1 to 8 */
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
};

struct cfdp_lv {
	uint8_t len;
	const uint8_t *data;
};

struct cfdp_extent {
	uint64_t start;
	uint64_t end;
};

#define CFDP_TLV_MAX          8u
#define CFDP_TLV_FS_REQUEST   0x00u
#define CFDP_TLV_FS_RESPONSE  0x01u
#define CFDP_TLV_MESSAGE      0x02u
#define CFDP_FS_CREATE_FILE   0u
#define CFDP_FS_DELETE_FILE   1u
#define CFDP_FS_RENAME_FILE   2u
#define CFDP_FS_APPEND_FILE   3u
#define CFDP_FS_REPLACE_FILE  4u
#define CFDP_FS_CREATE_DIR    5u
#define CFDP_FS_REMOVE_DIR    6u
#define CFDP_FS_DENY_FILE     7u
#define CFDP_FS_DENY_DIR      8u
#define CFDP_FS_NOT_PERFORMED 15u
#define CFDP_MSG_PROXY_PUT    0x00u
#define CFDP_MSG_ORIGIN       0x0au
#define CFDP_MSG_DIR_REQUEST  0x10u
#define CFDP_MSG_DIR_RESPONSE 0x11u

/* A TLV value aliases the PDU on decode, and the caller's buffer on encode. */
struct cfdp_tlv {
	uint8_t type;
	uint8_t len;
	const uint8_t *value;
};

struct cfdp_header {
	uint8_t version; /* CFDP_PROTOCOL_V1 or CFDP_PROTOCOL_V2, not the raw header bits */
	uint8_t pdu_type;
	uint8_t direction;
	uint8_t mode;
	uint8_t crc;
	uint8_t large_file;
	uint8_t segment_meta;
	uint8_t entity_octets;
	uint8_t seq_octets;
	uint16_t data_field_len; /* includes the CRC octets when crc is set */
	uint64_t source;
	uint64_t sequence;
	uint64_t dest;
	size_t header_len;
};

struct cfdp_pdu {
	struct cfdp_header header;
	uint8_t directive; /* 0 on a File Data PDU */
	uint8_t closure;
	uint8_t checksum_type;
	uint8_t condition;
	uint8_t delivery;
	uint8_t file_status;
	uint8_t end_system;
	uint8_t ack_directive;
	uint8_t ack_subtype;
	uint8_t transaction_status;
	uint8_t prompt_response; /* CFDP_PROMPT_NAK or CFDP_PROMPT_KEEPALIVE */
	uint8_t has_fault;
	uint32_t file_checksum;
	uint64_t file_size;
	uint64_t offset;
	uint64_t fault_entity;
	uint64_t scope_start;
	uint64_t scope_end;
	struct cfdp_lv source_name;
	struct cfdp_lv dest_name;
	const uint8_t *file_data;
	size_t file_data_len;
	size_t segment_count;
	struct cfdp_extent segments[CFDP_NAK_MAX];
	size_t tlv_count;
	struct cfdp_tlv tlv[CFDP_TLV_MAX];
};

/* Telecommand CRC of CFDP 4.1.3: polynomial 0x1021, register starts at
 * all ones, no final inversion. A good PDU, CRC octets included, leaves
 * a zero remainder.
 */
uint16_t cfdp_pdu_crc_init(void);
uint16_t cfdp_pdu_crc_feed(uint16_t crc, const uint8_t *data, size_t len);
uint16_t cfdp_pdu_crc(const uint8_t *data, size_t len);

size_t cfdp_header_len(uint8_t entity_octets, uint8_t seq_octets);

/* Version 2 unless the peer is version 1. */
unsigned cfdp_protocol_for_peer(unsigned peer_protocol);

/* Records that choice on tx. Version 1 clears the CRC and large-file flags. */
void cfdp_tx_set_peer(struct cfdp_tx *tx, unsigned peer_protocol);

int cfdp_encode_metadata(const struct cfdp_tx *tx, uint8_t checksum_type, uint8_t closure,
			 uint64_t file_size, const uint8_t *source_name, size_t source_len,
			 const uint8_t *dest_name, size_t dest_len, uint8_t *dst, size_t cap);

/* Metadata followed by the caller's TLVs. tlv_count 0 matches cfdp_encode_metadata. */
int cfdp_encode_metadata_tlvs(const struct cfdp_tx *tx, uint8_t checksum_type, uint8_t closure,
			      uint64_t file_size, const uint8_t *source_name, size_t source_len,
			      const uint8_t *dest_name, size_t dest_len, const struct cfdp_tlv *tlvs,
			      size_t tlv_count, uint8_t *dst, size_t cap);

int cfdp_encode_file_data(const struct cfdp_tx *tx, uint64_t offset, const uint8_t *data,
			  size_t data_len, uint8_t *dst, size_t cap);

/* Header and offset only. The file octets stay in data so the caller can
 * send them as their own vector. When the PDU CRC flag is set, crc_out
 * receives the two CRC octets over header || offset || data.
 */
int cfdp_encode_file_header(const struct cfdp_tx *tx, uint64_t offset, const uint8_t *data,
			    size_t data_len, uint8_t *hdr, size_t hdr_cap, size_t *hdr_len,
			    uint8_t crc_out[2]);

int cfdp_encode_eof(const struct cfdp_tx *tx, uint8_t condition, uint32_t checksum,
		    uint64_t file_size, int fault, uint64_t fault_entity, uint8_t *dst,
		    size_t cap);

int cfdp_encode_finished(const struct cfdp_tx *tx, uint8_t condition, uint8_t end_system,
			 uint8_t delivery, uint8_t file_status, int fault, uint64_t fault_entity,
			 uint8_t *dst, size_t cap);

/* Finished, then the caller's TLVs. tlv_count 0 matches cfdp_encode_finished. */
int cfdp_encode_finished_tlvs(const struct cfdp_tx *tx, uint8_t condition, uint8_t end_system,
			      uint8_t delivery, uint8_t file_status, int fault, uint64_t fault_entity,
			      const struct cfdp_tlv *tlvs, size_t tlv_count, uint8_t *dst, size_t cap);

int cfdp_encode_prompt(const struct cfdp_tx *tx, uint8_t response, uint8_t *dst, size_t cap);

int cfdp_encode_keepalive(const struct cfdp_tx *tx, uint64_t progress, uint8_t *dst, size_t cap);

int cfdp_encode_ack(const struct cfdp_tx *tx, uint8_t ack_directive, uint8_t ack_subtype,
		    uint8_t condition, uint8_t transaction_status, uint8_t *dst, size_t cap);

int cfdp_encode_nak(const struct cfdp_tx *tx, uint64_t scope_start, uint64_t scope_end,
		    const struct cfdp_extent *segments, size_t segment_count, uint8_t *dst,
		    size_t cap);

/* On success the name and file-data pointers alias pdu. */
int cfdp_decode_pdu(const uint8_t *pdu, size_t len, struct cfdp_pdu *out);

#endif
