/* Zevic's own collector (ZEVIC_GC_OWN, see zevic_gc.h): a conservative, non-moving mark and sweep collector.
 *
 * Memory is a contiguous region cut into blocks of 8 KiB. A block is free, or it holds cells of one size (16 to 2048
 * bytes), or it is part of a large object (a head block and the blocks after it). The header of a block says which,
 * and holds the bits: allocated, marked, and root. The blocks after the head of a large object hold the object's
 * data from their first byte, so they have no header: a table (g_tail) tells, for each of them, how far back the
 * head is. A word that may be a pointer is looked up in O(1): the block
 * number is (address - heap) / 8 KiB, the cell number follows from the header. Pointers into the middle of an object
 * keep it alive.
 *
 * On WebAssembly (the target of this file) a collection scans the static data, the part of the shadow stack that is
 * in use, the registered ranges and the root objects. WebAssembly keeps the values of local variables outside the
 * memory, where no collector can see them, so the collection must happen where no Zevic function is active: between
 * two calls from the host (zevic_gc_collect, exported). That is why nothing here collects by itself unless
 * zevic_gc_set_threshold is called. A later step is for the compiler to keep the pointers in the shadow stack
 * (LLVM's gcroot); the collector will not change.
 *
 * ZEVIC_GC_HOSTED builds it for tests on an ordinary machine: the memory is one mmap, and the roots are the
 * registered ranges only.
 *
 * On a native target (Linux for now; the platform part is plat_* and the thread part below it) the heap is a
 * reserved range of address space that is made usable as it grows. The roots are the static data (.data and .bss),
 * the registers and the stack of every thread, the registered ranges and the root objects. A collection stops the
 * other threads with a signal; each one leaves the signal frame, which holds all of its registers, on its own stack,
 * and waits. A collection starts by itself when the bytes allocated since the last one pass a threshold that follows
 * the size of the live data.
 */
#if !defined(__wasm__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "zevic_gc.h"

#include <stdint.h>

#if !defined(__wasm__) && !defined(ZEVIC_GC_HOSTED)
#define ZEVIC_GC_NATIVE
#endif

#ifdef ZEVIC_GC_HOSTED
#include <string.h>
#include <sys/mman.h>
#endif

#ifdef ZEVIC_GC_NATIVE
#ifdef _WIN32
#include <windows.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#endif
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#endif
#endif

#define BLOCK_SHIFT 13
#define BLOCK_SIZE ((uintptr_t)1 << BLOCK_SHIFT)
#define LARGE_LIMIT 2048
#ifdef ZEVIC_GC_NATIVE
#define MAX_BLOCKS 2097152 /* a heap of 16 GiB at most */
#else
#define MAX_BLOCKS 131072 /* a heap of 1 GiB at most */
#endif
#define MAX_CELLS 512
#define MAX_RANGES 16
#define MARK_STACK 8192

enum { K_FREE = 0, K_SMALL = 1, K_LARGE = 2 };

typedef struct {
    uint32_t kind;
    uint32_t cell;    /* small: the size of a cell; large head: the size of the object in bytes */
    uint32_t nblocks; /* large head: the blocks of the object */
    uint32_t ncells;
    uint32_t nused;
    uint32_t next; /* the next block with free cells of the same class (a block number + 1; 0: none) */
    uint32_t hint; /* every cell before this one is allocated */
    uint32_t atomic;
    uint32_t inv; /* small: ceil(2^32 / cell), to find a cell number without a division */
    uint8_t alloc[MAX_CELLS / 8];
    uint8_t mark[MAX_CELLS / 8];
    uint8_t root[MAX_CELLS / 8];
} block;

#define FIRST_CELL ((sizeof(block) + 15) & ~(uintptr_t)15)

static const uint16_t g_classes[] = {16,  32,  48,  64,  80,  96,   112,  128,  160,  192,  224,
                                     256, 320, 384, 448, 512, 640,  768,  1024, 1280, 1536, 2048};
#define NCLASSES ((int)(sizeof g_classes / sizeof g_classes[0]))

static uintptr_t g_lo;       /* the first block */
static uint32_t g_blocks;    /* the blocks that exist */
static uint32_t g_max;       /* the most blocks that can exist */
static uint16_t *g_tail;     /* for each block: 0, or the distance back to the head if it is a later block of a large object */
static int g_started;
static uint32_t g_partial[2][NCLASSES]; /* [atomic][class]: a list of blocks with free cells (a block number + 1) */
static uint32_t g_free_hint;            /* no free block before this one */

static uintptr_t g_allocated; /* bytes allocated since the last collection */
static uintptr_t g_threshold; /* a collection by itself after this many bytes (0: never) */
static int g_collecting;

static struct {
    uintptr_t lo, hi;
} g_ranges[MAX_RANGES];
static int g_nranges;

typedef struct {
    uintptr_t p, n;
} mentry;

typedef struct {
    mentry st[MARK_STACK];
    int sp;
} worker;

static worker g_mainw;     /* the thread that collects */
static volatile int g_overflow;
static int g_par;          /* the marking is done by several threads: mark bits are set atomically */

static inline int is_tail(uint32_t i) { return g_tail[i] != 0; }
static inline block *blk(uint32_t i) { return (block *)(g_lo + ((uintptr_t)i << BLOCK_SHIFT)); }
static inline uintptr_t cells_of(uint32_t i) { return g_lo + ((uintptr_t)i << BLOCK_SHIFT) + FIRST_CELL; }

static void zero(void *p, uintptr_t n) {
#ifdef ZEVIC_GC_NATIVE
    memset(p, 0, n);
#else
    volatile unsigned char *b = p;
    for (uintptr_t i = 0; i < n; i++) b[i] = 0;
#endif
}

/* ---- the memory ---- */


#ifdef ZEVIC_GC_NATIVE
/* the cache of a thread (see tc_alloc) */
#define TC_BATCH 32

typedef struct {
    void *slot[2][NCLASSES][TC_BATCH];
    uint8_t n[2][NCLASSES];
} tcache;

static _Thread_local tcache tl_cache;
static void tc_flush(void);
static volatile int g_multi; /* a second thread has been registered: the caches are used (alone, the lock costs less than the cache) */
#endif

#ifdef ZEVIC_GC_HOSTED

static int plat_start(void) {
    uintptr_t size = (uintptr_t)1 << 28;
    void *p = mmap(0, size + BLOCK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return 0;
    g_lo = ((uintptr_t)p + BLOCK_SIZE - 1) & ~(BLOCK_SIZE - 1);
    g_max = (uint32_t)(size >> BLOCK_SHIFT);
    g_tail = mmap(0, MAX_BLOCKS * sizeof(uint16_t), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                  -1, 0);
    return g_tail != MAP_FAILED;
}
static int plat_grow(uint32_t n) { return g_blocks + n <= g_max; }
static void plat_roots(void) {}

#elif defined(__wasm__)

extern unsigned char __global_base, __data_end, __stack_high;

static int plat_start(void) {
    enum { TABLE_PAGES = MAX_BLOCKS * 2 / 65536 };
    uint32_t old = (uint32_t)__builtin_wasm_memory_grow(0, TABLE_PAGES + 8);
    if (old == (uint32_t)-1) return 0;
    g_tail = (uint16_t *)((uintptr_t)old << 16); /* the table first, zeroed by the host */
    g_lo = (uintptr_t)(old + TABLE_PAGES) << 16;
    g_max = MAX_BLOCKS;
    return 1; /* the 8 pages after the table are the first 64 blocks */
}

static uint32_t g_committed; /* blocks that the host gave us */

static int plat_grow(uint32_t n) {
    if (g_committed == 0) g_committed = 64; /* plat_start's pages */
    if (g_blocks + n <= g_committed) return 1;
    uint32_t more = g_blocks + n - g_committed;
    uint32_t pages = (more + 7) / 8;
    if (pages < 8) pages = 8; /* 64 KiB steps are slow: ask for 512 KiB at least */
    uint32_t old = (uint32_t)__builtin_wasm_memory_grow(0, pages);
    if (old == (uint32_t)-1) return 0;
    if (((uintptr_t)old << 16) != g_lo + ((uintptr_t)g_committed << BLOCK_SHIFT)) return 0; /* not contiguous */
    g_committed += pages * 8;
    return 1;
}

static void scan_range(uintptr_t lo, uintptr_t hi);
static void scan_stack(uintptr_t lo, uintptr_t hi);

static void plat_roots(void) {
    volatile char here;
    scan_range((uintptr_t)&__global_base, (uintptr_t)&__data_end); /* static data */
    scan_stack((uintptr_t)&here & ~(uintptr_t)3, (uintptr_t)&__stack_high); /* the shadow stack in use */
}

#elif !defined(_WIN32) && !defined(__APPLE__) /* POSIX: Linux */

/* The heap is address space that was reserved at once and is made usable as it grows. */
static uint32_t g_usable; /* blocks that are readable and writable */

static int plat_start(void) {
    uintptr_t size = (uintptr_t)MAX_BLOCKS << BLOCK_SHIFT;
    void *p = mmap(0, size + BLOCK_SIZE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return 0;
    g_lo = ((uintptr_t)p + BLOCK_SIZE - 1) & ~(BLOCK_SIZE - 1);
    g_max = MAX_BLOCKS;
    g_tail = mmap(0, MAX_BLOCKS * sizeof(uint16_t), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                  -1, 0);
    return g_tail != MAP_FAILED;
}

static int plat_grow(uint32_t n) {
    if (g_blocks + n <= g_usable) return 1;
    uint32_t want = g_blocks + n - g_usable;
    want = (want + 127) & ~(uint32_t)127; /* whole MiB: the usable part ends on a page boundary (16 KiB pages) */
    if (g_usable + want > g_max) want = g_max - g_usable;
    if (g_blocks + n > g_usable + want) return 0;
    if (mprotect((void *)(g_lo + ((uintptr_t)g_usable << BLOCK_SHIFT)), (size_t)want << BLOCK_SHIFT,
                 PROT_READ | PROT_WRITE) != 0)
        return 0;
    g_usable += want;
    return 1;
}

static void scan_range(uintptr_t lo, uintptr_t hi);
static void scan_stack(uintptr_t lo, uintptr_t hi);

/* ---- the threads ---- */

#define MAX_THREADS 4096
#ifdef SIGPWR
#define SIG_SUSPEND SIGPWR
#else
#define SIG_SUSPEND SIGXCPU
#endif

typedef struct {
    int active;
    pthread_t id;
    uintptr_t lo, hi; /* the stack: its far end (hi) is where scanning stops */
    uintptr_t sp;     /* where a stopped thread was */
    tcache *tc;
} gthread;

static gthread g_threads[MAX_THREADS];
static int g_nthreads; /* slots in use: the highest active slot + 1 */
static _Thread_local int tl_slot = -1;
static volatile int g_lockv;                                  /* the allocator and the collector */
static pthread_mutex_t g_tlock = PTHREAD_MUTEX_INITIALIZER;  /* the thread table */
static volatile int g_stopped;                                /* 1: the world is stopped */
static volatile int g_acks;                                   /* the threads that have stopped */
static int g_handler_set;

static void suspend_handler(int sig, siginfo_t *si, void *uc) {
    (void)sig; (void)si; (void)uc;
    int saved = errno;
    int s = tl_slot;
    if (s >= 0) {
        volatile char here;
        g_threads[s].sp = (uintptr_t)&here; /* the signal frame, with every register, lies above this */
        __atomic_fetch_add(&g_acks, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&g_stopped, __ATOMIC_SEQ_CST)) {
            struct timespec ts = {0, 20000};
            nanosleep(&ts, 0);
        }
        __atomic_fetch_sub(&g_acks, 1, __ATOMIC_SEQ_CST);
    }
    errno = saved;
}

static int stack_of_self(uintptr_t *lo, uintptr_t *hi) {
    pthread_attr_t a;
    void *addr;
    size_t size;
    if (pthread_getattr_np(pthread_self(), &a) != 0) return 0;
    int ok = pthread_attr_getstack(&a, &addr, &size) == 0;
    pthread_attr_destroy(&a);
    if (!ok) return 0;
    *lo = (uintptr_t)addr;
    *hi = (uintptr_t)addr + size;
    return 1;
}

static int register_self(void) {
    if (tl_slot >= 0) return 1;
    uintptr_t lo, hi;
    if (!stack_of_self(&lo, &hi)) return 0;
    pthread_mutex_lock(&g_tlock);
    int s = 0;
    while (s < MAX_THREADS && g_threads[s].active) s++;
    if (s == MAX_THREADS) {
        pthread_mutex_unlock(&g_tlock);
        return 0;
    }
    g_threads[s].active = 1;
    g_threads[s].id = pthread_self();
    g_threads[s].lo = lo;
    g_threads[s].hi = hi;
    g_threads[s].tc = &tl_cache;
    if (s >= g_nthreads) g_nthreads = s + 1;
    tl_slot = s;
    if (g_nthreads > 1 || s > 0) g_multi = 1;
    pthread_mutex_unlock(&g_tlock);
    return 1;
}

int zevic_gc_thread_attach(void) {
    if (!g_started) zevic_gc_init();
    if (tl_slot >= 0) return 0; /* already known */
    return register_self();
}

void zevic_gc_thread_detach(void) {
    if (tl_slot < 0) return;
    tc_flush();
    pthread_mutex_lock(&g_tlock);
    g_threads[tl_slot].active = 0;
    while (g_nthreads > 0 && !g_threads[g_nthreads - 1].active) g_nthreads--;
    tl_slot = -1;
    pthread_mutex_unlock(&g_tlock);
}

/* Stop the other threads. The thread table stays locked until the world is started again. */
static void stop_world(void) {
    pthread_mutex_lock(&g_tlock);
    __atomic_store_n(&g_stopped, 1, __ATOMIC_SEQ_CST);
    int want = 0;
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].active || i == tl_slot) continue;
        if (pthread_kill(g_threads[i].id, SIG_SUSPEND) == 0) want++;
    }
    while (__atomic_load_n(&g_acks, __ATOMIC_SEQ_CST) < want) sched_yield();
}

static void start_world(void) {
    __atomic_store_n(&g_stopped, 0, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&g_acks, __ATOMIC_SEQ_CST) > 0) sched_yield();
    pthread_mutex_unlock(&g_tlock);
}

extern char __data_start[] __attribute__((weak));
extern char _end[] __attribute__((weak));
extern char edata[] __attribute__((weak));

static uintptr_t g_self_sp;

static void plat_roots(void) {
    /* static data: .data and .bss of the program */
    if (_end) {
        uintptr_t lo = __data_start ? (uintptr_t)__data_start : (uintptr_t)edata;
        if (lo && lo < (uintptr_t)_end) scan_range(lo, (uintptr_t)_end);
    }
    /* the stacks: this thread from its registers (see collect_now) and every other one from where it stopped */
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].active) continue;
        uintptr_t lo = i == tl_slot ? g_self_sp : g_threads[i].sp;
        if (lo < g_threads[i].lo || lo > g_threads[i].hi) lo = g_threads[i].lo;
        scan_stack(lo & ~(uintptr_t)(sizeof(void *) - 1), g_threads[i].hi);
    }
}

#elif defined(__APPLE__) /* macOS */

/* The heap is address space that was reserved at once and is made usable as it grows. */
static uint32_t g_usable;

static int plat_start(void) {
    uintptr_t size = (uintptr_t)MAX_BLOCKS << BLOCK_SHIFT;
    void *p = mmap(0, size + BLOCK_SIZE, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return 0;
    g_lo = ((uintptr_t)p + BLOCK_SIZE - 1) & ~(BLOCK_SIZE - 1);
    g_max = MAX_BLOCKS;
    g_tail = mmap(0, MAX_BLOCKS * sizeof(uint16_t), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1,
                  0);
    return g_tail != MAP_FAILED;
}

static int plat_grow(uint32_t n) {
    if (g_blocks + n <= g_usable) return 1;
    uint32_t want = g_blocks + n - g_usable;
    want = (want + 127) & ~(uint32_t)127; /* whole MiB: the usable part ends on a page boundary (16 KiB pages) */
    if (g_usable + want > g_max) want = g_max - g_usable;
    if (g_blocks + n > g_usable + want) return 0;
    if (mprotect((void *)(g_lo + ((uintptr_t)g_usable << BLOCK_SHIFT)), (size_t)want << BLOCK_SHIFT,
                 PROT_READ | PROT_WRITE) != 0)
        return 0;
    g_usable += want;
    return 1;
}

static void scan_range(uintptr_t lo, uintptr_t hi);
static void scan_stack(uintptr_t lo, uintptr_t hi);

/* ---- the threads: stopped with Mach (thread_suspend), their registers read with thread_get_state ---- */

#define MAX_THREADS 4096

#if defined(__aarch64__)
typedef arm_thread_state64_t gstate;
#define STATE_FLAVOR ARM_THREAD_STATE64
#define STATE_COUNT ARM_THREAD_STATE64_COUNT
#define STATE_SP(s) ((uintptr_t)arm_thread_state64_get_sp(s))
#define RED_ZONE 0
#else
typedef x86_thread_state64_t gstate;
#define STATE_FLAVOR x86_THREAD_STATE64
#define STATE_COUNT x86_THREAD_STATE64_COUNT
#define STATE_SP(s) ((uintptr_t)(s).__rsp)
#define RED_ZONE 128 /* the 128 bytes below the stack pointer that a leaf function uses */
#endif

typedef struct {
    int active;
    mach_port_t port;
    uintptr_t lo, hi;
    uintptr_t sp;
    int stopped;
    tcache *tc;
    gstate st; /* its registers while it is stopped */
} gthread;

static gthread g_threads[MAX_THREADS];
static int g_nthreads;
static _Thread_local int tl_slot = -1;
static volatile int g_lockv;   /* the allocator and the collector */
static volatile int g_tlockv;  /* the thread table */

static void tlock(void) {
    while (__atomic_exchange_n(&g_tlockv, 1, __ATOMIC_ACQUIRE)) sched_yield();
}
static void tunlock(void) { __atomic_store_n(&g_tlockv, 0, __ATOMIC_RELEASE); }

static int register_self(void) {
    if (tl_slot >= 0) return 1;
    pthread_t me = pthread_self();
    uintptr_t hi = (uintptr_t)pthread_get_stackaddr_np(me);
    uintptr_t lo = hi - pthread_get_stacksize_np(me);
    tlock();
    int s = 0;
    while (s < MAX_THREADS && g_threads[s].active) s++;
    if (s == MAX_THREADS) {
        tunlock();
        return 0;
    }
    g_threads[s].active = 1;
    g_threads[s].port = pthread_mach_thread_np(me);
    g_threads[s].lo = lo;
    g_threads[s].hi = hi;
    g_threads[s].tc = &tl_cache;
    g_threads[s].stopped = 0;
    if (s >= g_nthreads) g_nthreads = s + 1;
    tl_slot = s;
    if (g_nthreads > 1 || s > 0) g_multi = 1;
    tunlock();
    return 1;
}

int zevic_gc_thread_attach(void) {
    if (!g_started) zevic_gc_init();
    if (tl_slot >= 0) return 0; /* already known */
    return register_self();
}

void zevic_gc_thread_detach(void) {
    if (tl_slot < 0) return;
    tc_flush();
    tlock();
    g_threads[tl_slot].active = 0;
    while (g_nthreads > 0 && !g_threads[g_nthreads - 1].active) g_nthreads--;
    tl_slot = -1;
    tunlock();
}

/* Stop the other threads. The thread table stays locked until the world is started again. */
static void stop_world(void) {
    tlock();
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        t->stopped = 0;
        if (!t->active || i == tl_slot) continue;
        if (thread_suspend(t->port) != KERN_SUCCESS) continue;
        mach_msg_type_number_t count = STATE_COUNT;
        if (thread_get_state(t->port, STATE_FLAVOR, (thread_state_t)&t->st, &count) != KERN_SUCCESS) {
            thread_resume(t->port);
            continue;
        }
        t->sp = STATE_SP(t->st);
        t->stopped = 1;
    }
}

static void start_world(void) {
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        if (t->stopped) {
            thread_resume(t->port);
            t->stopped = 0;
            zero(&t->st, sizeof t->st); /* the old registers must not keep anything alive */
        }
    }
    tunlock();
}

static uintptr_t g_self_sp;

static void plat_roots(void) {
    /* static data: the __DATA segments of the program (the slide is what ASLR added) */
    const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(0);
    intptr_t slide = _dyld_get_image_vmaddr_slide(0);
    const struct load_command *lc = (const struct load_command *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        if (lc->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
            if (sg->segname[0] == '_' && sg->segname[1] == '_' && sg->segname[2] == 'D' && sg->segname[3] == 'A' &&
                sg->segname[4] == 'T' && sg->segname[5] == 'A' && sg->segname[6] == 0 && (sg->initprot & VM_PROT_WRITE)) {
                uintptr_t lo = (uintptr_t)(sg->vmaddr + slide);
                scan_range(lo, lo + (uintptr_t)sg->vmsize);
            }
        }
        lc = (const struct load_command *)((const char *)lc + lc->cmdsize);
    }
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        if (!t->active) continue;
        uintptr_t lo = i == tl_slot ? g_self_sp : t->sp;
        if (lo > t->lo + RED_ZONE && i != tl_slot) lo -= RED_ZONE;
        if (lo < t->lo || lo > t->hi) lo = t->lo;
        scan_stack(lo & ~(uintptr_t)(sizeof(void *) - 1), t->hi);
        if (t->stopped) scan_stack((uintptr_t)&t->st, (uintptr_t)&t->st + sizeof t->st);
    }
}

#else /* Windows */

/* The heap is address space that was reserved at once and is committed as it grows. */
static uint32_t g_usable; /* blocks that are committed */

static int plat_start(void) {
    uintptr_t size = (uintptr_t)MAX_BLOCKS << BLOCK_SHIFT;
    void *p = VirtualAlloc(0, size + BLOCK_SIZE, MEM_RESERVE, PAGE_NOACCESS);
    if (!p) return 0;
    g_lo = ((uintptr_t)p + BLOCK_SIZE - 1) & ~(BLOCK_SIZE - 1);
    g_max = MAX_BLOCKS;
    g_tail = VirtualAlloc(0, MAX_BLOCKS * sizeof(uint16_t), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return g_tail != 0;
}

static int plat_grow(uint32_t n) {
    if (g_blocks + n <= g_usable) return 1;
    uint32_t want = g_blocks + n - g_usable;
    want = (want + 127) & ~(uint32_t)127; /* whole MiB: the usable part ends on a page boundary (16 KiB pages) */
    if (g_usable + want > g_max) want = g_max - g_usable;
    if (g_blocks + n > g_usable + want) return 0;
    if (!VirtualAlloc((void *)(g_lo + ((uintptr_t)g_usable << BLOCK_SHIFT)), (size_t)want << BLOCK_SHIFT, MEM_COMMIT,
                      PAGE_READWRITE))
        return 0;
    g_usable += want;
    return 1;
}

static void scan_range(uintptr_t lo, uintptr_t hi);
static void scan_stack(uintptr_t lo, uintptr_t hi);

/* ---- the threads ---- */

#define MAX_THREADS 256

typedef struct {
    int active;
    HANDLE h; /* a handle of its own to the thread, for SuspendThread */
    uintptr_t lo, hi;
    uintptr_t sp; /* where a stopped thread was */
    int stopped;
    tcache *tc;
    CONTEXT ctx; /* its registers while it is stopped */
} gthread;

static gthread g_threads[MAX_THREADS];
static int g_nthreads;
static _Thread_local int tl_slot = -1;
static SRWLOCK g_lock = SRWLOCK_INIT;  /* the allocator and the collector */
static SRWLOCK g_tlock = SRWLOCK_INIT; /* the thread table */

static int register_self(void) {
    if (tl_slot >= 0) return 1;
    HANDLE h = 0;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h, 0, FALSE,
                         DUPLICATE_SAME_ACCESS))
        return 0;
    ULONG_PTR lo, hi;
    GetCurrentThreadStackLimits(&lo, &hi);
    AcquireSRWLockExclusive(&g_tlock);
    int s = 0;
    while (s < MAX_THREADS && g_threads[s].active) s++;
    if (s == MAX_THREADS) {
        ReleaseSRWLockExclusive(&g_tlock);
        CloseHandle(h);
        return 0;
    }
    g_threads[s].active = 1;
    g_threads[s].h = h;
    g_threads[s].lo = lo;
    g_threads[s].hi = hi;
    g_threads[s].tc = &tl_cache;
    g_threads[s].stopped = 0;
    if (s >= g_nthreads) g_nthreads = s + 1;
    tl_slot = s;
    if (g_nthreads > 1 || s > 0) g_multi = 1;
    ReleaseSRWLockExclusive(&g_tlock);
    return 1;
}

int zevic_gc_thread_attach(void) {
    if (!g_started) zevic_gc_init();
    if (tl_slot >= 0) return 0; /* already known */
    return register_self();
}

void zevic_gc_thread_detach(void) {
    if (tl_slot < 0) return;
    tc_flush();
    AcquireSRWLockExclusive(&g_tlock);
    CloseHandle(g_threads[tl_slot].h);
    g_threads[tl_slot].active = 0;
    while (g_nthreads > 0 && !g_threads[g_nthreads - 1].active) g_nthreads--;
    tl_slot = -1;
    ReleaseSRWLockExclusive(&g_tlock);
}

/* Stop the other threads. The thread table stays locked until the world is started again. */
static void stop_world(void) {
    AcquireSRWLockExclusive(&g_tlock);
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        t->stopped = 0;
        if (!t->active || i == tl_slot) continue;
        if (SuspendThread(t->h) == (DWORD)-1) continue;
        memset(&t->ctx, 0, sizeof t->ctx);
        t->ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER; /* GetThreadContext also waits for the stop to be complete */
        if (!GetThreadContext(t->h, &t->ctx)) {
            ResumeThread(t->h);
            continue;
        }
#if defined(__aarch64__) || defined(_M_ARM64)
        t->sp = (uintptr_t)t->ctx.Sp;
#elif defined(__x86_64__) || defined(_M_X64)
        t->sp = (uintptr_t)t->ctx.Rsp;
#else
        t->sp = (uintptr_t)t->ctx.Esp;
#endif
        t->stopped = 1;
    }
}

static void start_world(void) {
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        if (t->stopped) {
            ResumeThread(t->h);
            t->stopped = 0;
            memset(&t->ctx, 0, sizeof t->ctx); /* the old registers must not keep anything alive */
        }
    }
    ReleaseSRWLockExclusive(&g_tlock);
}

static uintptr_t g_self_sp;

static void plat_roots(void) {
    /* static data: the sections of the program that can be written and are not code */
    char *m = (char *)GetModuleHandleW(0);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(m + ((IMAGE_DOS_HEADER *)m)->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if ((sh[i].Characteristics & IMAGE_SCN_MEM_WRITE) && !(sh[i].Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
            uintptr_t lo = (uintptr_t)(m + sh[i].VirtualAddress);
            scan_range(lo, lo + sh[i].Misc.VirtualSize);
        }
    }
    /* the stacks and registers: this thread from its registers (see collect_now), the others from where they stopped */
    for (int i = 0; i < g_nthreads; i++) {
        gthread *t = &g_threads[i];
        if (!t->active) continue;
        uintptr_t lo = i == tl_slot ? g_self_sp : t->sp;
        if (lo < t->lo || lo > t->hi) lo = t->lo;
        scan_stack(lo & ~(uintptr_t)(sizeof(void *) - 1), t->hi);
        if (t->stopped) scan_stack((uintptr_t)&t->ctx, (uintptr_t)&t->ctx + sizeof t->ctx);
    }
}

#endif

/* ---- blocks ---- */

static int grow(uint32_t n) {
    if (!g_started) return 0;
    if (g_blocks + n > g_max || !plat_grow(n)) return 0;
    for (uint32_t i = 0; i < n; i++) {
        block *b = blk(g_blocks + i);
        zero(b, sizeof *b);
        b->kind = K_FREE;
    }
    g_blocks += n;
    return 1;
}

/* A run of n free blocks, or n blocks added at the end. Returns the first block number + 1; 0 for none. */
static uint32_t take_blocks(uint32_t n) {
    uint32_t run = 0;
    for (uint32_t i = g_free_hint; i < g_blocks; i++) {
        if (!is_tail(i) && blk(i)->kind == K_FREE) {
            if (++run == n) return i + 2 - n;
        } else {
            run = 0;
            if (i == g_free_hint) g_free_hint = i + 1;
        }
    }
    /* a run at the end may continue into the blocks that we add */
    uint32_t tail = 0;
    while (tail < n && tail < g_blocks && !is_tail(g_blocks - 1 - tail) && blk(g_blocks - 1 - tail)->kind == K_FREE) tail++;
    uint32_t first = g_blocks - tail;
    if (!grow(n - tail)) return 0;
    return first + 1;
}

static uint8_t g_class_tab[LARGE_LIMIT / 16 + 1]; /* the class of a size: [(n + 15) / 16] */

static void init_class_tab(void) {
    for (uintptr_t i = 0; i <= LARGE_LIMIT / 16; i++) {
        int c = 0;
        while (g_classes[c] < i * 16) c++;
        g_class_tab[i] = (uint8_t)c;
    }
}

static inline int class_of(uintptr_t n) { return g_class_tab[(n + 15) >> 4]; }

static void init_small(uint32_t i, int c, int atomic) {
    block *b = blk(i);
    zero(b, sizeof *b);
    b->kind = K_SMALL;
    b->cell = g_classes[c];
    b->inv = (uint32_t)((((uint64_t)1 << 32) + g_classes[c] - 1) / g_classes[c]);
    b->ncells = (uint32_t)((BLOCK_SIZE - FIRST_CELL) / g_classes[c]);
    b->atomic = (uint32_t)atomic;
}

static inline int bit(const uint8_t *v, uint32_t i) { return (v[i >> 3] >> (i & 7)) & 1; }
static inline void clear_bit(uint8_t *v, uint32_t i) { v[i >> 3] &= (uint8_t)~(1u << (i & 7)); }
static inline void set_bit(uint8_t *v, uint32_t i) { v[i >> 3] |= (uint8_t)(1u << (i & 7)); }
static inline void clr_bit(uint8_t *v, uint32_t i) { v[i >> 3] &= (uint8_t)~(1u << (i & 7)); }

static void collect_now(void);

/* For each class, the free cells of the 64 that were looked at last (a cursor): they are marked allocated when the word
   is taken, so that a cell costs a bit scan and a clear; flush_cursors gives back the ones not handed out. */
static struct {
    block *b;
    uintptr_t cells; /* the address of the first cell of the block */
    uint64_t fm;     /* the free cells of the word that are still to be handed out */
    uint32_t base;   /* the number of the first cell of the word */
} g_cur[2][NCLASSES];

static void flush_cursors(void) {
    for (int a = 0; a < 2; a++)
        for (int c = 0; c < NCLASSES; c++) {
            if (!g_cur[a][c].fm) continue;
            block *b = g_cur[a][c].b;
            uint64_t w;
            __builtin_memcpy(&w, b->alloc + ((g_cur[a][c].base >> 6) << 3), 8);
            w &= ~g_cur[a][c].fm;
            __builtin_memcpy(b->alloc + ((g_cur[a][c].base >> 6) << 3), &w, 8);
            b->nused -= (uint32_t)__builtin_popcountll(g_cur[a][c].fm);
            b->hint = g_cur[a][c].base; /* the cells are free again */
            g_cur[a][c].fm = 0;
        }
}

/* The next free cell of a class (not zeroed); 0 when there is no memory. */
static void *claim_one(int c, int atomic, int root) {
    if (!root && g_cur[atomic][c].fm) {
        uint64_t f = g_cur[atomic][c].fm;
        g_cur[atomic][c].fm = f & (f - 1);
        return (void *)(g_cur[atomic][c].cells + (uintptr_t)(g_cur[atomic][c].base + (uint32_t)__builtin_ctzll(f)) * g_cur[atomic][c].b->cell);
    }
    uint32_t *head = &g_partial[atomic][c];
    for (;;) {
        if (*head == 0) {
            uint32_t f = take_blocks(1);
            if (!f) return 0;
            init_small(f - 1, c, atomic);
            *head = f;
        }
        block *b = blk(*head - 1);
        uint32_t i = b->hint;
        while (i < b->ncells) { /* the next free cell, 64 cells at a time */
            uint64_t w;
            __builtin_memcpy(&w, b->alloc + ((i >> 6) << 3), 8);
            uint64_t f = ~w >> (i & 63);
            if (f) {
                i += (uint32_t)__builtin_ctzll(f);
                break;
            }
            i = ((i >> 6) + 1) << 6;
        }
        if (i >= b->ncells) { /* full: the next block */
            *head = b->next;
            b->next = 0;
            continue;
        }
        if (root) {
            set_bit(b->alloc, i);
            set_bit(b->root, i);
            b->nused++;
            b->hint = i + 1;
            return (void *)(cells_of(*head - 1) + (uintptr_t)i * b->cell);
        }
        uint32_t wi = i >> 6;
        uint64_t w;
        __builtin_memcpy(&w, b->alloc + (wi << 3), 8);
        uint64_t fm = ~w & (~(uint64_t)0 << (i & 63));
        if ((wi << 6) + 64 > b->ncells) fm &= ((uint64_t)1 << (b->ncells - (wi << 6))) - 1;
        w |= fm;
        __builtin_memcpy(b->alloc + (wi << 3), &w, 8);
        b->nused += (uint32_t)__builtin_popcountll(fm);
        b->hint = (wi + 1) << 6;
        g_cur[atomic][c].b = b;
        g_cur[atomic][c].cells = cells_of(*head - 1);
        g_cur[atomic][c].base = wi << 6;
        g_cur[atomic][c].fm = fm;
        return claim_one(c, atomic, 0);
    }
}

static inline void zero_cell(void *p, uintptr_t cell) {
    if (cell <= 128) { /* a few words: no call */
        uint64_t *w = p;
        for (uint32_t k = 0; k < cell / 8; k++) w[k] = 0;
    } else {
        zero(p, cell);
    }
}

static void *alloc_small(uintptr_t n, int atomic, int root) {
    int c = class_of(n);
    void *p = claim_one(c, atomic, root);
    if (p && !atomic) zero_cell(p, g_classes[c]);
    return p;
}

static void *alloc_large(uintptr_t n, int atomic, int root) {
    if (n > (uintptr_t)65000 * BLOCK_SIZE) return 0;
    uint32_t nb = (uint32_t)((n + FIRST_CELL + BLOCK_SIZE - 1) >> BLOCK_SHIFT);
    uint32_t f = take_blocks(nb);
    if (!f) return 0;
    block *h = blk(f - 1);
    zero(h, sizeof *h);
    h->kind = K_LARGE;
    h->cell = (uint32_t)n;
    h->nblocks = nb;
    h->atomic = (uint32_t)atomic;
    if (root) set_bit(h->root, 0);
    for (uint32_t k = 1; k < nb; k++) g_tail[f - 1 + k] = (uint16_t)k;
    void *p = (void *)cells_of(f - 1);
    if (!atomic) zero(p, n);
    return p;
}

#ifdef ZEVIC_GC_NATIVE
#ifdef _WIN32
#define LOCK() AcquireSRWLockExclusive(&g_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&g_lock)
#else
/* a spin lock: a mutex costs much more than the allocation it protects, and the lock is held for a few instructions
   (or for a collection, which stops the other threads, whether they spin here or not) */
#define LOCK() \
    while (__atomic_exchange_n(&g_lockv, 1, __ATOMIC_ACQUIRE)) sched_yield()
#define UNLOCK() __atomic_store_n(&g_lockv, 0, __ATOMIC_RELEASE)
#endif
#else
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#endif


#ifdef ZEVIC_GC_NATIVE
/* ---- the cache of a thread ----
 * A thread takes a few free cells of a class at once (under the lock) and hands them out without it. The cells are
 * allocated as far as the collector can see, and the collector marks every cell that is in a cache, so a cell that a
 * thread is about to hand out is never found free; a cell that it has just taken out of the cache is in a register or
 * on its stack, where the collector finds it. A thread that ends gives its cells back. */
static void tc_refill(int atomic, int c) { /* the lock is held */
    tcache *tc = &tl_cache;
    if (g_threshold && !g_collecting && g_allocated >= g_threshold) collect_now();
    int k = 0;
    while (k < TC_BATCH) {
        void *p = claim_one(c, atomic, 0);
        if (!p) break;
        tc->slot[atomic][c][k++] = p;
    }
    tc->n[atomic][c] = (uint8_t)k;
    g_allocated += (uintptr_t)k * g_classes[c];
}

static void tc_flush(void) { /* a thread ends: its cells are free again */
    if (!g_started) return;
    tcache *tc = &tl_cache;
    LOCK();
    for (int a = 0; a < 2; a++)
        for (int c = 0; c < NCLASSES; c++)
            while (tc->n[a][c] > 0) {
                uintptr_t w = (uintptr_t)tc->slot[a][c][--tc->n[a][c]];
                uint32_t i = (uint32_t)((w - g_lo) >> BLOCK_SHIFT);
                i -= g_tail[i];
                block *b = blk(i);
                uint32_t cell = (uint32_t)(((uint64_t)(w - (g_lo + ((uintptr_t)i << BLOCK_SHIFT)) - FIRST_CELL) * b->inv) >> 32);
                clear_bit(b->alloc, cell);
                if (b->nused) b->nused--;
                if (cell < b->hint) b->hint = cell;
            }
    UNLOCK();
}

static inline void *tc_alloc(uintptr_t n, int atomic) { /* n is small; the thread is known to the collector */
    int c = class_of(n);
    tcache *tc = &tl_cache;
    if (tc->n[atomic][c] == 0) {
        LOCK();
        tc_refill(atomic, c);
        UNLOCK();
        if (tc->n[atomic][c] == 0) return 0;
    }
    void *p = tc->slot[atomic][c][--tc->n[atomic][c]];
    if (!atomic) zero_cell(p, g_classes[c]);
    return p;
}

/* The collector, with the world stopped: every cell in a cache stays allocated (its contents are not scanned). */
static void mark_caches(void) {
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].active || !g_threads[i].tc) continue;
        tcache *tc = g_threads[i].tc;
        for (int a = 0; a < 2; a++)
            for (int c = 0; c < NCLASSES; c++)
                for (int k = 0; k < tc->n[a][c]; k++) {
                    uintptr_t w = (uintptr_t)tc->slot[a][c][k];
                    uint32_t bi = (uint32_t)((w - g_lo) >> BLOCK_SHIFT);
                    block *b = blk(bi);
                    uint32_t cell = (uint32_t)(((uint64_t)(w - (g_lo + ((uintptr_t)bi << BLOCK_SHIFT)) - FIRST_CELL) * b->inv) >> 32);
                    set_bit(b->mark, cell);
                }
    }
}
#endif

static void *allocate_locked(uintptr_t n, int atomic, int root) {
    if (n == 0) n = 1;
    if (!g_started) zevic_gc_init();
    if (!g_started) return 0;
    if (g_threshold && !g_collecting && g_allocated >= g_threshold) collect_now();
    void *p = n <= LARGE_LIMIT ? alloc_small(n, atomic, root) : alloc_large(n, atomic, root);
#ifdef ZEVIC_GC_NATIVE
    if (!p && !g_collecting) { /* out of memory: a collection may give some back */
        collect_now();
        p = n <= LARGE_LIMIT ? alloc_small(n, atomic, root) : alloc_large(n, atomic, root);
    }
#endif
    if (p) g_allocated += n <= LARGE_LIMIT ? g_classes[class_of(n)] : n; /* what it takes: the size of the cell */
#ifdef ZEVIC_GC_NATIVE
    else {
        size_t bl, fr, by;
        zevic_gc_stats(&bl, &fr, &by);
        fprintf(stderr, "gc: no memory for %zu bytes (heap %zu blocks, %zu free, %zu bytes in use, usable %u)\n", (size_t)n, bl, fr, by, g_usable);
    }
#endif
    return p;
}

static void *allocate(uintptr_t n, int atomic, int root) {
#ifdef ZEVIC_GC_NATIVE
    if (g_multi && !root && tl_slot >= 0 && n >= 1 && n <= LARGE_LIMIT) {
        void *p = tc_alloc(n, atomic);
        if (p) return p;
    }
#endif
    LOCK();
    void *p = allocate_locked(n, atomic, root);
    UNLOCK();
    return p;
}

/* ---- marking ---- */

static void push(worker *k, uintptr_t p, uintptr_t n) {
    if (k->sp == MARK_STACK) {
        g_overflow = 1; /* the object stays marked; mark_overflow will scan it */
        return;
    }
    k->st[k->sp].p = p;
    k->st[k->sp].n = n;
    k->sp++;
}

/* Set a mark bit; 1 if it was clear. With several marking threads, the test and the set are one atomic step. */
static inline int mark_new(uint8_t *v, uint32_t i) {
    uint8_t m = (uint8_t)(1u << (i & 7));
    if (g_par) return !(__atomic_fetch_or(&v[i >> 3], m, __ATOMIC_RELAXED) & m);
    if (v[i >> 3] & m) return 0;
    v[i >> 3] |= m;
    return 1;
}

/* A word that may point into an object: mark the object. */
static void mark_word(worker *k, uintptr_t w) {
    if (w < g_lo || w >= g_lo + ((uintptr_t)g_blocks << BLOCK_SHIFT)) return;
    uint32_t i = (uint32_t)((w - g_lo) >> BLOCK_SHIFT);
    i -= g_tail[i];
    block *b = blk(i);
    if (b->kind == K_SMALL) {
        uintptr_t off = w - (g_lo + ((uintptr_t)i << BLOCK_SHIFT));
        if (off < FIRST_CELL) return;
        uint32_t c = (uint32_t)(((uint64_t)(off - FIRST_CELL) * b->inv) >> 32); /* exact: the offset is under 8192 */
        if (c >= b->ncells || !bit(b->alloc, c) || !mark_new(b->mark, c)) return;
        if (!b->atomic) push(k, cells_of(i) + (uintptr_t)c * b->cell, b->cell);
    } else if (b->kind == K_LARGE) {
        if (w < cells_of(i) || !mark_new(b->mark, 0)) return;
        if (!b->atomic) push(k, cells_of(i), b->cell);
    }
}

static void scan_range_k(worker *k, uintptr_t lo, uintptr_t hi) {
    lo = (lo + sizeof(void *) - 1) & ~(uintptr_t)(sizeof(void *) - 1);
    for (; lo + sizeof(void *) <= hi; lo += sizeof(void *)) mark_word(k, *(const uintptr_t *)lo);
}

static void scan_range(uintptr_t lo, uintptr_t hi) { scan_range_k(&g_mainw, lo, hi); }

/* The stacks and the registers: a pointer just after the end of an object (a slice, or a loop that has come to the end
   of an array) is also a pointer to the object, so the byte before the word is looked up too. Objects have no extra
   byte for that. A pointer like this inside an object does not keep the one before it alive: an empty slice at the end
   of an array has nothing to read. */
static void scan_stack(uintptr_t lo, uintptr_t hi) {
    lo = (lo + sizeof(void *) - 1) & ~(uintptr_t)(sizeof(void *) - 1);
    for (; lo + sizeof(void *) <= hi; lo += sizeof(void *)) {
        uintptr_t w = *(const uintptr_t *)lo;
        mark_word(&g_mainw, w);
        if (w) mark_word(&g_mainw, w - 1);
    }
}

/* The objects that are to be scanned wait in a small queue after their lines have been asked for, so that they are
   in the cache when it is their turn (a stack alone gives back the object that was pushed a moment ago). */
#define PQ 8

static void drain_k(worker *k) {
    mentry q[PQ];
    int qh = 0, qn = 0;
    for (;;) {
        while (qn < PQ && k->sp > 0) {
            k->sp--;
            q[(qh + qn) & (PQ - 1)] = k->st[k->sp];
            __builtin_prefetch((const void *)q[(qh + qn) & (PQ - 1)].p);
            qn++;
        }
        if (qn == 0) break;
        mentry e = q[qh];
        qh = (qh + 1) & (PQ - 1);
        qn--;
        scan_range_k(k, e.p, e.p + e.n);
    }
}

/* While the roots are found, the objects are scanned at once, unless the threads will do it together afterwards. */
static void drain(void) {
    if (!g_par || g_mainw.sp > MARK_STACK / 2) drain_k(&g_mainw);
}

/* The mark stack was full: scan every marked object that holds pointers again, until nothing is lost. */
static void mark_overflow(void) {
    while (g_overflow) {
        g_overflow = 0;
        for (uint32_t i = 0; i < g_blocks; i++) {
            if (is_tail(i)) continue;
            block *b = blk(i);
            if (b->kind == K_SMALL && !b->atomic) {
                for (uint32_t c = 0; c < b->ncells; c++)
                    if (bit(b->mark, c)) {
                        uintptr_t p = cells_of(i) + (uintptr_t)c * b->cell;
                        scan_range(p, p + b->cell);
                        drain_k(&g_mainw);
                    }
            } else if (b->kind == K_LARGE && !b->atomic && bit(b->mark, 0)) {
                scan_range(cells_of(i), cells_of(i) + b->cell);
                drain_k(&g_mainw);
            }
        }
    }
}

static void mark_roots(void) {
    for (uint32_t i = 0; i < g_blocks; i++) {
        if (is_tail(i)) continue;
        block *b = blk(i);
        if (b->kind == K_SMALL) {
            for (uint32_t c = 0; c < b->ncells; c += 8) {
                if (!b->root[c >> 3]) continue;
                for (uint32_t k = c; k < c + 8 && k < b->ncells; k++)
                    if (bit(b->root, k) && bit(b->alloc, k) && !bit(b->mark, k)) {
                        set_bit(b->mark, k);
                        if (!b->atomic) push(&g_mainw, cells_of(i) + (uintptr_t)k * b->cell, b->cell);
                    }
            }
        } else if (b->kind == K_LARGE && bit(b->root, 0) && !bit(b->mark, 0)) {
            set_bit(b->mark, 0);
            if (!b->atomic) push(&g_mainw, cells_of(i), b->cell);
        }
        drain();
    }
    for (int r = 0; r < g_nranges; r++) {
        scan_range(g_ranges[r].lo, g_ranges[r].hi);
        drain();
    }
    plat_roots();
    drain();
}


/* ---- marking by several threads ---- */

/* When a lot is alive, the threads that collect and some helpers (made for this collection, before the others are
 * stopped: a thread cannot be made while one of the stopped threads may hold a lock of the C library) take the
 * objects that are to be scanned from each other: a worker that has many gives some away, and one that has none
 * takes from the shared stack. The marking is over when every worker waits and nothing is shared. */
#ifdef ZEVIC_GC_NATIVE
#define MAX_HELPERS 3
#define SHARED_MAX 8192
#define PAR_LIVE ((size_t)24 << 20) /* the helpers start when at least this much was alive at the last collection */

static mentry g_shared[SHARED_MAX];
static volatile int g_shared_n, g_idle, g_nworkers, g_phase;
static volatile int g_qlock;
static worker *g_helpw[MAX_HELPERS];
static size_t g_live; /* the bytes that were alive after the last collection */

#ifdef _WIN32
#define YIELD() SwitchToThread()
#else
#define YIELD() sched_yield()
#endif

static void qlock(void) {
    while (__atomic_exchange_n(&g_qlock, 1, __ATOMIC_ACQUIRE)) YIELD();
}
static void qunlock(void) { __atomic_store_n(&g_qlock, 0, __ATOMIC_RELEASE); }

static void drain_sharing(worker *k) {
    mentry q[PQ];
    int qh = 0, qn = 0;
    for (;;) {
        while (qn < PQ && k->sp > 0) {
            k->sp--;
            q[(qh + qn) & (PQ - 1)] = k->st[k->sp];
            __builtin_prefetch((const void *)q[(qh + qn) & (PQ - 1)].p);
            qn++;
        }
        if (qn == 0) break;
        mentry e = q[qh];
        qh = (qh + 1) & (PQ - 1);
        qn--;
        scan_range_k(k, e.p, e.p + e.n);
        if (k->sp >= 4 && g_shared_n < 8 * g_nworkers) { /* keep the shared stack stocked: give the oldest (the biggest) */
            int d = k->sp / 2 < 16 ? k->sp / 2 : 16;
            qlock();
            for (int j = 0; j < d && g_shared_n < SHARED_MAX; j++) g_shared[g_shared_n++] = k->st[j];
            for (int j = d; j < k->sp; j++) k->st[j - d] = k->st[j];
            k->sp -= d;
            qunlock();
        }
    }
}

static int take_shared(worker *k) { /* the lock is held */
    int t = g_shared_n < 4 ? g_shared_n : 4;
    for (int j = 0; j < t; j++) k->st[k->sp++] = g_shared[--g_shared_n];
    return t;
}

static void worker_run(worker *k) {
    for (;;) {
        drain_sharing(k);
        qlock();
        if (g_shared_n > 0) {
            take_shared(k);
            qunlock();
            continue;
        }
        g_idle++;
        qunlock();
        for (;;) {
            if (g_shared_n > 0) {
                qlock();
                if (g_shared_n > 0) {
                    g_idle--;
                    take_shared(k);
                    qunlock();
                    break;
                }
                qunlock();
            }
            if (g_idle == g_nworkers) return;
            YIELD();
        }
    }
}

#ifdef _WIN32
static DWORD WINAPI helper_main(LPVOID arg) {
    while (!__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE)) YIELD(); /* acquire: g_par and the roots found so far are seen */
    if (g_phase == 1) worker_run((worker *)arg);
    return 0;
}
static HANDLE g_helpt[MAX_HELPERS];
static int ncpu(void) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
}
static worker *new_worker(void) {
    return VirtualAlloc(0, sizeof(worker), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}
static int spawn(int i) {
    g_helpt[i] = CreateThread(0, 0, helper_main, g_helpw[i], 0, 0);
    return g_helpt[i] != 0;
}
static void join(int i) {
    WaitForSingleObject(g_helpt[i], INFINITE);
    CloseHandle(g_helpt[i]);
}
#else
static void *helper_main(void *arg) {
    while (!__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE)) YIELD(); /* acquire: g_par and the roots found so far are seen */
    if (g_phase == 1) worker_run((worker *)arg);
    return 0;
}
static pthread_t g_helpt[MAX_HELPERS];
static int ncpu(void) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n < 1 ? 1 : (int)n;
}
static worker *new_worker(void) {
    void *p = mmap(0, sizeof(worker), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? 0 : p;
}
static int spawn(int i) { return pthread_create(&g_helpt[i], 0, helper_main, g_helpw[i]) == 0; }
static void join(int i) { pthread_join(g_helpt[i], 0); }
#endif

static int g_helpers = -1; /* how many helpers; -1: not decided */

/* ZEVIC_GC_MARKERS=n makes it n helpers whatever the size of the heap (for tests and measuring). Without it: on a
   machine with at least 4 processors, 3 helpers when a lot is alive; on fewer, none, because the helpers that wait
   for work take the processor from the thread that has it. */
static int decide_helpers(void) {
    const char *e = getenv("ZEVIC_GC_MARKERS");
    if (e && e[0] >= '0' && e[0] <= '3') return -(e[0] - '0') - 2; /* forced: below -1 */
    int c = ncpu();
    return c >= 4 ? MAX_HELPERS : 0;
}

/* Start the helpers; how many started. They wait for g_phase. */
static int start_helpers(void) {
    if (g_helpers == -1) g_helpers = decide_helpers();
    int want = g_helpers;
    if (want < -1) want = -want - 2; /* forced */
    else if (g_live < PAR_LIVE) want = 0;
    int n = 0;
    g_phase = 0;
    for (int i = 0; i < want; i++) {
        if (!g_helpw[i] && !(g_helpw[i] = new_worker())) break;
        g_helpw[i]->sp = 0;
        if (!spawn(i)) break;
        n++;
    }
    return n;
}

static size_t g_par_count; /* the collections that used helpers */
size_t zevic_gc_parallel_collections(void) { return g_par_count; }

static void mark_parallel(int nh) {
    g_par_count++;
    g_nworkers = nh + 1;
    g_idle = 0;
    g_shared_n = 0;
    __atomic_store_n(&g_phase, 1, __ATOMIC_SEQ_CST);
    worker_run(&g_mainw);
    for (int i = 0; i < nh; i++) join(i);
    g_phase = 0;
}
#endif

/* ---- sweeping ---- */

static void sweep(void) {
    for (int a = 0; a < 2; a++)
        for (int c = 0; c < NCLASSES; c++) g_partial[a][c] = 0;
    g_free_hint = 0;
    for (uint32_t i = 0; i < g_blocks; i++) {
        if (is_tail(i)) continue;
        block *b = blk(i);
        if (b->kind == K_SMALL) {
            uint32_t used = 0;
            for (uint32_t k = 0; k < (b->ncells + 7) / 8; k++) { /* what was not marked is free: byte by byte */
                b->alloc[k] &= b->mark[k];
                b->root[k] &= b->mark[k];
                used += (uint32_t)__builtin_popcount(b->alloc[k]);
            }
            for (uint32_t k = 0; k < MAX_CELLS / 8; k++) b->mark[k] = 0;
            b->nused = used;
            b->hint = 0;
            b->next = 0;
            if (used == 0) {
                b->kind = K_FREE;
            } else if (used < b->ncells) {
                int cls = class_of(b->cell);
                b->next = g_partial[b->atomic][cls];
                g_partial[b->atomic][cls] = i + 1;
            }
        } else if (b->kind == K_LARGE) {
            if (bit(b->mark, 0)) {
                clr_bit(b->mark, 0);
                i += b->nblocks - 1;
            } else {
                uint32_t nb = b->nblocks;
                for (uint32_t k = 0; k < nb; k++) { /* the tail blocks have the object's data where a header goes */
                    g_tail[i + k] = 0;
                    zero(blk(i + k), sizeof(block));
                }
                i += nb - 1;
            }
        }
    }
}


#ifdef ZEVIC_GC_NATIVE
/* How often to collect: after a collection the next one comes when g_factor times the live bytes have been allocated.
 * The factor is 1 at first; when the collections take little of the time (under 15 %) it goes down (to 1/4), so that
 * the heap is smaller, and when they take much (over 30 %) it goes up again (to 1). */
static double g_factor = 1.0;
static uint64_t g_last_end; /* when the last collection ended (ns) */

static uint64_t now_ns(void) {
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e9 / (double)f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
#endif
}

static void tune_factor(uint64_t start, uint64_t end) {
    if (g_last_end && start > g_last_end) {
        double gc = (double)(end - start), mut = (double)(start - g_last_end);
        double overhead = gc / (gc + mut);
        if (overhead > 0.30) {
            g_factor *= 1.25;
            if (g_factor > 1.0) g_factor = 1.0;
        } else if (overhead < 0.15) {
            g_factor *= 0.8;
            if (g_factor < 0.25) g_factor = 0.25;
        }
    }
    g_last_end = end;
}
#endif


#ifdef ZEVIC_GC_NATIVE
/* ---- giving memory back ----
 * After a collection, the free blocks that the next cycle will not need (it allocates g_threshold bytes) are given
 * back to the system, the highest ones first; g_rel remembers which have been, so that they are not given twice. */
static uint8_t g_rel[MAX_BLOCKS / 8];

static void release_pages(uintptr_t addr, size_t n) {
    /* only whole pages (a page may be bigger than a block: 16 KiB on an Apple processor); a system call rounds a
       range outwards, and that would take the memory of the blocks next to it */
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t ps = si.dwPageSize;
#else
    uintptr_t ps = (uintptr_t)sysconf(_SC_PAGESIZE);
#endif
    uintptr_t a = (addr + ps - 1) & ~(ps - 1), e = (addr + n) & ~(ps - 1);
    if (e <= a) return;
#ifdef _WIN32
    VirtualAlloc((void *)a, e - a, MEM_RESET, PAGE_READWRITE);
#elif defined(__APPLE__)
    madvise((void *)a, e - a, MADV_FREE);
#else
    madvise((void *)a, e - a, MADV_DONTNEED);
#endif
}

static void release_excess(void) {
    static int off = -1;
    if (off < 0) off = getenv("ZEVIC_GC_NO_RELEASE") != 0; /* for finding a fault */
    if (off) return;
    uint32_t freeb = 0, relb = 0;
    for (uint32_t i = 0; i < g_blocks; i++) {
        int fr = !is_tail(i) && blk(i)->kind == K_FREE;
        if (fr) {
            freeb++;
            if (bit(g_rel, i)) relb++;
        } else if (bit(g_rel, i)) {
            clr_bit(g_rel, i); /* in use again */
        }
    }
    uint32_t keep = (uint32_t)(g_threshold >> BLOCK_SHIFT) + 16;
    uint32_t fresh = freeb - relb;
    if (fresh <= keep) return;
    uint32_t excess = fresh - keep;
    uint32_t i = g_blocks;
    while (i > 0 && excess > 0) {
        i--;
        if (is_tail(i) || blk(i)->kind != K_FREE || bit(g_rel, i)) continue;
        uint32_t hi = i; /* the run of free blocks that ends here */
        while (i > 0 && !is_tail(i - 1) && blk(i - 1)->kind == K_FREE && !bit(g_rel, i - 1)) i--;
        uint32_t len = hi - i + 1;
        if (len < 16) continue; /* not worth a call */
        uint32_t n = len < excess ? len : excess;
        uint32_t from = hi + 1 - n;
        release_pages(g_lo + ((uintptr_t)from << BLOCK_SHIFT), (size_t)n << BLOCK_SHIFT);
        for (uint32_t k = from; k <= hi; k++) set_bit(g_rel, k);
        excess -= n;
    }
}
#endif

/* ZEVIC_GC_STATS=1 prints a summary on stderr when the program ends: collections, the time of the marking and of the sweeping, the peak */
#ifdef ZEVIC_GC_NATIVE
static int g_stats_on;
static unsigned long g_st_n, g_st_mark_ns, g_st_sweep_ns;
static void stats_print(void) {
    fprintf(stderr, "gc_own: %lu collections, mark %.1f ms, sweep %.1f ms\n", g_st_n, (double)g_st_mark_ns / 1e6,
            (double)g_st_sweep_ns / 1e6);
}
#endif

static void collect_core(void) {
    if (!g_started || g_collecting) return;
    g_collecting = 1;
    g_mainw.sp = 0;
    g_overflow = 0;
#ifdef ZEVIC_GC_NATIVE
    uint64_t t_start = now_ns();
    int nh = start_helpers();
    stop_world();
    mark_caches();
    g_par = nh > 0;
#endif
    flush_cursors();
    mark_roots();
#ifdef ZEVIC_GC_NATIVE
    if (nh > 0) mark_parallel(nh);
    g_par = 0;
#endif
    mark_overflow();
#ifdef ZEVIC_GC_NATIVE
    uint64_t t_marked = now_ns();
#endif
    /* the mark stack and the shared stack are in static data, which is a root: clear what is left in them */
    zero(g_mainw.st, sizeof g_mainw.st);
#ifdef ZEVIC_GC_NATIVE
    zero(g_shared, sizeof g_shared);
#endif
#ifdef ZEVIC_GC_NATIVE
    start_world();
#endif
    sweep();
    g_allocated = 0;
#ifdef ZEVIC_GC_NATIVE
    if (g_stats_on) {
        uint64_t t_end = now_ns();
        g_st_n++;
        g_st_mark_ns += t_marked - t_start;
        g_st_sweep_ns += t_end - t_marked;
    }
    tune_factor(t_start, now_ns());
    {
        /* the next collection comes when a part of what is alive (g_factor of it) has been allocated, at least 8 MiB */
        size_t live;
        zevic_gc_stats(0, 0, &live);
        g_live = live;
        /* at least 8 MiB for each thread that runs: more threads allocate faster, and each collection costs the same */
        int nt = 0;
        for (int i = 0; i < g_nthreads; i++) nt += g_threads[i].active;
        size_t min = ((size_t)8 << 20) * (size_t)(nt < 1 ? 1 : nt > 8 ? 8 : nt);
        size_t want = (size_t)((double)live * g_factor);
        g_threshold = want > min ? want : min;
        release_excess();
    }
#endif
    g_collecting = 0;
}

#ifdef ZEVIC_GC_NATIVE
/* The registers of this thread must be where the scan of its stack sees them: setjmp (the registers that a call
   keeps) and __builtin_unwind_init (all of them) put them in this frame, and the scan starts below it. */
static __attribute__((noinline)) void collect_now(void) {
    jmp_buf regs;
    volatile char here;
#ifndef ZEVIC_NO_UNWIND_INIT
    __builtin_unwind_init();
#endif
    setjmp(regs);
    g_self_sp = (uintptr_t)&here < (uintptr_t)&regs ? (uintptr_t)&here : (uintptr_t)&regs;
    collect_core();
    __asm__ volatile("" : : "r"(&regs) : "memory");
}
#else
static void collect_now(void) { collect_core(); }
#endif

/* ---- the interface ---- */

void zevic_gc_init(void) {
    if (g_started) return;
    if (!plat_start()) return;
    init_class_tab();
#ifdef ZEVIC_GC_NATIVE
#if !defined(_WIN32) && !defined(__APPLE__)
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = suspend_handler;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigfillset(&sa.sa_mask);
    if (sigaction(SIG_SUSPEND, &sa, 0) == 0) g_handler_set = 1;
#endif
    g_started = 1;
    register_self(); /* the thread that starts the collector: the main one */
    g_threshold = (size_t)8 << 20;
    if (getenv("ZEVIC_GC_STATS")) {
        g_stats_on = 1;
        atexit(stats_print);
    }
#else
    g_started = 1;
#endif
}

void *zevic_gc_alloc(size_t n) { return allocate(n, 0, 0); }
void *zevic_gc_alloc_atomic(size_t n) { return allocate(n, 1, 0); }
void *zevic_gc_alloc_root(size_t n) { return allocate(n, 0, 1); }

static void free_root_locked(void *p) {
    uintptr_t w = (uintptr_t)p;
    if (!g_started || w < g_lo || w >= g_lo + ((uintptr_t)g_blocks << BLOCK_SHIFT)) return;
    uint32_t i = (uint32_t)((w - g_lo) >> BLOCK_SHIFT);
    if (is_tail(i)) return;
    block *b = blk(i);
    if (b->kind == K_SMALL && w >= cells_of(i)) {
        uint32_t c = (uint32_t)((w - cells_of(i)) / b->cell);
        if (c < b->ncells) clr_bit(b->root, c);
    } else if (b->kind == K_LARGE && w == cells_of(i)) {
        clr_bit(b->root, 0);
    }
}

void zevic_gc_free_root(void *p) {
    LOCK();
    free_root_locked(p);
    UNLOCK();
}

#ifdef __wasm__
__attribute__((export_name("zevic_gc_collect")))
#endif
void zevic_gc_collect(void) {
    LOCK();
    collect_now();
    UNLOCK();
}

/* Collect by itself after this many bytes were allocated (0, the default: never; see the top of this file). */
void zevic_gc_set_threshold(size_t bytes) { g_threshold = bytes; }

/* More memory that holds pointers into the heap, besides the static data: [lo, hi). */
void zevic_gc_add_roots(void *lo, void *hi) {
    if (g_nranges < MAX_RANGES) {
        g_ranges[g_nranges].lo = (uintptr_t)lo;
        g_ranges[g_nranges].hi = (uintptr_t)hi;
        g_nranges++;
    }
}

void zevic_gc_remove_roots(void *lo) {
    for (int r = 0; r < g_nranges; r++)
        if (g_ranges[r].lo == (uintptr_t)lo) {
            g_ranges[r] = g_ranges[--g_nranges];
            return;
        }
}

/* The numbers behind a test or a tool: the blocks, the free ones, and the bytes of objects. */
void zevic_gc_stats(size_t *blocks, size_t *free_blocks, size_t *bytes) {
    size_t f = 0, by = 0;
    for (uint32_t i = 0; i < g_blocks; i++) {
        if (is_tail(i)) continue;
        block *b = blk(i);
        if (b->kind == K_FREE) f++;
        else if (b->kind == K_SMALL) by += (size_t)b->nused * b->cell;
        else if (b->kind == K_LARGE) by += b->cell;
    }
    if (blocks) *blocks = g_blocks;
    if (free_blocks) *free_blocks = f;
    if (bytes) *bytes = by;
}
