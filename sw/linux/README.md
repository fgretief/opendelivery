# OpenDelivery Linux driver

Out-of-tree misc driver for a Linux 6.x kernel. It registers `/dev/odl` and accepts a
file descriptor for the file the CFDP sender will transmit. The module resolves that
descriptor in the calling process and holds the open file. It does not yet read the
file or drive the fabric.

The HDL repositories keep software under `sw/`. OpenFibre's `sw/` is the generated
register-map header, and the reference systems keep host software or bare-metal firmware
elsewhere. This module lives in `sw/linux/` so a generated `sw/odl_regs.h` can sit beside
it later. There is no in-tree driver in the other repositories to copy.

The module is GPL-2.0 because it links the kernel. The text is [COPYING.txt](COPYING.txt). The VHDL in `hdl/` is Apache License 2.0 with the Solderpad Hardware License v2.1.

## Build

On the machine that will load the module, with the headers for that kernel installed
(`linux-headers-$(uname -r)` on Debian and Ubuntu):

```shell
cd sw/linux
make
sudo insmod fds.ko
```

`KDIR` selects another 6.x build tree:

```shell
make KDIR=/path/to/kernel/build
```

Remove it with `sudo rmmod fds`. Build products are gitignored in this directory.

## Interface

| ioctl | Argument | Effect |
| --- | --- | --- |
| `FDS_IOC_GET_VERSION` | `struct fds_version` | Reports `FDS_ABI_VERSION` |
| `FDS_IOC_SET_FILE` | `struct fds_file` | Holds a readable regular file. Replaces any file already held |
| `FDS_IOC_CLEAR_FILE` | none | Drops the held file |

`fdsd` is the one process that opens `/dev/fds`. The check from the daemon is in
[sw/fds/README.md](../fds/README.md), under "With the kernel driver".

`read` and `write` on `/dev/fds` are rejected. The file bytes are fetched by the driver,
with `kernel_read()`, once the CFDP engine path exists. A Class 2 NAK uses the same read
at the requested offset. The descriptor must be a regular file. The integer is only valid
in the process that issues `FDS_IOC_SET_FILE`.
