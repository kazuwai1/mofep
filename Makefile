# MoFEP (formerly myfep) build - single-source form (from gas41).
#
#   make            -> mofepa.sys (X-format device driver, libanthy)
#   make ENGINE=rk  -> mofepc.sys (libRK/Canna build)
#   make ENGINE=sj3 -> mofeps.sys (sj3/libsj3anthy build)
#   make ENGINE=mzcjr -> mofepm.sys (Mzcjr/libmzcjr build)
#   make test       -> host test suite in tests/
#   make clean
#
# FP call trace debug build (SX-WINDOW diagnosis, banner
# "0.5+fpdebug", readout with fpget.x): add FP_TRACE=1, e.g.
#   rm -f mofepa.sys && make FP_TRACE=1 ANTHY_DIR=libanthy
#   make fpget.x
# Make does not track flag changes, so remove the .sys first
# when switching between normal and trace builds.  A normal
# build contains no trace code at all.
#
# Release version is MOFEP_VERSION in mofep.h.
#
# Project split (docs/release_plan.md section 2):
#   - MoFEP本体 (this directory, MIT): mofep.S, mofep_*.c, mofep.h,
#     anthy_bridge.c/.h (SJIS bridge), mofep.ld, *.env samples.
#   - libanthy (separate project, LGPLv3 conditions): only its
#     public header <anthy/anthy.h> and libanthy.a are used, via
#     ANTHY_DIR below.  No libanthy-internal headers are included
#     here.
#   - libRK (canna) for x68k (separate project, NEC/Canna
#     Project permissive terms + pubdic+ MIT dictionary):
#     library sources and the basic dictionary set, referenced
#     as a git submodule at canna-librk-x68k/ (RK_DIR below).  The
#     wrapper layer (mofep_*_rk.*) stays in this directory,
#     symmetric with the libanthy wrapper.
#   - Dictionary generation (separate project, GPLv2 family): not
#     part of this build at all.  The .dic file is loaded at run
#     time with /D; see the documentation for how to obtain it.
#
# The gcc driver invokes ld.x, which links an ELF (mofep.sys.elf,
# kept for objdump/nm inspection) and converts it to X format with
# elf2x68k.py, generating the relocation table.  PATH must contain
# the elf2x68k bin directory so ld.x can find m68k-xelf-ld.bfd.

ELF2X68K ?=
CC       := m68k-xelf-gcc
#export PATH := $(ELF2X68K)/bin:$(PATH)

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

# FP trace debug build switch (see header comment).
FP_TRACE ?= 0
ifeq ($(FP_TRACE),1)
TRACE_DEFS := -DMOFEP_FP_TRACE
TRACE_SRCS := mofep_fptrace.c
else
TRACE_DEFS :=
TRACE_SRCS :=
endif
CFLAGS_C += $(TRACE_DEFS)

SRCS := mofep.S mofep_dic.c mofep_anthy.c mofep_conv.c mofep_fp.c \
        mofep_keybind.c mofep_shim.c mofep_runtime.c anthy_bridge.c \
        $(TRACE_SRCS)
HDRS := mofep.h mofep_fp.h mofep_fptrace.h anthy_bridge.h

# ---- libRK (Canna) build: make ENGINE=rk -> mofepc.sys ----
# libRK is a separate project (libRK (canna) for x68k),
# referenced as a git submodule at canna-librk-x68k/ like libanthy.
# Override RK_DIR for a sibling checkout:
#   make ENGINE=rk RK_DIR=../canna-librk-x68k
# Sources are in $(RK_DIR)/src, headers in $(RK_DIR)/include.
# Compiled freestanding like the rest of the driver; malloc
# etc. come from the shim arena, file I/O from mofep_shim_rk.c.
ENGINE ?= anthy
RK_DIR ?= canna-librk-x68k
RK_SRCS := $(addprefix $(RK_DIR)/src/, bits.c bun.c context.c \
        dd.c dic.c dicsw.c fq.c kana.c ncache.c ngram.c \
        nword.c permdic.c tempdic.c util.c)
RK_CFLAGS := -O2 -finput-charset=euc-jp -I$(RK_DIR)/include -I$(RK_DIR)/src \
        -DUSE_SJIS_TEXT_DIC -DUSE_MALLOC_FOR_BIG_ARRAY \
        -Wno-unused-parameter -Wno-unused-but-set-variable
RK_DRIVER_SRCS := mofep.S mofep_dic_rk.c mofep_rk.c mofep_conv_rk.c mofep_fp.c \
        mofep_keybind.c mofep_shim.c mofep_shim_rk.c mofep_runtime.c \
        $(TRACE_SRCS)

# ---- sj3 build: make ENGINE=sj3 -> mofeps.sys ----
# sj3 for x68k is a separate project, referenced as a git
# submodule at sj3-x68k/ like libanthy/libRK.  Override SJ3_DIR
# for a sibling checkout:
#   make ENGINE=sj3 SJ3_DIR=../sj3-x68k
# Built as an archive (libanthy way): libsj3anthy.a plus the
# Anthy-compatible public header under $(SJ3_DIR)/include.
# The main dictionary is not loaded into memory; it is opened
# at installation and read in 2KB segments on demand.
SJ3_DIR ?= sj3-x68k
LIBSJ3  ?= $(SJ3_DIR)/libsj3anthy.a
SJ3_DRIVER_SRCS := mofep.S mofep_dic_sj3.c mofep_sj3.c mofep_conv.c mofep_fp.c \
        mofep_keybind.c mofep_shim_sj3.c mofep_runtime.c anthy_bridge.c \
        $(TRACE_SRCS)

# ---- Mzcjr build: make ENGINE=mzcjr -> mofepm.sys ----
# Mzcjr (Mozc-style engine) is a separate project, referenced
# as a git submodule at mzcjr-x68k/ like sj3.  Override
# MZCJR_DIR for a sibling checkout:
#   make ENGINE=mzcjr MZCJR_DIR=../mzcjr-x68k
# Built as an archive (libanthy way): libmzcjr.a plus the
# Anthy-compatible public header under $(MZCJR_DIR)/include.
# The main dictionary (MZCJR.DIC) is not loaded into memory;
# it is opened at installation and buckets are read on demand.
# The engine is Shift_JIS native, so anthy_bridge.c is not
# linked (identity bridge in mofep_shim_mzcjr.c).
MZCJR_DIR ?= mzcjr-x68k
LIBMZCJR  ?= $(MZCJR_DIR)/libmzcjr.a
MZCJR_DRIVER_SRCS := mofep.S mofep_dic_mzcjr.c mofep_mzcjr.c mofep_conv.c mofep_fp.c \
        mofep_keybind.c mofep_shim_mzcjr.c mofep_runtime.c \
        $(TRACE_SRCS)

ifeq ($(ENGINE),rk)
all: mofepc.sys
else ifeq ($(ENGINE),sj3)
all: mofeps.sys
else ifeq ($(ENGINE),mzcjr)
all: mofepm.sys
else
all: mofepa.sys
endif

mofepa.sys: $(SRCS) $(HDRS) mofep.ld $(LIBANTHY)
	$(CC) $(CFLAGS) $(CFLAGS_C) -I$(ANTHY_INC) \
		$(LDFLAGS) $(SRCS) $(LIBANTHY) -lm -lgcc -o $@
	ls -l $@
	md5sum $@

# libRK objects are built separately so they can use -O2 and the
# EUC-JP input charset while the driver C code stays -Os.
RK_OBJS := $(RK_SRCS:%.c=rk-obj/%.o)
$(RK_OBJS): rk-obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CFLAGS_C) $(RK_CFLAGS) -c $< -o $@

mofepc.sys: $(RK_DRIVER_SRCS) $(RK_OBJS) mofep.h mofep_fp.h mofep_fptrace.h mofep_rk.h mofep.ld
	$(CC) $(CFLAGS) $(CFLAGS_C) -DMOFEP_ENGINE_RK -I$(RK_DIR)/include \
		$(LDFLAGS) $(RK_DRIVER_SRCS) $(RK_OBJS) -lm -lgcc -o $@
	ls -l $@
	md5sum $@

$(LIBSJ3):
	$(MAKE) -C $(SJ3_DIR) $(if $(ELF2X68K),ELF2X68K=$(ELF2X68K))

mofeps.sys: $(SJ3_DRIVER_SRCS) $(HDRS) mofep.ld $(LIBSJ3)
	$(CC) $(CFLAGS) $(CFLAGS_C) -DMOFEP_ENGINE_SJ3 -I$(SJ3_DIR)/include \
		$(LDFLAGS) $(SJ3_DRIVER_SRCS) $(LIBSJ3) -lgcc -o $@
	ls -l $@
	md5sum $@

$(LIBMZCJR):
	$(MAKE) -C $(MZCJR_DIR) $(if $(ELF2X68K),ELF2X68K=$(ELF2X68K))

mofepm.sys: $(MZCJR_DRIVER_SRCS) $(HDRS) mofep.ld $(LIBMZCJR)
	$(CC) $(CFLAGS) $(CFLAGS_C) -DMOFEP_ENGINE_MZCJR -I$(MZCJR_DIR)/include \
		$(LDFLAGS) $(MZCJR_DRIVER_SRCS) $(LIBMZCJR) -lgcc -o $@
	ls -l $@
	md5sum $@

test:
	$(MAKE) -C tests test ANTHY_DIR=$(abspath $(ANTHY_DIR))

# FP trace readout program (for FP_TRACE=1 drivers; detects a
# normal driver and reports it).  Needs elf2x68k.py on PATH,
# like the driver build.
fpget.x: fpget.c mofep_fptrace.h
	$(CC) -m68000 -Os -Wall -Wextra -specs=hupair.specs \
		-specs=nano.specs -o fpget.x.elf fpget.c
	elf2x68k.py -o fpget.x fpget.x.elf
	ls -l $@
	md5sum $@

clean:
	rm -f mofepa.sys mofepa.sys.elf mofepc.sys mofepc.sys.elf mofeps.sys mofeps.sys.elf mofepm.sys mofepm.sys.elf
	rm -f fpget.x fpget.x.elf
	rm -rf rk-obj
	$(MAKE) -C tests clean

.PHONY: all test clean
