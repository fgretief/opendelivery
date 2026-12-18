# Out-of-tree build against the headers of a running 6.x kernel:
#   make -C /lib/modules/$(uname -r)/build M=$PWD
# KDIR overrides that tree, for a cross build or a kernel that is not running.

ifneq ($(KERNELRELEASE),)

obj-m += fds.o
ccflags-y += -I$(src) -Wall

else

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

.PHONY: all clean modules_install

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

# OpenEmbedded module.bbclass installs with this target.
# Command-line variables such as INSTALL_MOD_PATH are passed through to kbuild.
modules_install:
	$(MAKE) -C $(KDIR) M=$(PWD) modules_install

endif
