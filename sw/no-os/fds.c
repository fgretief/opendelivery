/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Bare-metal driver for the OpenDelivery CFDP sender. fds_set_source() records
 * the function that yields file bytes. The engine read is the next piece:
 * call read() at offset 0 for Class 1, and at the NAK offset for Class 2.
 * Register access is a plain load or store at the MMIO base. The caller
 * serializes access. This file uses no lock and no heap.
 */

#include "fds.h"

int fds_init(struct fds *dev, const struct fds_cfg *cfg)
{
	if (dev == NULL || cfg == NULL) {
		return -FDS_EINVAL;
	}

	dev->base = cfg->base;
	dev->read = NULL;
	dev->read_ctx = NULL;
	return FDS_OK;
}

int fds_deinit(struct fds *dev)
{
	if (dev == NULL) {
		return -FDS_EINVAL;
	}

	dev->base = 0;
	dev->read = NULL;
	dev->read_ctx = NULL;
	return FDS_OK;
}

int fds_set_source(struct fds *dev, fds_read_fn read, void *ctx)
{
	if (dev == NULL || read == NULL) {
		return -FDS_EINVAL;
	}

	dev->read = read;
	dev->read_ctx = ctx;
	return FDS_OK;
}

int fds_clear_source(struct fds *dev)
{
	if (dev == NULL) {
		return -FDS_EINVAL;
	}

	dev->read = NULL;
	dev->read_ctx = NULL;
	return FDS_OK;
}

uint32_t fds_read32(const struct fds *dev, uintptr_t offset)
{
	volatile uint32_t *reg;

	reg = (volatile uint32_t *)(dev->base + offset);
	return *reg;
}

void fds_write32(struct fds *dev, uintptr_t offset, uint32_t value)
{
	volatile uint32_t *reg;

	reg = (volatile uint32_t *)(dev->base + offset);
	*reg = value;
}
