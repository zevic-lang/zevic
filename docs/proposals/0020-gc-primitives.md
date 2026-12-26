# Proposal 0020: variables and atomic operations in `unsafe` (to write the collector in Zevic)

- Status: accepted (2026-12-26; implemented)
- Date: 2026-12-26

## Motivation

The garbage collector is C (`runtime/gc_own.c`, 1600 lines). It is to be written in Zevic. Two things are missing from the language for that, and both are missing for a kernel too (Zevos):

1. **State that lives as long as the program.** A collector has a heap, free lists and a few numbers. Zevic forbids mutable global state (`mut` at the top level, `static mut`), and that stays so for normal code.
2. **Atomic operations**, to stop the other threads and to take a lock.

## Proposal

All of it only inside `unsafe`, in `Zevic.Unsafe`.

- `Unsafe.Slot<T>("name") -> *T`: the one variable of the program with that name, filled with zeros. The same name in two places is the same variable (with the same size, or it is an error). `name` is a string literal. `Unsafe.TlsSlot<T>("name")` is one variable for each thread. `T` is anything `Alloc` accepts.
- `p.AtomicLoad(i)`, `p.AtomicStore(i, v)`, `p.AtomicXchg(i, v)`, `p.AtomicAdd/Sub/And/Or/Xor(i, v)` (the old value is the result), `p.AtomicCas(i, expected, v)` (true if it stored). All sequentially consistent. `T` is an integer (1, 2, 4 or 8 bytes) or a pointer (load, store, exchange, compare).
- `Unsafe.Fence()`: a full barrier.

## How it is built

LLVM: a global `[N x i8] zeroinitializer` (`thread_local` for a Tls slot), `load atomic`, `store atomic`, `atomicrmw`, `cmpxchg`, `fence`, all `seq_cst`. Raicho: a global without bytes (and `tls=ie`), `aload`, `astore`, `armw.<op>`, `acas`, `fence`. Both go through the IR builder like every other instruction.

## Why not a language feature for global state

A `static mut` that anyone can use would give every program the shared mutable state that the language leaves out on purpose. A slot is a pointer that is got inside `unsafe`, so the part of a program that touches it is marked, and a library that uses a slot says so.

## Not in this proposal

Weaker memory orders (`acquire`, `release`), 128-bit operations, a typed wrapper (an `Atomic<T>` class) that the standard library can write on top of this.

## Test

`tests/golden/193-unsafe-atomics`, on both backends.
