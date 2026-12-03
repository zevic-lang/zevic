#!/bin/sh
# Builds the x86_64 kernel (no runtime, no GC) and checks the image.
# usage: examples/hello-os-x64/run.sh [path-to-zevic]   (run from the repository root)
set -eu
ZEVIC=${1:-build/zevicc}
HERE=examples/hello-os-x64
OUT=${TMPDIR:-/tmp}/zevic-hello-os-x64.$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
"$ZEVIC" --freestanding --target x86_64-unknown-none-elf -T $HERE/linker.ld --entry _start \
    --cflag -mno-sse --cflag -mno-red-zone --cflag -mcmodel=kernel \
    $HERE/src/Main.zev $HERE/native/boot.S -o "$OUT/kernel.elf"
if command -v readelf >/dev/null 2>&1; then
    readelf -h "$OUT/kernel.elf" | grep -q "X86-64" || { echo "not an x86-64 image"; exit 1; }
fi
if command -v nm >/dev/null 2>&1; then
    if nm "$OUT/kernel.elf" | grep -E " [TtDdBbRr] (zevic_(rt|gc)|GC_|malloc|printf)" ; then
        echo "the runtime was linked"; exit 1
    fi
fi
echo "built: no runtime, no GC"
