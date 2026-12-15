# SPDX-License-Identifier: GPL-2.0-only
ifneq ($(KERNELRELEASE),)
obj-m := HwsClassic.o
HwsClassic-y := classic_pci.o classic_novideo.o classic_pixels.o \
	products/hws/hws_video.o products/hwsuhdX1/hws_video.o \
	products/ahd/hws_video.o products/ahdX8/hws_video.o \
	products/HwsSDVideo/hws_video.o
else
KERNELDIR ?= /lib/modules/$(shell uname -r)/build
.PHONY: all install clean
all:
	$(MAKE) -C "$(KERNELDIR)" M="$(CURDIR)" modules
install:
	$(MAKE) -C "$(KERNELDIR)" M="$(CURDIR)" modules_install
clean:
	$(MAKE) -C "$(KERNELDIR)" M="$(CURDIR)" clean
endif
