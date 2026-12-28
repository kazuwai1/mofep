# MoFEP (formerly myfep) build - single-source form (from gas41).
#
#   make            -> mofepa.sys (X-format device driver)
#   make test       -> host test suite in tests/
#   make clean
#
# Release version is MOFEP_VERSION in mofep.h.
#
# Three-project split (docs/release_plan.md section 2):
#   - MoFEP本体 (this directory, MIT): mofep.S, mofep_*.c, mofep.h,
#     anthy_bridge.c/.h (SJIS bridge), mofep.ld, *.env samples.
#   - libanthy (separate project, LGPLv3 conditions): only its
#     public header <anthy/anthy.h> and libanthy.a are used, via
#     ANTHY_DIR below.  No libanthy-internal headers are included
#     here.
#   - Dictionary generation (separate project, GPLv2 family): not
#     part of this build at all.  The .dic file is loaded at run
#     time with /D; see the documentation for how to obtain it.
#
# The gcc driver invokes ld.x, which links an ELF (mofepa.sys.elf,
# kept for objdump/nm inspection) and converts it to X format with
# elf2x68k.py, generating the relocation table.  PATH must contain
# the elf2x68k bin directory so ld.x can find m68k-xelf-ld.bfd.

ELF2X68K ?= $(HOME)/workspace/elf2x68k/m68k-xelf
CC       := $(ELF2X68K)/bin/m68k-xelf-gcc
export PATH := $(ELF2X68K)/bin:$(PATH)

# libanthy project location.  Default is the sibling checkout
# ../libanthy-x68k (three-project layout).  When libanthy is
# placed as a git submodule inside this directory, override:
#   make ANTHY_DIR=libanthy
# ANTHY_INC / LIBANTHY can also be overridden individually if
# the libanthy project layout differs from the defaults below
# (public header under $(ANTHY_DIR)/anthy-src, driver archive
# at $(ANTHY_DIR)/x68k-obj-driver/libanthy.a).
ANTHY_DIR ?= ../libanthy-x68k
ANTHY_INC ?= $(ANTHY_DIR)/anthy-src
LIBANTHY  ?= $(ANTHY_DIR)/x68k-obj-driver/libanthy.a

# -nostdlib/-nostartfiles: no crt0, the device header is the image head.
# -Wl,-T,mofep.ld      : place .header first, base address 0.
# -Wl,-s               : strip X-format symbol table.
CFLAGS  := -m68000 -nostdlib -nostartfiles
LDFLAGS := -Wl,-T,mofep.ld -Wl,-s
# C code: freestanding, no libc.  memcpy/memset etc. are in
# mofep_runtime.c; the libanthy libc shim is mofep_shim.c;
# __mulsi3/__divsi3 etc. come from libgcc (-lgcc).
CFLAGS_C := -m68000 -Os -g0 -Wall -Wextra -fno-common -ffreestanding \
            -fno-asynchronous-unwind-tables -fno-exceptions

SRCS := mofep.S mofep_dic.c mofep_anthy.c mofep_conv.c \
        mofep_keybind.c mofep_shim.c mofep_runtime.c anthy_bridge.c
HDRS := mofep.h anthy_bridge.h

all: mofepa.sys

mofepa.sys: $(SRCS) $(HDRS) mofep.ld $(LIBANTHY)
	$(CC) $(CFLAGS) $(CFLAGS_C) -I$(ANTHY_INC) \
		$(LDFLAGS) $(SRCS) $(LIBANTHY) -lm -lgcc -o $@
	ls -l $@
	md5sum $@

test:
	$(MAKE) -C tests test ANTHY_DIR=$(abspath $(ANTHY_DIR))

clean:
	rm -f mofepa.sys mofepa.sys.elf
	$(MAKE) -C tests clean

.PHONY: all test clean
