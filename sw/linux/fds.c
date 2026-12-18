// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026 by Francois Retief
 * Authors: Francois Retief
 *
 * Out-of-tree misc driver for the OpenDelivery File Delivery Service (FDS).
 * Userspace passes a file descriptor and starts a transfer. The worker reads
 * the file sequentially via kernel_read(); the AXI-DMA feed into odl_core
 * replaces the sink inside fds_transfer_work().
 */

#include <linux/bitops.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/stat.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/workqueue.h>

#include "fds_ioctl.h"

#define FDS_CHUNK_SIZE 4096u

struct fds {
	struct miscdevice misc;
	struct mutex lock;
	wait_queue_head_t waitq;
	struct work_struct work;
	unsigned long opened;

	struct file *source;
	struct file *active_file;

	u32 state;
	u32 condition;
	u64 bytes_total;
	u64 bytes_sent;
	bool cancel_req;
};

static struct fds fds_dev;

static bool fds_checksum_valid(u32 type)
{
	return type == FDS_CHECKSUM_MODULAR ||
	       type == FDS_CHECKSUM_CRC32C ||
	       type == FDS_CHECKSUM_NULL;
}

static bool fds_state_terminal(u32 state)
{
	return state == FDS_STATE_DONE ||
	       state == FDS_STATE_CANCELLED ||
	       state == FDS_STATE_ERROR;
}

static void fds_transfer_work(struct work_struct *work)
{
	struct fds *fds = container_of(work, struct fds, work);
	struct file *file;
	void *buf;
	loff_t pos = 0;
	u32 final_state = FDS_STATE_DONE;
	u32 final_cond = 0;

	mutex_lock(&fds->lock);
	file = fds->active_file;
	mutex_unlock(&fds->lock);

	if (!file)
		return;

	buf = kmalloc(FDS_CHUNK_SIZE, GFP_KERNEL);
	if (!buf) {
		final_state = FDS_STATE_ERROR;
		final_cond = ENOMEM;
		goto finish;
	}

	for (;;) {
		ssize_t n;

		mutex_lock(&fds->lock);
		if (fds->cancel_req) {
			mutex_unlock(&fds->lock);
			final_state = FDS_STATE_CANCELLED;
			final_cond = 0x0f; /* CFDP Cancel.request condition code */
			break;
		}
		mutex_unlock(&fds->lock);

		n = kernel_read(file, buf, FDS_CHUNK_SIZE, &pos);
		if (n < 0) {
			final_state = FDS_STATE_ERROR;
			final_cond = (u32)(-n);
			break;
		}
		if (n == 0)
			break;

		/* TODO: hand buf[0..n) to AXI-DMA -> odl_core S_File port. */

		mutex_lock(&fds->lock);
		fds->bytes_sent += (u64)n;
		mutex_unlock(&fds->lock);
	}

	kfree(buf);

finish:
	mutex_lock(&fds->lock);
	fds->active_file = NULL;
	fds->state = final_state;
	fds->condition = final_cond;
	fds->cancel_req = false;
	mutex_unlock(&fds->lock);

	fput(file);
	wake_up_interruptible(&fds->waitq);
}

static int fds_clear_file(struct fds *fds)
{
	struct file *previous;

	mutex_lock(&fds->lock);
	if (fds->state == FDS_STATE_RUNNING) {
		mutex_unlock(&fds->lock);
		return -EBUSY;
	}
	previous = fds->source;
	fds->source = NULL;
	mutex_unlock(&fds->lock);

	if (previous)
		fput(previous);
	return 0;
}

static int fds_open(struct inode *inode, struct file *filp)
{
	if (test_and_set_bit(0, &fds_dev.opened))
		return -EBUSY;

	filp->private_data = &fds_dev;
	return 0;
}

static int fds_release(struct inode *inode, struct file *filp)
{
	struct fds *fds = filp->private_data;

	mutex_lock(&fds->lock);
	fds->cancel_req = true;
	mutex_unlock(&fds->lock);

	cancel_work_sync(&fds->work);
	fds_clear_file(fds);

	mutex_lock(&fds->lock);
	fds->state = FDS_STATE_IDLE;
	fds->condition = 0;
	fds->bytes_total = 0;
	fds->bytes_sent = 0;
	fds->cancel_req = false;
	mutex_unlock(&fds->lock);

	clear_bit(0, &fds->opened);
	return 0;
}

/* Take a reference to a regular file opened for reading. */
static int fds_set_file(struct fds *fds, int fd)
{
	struct file *source;
	struct file *previous;

	source = fget(fd);
	if (!source)
		return -EBADF;
	if (!S_ISREG(file_inode(source)->i_mode) || !(source->f_mode & FMODE_READ)) {
		fput(source);
		return -EINVAL;
	}

	mutex_lock(&fds->lock);
	if (fds->state == FDS_STATE_RUNNING) {
		mutex_unlock(&fds->lock);
		fput(source);
		return -EBUSY;
	}
	previous = fds->source;
	fds->source = source;
	mutex_unlock(&fds->lock);

	if (previous)
		fput(previous);
	return 0;
}

static int fds_start(struct fds *fds, const struct fds_start *req)
{
	if (!fds_checksum_valid(req->checksum_type))
		return -EINVAL;

	mutex_lock(&fds->lock);
	if (fds->state == FDS_STATE_RUNNING) {
		mutex_unlock(&fds->lock);
		return -EBUSY;
	}
	if (!fds->source) {
		mutex_unlock(&fds->lock);
		return -EINVAL;
	}

	fds->active_file = get_file(fds->source);
	fds->state = FDS_STATE_RUNNING;
	fds->condition = 0;
	fds->bytes_total = (u64)i_size_read(file_inode(fds->source));
	fds->bytes_sent = 0;
	fds->cancel_req = false;
	mutex_unlock(&fds->lock);

	schedule_work(&fds->work);
	return 0;
}

static int fds_cancel(struct fds *fds)
{
	mutex_lock(&fds->lock);
	if (fds->state == FDS_STATE_RUNNING)
		fds->cancel_req = true;
	mutex_unlock(&fds->lock);
	return 0;
}

static __poll_t fds_poll(struct file *filp, poll_table *wait)
{
	struct fds *fds = filp->private_data;
	__poll_t mask = 0;

	poll_wait(filp, &fds->waitq, wait);

	mutex_lock(&fds->lock);
	if (fds_state_terminal(fds->state))
		mask |= EPOLLIN | EPOLLRDNORM;
	mutex_unlock(&fds->lock);

	return mask;
}

static long fds_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct fds *fds = filp->private_data;
	struct fds_version version;
	struct fds_file file_req;
	struct fds_start start_req;
	struct fds_status status;

	switch (cmd) {
	case FDS_IOC_GET_VERSION:
		version.abi = FDS_ABI_VERSION;
		if (copy_to_user((void __user *)arg, &version, sizeof(version)))
			return -EFAULT;
		return 0;
	case FDS_IOC_SET_FILE:
		if (copy_from_user(&file_req, (void __user *)arg, sizeof(file_req)))
			return -EFAULT;
		return fds_set_file(fds, file_req.fd);
	case FDS_IOC_CLEAR_FILE:
		return fds_clear_file(fds);
	case FDS_IOC_START:
		if (copy_from_user(&start_req, (void __user *)arg, sizeof(start_req)))
			return -EFAULT;
		return fds_start(fds, &start_req);
	case FDS_IOC_CANCEL:
		return fds_cancel(fds);
	case FDS_IOC_GET_STATUS:
		mutex_lock(&fds->lock);
		status.state = fds->state;
		status.condition = fds->condition;
		status.bytes_total = fds->bytes_total;
		status.bytes_sent = fds->bytes_sent;
		if (fds_state_terminal(fds->state))
			fds->state = FDS_STATE_IDLE;
		mutex_unlock(&fds->lock);
		if (copy_to_user((void __user *)arg, &status, sizeof(status)))
			return -EFAULT;
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations fds_fops = {
	.owner = THIS_MODULE,
	.open = fds_open,
	.release = fds_release,
	.poll = fds_poll,
	.unlocked_ioctl = fds_ioctl,
};

static int __init fds_init(void)
{
	int ret;

	mutex_init(&fds_dev.lock);
	init_waitqueue_head(&fds_dev.waitq);
	INIT_WORK(&fds_dev.work, fds_transfer_work);

	fds_dev.misc.minor = MISC_DYNAMIC_MINOR;
	fds_dev.misc.name = "fds";
	fds_dev.misc.fops = &fds_fops;

	ret = misc_register(&fds_dev.misc);
	if (ret)
		return ret;

	pr_info("fds: /dev/fds registered (abi %u)\n", FDS_ABI_VERSION);
	return 0;
}

static void __exit fds_exit(void)
{
	misc_deregister(&fds_dev.misc);

	mutex_lock(&fds_dev.lock);
	fds_dev.cancel_req = true;
	mutex_unlock(&fds_dev.lock);

	cancel_work_sync(&fds_dev.work);
	fds_clear_file(&fds_dev);
	pr_info("fds: removed\n");
}

module_init(fds_init);
module_exit(fds_exit);

MODULE_AUTHOR("Francois Retief");
MODULE_DESCRIPTION("OpenDelivery File Delivery Service driver");
MODULE_LICENSE("GPL");
