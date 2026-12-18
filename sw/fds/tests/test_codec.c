/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Codec tests. No socket and no fdsd. The worked-example octets are the
 * oracle in docs/architecture.md section 2, the same bytes odl_pkg checks.
 */

#include <stdio.h>
#include <string.h>

#include "cfdp/checksum.h"
#include "cfdp/pdu.h"

static int failures;

static void expect(int cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "fail: %s\n", msg);
		failures++;
	}
}

static struct cfdp_tx worked_tx(void)
{
	struct cfdp_tx tx;

	memset(&tx, 0, sizeof(tx));
	tx.direction = CFDP_DIR_TO_RECEIVER;
	tx.mode = CFDP_MODE_UNACK;
	tx.entity_octets = 1;
	tx.seq_octets = 1;
	tx.source = 1;
	tx.sequence = 7;
	tx.dest = 2;
	return tx;
}

static void expect_bytes(const uint8_t *got, int n, const uint8_t *exp, size_t exp_n, const char *msg)
{
	size_t i;

	expect(n >= 0 && (size_t)n == exp_n, msg);
	if (n < 0 || (size_t)n != exp_n) {
		return;
	}
	for (i = 0; i < exp_n; i++) {
		if (got[i] != exp[i]) {
			fprintf(stderr, "fail: %s octet %zu is %02x, expected %02x\n", msg, i, got[i],
				exp[i]);
			failures++;
			return;
		}
	}
}

static void test_checksums(void)
{
	static const uint8_t file[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
					 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};
	static const uint8_t digits[] = "123456789";
	struct cfdp_modular sum;
	struct cfdp_crc32c crc;
	uint32_t value = 1;
	uint8_t one = 0xab;

	expect(cfdp_file_checksum(CFDP_CHECKSUM_MODULAR, file, sizeof(file), &value) == CFDP_OK,
	       "modular call");
	expect(value == 0x181c2015u, "annex F modular sum");

	cfdp_modular_reset(&sum);
	cfdp_modular_update(&sum, file, 8);
	cfdp_modular_update(&sum, file + 8, 7);
	expect(cfdp_modular_result(sum) == 0x181c2015u, "split segments");
	expect(cfdp_file_checksum(CFDP_CHECKSUM_MODULAR, &one, 1, &value) == CFDP_OK, "one octet");
	expect(value == 0xab000000u, "single octet pad");

	cfdp_modular_reset(&sum);
	sum.acc = 0xffffffffu;
	cfdp_modular_update(&sum, (const uint8_t *)"\x00\x00\x00\x01", 4);
	expect(cfdp_modular_result(sum) == 0, "carry discarded");

	expect(cfdp_file_checksum(CFDP_CHECKSUM_CRC32C, file, sizeof(file), &value) == CFDP_OK,
	       "crc32c file call");
	expect(value == 0x68ef03f6u, "annex F CRC-32C");
	expect(cfdp_file_checksum(CFDP_CHECKSUM_CRC32C, digits, 9, &value) == CFDP_OK, "digits call");
	expect(value == 0xe3069283u, "CRC-32C of 123456789");

	cfdp_crc32c_reset(&crc);
	cfdp_crc32c_update(&crc, file, 8);
	cfdp_crc32c_update(&crc, file + 8, 7);
	expect(cfdp_crc32c_result(crc) == 0x68ef03f6u, "split CRC-32C");

	expect(cfdp_file_checksum(CFDP_CHECKSUM_NULL, file, sizeof(file), &value) == CFDP_OK, "null call");
	expect(value == 0, "null of a non-empty file");
	expect(cfdp_file_checksum(CFDP_CHECKSUM_NULL, NULL, 0, &value) == CFDP_OK, "null empty");
	expect(value == 0, "null of an empty file");
	expect(cfdp_file_checksum(CFDP_CHECKSUM_MODULAR, NULL, 0, &value) == CFDP_OK, "modular empty");
	expect(value == 0, "modular empty is zero");
	expect(cfdp_file_checksum(CFDP_CHECKSUM_CRC32C, NULL, 0, &value) == CFDP_OK, "crc empty");
	expect(value == 0, "CRC-32C empty is zero");
	expect(cfdp_file_checksum(1, file, sizeof(file), &value) == CFDP_ERR_RANGE, "type 1 rejected");
}

static void test_worked_example(void)
{
	static const uint8_t file[15] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
					 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};
	static const uint8_t meta_exp[] = {0x24, 0x00, 0x0a, 0x00, 0x01, 0x07, 0x02, 0x07, 0x00,
					    0x00, 0x00, 0x00, 0x0f, 0x01, 0x61, 0x01, 0x62};
	static const uint8_t data0_exp[] = {0x34, 0x00, 0x0c, 0x00, 0x01, 0x07, 0x02, 0x00, 0x00,
					     0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
	static const uint8_t data1_exp[] = {0x34, 0x00, 0x0b, 0x00, 0x01, 0x07, 0x02, 0x00, 0x00,
					     0x00, 0x08, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e};
	static const uint8_t eof_exp[] = {0x24, 0x00, 0x0a, 0x00, 0x01, 0x07, 0x02, 0x04, 0x00,
					   0x18, 0x1c, 0x20, 0x15, 0x00, 0x00, 0x00, 0x0f};
	static const uint8_t cancel_exp[] = {0x24, 0x00, 0x0d, 0x00, 0x01, 0x07, 0x02, 0x04, 0xf0,
					      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x01, 0x01};
	struct cfdp_tx tx = worked_tx();
	struct cfdp_pdu pdu;
	uint8_t buf[64];
	uint32_t sum = 0;
	int n;

	expect(cfdp_file_checksum(CFDP_CHECKSUM_MODULAR, file, sizeof(file), &sum) == CFDP_OK, "sum");
	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_MODULAR, 0, 15, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect_bytes(buf, n, meta_exp, sizeof(meta_exp), "metadata");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode metadata");
	expect(pdu.header.large_file == 0 && pdu.file_size == 15, "32-bit file size");
	expect(pdu.checksum_type == CFDP_CHECKSUM_MODULAR && pdu.closure == 0, "metadata flags");
	expect(pdu.source_name.len == 1 && pdu.source_name.data[0] == 'a', "source name");
	expect(pdu.dest_name.len == 1 && pdu.dest_name.data[0] == 'b', "dest name");

	n = cfdp_encode_file_data(&tx, 0, file, 8, buf, sizeof(buf));
	expect_bytes(buf, n, data0_exp, sizeof(data0_exp), "file data 0");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode file data 0");
	expect(pdu.offset == 0 && pdu.file_data_len == 8 && memcmp(pdu.file_data, file, 8) == 0,
	       "first segment");

	n = cfdp_encode_file_data(&tx, 8, file + 8, 7, buf, sizeof(buf));
	expect_bytes(buf, n, data1_exp, sizeof(data1_exp), "file data 1");

	n = cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, sum, 15, 0, 0, buf, sizeof(buf));
	expect_bytes(buf, n, eof_exp, sizeof(eof_exp), "eof");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode eof");
	expect(pdu.condition == CFDP_COND_NO_ERROR && pdu.file_checksum == 0x181c2015u, "eof sum");
	expect(pdu.has_fault == 0 && pdu.file_size == 15, "eof without fault tlv");

	n = cfdp_encode_eof(&tx, CFDP_COND_CANCEL, 0, 0, 1, 1, buf, sizeof(buf));
	expect_bytes(buf, n, cancel_exp, sizeof(cancel_exp), "eof cancel");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode cancel");
	expect(pdu.condition == CFDP_COND_CANCEL && pdu.has_fault && pdu.fault_entity == 1, "fault entity");
}

static void test_large_file_header(void)
{
	struct cfdp_tx tx = worked_tx();
	struct cfdp_pdu pdu;
	uint8_t buf[64];
	uint8_t payload[4] = {1, 2, 3, 4};
	uint64_t size = (1ull << 32) + 15u;
	int n;

	tx.large_file = 1;
	tx.entity_octets = 2;
	tx.seq_octets = 4;
	tx.sequence = 0x7b;
	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_CRC32C, 0, size, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect(n > 0, "large metadata encodes");
	expect(cfdp_header_len(2, 4) == 12, "header length");
	expect(buf[0] == 0x25, "large-file directive byte");
	expect(buf[3] == 0x13, "entity 2, sequence 4");
	expect(buf[4] == 0x00 && buf[5] == 0x01, "source id");
	expect(buf[6] == 0x00 && buf[7] == 0x00 && buf[8] == 0x00 && buf[9] == 0x7b, "sequence");
	expect(buf[10] == 0x00 && buf[11] == 0x02, "destination id");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode large metadata");
	expect(pdu.header.large_file == 1 && pdu.file_size == size, "64-bit file size");
	expect(pdu.checksum_type == CFDP_CHECKSUM_CRC32C, "CRC-32C type");

	n = cfdp_encode_file_data(&tx, size - 4u, payload, sizeof(payload), buf, sizeof(buf));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode large file data");
	expect(pdu.offset == size - 4u && pdu.file_data_len == 4, "64-bit offset");

	tx.crc = 1;
	n = cfdp_encode_file_data(&tx, 0, payload, 1, buf, sizeof(buf));
	expect(n > 12 && buf[0] == 0x37 && buf[1] == 0x00 && buf[2] == 0x0b, "crc and large file byte");
	expect(cfdp_pdu_crc(buf, (size_t)n) == 0, "crc remainder is zero");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode with crc");
	buf[n - 1] ^= 0x01;
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_ERR_CRC, "bad PDU CRC");
}

static void test_truncated(void)
{
	struct cfdp_tx tx = worked_tx();
	struct cfdp_pdu pdu;
	uint8_t buf[64];
	int n;

	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_NULL, 0, 0, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect(n > 4, "metadata for truncation");
	expect(cfdp_decode_pdu(buf, (size_t)n - 1, &pdu) == CFDP_ERR_TRUNCATED, "short buffer");
	expect(cfdp_decode_pdu(buf, 3, &pdu) == CFDP_ERR_TRUNCATED, "short header");
	buf[1] = 0x01;
	buf[2] = 0x00;
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_ERR_TRUNCATED, "length past the buffer");
}

static void test_protocol_versions(void)
{
	static const uint8_t file[8] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
	struct cfdp_tx tx = worked_tx();
	struct cfdp_pdu pdu;
	uint8_t buf[64];
	int n;

	expect(cfdp_protocol_for_peer(0) == CFDP_PROTOCOL_V2, "unset peer is version 2");
	expect(cfdp_protocol_for_peer(2) == CFDP_PROTOCOL_V2, "peer 2");
	expect(cfdp_protocol_for_peer(5) == CFDP_PROTOCOL_V2, "unknown peer stays version 2");
	expect(cfdp_protocol_for_peer(1) == CFDP_PROTOCOL_V1, "peer 1");

	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_MODULAR, 0, 15, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect(n > 0 && buf[0] == 0x24, "a new transaction generates version 2");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK && pdu.header.version == CFDP_PROTOCOL_V2,
	       "inbound version 2");

	tx.protocol = CFDP_PROTOCOL_V2;
	tx.crc = 1;
	tx.large_file = 1;
	cfdp_tx_set_peer(&tx, 1);
	expect(tx.protocol == CFDP_PROTOCOL_V1 && tx.crc == 0 && tx.large_file == 0, "peer 1 clears v2 flags");
	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_MODULAR, 0, 15, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect(n > 0 && (buf[0] & 0xe0) == 0x00, "version 1 header bits 000");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode version 1 metadata");
	expect(pdu.header.version == CFDP_PROTOCOL_V1 && pdu.header.large_file == 0 && pdu.header.crc == 0,
	       "inbound version 1");
	expect(pdu.checksum_type == CFDP_CHECKSUM_MODULAR && pdu.file_size == 15, "version 1 modular size");

	n = cfdp_encode_file_data(&tx, 0, file, sizeof(file), buf, sizeof(buf));
	expect(n > 0 && (buf[0] >> 5) == CFDP_WIRE_V1, "version 1 file data");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK && pdu.offset == 0, "decode version 1 file data");
	n = cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, 0x181c2015u, 15, 0, 0, buf, sizeof(buf));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK && pdu.header.version == CFDP_PROTOCOL_V1,
	       "version 1 eof");

	tx.large_file = 1;
	expect(cfdp_encode_file_data(&tx, 0, file, 4, buf, sizeof(buf)) == CFDP_ERR_RANGE,
	       "version 1 rejects a 64-bit file");
	tx.large_file = 0;
	tx.crc = 1;
	expect(cfdp_encode_eof(&tx, CFDP_COND_NO_ERROR, 0, 15, 0, 0, buf, sizeof(buf)) == CFDP_ERR_RANGE,
	       "version 1 rejects a PDU CRC");
	tx.crc = 0;
	expect(cfdp_encode_metadata(&tx, CFDP_CHECKSUM_CRC32C, 0, 15, (const uint8_t *)"a", 1,
				    (const uint8_t *)"b", 1, buf, sizeof(buf)) == CFDP_ERR_RANGE,
	       "version 1 rejects a checksum type");

	tx = worked_tx();
	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_MODULAR, 0, 8, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	buf[0] = (uint8_t)((buf[0] & 0x1fu) | (2u << 5));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_ERR_RANGE, "header version 010 rejected");
	buf[0] = (uint8_t)(buf[0] & 0x1fu);
	buf[8] = 0x02;
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_ERR_RANGE, "version 1 checksum nibble rejected");

	cfdp_tx_set_peer(&tx, 2);
	n = cfdp_encode_metadata(&tx, CFDP_CHECKSUM_CRC32C, 0, 8, (const uint8_t *)"a", 1,
				 (const uint8_t *)"b", 1, buf, sizeof(buf));
	expect(n > 0 && (buf[0] >> 5) == CFDP_WIRE_V2, "every other peer is sent version 2");
}

static void test_ack_nak_finished(void)
{
	struct cfdp_tx tx = worked_tx();
	struct cfdp_pdu pdu;
	struct cfdp_extent gaps[2];
	uint8_t buf[64];
	int n;

	tx.mode = CFDP_MODE_ACK;
	tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_ack(&tx, CFDP_DIRECTIVE_EOF, CFDP_ACK_SUBTYPE_EOF, CFDP_COND_NO_ERROR,
			    CFDP_TXN_ACTIVE, buf, sizeof(buf));
	expect(n > 0 && buf[0] == 0x28, "ack toward the sender, class 2");
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode ack");
	expect(pdu.directive == CFDP_DIRECTIVE_ACK && pdu.ack_directive == CFDP_DIRECTIVE_EOF, "ack eof");
	expect(pdu.ack_subtype == 0 && pdu.transaction_status == CFDP_TXN_ACTIVE, "ack status");

	tx.direction = CFDP_DIR_TO_SENDER;
	n = cfdp_encode_finished(&tx, CFDP_COND_NO_ERROR, CFDP_END_SYSTEM, CFDP_DELIVERY_COMPLETE,
				 CFDP_FILE_RETAINED, 0, 0, buf, sizeof(buf));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode finished");
	expect(pdu.directive == CFDP_DIRECTIVE_FINISHED && pdu.delivery == CFDP_DELIVERY_COMPLETE,
	       "delivery complete");
	expect(pdu.file_status == CFDP_FILE_RETAINED && pdu.end_system == CFDP_END_SYSTEM, "file retained");
	expect(pdu.has_fault == 0, "finished without fault");

	n = cfdp_encode_finished(&tx, CFDP_COND_CANCEL, CFDP_END_SYSTEM, CFDP_DELIVERY_INCOMPLETE, 0, 1,
				 tx.source, buf, sizeof(buf));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode finished cancel");
	expect(pdu.condition == CFDP_COND_CANCEL && pdu.has_fault && pdu.fault_entity == tx.source,
	       "finished fault");

	tx.direction = CFDP_DIR_TO_SENDER;
	tx.large_file = 1;
	gaps[0].start = 0;
	gaps[0].end = 100;
	gaps[1].start = 1000;
	gaps[1].end = (1ull << 33);
	n = cfdp_encode_nak(&tx, 0, (1ull << 33), gaps, 2, buf, sizeof(buf));
	expect(cfdp_decode_pdu(buf, (size_t)n, &pdu) == CFDP_OK, "decode nak");
	expect(pdu.directive == CFDP_DIRECTIVE_NAK && pdu.segment_count == 2, "two gaps");
	expect(pdu.segments[1].end == (1ull << 33) && pdu.scope_end == (1ull << 33), "64-bit nak extent");
	expect(cfdp_decode_pdu(buf, (size_t)n - 1, &pdu) == CFDP_ERR_TRUNCATED, "truncated nak");
}

/* Header and offset in one buffer, file octets left outside it. The CRC
 * covers both, matching a contiguous encode of the same PDU.
 */
static void test_file_header_vectors(void)
{
	static const uint8_t file[8] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
	struct cfdp_tx tx = worked_tx();
	uint8_t full[64];
	uint8_t hdr[32];
	uint8_t crc[2];
	uint8_t joined[64];
	size_t hdr_len = 0;
	int n;
	int rc;

	n = cfdp_encode_file_data(&tx, 0, file, sizeof(file), full, sizeof(full));
	rc = cfdp_encode_file_header(&tx, 0, file, sizeof(file), hdr, sizeof(hdr), &hdr_len, NULL);
	expect(rc == CFDP_OK && n > 0 && hdr_len + sizeof(file) == (size_t)n, "header length");
	if (rc == CFDP_OK && n > 0 && hdr_len + sizeof(file) <= sizeof(joined)) {
		memcpy(joined, hdr, hdr_len);
		memcpy(joined + hdr_len, file, sizeof(file));
		expect(memcmp(joined, full, (size_t)n) == 0, "header || file matches contiguous PDU");
	}

	tx.crc = 1;
	n = cfdp_encode_file_data(&tx, 0, file, sizeof(file), full, sizeof(full));
	rc = cfdp_encode_file_header(&tx, 0, file, sizeof(file), hdr, sizeof(hdr), &hdr_len, crc);
	expect(rc == CFDP_OK && n > 2 && hdr_len + sizeof(file) + 2u == (size_t)n, "crc header length");
	if (rc == CFDP_OK && n > 2 && hdr_len + sizeof(file) + 2u <= sizeof(joined)) {
		memcpy(joined, hdr, hdr_len);
		memcpy(joined + hdr_len, file, sizeof(file));
		joined[hdr_len + sizeof(file)] = crc[0];
		joined[hdr_len + sizeof(file) + 1] = crc[1];
		expect(memcmp(joined, full, (size_t)n) == 0, "three vectors match contiguous PDU");
		expect(cfdp_pdu_crc(joined, (size_t)n) == 0, "split CRC remainder");
	}
	expect(cfdp_encode_file_header(&tx, 0, file, sizeof(file), hdr, 4, &hdr_len, crc) ==
		       CFDP_ERR_TRUNCATED,
	       "header buffer too small");
}

int main(void)
{
	test_checksums();
	test_worked_example();
	test_protocol_versions();
	test_large_file_header();
	test_truncated();
	test_ack_nak_finished();
	test_file_header_vectors();
	if (failures != 0) {
		fprintf(stderr, "%d failure(s)\n", failures);
		return 1;
	}
	printf("cfdp codec tests passed\n");
	return 0;
}
