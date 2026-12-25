#!/bin/sh
# Build the compiler (the "seed") from bootstrap/rch/zevic.rcht.* with the Raicho toolchain only: no LLVM, no clang.
#   tools/bootstrap-build-raicho.sh OUTPUT
# raicho and rcc come from ZEVIC_RAICHO and ZEVIC_RCC, or from third_party/rcc (`make raicho-toolchain`).
set -eu
OUT="$1"
HOME_DIR="$(cd "$(dirname "$0")/.." && pwd)"
RCC="${ZEVIC_RCC:-$HOME_DIR/third_party/rcc/build/rcc}"
RAICHO="${ZEVIC_RAICHO:-$HOME_DIR/third_party/rcc/third_party/raicho/build/raicho}"
RT="$HOME_DIR/runtime"
TMP="$(dirname "$OUT")/raicho-seed"
mkdir -p "$TMP" "$(dirname "$OUT")"
OBJS=""
for p in "$HOME_DIR"/bootstrap/rch/zevic.rcht.*; do
    o="$TMP/$(basename "$p").o"
    "$RAICHO" cc "$p" -o "$o"
    OBJS="$OBJS $o"
done
FLAGS="-O2 -w -DZEVIC_GC_OWN -DZEVIC_NO_UNWIND_INIT -I$RT"
"$RCC" -c $FLAGS "$RT/zevic_rt.c" -o "$TMP/zevic_rt.o"
"$RCC" -c $FLAGS "$RT/gc_own.c" -o "$TMP/gc_own.o"
# shellcheck disable=SC2086
"$RCC" $OBJS "$TMP/zevic_rt.o" "$TMP/gc_own.o" -o "$OUT"
