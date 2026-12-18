/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * FreeRTOS driver for the OpenDelivery CFDP sender.
 * The caller supplies a read function. FreeRTOS has no file type of its own.
 */

#ifndef __FDS_FREERTOS_H__
#define __FDS_FREERTOS_H__

#include <stddef.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "semphr.h"

/* Negative return codes. The values match errno. */
#define FDS_OK      0
#define FDS_EIO     5
#define FDS_EINVAL  22

/* Read len bytes at an absolute file offset into dst.
 * On success return FDS_OK and set *nread to the count copied.
 * *nread == 0 means end of file. A short count is a successful partial read.
 * Return a negative code on failure.
 */
typedef int (*fds_read_fn)(void *ctx, uint64_t offset, void *dst, size_t len, size_t *nread);

struct fds_cfg {
	uintptr_t base;
};

struct fds {
	uintptr_t base;
	fds_read_fn read;
	void *read_ctx;
	SemaphoreHandle_t lock;
	StaticSemaphore_t lock_mem;
};

/* Requires configSUPPORT_STATIC_ALLOCATION == 1. The caller owns dev. */
int fds_init(struct fds *dev, const struct fds_cfg *cfg);
int fds_deinit(struct fds *dev);

/* Replace the byte source. ctx may be NULL. The caller keeps ctx alive
 * until fds_clear_source() or a later fds_set_source().
 */
int fds_set_source(struct fds *dev, fds_read_fn read, void *ctx);
int fds_clear_source(struct fds *dev);

/* One 32-bit load or store. offset is a byte offset from sw/odl_regs.h and must be 4-aligned.
 * Both calls take the driver mutex.
 */
uint32_t fds_read32(struct fds *dev, uintptr_t offset);
void fds_write32(struct fds *dev, uintptr_t offset, uint32_t value);

#endif /* __FDS_FREERTOS_H__ */
