# OpenDelivery Zephyr driver

This driver is a work in progress. It can read the version register and read,
modify, and write the scratch register. It does not yet feed the CFDP engine.

Out-of-tree Zephyr module for the CFDP sender. Zephyr has no process-wide file
descriptor table, so the application opens the file and passes the `struct fs_file_t`.
The driver stores that pointer. `fds_read32` and `fds_write32` load and store
one word at a byte offset from the management window. The offsets are
`sw/odl_regs.h`, generated from the VHDL register map. A later read loop will
use `fs_read()` from offset 0, and `fs_seek()` plus `fs_read()` when a Class 2
NAK names an offset.

The device itself comes from devicetree, matched by `opendelivery,fds`, and exposes
the AXI4-Lite management window as `reg`. One node produces one device.

This directory is the Zephyr module root. This driver is Apache-2.0. The VHDL
is the Apache License 2.0 with the Solderpad Hardware License v2.1.

## Enable the module

Set `ZEPHYR_EXTRA_MODULES` before `find_package(Zephyr)` in the application
`CMakeLists.txt`. The path is this directory, the one that contains `zephyr/module.yml`.

```cmake
list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../OpenDelivery/sw/zephyr)

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(fds_app)
target_sources(app PRIVATE src/main.c)
```

`prj.conf`:

```
CONFIG_FILE_SYSTEM=y
CONFIG_FDS=y
```

`CONFIG_FDS` appears, and defaults to y, once the devicetree has an okay node and the
filesystem is enabled.

Devicetree, with the parent changed to the bus that owns the address:

```devicetree
&soc {
	fds0: fds@40000000 {
		compatible = "opendelivery,fds";
		reg = <0x40000000 0x1000>;
		status = "okay";
	};
};
```

## Application

```c
#include <zephyr/fs/fs.h>
#include <fds.h>

static struct fs_file_t source;

void send_file(void)
{
	const struct device *fds = DEVICE_DT_GET(DT_NODELABEL(fds0));

	fs_file_t_init(&source);
	fs_open(&source, "/lfs/payload.bin", FS_O_READ);
	fds_set_file(fds, &source);
}
```

`source` and the open file stay valid until `fds_clear_file()`. The caller closes
the file after that. `fs_open()` returns an error the application still has to check.

`example/` is the guest application for Renode. It attaches `/lfs/payload.bin`, whose
bytes are the 15-octet file of the architecture worked example.
