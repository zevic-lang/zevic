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
2. (done on Linux, 2026-12-03; opt in with `--gc own`) Native: roots by scanning the stacks and registers of the threads (it needs the thread hooks, `setjmp` for the registers, and the data segments of each platform: Linux, macOS, Windows), then `ZEVIC_GC_OWN` can be tried with `-DZEVIC_GC_OWN` on one platform at a time, and compared with Boehm on the tests and on the examples.
3. Precise roots: the compiler writes the pointers it holds into a shadow stack (LLVM `gcroot`), which also lets the collector run inside a call on WebAssembly. Then generations, if the measurements ask for them.
4. Remove `runtime/third_party/bgc` when every platform has been on our collector for a release.

### Native collector on Linux (step 2)

`gc_own.c` has a native platform part. The heap is address space reserved at once (16 GiB, `PROT_NONE`) and made usable with `mprotect` as it grows. Roots: `.data` and `.bss` (`__data_start` to `_end`), the registers of the collecting thread (`setjmp` and `__builtin_unwind_init` put them in its frame) and the stack of every thread. A thread is known from `zevic_gc_thread_attach` (the runtime calls it at the start of each thread, and the first call of `zevic_gc_init` registers the main one). A collection holds the allocator lock, sends `SIGPWR` to the other threads, and each one waits in the handler; the signal frame, which holds all its registers, is on its own stack, so scanning from the handler's frame covers them. An allocation takes one byte more, so that a slice pointing just after the end of an object does not keep the next one. A collection starts when the bytes allocated since the last one reach the live bytes (at least 8 MiB).

Windows (2026-12-03): the heap is reserved with `VirtualAlloc` and committed as it grows, the roots are the sections of the executable that can be written and are not code, the stack limits come from `GetCurrentThreadStackLimits`, and a collection stops the other threads with `SuspendThread` and reads their registers with `GetThreadContext` (the context is scanned too). The lock is an `SRWLOCK`. It passes the golden tests, the examples and zevpm on x64 in CI; the multi-thread stress test (`gc_native_test`) is POSIX only.

Measured on Linux x86-64 (2 cores), best of 3, `-O2`, own against Boehm (parallel marking on): strings and small arrays, 2 million short strings: 0.31 s / 17 MB against 0.32 s / 13 MB; binary trees with a 2-million-node tree alive and 200 short-lived trees: 0.50 s / 248 MB against 0.36 s / 120 MB. The difference is the marking of the big live tree (Boehm marks with two threads), and the heap: a collection starts when as much has been allocated as is alive, and a smaller ratio (live/2: 176 MB, 0.60 s) trades memory for time the wrong way here. Next to measure: the multi-thread allocation, and a mark that uses several threads.

macOS (2026-12-03): the heap is `mmap`, the roots are the writable `__DATA` segments of the main image (found by walking the load commands, plus the slide), the stack is `pthread_get_stackaddr_np`/`pthread_get_stacksize_np`, and a collection stops the other threads with `thread_suspend` and reads their registers with `thread_get_state` (the state is scanned too; x86-64 also scans the 128-byte red zone). It was written without a Mac at hand and is checked by the CI (the golden tests, the examples, zevpm and `gc_native_test` with `ZEVIC_GC=own`).

Not done: returning memory to the system (`madvise`); a lock-free fast path per thread; arm64 has been compiled for but not run (no qemu in the environment that wrote it).

### Default, memory (2026-12-03)

The own collector is the default on Linux, Windows and macOS. Boehm stays in the tree for the other targets and `--gc boehm`; the CI runs the golden tests, the examples and zevpm on it. After a collection the next one comes when `factor x live` bytes (counted as the size of the cells) have been allocated, at least 8 MiB for each running thread; the factor starts at 1, goes down to 1/4 while the collections take under 15 % of the time and up again when they take over 30 %. Free blocks that the next cycle will not need (more than the threshold) are given back (`madvise`, `MADV_FREE` on macOS, `MEM_RESET` on Windows). With one thread the cells come from the shared lists under a spin lock; with more, from a cache of each thread.

Still open: the binary-tree benchmark uses about twice the memory of Boehm (the collections cost too much of the time for the factor to go down: the marking of a big live tree), and the next step is the hybrid: a precise heap (type maps from the compiler) with conservative stacks, registers and globals.

### Measured before the hybrid (2026-12-04)

Words that the marker reads, counted over the benchmarks (binary trees, strings) and over the compiler compiling itself: **about 83 % of the words are not pointers into live cells** (zeros, integers, tags), and of the words that point into the heap, all but a handful are real cells (`inheap` against `hit` differ by 1 in 2 million). So the conservative scan retains almost nothing by mistake on these programs, and a precise heap would only skip the loads of the words that are rejected by one comparison anyway, which may save 20-30 % of the marking time and not more. The things that a precise heap makes possible (compaction, which needs precise stacks too) are a different, larger step. The memory, 2x Boehm's on the tree benchmark, comes from how often the collector runs against how long a collection takes, not from conservativeness. Order from here: a faster mark first (a FIFO prefetch queue, as Boehm has), then typed allocation if the numbers still ask for it.

The first step of that order is in (2026-12-04): the objects to scan wait in a queue of 8 after their lines have been asked for with a prefetch. The tree benchmark takes about 10 % less on the 2-processor machine that measured it (noisy: 0.76 s against 0.86 s, medians); the strings one did not change.
