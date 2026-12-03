#!/bin/sh
# Build for WebAssembly (--target wasm32) and run the modules with Node: a bare module (--freestanding), programs with the
# runtime and the collector, and a package built by zevpm.
# Needs: lld (wasm-ld) and node.
# Usage: tests/cross/wasm32.sh [path-to-zevic [path-to-zevpm]]
set -eu
ZEVIC="${1:-build/zevicc}"
ZEVPM="${2:-build/zevpm}"
ZEVIC="$(cd "$(dirname "$ZEVIC")" && pwd)/$(basename "$ZEVIC")"
ZEVPM="$(cd "$(dirname "$ZEVPM")" && pwd)/$(basename "$ZEVPM")"
command -v wasm-ld >/dev/null 2>&1 || { echo "skipped: wasm-ld is not installed"; exit 0; }
command -v node >/dev/null 2>&1 || { echo "skipped: node is not installed"; exit 0; }
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
cat > "$TMP/calc.zev" <<'ZEV'
module Calc

export "C" fn zevic_panic(msg: *U8, len: CLongLong, file: *U8, line: CInt) {
    while (true) {}
}

export "C" fn add(a: CInt, b: CInt) -> CInt {
    (a.ToI32Wrap() + b.ToI32Wrap()).ToCInt()
}

export "C" fn fib(n: CInt) -> CLongLong {
    mut a: I64 = 0
    mut b: I64 = 1
    mut i: I64 = 0
    let k: I64 = n.ToI64Wrap()
    while (i < k) {
        let t: I64 = a + b
        a = b
        b = t
        i += 1
    }
    a.ToCLongLong()
}

// memory: the module exports it, and the host reads what a function wrote
export "C" fn fill(p: *U8, n: CInt) -> CInt {
    unsafe {
        mut i: I64 = 0
        while (i < n.ToI64Wrap()) {
            p.Write(i, (i * 3).ToU8Wrap())
            i += 1
        }
    }
    n
}
ZEV
"$ZEVIC" --freestanding --target wasm32 "$TMP/calc.zev" -o "$TMP/calc.wasm"
test -f "$TMP/calc.wasm" || { echo "FAIL: no calc.wasm"; exit 1; }
head -c 4 "$TMP/calc.wasm" | od -An -c | grep -q 'm' || { echo "FAIL: not a wasm module"; exit 1; }
cat > "$TMP/run.js" <<'JS'
const fs = require("fs");
WebAssembly.instantiate(fs.readFileSync(process.argv[2])).then(({ instance }) => {
  const e = instance.exports;
  const ok = e.add(2, 40) === 42 && e.fib(50) === 12586269025n && typeof e.memory === "object";
  const base = 1024;
  e.fill(base, 8);
  const m = new Uint8Array(e.memory.buffer, base, 8);
  const good = ok && Array.from(m).join(",") === "0,3,6,9,12,15,18,21";
  console.log(good ? "wasm ok" : "wasm WRONG " + [e.add(2, 40), e.fib(50), Array.from(m)]);
  process.exit(good ? 0 : 1);
});
JS
node "$TMP/run.js" "$TMP/calc.wasm"
# with the runtime: the programs of examples/ (found next to this script) and the collector
HERE="$(cd "$(dirname "$0")" && pwd)"
EX="$HERE/../../examples"
"$ZEVIC" --target wasm32 "$EX/02_fizzbuzz/src/Main.zev" -o "$TMP/fizz.wasm"
node "$HERE/wasm_host.js" "$TMP/fizz.wasm" > "$TMP/fizz.out"
test "$(sed -n 3p "$TMP/fizz.out")" = "Fizz" && test "$(sed -n 15p "$TMP/fizz.out")" = "FizzBuzz" || { echo "FAIL: fizzbuzz under wasm"; exit 1; }
"$ZEVIC" --target wasm32 "$EX/05_shapes/src/Main.zev" -o "$TMP/shapes.wasm"
node "$HERE/wasm_host.js" "$TMP/shapes.wasm" | grep -q "total = 24.0" || { echo "FAIL: shapes under wasm"; exit 1; }
"$ZEVIC" --target wasm32 "$HERE/wasm_gc.zev" -o "$TMP/gc.wasm"
node "$HERE/wasm_gc.js" "$TMP/gc.wasm"
# a package: zevpm names the module build/wasm32/<Name>.wasm
cd "$TMP"
"$ZEVPM" new w >/dev/null
cp "$HERE/wasm_gc.zev" w/src/Main.zev
cd w
"$ZEVPM" build --target wasm32 >/dev/null
test -f build/wasm32/W.wasm || test -f build/wasm32/w.wasm || { echo "FAIL: zevpm build --target wasm32"; ls -R build; exit 1; }
echo "ok   wasm32 (zevic, zevpm, node)"
