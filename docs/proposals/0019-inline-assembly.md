# Proposal 0019: inline assembly (`Unsafe.Asm`)

- Status: accepted (2026-12-02; implemented)
- Date: 2026-12-02

## Motivation

Proposal 0013 (`--freestanding`) leaves inline assembly out. A kernel then needs a `.S` file for every instruction the language has no word for (`cli`, `hlt`, `in`, `out`, `mov cr3`), and a call, with the cost of a call and of the C ABI, for each of them. The Zevos kernel has a `boot.S` with about twenty such functions of two lines each. LLVM already has inline assembly in its IR; Zevic only has to give it a face.

## Proposal

`Unsafe.Asm<T>(code, constraints, args...)`, only inside `unsafe` (the specification: "Inline assembly").

- It is a function-like intrinsic of `Zevic.Unsafe` (like `Unsafe.At`), not a new keyword and not a new syntax: nothing changes in the lexer, the parser or `zevfmt`, and a program that does not use it is not touched.
- It becomes `call T asm sideeffect [inteldialect] "code", "constraints,~{memory}[,~{dirflag},~{fpsr},~{flags}]"(args)`. The code and the constraints are those of LLVM, which every compiler of this kind shares (clang, rustc `llvm_asm!`), and the person who writes assembly knows them.
- Intel syntax on x86, because Zevos and the other kernels in Zevic are written that way; the syntax of the target elsewhere. The architecture is the one of `--target`, or of this machine without it.
- `memory` (and the x86 flags) are always clobbered, so the code cannot be moved across a memory access by the optimizer, which is the safe choice and what a kernel wants. A finer control (`nomem`, `pure`) can be added later with an extra argument without breaking anything.

## Why not `asm { ... }` with a block, or `asm("..." : out(...) in(...))`

A syntax of its own is better to read, and it can come later: it would be sugar that writes the same call. A first version that is a function needs no change in four tools (parser, formatter, language server, the editor grammar) and can be tried at once. The cost is that the constraints are the LLVM strings.

## Not in this proposal

- Named operands (`{x}`) and `in(reg)` / `out(reg)` forms, `options(...)`.
- A global assembly (a whole function or a section from Zevic): `.S` files still do that.
- Inline assembly on WebAssembly (LLVM does not support it there).

## Test

`tests/golden/150-err-asm` (the errors, on every platform) and the `asm` scenario of `zevtest` (a program that uses it, written for x86-64 and for AArch64, run on the machine of the test).
