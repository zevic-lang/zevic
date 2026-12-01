# Proposal 0017: WebAssembly (`--target wasm32`)

- Status: accepted (2026-12-01; implemented; the runtime and the collector: 2026-12-02)
- Date: 2026-12-01

## Motivation

Zevic writes LLVM IR, and LLVM has a WebAssembly back end, so a Zevic function can run in a browser, in Node or in any other host that runs `.wasm`. Proposal 0013 (`--freestanding`) already makes a program without the runtime, the garbage collector and the C library, which is what a first WebAssembly module needs: the host is the operating system.

## Proposal

```
zevic --target wasm32 calc.zev -o calc.wasm
zevpm build --target wasm32          # build/wasm32/<Name>.wasm
```

- `wasm32` is the name of the triple `wasm32-unknown-unknown`; any `wasm32-…` or `wasm64-…` triple is also accepted.
- `--target wasm32` builds the program **with the runtime and the collector** (below). `--freestanding --target wasm32` builds a bare module, as in proposal 0013: no runtime, so `zevic_panic` is yours. `--test` is not supported. `--linker-script` and `--entry` are errors (the module has no start function).
- The default output is `<name>.wasm` (in the current directory, like the other outputs); `-o name.o` still stops after the object file.
- The module is linked with `wasm-ld` (from `lld`, through clang) with `--no-entry --export-dynamic`: every function written with `export "C"` is exported with its own name, and so is the linear memory (`memory`). `--ldflag` passes more options to `wasm-ld`.
- `CLong` is 4 bytes, as in the C ABI of WebAssembly (like on Windows). Pointers are 32 bits; `Address()` still gives an `I64`.
- As in a freestanding program, the function `zevic_panic` must be defined when the code can panic; it is exported too (a host may ignore it). A loop is a fine body, and so is `unreachable` through a failing operation.
- `runtime/wasm_builtins.c` is linked in: it has `__multi3`, which the 64-bit multiplication with an overflow check needs and which WebAssembly has no instruction for.
- `zevpm build --target wasm32` names the module `build/wasm32/<Name>.wasm`.

## The runtime and the collector (`--target wasm32`)

- `runtime/zevic_rt_wasm.c` is the runtime for WebAssembly, with no C library: strings, string builders, arrays, `Handle`, numbers (`runtime/zevic_num.h`: exact `printf` and correctly rounded `strtod`, checked against the C library by `tests/gc/num_test.c`), `malloc` for linked C code. What needs an operating system (files, sockets, processes, threads) is not there: using it is a link error that names the function.
- The host gives the module imports: `zevic.write(fd, ptr, len)`, `zevic.exit(code)`, `zevic.time_ns()` (and `math.*` for the math functions). `tests/cross/wasm_host.js` is a host for Node.
- A program with `module Main` exports `main`; a module without it is a library whose `export "C"` functions the host calls (the runtime starts itself on the first allocation). Every `export "C"` function and `memory` are exported.
- `CLong` and `CULong` are 32 bits, so a `Handle` id is a 32-bit number.
- The collector is `runtime/gc_own.c` (proposal 0018). **It collects between two calls from the host**: the host calls the exported `zevic_gc_collect()` when no Zevic function is active, because WebAssembly keeps local variables where a collector cannot see them. Nothing is collected inside a call. (A later step: the compiler keeps the pointers in the shadow stack, with LLVM's `gcroot`, and then the collector can run at any allocation.)

## Not in this proposal

- WASI (files, standard output), a JavaScript loader for browsers, `[wasm]` in `zevic.toml`, the component model, threads.
- The collector running inside a call (see above).

## Test

`tests/cross/wasm32.sh` builds a bare module (`add`, a 64-bit `fib`, memory written by a function), `examples/02_fizzbuzz` and `05_shapes` with the runtime, and `tests/cross/wasm_gc.zev` (strings kept through a `Handle` survive 40 rounds of garbage and collections, and the memory stays under 8 MB), runs them under Node, and checks `zevpm build --target wasm32`. CI runs it on Linux (it needs `lld` and `node`).
