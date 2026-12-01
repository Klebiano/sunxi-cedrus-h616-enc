# Out-of-tree build Makefile for experimental sunxi-cedrus H.264 encoder (H616/H618)
ccflags-y += -DCONFIG_DEBUG_INFO_BTF=1 -DCONFIG_DEBUG_INFO_BTF_MODULES=1
obj-m += sunxi-cedrus.o

sunxi-cedrus-y := \
	cedrus.o \
	cedrus_context.o \
	cedrus_dec.o \
	cedrus_dec_h264.o \
	cedrus_dec_h265.o \
	cedrus_dec_mpeg2.o \
	cedrus_dec_vp8.o \
	cedrus_enc.o \
	cedrus_enc_h264.o \
	cedrus_engine.o \
	cedrus_proc.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) KBUILD_MODPOST_WARN=1 modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
