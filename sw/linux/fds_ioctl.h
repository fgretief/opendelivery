/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Userspace interface of the OpenDelivery File Delivery Service (FDS) driver.
 * The same header is included by the kernel module and by a userspace program.
 */

#ifndef __FDS_IOCTL_H__
#define __FDS_IOCTL_H__

#include <linux/types.h>
#ifdef __KERNEL__
#include <linux/ioctl.h>
#else
#include <sys/ioctl.h>
#endif

/* ABI of this header. FDS_IOC_GET_VERSION reports the number the module implements. */
#define FDS_ABI_VERSION 1u

#define FDS_IOC_MAGIC 'D'

/* Matches default NameOctets_g in odl_core. */
#define FDS_NAME_MAX 64u

/* CFDP checksum types supported by odl_core. */
#define FDS_CHECKSUM_MODULAR 0u
#define FDS_CHECKSUM_CRC32C  2u
#define FDS_CHECKSUM_NULL    15u

/* Transfer states reported by FDS_IOC_GET_STATUS. */
#define FDS_STATE_IDLE      0u
#define FDS_STATE_RUNNING   1u
#define FDS_STATE_DONE      2u
#define FDS_STATE_CANCELLED 3u
#define FDS_STATE_ERROR     4u

struct fds_version {
	__u32 abi;
};

/* File descriptor of a regular file the driver will read. The integer is resolved
 * in the calling process. The driver keeps its own reference to the open file.
 */
struct fds_file {
	__s32 fd;
};

/* Parameters for starting one Class 1 send of the currently held file. */
struct fds_start {
	__u32 checksum_type;
	__u32 segment_octets;
	char remote_name[FDS_NAME_MAX];
};

/* Current transfer status. poll() signals EPOLLIN when state is terminal. */
struct fds_status {
	__u32 state;
	__u32 condition;
	__u64 bytes_total;
	__u64 bytes_sent;
};

#define FDS_IOC_GET_VERSION _IOR(FDS_IOC_MAGIC, 0, struct fds_version)
#define FDS_IOC_SET_FILE    _IOW(FDS_IOC_MAGIC, 1, struct fds_file)
#define FDS_IOC_CLEAR_FILE  _IO(FDS_IOC_MAGIC, 2)
#define FDS_IOC_START       _IOW(FDS_IOC_MAGIC, 3, struct fds_start)
#define FDS_IOC_CANCEL      _IO(FDS_IOC_MAGIC, 4)
#define FDS_IOC_GET_STATUS  _IOR(FDS_IOC_MAGIC, 5, struct fds_status)

#endif /* __FDS_IOCTL_H__ */
