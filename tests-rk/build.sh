#!/bin/sh
# Build the run68 wrapper test.  Run from mofep-rk/ after
# sourcing ~/workspace/tools/env.sh.
set -e
RK_DIR=${RK_DIR:-canna-librk-x68k}
RK_SRCS="$RK_DIR/src/bits.c $RK_DIR/src/bun.c $RK_DIR/src/context.c \
$RK_DIR/src/dd.c $RK_DIR/src/dic.c $RK_DIR/src/dicsw.c $RK_DIR/src/fq.c \
$RK_DIR/src/kana.c $RK_DIR/src/ncache.c $RK_DIR/src/ngram.c \
$RK_DIR/src/nword.c $RK_DIR/src/permdic.c $RK_DIR/src/tempdic.c \
$RK_DIR/src/util.c"
for f in $RK_SRCS; do
  o=rk-obj/${f%.c}.o
  mkdir -p $(dirname $o)
  m68k-xelf-gcc -m68000 -O2 -ffreestanding -finput-charset=euc-jp \
    -I$RK_DIR/include -I$RK_DIR/src -DUSE_SJIS_TEXT_DIC \
    -DUSE_MALLOC_FOR_BIG_ARRAY -Wno-unused-parameter \
    -Wno-unused-but-set-variable -c $f -o $o
done
m68k-xelf-gcc -m68000 -O2 -ffreestanding -DMOFEP_ENGINE_RK -DMOFEP_RK_TEST  -I. -I$RK_DIR/include \
  -o tests-rk/test_rk_wrapper.x tests-rk/test_rk_wrapper.c \
  mofep_rk.c mofep_shim.c mofep_shim_rk.c mofep_runtime.c \
  rk-obj/$RK_DIR/src/*.o -lm -Wl,--allow-multiple-definition
ls -l tests-rk/test_rk_wrapper.x
