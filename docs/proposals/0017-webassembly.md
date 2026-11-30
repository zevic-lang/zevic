# Proposal 0017: WebAssembly (`--target wasm32`)

- Status: accepted (2026-12-01; implemented)
- Date: 2026-12-01

## Motivation

Zevic writes LLVM IR, and LLVM has a WebAssembly back end, so a Zevic function can run in a browser, in Node or in any other host that runs `.wasm`. Proposal 0013 (`--freestanding`) already makes a program without the runtime, the garbage collector and the C library, which is what a first WebAssembly module needs: the host is the operating system.

## Proposal

```
zevic --target wasm32 calc.zev -o calc.wasm
zevpm build --target wasm32          # build/wasm32/<Name>.wasm
```

- `wasm32` is the name of the triple `wasm32-unknown-unknown`; any `wasm32-…` or `wasm64-…` triple is also accepted.
- The target implies `--freestanding`. It cannot be combined with `--test`. `--linker-script` and `--entry` are errors (the module has no start function).
- The default output is `<name>.wasm` (in the current directory, like the other outputs); `-o name.o` still stops after the object file.
- The module is linked with `wasm-ld` (from `lld`, through clang) with `--no-entry --export-dynamic`: every function written with `export "C"` is exported with its own name, and so is the linear memory (`memory`). `--ldflag` passes more options to `wasm-ld`.
- `CLong` is 4 bytes, as in the C ABI of WebAssembly (like on Windows). Pointers are 32 bits; `Address()` still gives an `I64`.
- As in a freestanding program, the function `zevic_panic` must be defined when the code can panic; it is exported too (a host may ignore it). A loop is a fine body, and so is `unreachable` through a failing operation.
- `runtime/wasm_builtins.c` is linked in: it has `__multi3`, which the 64-bit multiplication with an overflow check needs and which WebAssembly has no instruction for.
- `zevpm build --target wasm32` names the module `build/wasm32/<Name>.wasm`.

## Not in this proposal

- The runtime, strings, arrays, classes and closures: they need the garbage collector and an allocator for the linear memory (a later proposal).
- WASI (files, standard output), a JavaScript loader, `[wasm]` in `zevic.toml`, the component model.

## Test

`tests/cross/wasm32.sh` compiles a module with `add`, `fib` (64 bits) and a function that writes to the memory, runs it under Node, and checks `zevpm build --target wasm32`. CI runs it on Linux (it needs `lld` and `node`).
