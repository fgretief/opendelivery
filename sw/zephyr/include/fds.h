/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Application interface of the OpenDelivery CFDP sender.
 */

#ifndef __FDS_H__
#define __FDS_H__

#include <errno.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/fs/fs.h>

struct fds_driver_api {
	int (*set_file)(const struct device *dev, struct fs_file_t *file);
	int (*clear_file)(const struct device *dev);
	uint32_t (*read32)(const struct device *dev, uint32_t offset);
	void (*write32)(const struct device *dev, uint32_t offset, uint32_t value);
};

/* Record the open file the sender will read. The caller owns file and keeps
 * that object, and the file, alive until fds_clear_file() or a later
 * fds_set_file(). The file must be opened with FS_O_READ.
 */
static inline int fds_set_file(const struct device *dev, struct fs_file_t *file)
{
	const struct fds_driver_api *api = (const struct fds_driver_api *)dev->api;

	if (!device_is_ready(dev)) {
		return -ENODEV;
	}
	if (file == NULL || (file->flags & FS_O_READ) == 0) {
		return -EINVAL;
	}
	return api->set_file(dev, file);
}

static inline int fds_clear_file(const struct device *dev)
{
	const struct fds_driver_api *api = (const struct fds_driver_api *)dev->api;

	if (!device_is_ready(dev)) {
		return -ENODEV;
	}
	return api->clear_file(dev);
}

/* One 32-bit load or store. offset is a byte offset from sw/odl_regs.h and must be 4-aligned.
 * A device that is not ready returns 0 from the load and ignores the store.
 */
static inline uint32_t fds_read32(const struct device *dev, uint32_t offset)
{
	const struct fds_driver_api *api = (const struct fds_driver_api *)dev->api;

	if (!device_is_ready(dev)) {
		return 0;
	}
	return api->read32(dev, offset);
}

static inline void fds_write32(const struct device *dev, uint32_t offset, uint32_t value)
{
	const struct fds_driver_api *api = (const struct fds_driver_api *)dev->api;

	if (!device_is_ready(dev)) {
		return;
	}
	api->write32(dev, offset, value);
}

#endif
