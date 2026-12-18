/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Renode guest for the bare-metal driver. The file octets are the worked
 * example of the architecture (section 2). Compile with fds.c for the
 * processor the repl emulates. The caller is the only context.
 */

#include <stddef.h>
#include <stdint.h>

#include "fds.h"
#include "odl_regs.h"

/* The co-simulation board provides this. A build without it leaves the
 * function at address 0 and the example still records the three words below.
 */
extern void fds_board_puts(const char *text) __attribute__((weak));

volatile uint32_t fds_example_version;
volatile uint32_t fds_example_scratch;
volatile uint32_t fds_example_status;

static void report(const char *text)
{
	if (fds_board_puts != 0) {
		fds_board_puts(text);
	}
}

static void report_hex(uint32_t value)
{
	static const char digits[] = "0123456789abcdef";
	char text[11];
	int i;

	text[0] = '0';
	text[1] = 'x';
	for (i = 0; i < 8; i++) {
		text[2 + i] = digits[(value >> (28 - 4 * i)) & 0xfu];
	}
	text[10] = '\0';
	report(text);
}

static const uint8_t payload[] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
};

struct image {
	const uint8_t *data;
	size_t length;
};

static int image_read(void *ctx, uint64_t offset, void *dst, size_t len, size_t *nread)
{
	struct image *image = ctx;
	const uint8_t *src;
	size_t have;
	size_t i;

	if (offset >= image->length) {
		*nread = 0;
		return FDS_OK;
	}
	have = image->length - (size_t)offset;
	if (len > have) {
		len = have;
	}
	src = image->data + (size_t)offset;
	for (i = 0; i < len; i++) {
		((uint8_t *)dst)[i] = src[i];
	}
	*nread = len;
	return FDS_OK;
}

int main(void)
{
	struct fds sender;
	struct fds_cfg cfg = { .base = 0x40000000u };
	static struct image image;
	uint32_t scratch;

	image.data = payload;
	image.length = sizeof(payload);

	if (fds_init(&sender, &cfg) != FDS_OK) {
		return 1;
	}
	if (fds_set_source(&sender, image_read, &image) != FDS_OK) {
		return 1;
	}

	fds_example_version = fds_read32(&sender, ODL_REG_ID);
	scratch = fds_read32(&sender, ODL_REG_SCRATCH);
	scratch ^= 0xA5A55A5Au;
	fds_write32(&sender, ODL_REG_SCRATCH, scratch);
	fds_example_scratch = fds_read32(&sender, ODL_REG_SCRATCH);
	if (fds_example_version == ODL_REG_MAP_ID &&
	    fds_example_scratch == scratch) {
		fds_example_status = 1u;
	} else {
		fds_example_status = 2u;
	}

	report("version ");
	report_hex(fds_example_version);
	report("\nscratch ");
	report_hex(fds_example_scratch);
	report(fds_example_status == 1u ? "\nok\n" : "\nfail\n");
	return fds_example_status == 1u ? 0 : 1;
}
