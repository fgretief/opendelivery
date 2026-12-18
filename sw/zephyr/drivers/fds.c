/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Zephyr driver for the OpenDelivery CFDP sender. The application passes an
 * open struct fs_file_t. The read into the engine is the next piece: a
 * sequential fs_read() from offset 0, and fs_seek() plus fs_read() for a NAK.
 */

#define DT_DRV_COMPAT opendelivery_fds

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/sys_io.h>

#include <fds.h>

LOG_MODULE_REGISTER(fds, CONFIG_FDS_LOG_LEVEL);

struct fds_config {
	uintptr_t base;
};

struct fds_data {
	struct k_mutex lock;
	struct fs_file_t *file;
};

static int fds_set_file(const struct device *dev, struct fs_file_t *file)
{
	struct fds_data *data = dev->data;
	struct fs_file_t *previous;

	(void)k_mutex_lock(&data->lock, K_FOREVER);
	previous = data->file;
	data->file = file;
	k_mutex_unlock(&data->lock);

	if (previous != NULL && previous != file) {
		LOG_INF("source file replaced");
	}
	return 0;
}

static int fds_clear_file(const struct device *dev)
{
	struct fds_data *data = dev->data;

	(void)k_mutex_lock(&data->lock, K_FOREVER);
	data->file = NULL;
	k_mutex_unlock(&data->lock);
	return 0;
}

static uint32_t fds_read32(const struct device *dev, uint32_t offset)
{
	const struct fds_config *cfg = dev->config;
	struct fds_data *data = dev->data;
	uint32_t value;

	(void)k_mutex_lock(&data->lock, K_FOREVER);
	value = sys_read32(cfg->base + offset);
	k_mutex_unlock(&data->lock);
	return value;
}

static void fds_write32(const struct device *dev, uint32_t offset, uint32_t value)
{
	const struct fds_config *cfg = dev->config;
	struct fds_data *data = dev->data;

	(void)k_mutex_lock(&data->lock, K_FOREVER);
	sys_write32(value, cfg->base + offset);
	k_mutex_unlock(&data->lock);
}

static const struct fds_driver_api fds_api = {
	.set_file = fds_set_file,
	.clear_file = fds_clear_file,
	.read32 = fds_read32,
	.write32 = fds_write32,
};

static int fds_init(const struct device *dev)
{
	const struct fds_config *cfg = dev->config;
	struct fds_data *data = dev->data;

	k_mutex_init(&data->lock);
	data->file = NULL;
	LOG_INF("CFDP sender at 0x%08lx", (unsigned long)cfg->base);
	return 0;
}

#define FDS_DEFINE(inst)                                                               \
	static struct fds_data fds_data_##inst;                                            \
	static const struct fds_config fds_config_##inst = {                               \
		.base = DT_INST_REG_ADDR(inst),                                                \
	};                                                                                 \
	DEVICE_DT_INST_DEFINE(inst, fds_init, NULL, &fds_data_##inst, &fds_config_##inst,  \
			      POST_KERNEL, CONFIG_FDS_INIT_PRIORITY, &fds_api);

DT_INST_FOREACH_STATUS_OKAY(FDS_DEFINE)
