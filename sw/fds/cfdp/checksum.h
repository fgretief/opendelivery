/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * File checksums carried in the EOF PDU (CFDP 4.2.2, 4.2.5, annex C).
 * Type 0 is the modular sum. Type 2 is CRC-32C. Type 15 is the null checksum.
 */

#ifndef CFDP_CHECKSUM_H
#define CFDP_CHECKSUM_H

#include <stddef.h>
#include <stdint.h>

#include "cfdp.h"

#define CFDP_CHECKSUM_MODULAR 0u
#define CFDP_CHECKSUM_CRC32C  2u
#define CFDP_CHECKSUM_NULL    15u

/* Modular sum (CFDP 4.2.5). Words are big-endian from offset 0.
 * A short tail is padded with zero octets on the right, and only in the sum.
 * The carry out of the high octet is discarded.
 */
struct cfdp_modular {
	uint32_t acc;
	uint8_t hold[4];
	uint8_t hold_n;
};

void cfdp_modular_reset(struct cfdp_modular *sum);
void cfdp_modular_update(struct cfdp_modular *sum, const uint8_t *data, size_t len);
uint32_t cfdp_modular_result(struct cfdp_modular sum);

/* CRC-32C (CFDP 4.2.2.5, RFC 4960 appendix B). Castagnoli polynomial,
 * reflected, initial register all ones, result inverted.
 */
struct cfdp_crc32c {
	uint32_t reg;
};

void cfdp_crc32c_reset(struct cfdp_crc32c *crc);
void cfdp_crc32c_update(struct cfdp_crc32c *crc, const uint8_t *data, size_t len);
uint32_t cfdp_crc32c_result(struct cfdp_crc32c crc);

/* Type 15. The file octets are not added. The result is zero. */
uint32_t cfdp_null_checksum(const uint8_t *data, size_t len);

/* One of the three types above. Any other type returns CFDP_ERR_RANGE. */
int cfdp_file_checksum(unsigned type, const uint8_t *data, size_t len, uint32_t *out);

#endif
