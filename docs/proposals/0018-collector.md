# Proposal 0018: the collector behind `zevic_gc.h`, and our own

- Status: accepted (2026-12-02; the interface and the first collector are implemented)
- Date: 2026-12-02

## Motivation

Zevic's memory is managed by the Boehm collector (`runtime/third_party/bgc`). It is a good collector, but it is a large piece of C that we do not own, and it does not support WebAssembly, where a collector must also be different (see 0017). We want to own the collector in the end, and to be able to replace it one target at a time.

## Proposal

- `runtime/zevic_gc.h` is the whole interface between the runtime and a collector: `zevic_gc_init`, `zevic_gc_alloc` (zeroed, scanned), `zevic_gc_alloc_atomic` (no pointers, not scanned), `zevic_gc_alloc_root` and `zevic_gc_free_root` (never collected), `zevic_gc_collect`, and the thread hooks. `zevic_rt.c` and `zevic_rt_wasm.c` use nothing else.
- A back end is chosen by a macro: `ZEVIC_GC_BOEHM` (the default, on every native target), `ZEVIC_GC_NONE` (WASI: memory is never given back), `ZEVIC_GC_OWN` (`--target wasm32`). To replace Boehm on a platform, write a back end and select it there; the compiler and the library do not change.
- `runtime/gc_own.c` is our collector: conservative, non-moving mark and sweep. The heap is cut into 8 KiB blocks: free, cells of one size class (16 to 2048 bytes), or a large object. A pointer is looked up in O(1), and pointers into the middle of an object keep it alive. Roots are the static data, the shadow stack in use, ranges that were registered (`zevic_gc_add_roots`) and the root objects. `tests/gc/gc_own_test.c` tests it on a normal machine (`make test-gc`, `ZEVIC_GC_HOSTED`).

## The way to replacing Boehm

1. (done) The interface, and the collector for WebAssembly, where the collection is between calls from the host.
2. Native: roots by scanning the stacks and registers of the threads (it needs the thread hooks, `setjmp` for the registers, and the data segments of each platform: Linux, macOS, Windows), then `ZEVIC_GC_OWN` can be tried with `-DZEVIC_GC_OWN` on one platform at a time, and compared with Boehm on the tests and on the examples.
3. Precise roots: the compiler writes the pointers it holds into a shadow stack (LLVM `gcroot`), which also lets the collector run inside a call on WebAssembly. Then generations, if the measurements ask for them.
4. Remove `runtime/third_party/bgc` when every platform has been on our collector for a release.
