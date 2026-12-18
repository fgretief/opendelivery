# OpenDelivery bare-metal driver

This driver is a work in progress. It can read the version register and read,
modify, and write the scratch register. It does not yet feed the CFDP engine.

This driver runs with no operating system. It has no lock, no heap, and no
filesystem. The application owns `struct fds` and supplies a function that
copies bytes from an absolute offset. The driver stores that function and the
MMIO base of the AXI4-Lite management port. `fds_read32` and `fds_write32`
load and store one word at a byte offset from that base. The offsets are
`sw/odl_regs.h`, generated from the VHDL register map.

Copy `fds.h` and `fds.c` into the firmware. The sources need a freestanding C99
compiler (`stdint.h` and `stddef.h` only). The caller serializes `fds_init`,
`fds_set_source`, and the future read loop. This driver is Apache-2.0. The VHDL is
the Apache License 2.0 with the Solderpad Hardware License v2.1.

```c
#include "fds.h"

static struct fds sender;

void sender_start(const uint8_t *data, size_t length)
{
	struct fds_cfg cfg = { .base = 0x40000000u };
	static struct image image;

	image.data = data;
	image.length = length;
	fds_init(&sender, &cfg);
	fds_set_source(&sender, image_read, &image);
}
```

`image_read` has type `fds_read_fn`. A memory image:

```c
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
```

The copy loop stays freestanding. A flash reader uses the same function type:
turn `offset` into a page address, copy what that page holds, and return a
short count when the request crosses a page. Return `-FDS_EIO` when the read
fails.

Class 1 will call the function at offset 0, then at the next unread offset.
Class 2 will call it at the offset carried by a NAK. Each call is absolute, so
a retransmission does not depend on a saved cursor.

`example/` is the guest application for Renode. It attaches the 15-octet file of
the architecture worked example.
