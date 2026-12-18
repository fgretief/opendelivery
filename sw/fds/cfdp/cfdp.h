/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Shared result codes for the OpenDelivery CFDP codec.
 * Negative values are failures. The codec does not use errno.
 */

#ifndef CFDP_H
#define CFDP_H

enum {
	CFDP_OK = 0,
	CFDP_ERR_TRUNCATED = -1, /* buffer shorter than the header or the data field */
	CFDP_ERR_CRC = -2,       /* PDU CRC does not match (CFDP 4.1.2) */
	CFDP_ERR_RANGE = -3,     /* width, length, or body that cannot be represented */
	CFDP_ERR_DIRECTIVE = -4  /* directive code this codec does not decode */
};

#endif
