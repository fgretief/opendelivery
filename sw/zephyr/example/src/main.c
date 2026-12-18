/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Renode guest for the Zephyr driver. The file octets are the worked example
 * of the architecture (section 2). A littlefs image mounted at /lfs supplies
 * payload.bin with those octets. The co-simulation wrapper reads the symbol
 * fds_example_payload when it builds that image.
 */

#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>

#include <fds.h>
#include "odl_regs.h"

volatile uint32_t fds_example_version;
volatile uint32_t fds_example_scratch;
volatile uint32_t fds_example_status;

const uint8_t fds_example_payload[] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
};

const size_t fds_example_payload_len = sizeof(fds_example_payload);

int main(void)
{
	const struct device *fds = DEVICE_DT_GET(DT_NODELABEL(fds0));
	struct fs_file_t source;
	int rc;

	printk("fds: payload %u octets\n", (unsigned int)fds_example_payload_len);

	fs_file_t_init(&source);
	rc = fs_open(&source, "/lfs/payload.bin", FS_O_READ);
	if (rc != 0) {
		printk("fds: open failed (%d)\n", rc);
		return 0;
	}

	rc = fds_set_file(fds, &source);
	if (rc != 0) {
		printk("fds: set file failed (%d)\n", rc);
		fs_close(&source);
		return 0;
	}

	{
		uint32_t scratch;

		fds_example_version = fds_read32(fds, ODL_REG_ID);
		scratch = fds_read32(fds, ODL_REG_SCRATCH);
		scratch ^= 0xA5A55A5Au;
		fds_write32(fds, ODL_REG_SCRATCH, scratch);
		fds_example_scratch = fds_read32(fds, ODL_REG_SCRATCH);
		if (fds_example_version == ODL_REG_MAP_ID &&
		    fds_example_scratch == scratch) {
			fds_example_status = 1u;
		} else {
			fds_example_status = 2u;
		}
	}

	printk("fds: version 0x%08x scratch 0x%08x %s\n",
	       (unsigned int)fds_example_version, (unsigned int)fds_example_scratch,
	       fds_example_status == 1u ? "ok" : "fail");
	return 0;
}
