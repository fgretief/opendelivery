/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Modular checksum and CRC-32C for the EOF field. The pad octets of a short
 * modular word are not part of the file (CFDP 4.2.5 note 2).
 */

#include "checksum.h"

#include "cfdp.h"

void cfdp_modular_reset(struct cfdp_modular *sum)
{
	sum->acc = 0;
	sum->hold_n = 0;
}

static void modular_add_word(struct cfdp_modular *sum, const uint8_t word[4])
{
	uint32_t value = ((uint32_t)word[0] << 24) | ((uint32_t)word[1] << 16) |
			 ((uint32_t)word[2] << 8) | (uint32_t)word[3];

	sum->acc += value;
}

void cfdp_modular_update(struct cfdp_modular *sum, const uint8_t *data, size_t len)
{
	size_t i = 0;

	if (sum->hold_n > 0) {
		while (i < len && sum->hold_n < 4) {
			sum->hold[sum->hold_n++] = data[i++];
		}
		if (sum->hold_n == 4) {
			modular_add_word(sum, sum->hold);
			sum->hold_n = 0;
		}
	}
	while (len - i >= 4) {
		modular_add_word(sum, data + i);
		i += 4;
	}
	while (i < len) {
		sum->hold[sum->hold_n++] = data[i++];
	}
}

uint32_t cfdp_modular_result(struct cfdp_modular sum)
{
	if (sum.hold_n > 0) {
		while (sum.hold_n < 4) {
			sum.hold[sum.hold_n++] = 0;
		}
		modular_add_word(&sum, sum.hold);
	}
	return sum.acc;
}

void cfdp_crc32c_reset(struct cfdp_crc32c *crc)
{
	crc->reg = 0xffffffffu;
}

void cfdp_crc32c_update(struct cfdp_crc32c *crc, const uint8_t *data, size_t len)
{
	size_t i;
	int bit;

	for (i = 0; i < len; i++) {
		crc->reg ^= data[i];
		for (bit = 0; bit < 8; bit++) {
			uint32_t mask = -(crc->reg & 1u);

			crc->reg = (crc->reg >> 1) ^ (0x82f63b78u & mask);
		}
	}
}

uint32_t cfdp_crc32c_result(struct cfdp_crc32c crc)
{
	return ~crc.reg;
}

uint32_t cfdp_null_checksum(const uint8_t *data, size_t len)
{
	(void)data;
	(void)len;
	return 0;
}

int cfdp_file_checksum(unsigned type, const uint8_t *data, size_t len, uint32_t *out)
{
	if (out == NULL || (len > 0 && data == NULL)) {
		return CFDP_ERR_RANGE;
	}
	if (type == CFDP_CHECKSUM_MODULAR) {
		struct cfdp_modular sum;

		cfdp_modular_reset(&sum);
		cfdp_modular_update(&sum, data, len);
		*out = cfdp_modular_result(sum);
		return CFDP_OK;
	}
	if (type == CFDP_CHECKSUM_CRC32C) {
		struct cfdp_crc32c crc;

		cfdp_crc32c_reset(&crc);
		cfdp_crc32c_update(&crc, data, len);
		*out = cfdp_crc32c_result(crc);
		return CFDP_OK;
	}
	if (type == CFDP_CHECKSUM_NULL) {
		*out = cfdp_null_checksum(data, len);
		return CFDP_OK;
	}
	return CFDP_ERR_RANGE;
}
