/* The memory manager that the runtime uses. zevic_rt.c calls these functions and nothing else of a collector, so a
 * collector is one of the back ends below, and replacing Boehm's is a matter of writing one more:
 *
 *   ZEVIC_GC_BOEHM  the Boehm-Demers-Weiser collector (runtime/third_party/bgc): the default
 *   ZEVIC_GC_NONE   no collector: memory is never given back (WASI, a short program)
 *   ZEVIC_GC_OWN    our own collector (runtime/gc_own.c): `--target wasm32`
 *
 * The contract of a back end:
 *  - zevic_gc_alloc: n bytes, zeroed, scanned for pointers, collected when nothing points to them
 *  - zevic_gc_alloc_atomic: n bytes that hold no pointers (string bytes): not scanned, not zeroed
 *  - zevic_gc_alloc_root: like zevic_gc_alloc, but never collected until zevic_gc_free_root: it is a root
 *  - zevic_gc_collect: a collection now (the back end may also collect by itself when it allocates)
 *  - zevic_gc_thread_attach / detach: a thread that the runtime did not start through the collector (Windows)
 *  - NULL from an allocation means out of memory
 */
#ifndef ZEVIC_GC_H
#define ZEVIC_GC_H

#include <stddef.h>

#if !defined(ZEVIC_GC_BOEHM) && !defined(ZEVIC_GC_NONE) && !defined(ZEVIC_GC_OWN)
#if defined(__wasi__)
#define ZEVIC_GC_NONE
#elif defined(__wasm__)
#define ZEVIC_GC_OWN
#else
#define ZEVIC_GC_BOEHM
#endif
#endif

#if defined(ZEVIC_GC_BOEHM)

#include "gc.h"

static inline void zevic_gc_init(void) {
    /* The heap never holds code; macOS/arm64 refuses executable mappings ("Cannot allocate executable pages") */
    GC_set_pages_executable(0);
    GC_INIT();
}
static inline void *zevic_gc_alloc(size_t n) { return GC_MALLOC(n); }
static inline void *zevic_gc_alloc_atomic(size_t n) { return GC_MALLOC_ATOMIC(n); }
static inline void *zevic_gc_alloc_root(size_t n) { return GC_MALLOC_UNCOLLECTABLE(n); }
static inline void zevic_gc_free_root(void *p) { GC_FREE(p); }
static inline void zevic_gc_collect(void) { GC_gcollect(); }
static inline int zevic_gc_thread_attach(void) {
    struct GC_stack_base sb;
    return GC_get_stack_base(&sb) == GC_SUCCESS && GC_register_my_thread(&sb) == GC_SUCCESS;
}
static inline void zevic_gc_thread_detach(void) { GC_unregister_my_thread(); }

#elif defined(ZEVIC_GC_NONE)

#include <stdlib.h>

static inline void zevic_gc_init(void) {}
static inline void *zevic_gc_alloc(size_t n) { return calloc(1, n); }
static inline void *zevic_gc_alloc_atomic(size_t n) { return malloc(n); }
static inline void *zevic_gc_alloc_root(size_t n) { return calloc(1, n); }
static inline void zevic_gc_free_root(void *p) { (void)p; }
static inline void zevic_gc_collect(void) {}
static inline int zevic_gc_thread_attach(void) { return 0; }
static inline void zevic_gc_thread_detach(void) {}

#else /* ZEVIC_GC_OWN: defined in gc_own.c */

void zevic_gc_init(void);
void *zevic_gc_alloc(size_t n);
void *zevic_gc_alloc_atomic(size_t n);
void *zevic_gc_alloc_root(size_t n);
void zevic_gc_free_root(void *p);
void zevic_gc_collect(void);
#if defined(__wasm__) || defined(ZEVIC_GC_HOSTED)
static inline int zevic_gc_thread_attach(void) { return 0; }
static inline void zevic_gc_thread_detach(void) {}
#else
/* a native target: a thread must be known to the collector, so that its stack is scanned */
int zevic_gc_thread_attach(void);
void zevic_gc_thread_detach(void);
#endif

/* only in this back end */
void zevic_gc_set_threshold(size_t bytes);
void zevic_gc_add_roots(void *lo, void *hi);
void zevic_gc_remove_roots(void *lo);
void zevic_gc_stats(size_t *blocks, size_t *free_blocks, size_t *bytes);
#if !defined(__wasm__) && !defined(ZEVIC_GC_HOSTED)
size_t zevic_gc_parallel_collections(void); /* how many collections were marked by several threads */
#endif

#endif

#endif
