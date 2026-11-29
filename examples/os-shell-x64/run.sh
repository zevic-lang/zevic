#!/bin/sh
# Builds the kernel and the image, boots it in QEMU with a disk, and checks a session of the shell.
# usage: examples/os-shell-x64/run.sh   (zevic, zevpm and zevimg on PATH or in build/; needs qemu and xorriso)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=$(cd "$HERE/../.." && pwd)/build
PATH="$BIN:$PATH"
cd "$HERE"
for t in qemu-system-x86_64 xorriso; do
    command -v "$t" >/dev/null 2>&1 || { echo "skipped: $t is not installed"; exit 0; }
done
zevimg build >/dev/null
DISK=$(mktemp -u)
trap 'rm -f "$DISK"' EXIT
OUT=$( (sleep 4; for c in "format" "yes" "write a.txt hello disk" "peek 0xffffffff80000000 b" "peek 0 b" "cat a.txt"; do printf '%s\r' "$c"; sleep 1; done; sleep 1) |
    zevimg run --headless --disk "$DISK" --timeout 16 2>/dev/null || true)
# a second boot: the file is still on the disk
OUT2=$( (sleep 4; printf 'cat a.txt\r'; sleep 1) | zevimg run --headless --disk "$DISK" --timeout 8 2>/dev/null || true)
fail() { echo "FAILED: $1"; echo "$OUT"; echo "$OUT2"; exit 1; }
echo "$OUT" | grep -q "hello disk" || fail "cat after write"
echo "$OUT" | grep -q "page fault" || fail "a fault at a typed address"
echo "$OUT" | grep -q "0xffffffff80000000: 48" || fail "peek"
echo "$OUT2" | grep -q "files are kept" || fail "the file system after a reboot"
echo "$OUT2" | grep -q "hello disk" || fail "the file after a reboot"
echo "os-shell-x64: ok (shell, peek, fault, disk, reboot)"
