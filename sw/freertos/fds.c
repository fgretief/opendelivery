/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * FreeRTOS driver for the OpenDelivery CFDP sender. fds_set_source() records
 * the function that yields file bytes. The engine read is the next piece:
 * call read() at offset 0 for Class 1, and at the NAK offset for Class 2.
 */

#include "fds.h"

static void fds_lock(struct fds *dev)
{
	(void)xSemaphoreTake(dev->lock, portMAX_DELAY);
}

static void fds_unlock(struct fds *dev)
{
	(void)xSemaphoreGive(dev->lock);
}

int fds_init(struct fds *dev, const struct fds_cfg *cfg)
{
	if (dev == NULL || cfg == NULL) {
		return -FDS_EINVAL;
	}

	dev->base = cfg->base;
	dev->read = NULL;
	dev->read_ctx = NULL;
	dev->lock = xSemaphoreCreateMutexStatic(&dev->lock_mem);
	if (dev->lock == NULL) {
		return -FDS_EINVAL;
	}
	return FDS_OK;
}

int fds_deinit(struct fds *dev)
{
	if (dev == NULL || dev->lock == NULL) {
		return -FDS_EINVAL;
	}

	fds_lock(dev);
	dev->read = NULL;
	dev->read_ctx = NULL;
	fds_unlock(dev);

	vSemaphoreDelete(dev->lock);
	dev->lock = NULL;
	return FDS_OK;
}

int fds_set_source(struct fds *dev, fds_read_fn read, void *ctx)
{
	if (dev == NULL || dev->lock == NULL || read == NULL) {
		return -FDS_EINVAL;
	}

	fds_lock(dev);
	dev->read = read;
	dev->read_ctx = ctx;
	fds_unlock(dev);
	return FDS_OK;
}

int fds_clear_source(struct fds *dev)
{
	if (dev == NULL || dev->lock == NULL) {
		return -FDS_EINVAL;
	}

	fds_lock(dev);
	dev->read = NULL;
	dev->read_ctx = NULL;
	fds_unlock(dev);
	return FDS_OK;
}

uint32_t fds_read32(struct fds *dev, uintptr_t offset)
{
	volatile uint32_t *reg;
	uint32_t value;

	if (dev == NULL || dev->lock == NULL) {
		return 0;
	}

	fds_lock(dev);
	reg = (volatile uint32_t *)(dev->base + offset);
	value = *reg;
	fds_unlock(dev);
	return value;
}

void fds_write32(struct fds *dev, uintptr_t offset, uint32_t value)
{
	volatile uint32_t *reg;

	if (dev == NULL || dev->lock == NULL) {
		return;
	}

	fds_lock(dev);
	reg = (volatile uint32_t *)(dev->base + offset);
	*reg = value;
	fds_unlock(dev);
}
