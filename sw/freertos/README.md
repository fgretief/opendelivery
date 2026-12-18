# OpenDelivery FreeRTOS driver

This driver is a work in progress. It can read the version register and read,
modify, and write the scratch register. It does not yet feed the CFDP engine.

FreeRTOS has no file descriptor and no filesystem. The application supplies a
function that copies bytes from an absolute offset. A FatFs `FIL`, a memory
image, or a flash reader can sit behind that function. The driver stores the
function and the MMIO base of the AXI4-Lite management port. `fds_read32` and
`fds_write32` load and store one word at a byte offset from that base, and
each call takes the driver mutex. The offsets are `sw/odl_regs.h`, generated
from the VHDL register map.

Copy `fds.h` and `fds.c` into the firmware and add the FreeRTOS include path.
The port needs FreeRTOS 10 or newer and `configSUPPORT_STATIC_ALLOCATION` set
to 1. The mutex is stored inside `struct fds`, so the driver does not call the
heap. This driver is Apache-2.0. The VHDL is the Apache License 2.0 with the Solderpad
Hardware License v2.1.

```c
#include "fds.h"

static struct fds sender;

void sender_start(void)
{
	struct fds_cfg cfg = { .base = 0x40000000u };

	fds_init(&sender, &cfg);
	fds_set_source(&sender, image_read, &image);
}
```

`image_read` is a function of type `fds_read_fn`. For a byte array:

```c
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
```

A FatFs file uses the same function type. `f_lseek()` to `offset`, then `f_read()`.
Return `-FDS_EIO` when a FatFs call fails. The caller keeps the `FIL` open until
`fds_clear_source()`.

Class 1 will call the function at offset 0, then at the next unread offset.
Class 2 will call it at the offset carried by a NAK. Each call is absolute, so
a retransmission does not depend on a saved cursor.

`example/` is the guest application for Renode. It attaches the 15-octet file of
the architecture worked example.
