/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Renode guest for the FreeRTOS driver. The file octets are the worked example
 * of the architecture (section 2). Compile with fds.c, this file, and the
 * FreeRTOS port for the processor the repl emulates.
 */

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "fds.h"
#include "odl_regs.h"

volatile uint32_t fds_example_version;
volatile uint32_t fds_example_scratch;
volatile uint32_t fds_example_status;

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
	size_t have;

	if (offset >= image->length) {
		*nread = 0;
		return FDS_OK;
	}
	have = image->length - (size_t)offset;
	if (len > have) {
		len = have;
	}
	memcpy(dst, image->data + (size_t)offset, len);
	*nread = len;
	return FDS_OK;
}

static void sender_task(void *arg)
{
	struct fds sender;
	struct fds_cfg cfg = { .base = 0x40000000u };
	static struct image image;

	(void)arg;
	image.data = payload;
	image.length = sizeof(payload);

	if (fds_init(&sender, &cfg) != FDS_OK) {
		vTaskSuspend(NULL);
	}
	if (fds_set_source(&sender, image_read, &image) != FDS_OK) {
		vTaskSuspend(NULL);
	}

	{
		uint32_t scratch;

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
	}

	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}

int main(void)
{
	xTaskCreate(sender_task, "fds", configMINIMAL_STACK_SIZE + 128, NULL, 1, NULL);
	vTaskStartScheduler();
	return 0;
}
