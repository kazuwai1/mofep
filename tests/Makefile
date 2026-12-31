# MoFEP host test suite (permanent; docs/release_plan.md section 5).
#
#   make test             run everything (keybind, forced, romaji,
#                         startup display, anthy)
#   make test-keybind     key-definition parser / matching
#   make test-forced      romaji + forced conversion (input state)
#   make test-romaji      romaji input table in the GAS source
#   make test-startup     startup banner / /V display policy (source)
#   make test-anthy       libanthy conversion dump vs expected file
#   make update-expected  regenerate expected_anthy_dump.txt
#                         (only after reviewing the diff!)
#   make clean
#
# Paths can be overridden:
#   make test ANTHY_DIR=/path/to/libanthy DIC=/path/to/anthy.dic
# ANTHY_DIR is the libanthy project directory holding
# anthy-src/; default is the sibling checkout
# ../../libanthy-x68k (three-project layout, relative to
# tests/).  When libanthy is a git submodule of the MoFEP
# project (../libanthy from here), use:
#   make test ANTHY_DIR=../libanthy
# The dictionary belongs to the separate dictionary project;
# DIC defaults to the sibling dictionary project
# (../../anthy-dic-x68k/anthy-1.5m.dic, relative to tests/)
# and should be overridden to point at the dictionary file.
# The SJIS bridge (../anthy_bridge.c/.h) is part of MoFEP本体,
# not libanthy.  Note: the top-level Makefile passes ANTHY_DIR
# as an absolute path, so `make test ANTHY_DIR=...` from the
# project root resolves relative to the root, not tests/.

CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra
ANTHY_DIR ?= ../../libanthy-x68k
ANTHY_SRC ?= $(ANTHY_DIR)/anthy-src
DIC        ?= ../../anthy-dic-x68k/anthy-1.5m.dic
BUILD       = build

ANTHY_SRCS := $(sort $(wildcard \
	$(ANTHY_SRC)/src-main/*.c \
	$(ANTHY_SRC)/src-splitter/*.c \
	$(ANTHY_SRC)/src-worddic/*.c \
	$(ANTHY_SRC)/src-ordering/*.c \
	$(ANTHY_SRC)/src-diclib/*.c))
ANTHY_OBJS := $(addprefix $(BUILD)/host-obj/, \
	$(notdir $(ANTHY_SRCS:.c=.o)))

vpath %.c $(ANTHY_SRC)/src-main $(ANTHY_SRC)/src-splitter \
	$(ANTHY_SRC)/src-worddic $(ANTHY_SRC)/src-ordering \
	$(ANTHY_SRC)/src-diclib

.PHONY: test test-keybind test-forced test-romaji test-startup test-anthy test-fp update-expected clean

test: test-keybind test-forced test-romaji test-startup test-anthy test-fp
	@echo "== all tests passed =="

test-keybind: $(BUILD)/test_keybind
	./$(BUILD)/test_keybind ../default.env ../xfless.env

test-forced: $(BUILD)/test_forced
	./$(BUILD)/test_forced

test-romaji:
	python3 test_romaji_table.py ../mofep.S

test-startup:
	python3 test_startup_display.py ..

test-fp: $(BUILD)/test_fp
	./$(BUILD)/test_fp

test-anthy: $(BUILD)/test_anthy_dump
	./$(BUILD)/test_anthy_dump $(DIC) > $(BUILD)/anthy_dump.out
	diff -u expected_anthy_dump.txt $(BUILD)/anthy_dump.out
	@echo "test_anthy_dump: dump matches expected_anthy_dump.txt -> PASS"

update-expected: $(BUILD)/test_anthy_dump
	./$(BUILD)/test_anthy_dump $(DIC) > expected_anthy_dump.txt
	@echo "expected_anthy_dump.txt regenerated; review the diff"

$(BUILD)/test_keybind: test_keybind.c ../mofep_keybind.c ../mofep.h \
		../default.env ../xfless.env
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ test_keybind.c

$(BUILD)/test_forced: test_forced.c ../mofep_conv.c ../mofep.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DCONV_HOST_TEST \
		-I$(ANTHY_SRC) -I.. \
		-o $@ test_forced.c ../mofep_conv.c

$(BUILD)/test_fp: test_fp.c ../mofep_fp.c ../mofep_fp.h ../mofep.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DFP_HOST_TEST -I.. -o $@ test_fp.c ../mofep_fp.c

$(BUILD)/test_anthy_dump: test_anthy_dump.c ../anthy_bridge.c ../anthy_bridge.h \
		$(BUILD)/libanthy_host.a
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -I$(ANTHY_SRC) -I.. \
		-o $@ test_anthy_dump.c ../anthy_bridge.c \
		$(BUILD)/libanthy_host.a -lm

$(BUILD)/libanthy_host.a: $(ANTHY_OBJS)
	$(AR) rcs $@ $(ANTHY_OBJS)

$(BUILD)/host-obj/%.o: %.c
	@mkdir -p $(BUILD)/host-obj
	$(CC) -O2 -I$(ANTHY_SRC) -DHAVE_CONFIG_H -c $< -o $@

clean:
	rm -rf $(BUILD)
