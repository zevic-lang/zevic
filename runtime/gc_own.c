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
 */
#include "zevic_gc.h"

#include <stdint.h>

#ifdef ZEVIC_GC_HOSTED
#include <string.h>
#include <sys/mman.h>
#endif

#define BLOCK_SHIFT 13
#define BLOCK_SIZE ((uintptr_t)1 << BLOCK_SHIFT)
#define LARGE_LIMIT 2048
#define MAX_BLOCKS 131072 /* a heap of 1 GiB at most */
#define MAX_CELLS 512
#define MAX_RANGES 16
#define MARK_STACK 4096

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

static struct {
    uintptr_t p, n;
} g_stack[MARK_STACK];
static int g_sp;
static int g_overflow;

static inline int is_tail(uint32_t i) { return g_tail[i] != 0; }
static inline block *blk(uint32_t i) { return (block *)(g_lo + ((uintptr_t)i << BLOCK_SHIFT)); }
static inline uintptr_t cells_of(uint32_t i) { return g_lo + ((uintptr_t)i << BLOCK_SHIFT) + FIRST_CELL; }

static void zero(void *p, uintptr_t n) {
    volatile unsigned char *b = p;
    for (uintptr_t i = 0; i < n; i++) b[i] = 0;
}

/* ---- the memory ---- */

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

#else /* WebAssembly */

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

static void plat_roots(void) {
    volatile char here;
    scan_range((uintptr_t)&__global_base, (uintptr_t)&__data_end); /* static data */
    scan_range((uintptr_t)&here & ~(uintptr_t)3, (uintptr_t)&__stack_high); /* the shadow stack in use */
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

static int class_of(uintptr_t n) {
    for (int c = 0; c < NCLASSES; c++)
        if (n <= g_classes[c]) return c;
    return -1;
}

static void init_small(uint32_t i, int c, int atomic) {
    block *b = blk(i);
    zero(b, sizeof *b);
    b->kind = K_SMALL;
    b->cell = g_classes[c];
    b->ncells = (uint32_t)((BLOCK_SIZE - FIRST_CELL) / g_classes[c]);
    b->atomic = (uint32_t)atomic;
}

static inline int bit(const uint8_t *v, uint32_t i) { return (v[i >> 3] >> (i & 7)) & 1; }
static inline void set_bit(uint8_t *v, uint32_t i) { v[i >> 3] |= (uint8_t)(1u << (i & 7)); }
static inline void clr_bit(uint8_t *v, uint32_t i) { v[i >> 3] &= (uint8_t)~(1u << (i & 7)); }

static void collect_now(void);

static void *alloc_small(uintptr_t n, int atomic, int root) {
    int c = class_of(n);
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
        while (i < b->ncells && bit(b->alloc, i)) i++;
        if (i >= b->ncells) { /* full: the next block */
            *head = b->next;
            b->next = 0;
            continue;
        }
        set_bit(b->alloc, i);
        if (root) set_bit(b->root, i);
        b->nused++;
        b->hint = i + 1;
        void *p = (void *)(cells_of(*head - 1) + (uintptr_t)i * b->cell);
        if (!atomic) zero(p, b->cell);
        return p;
    }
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

static void *allocate(uintptr_t n, int atomic, int root) {
    if (n == 0) n = 1;
    if (!g_started) zevic_gc_init();
    if (!g_started) return 0;
    if (g_threshold && !g_collecting && g_allocated >= g_threshold) collect_now();
    void *p = n <= LARGE_LIMIT ? alloc_small(n, atomic, root) : alloc_large(n, atomic, root);
    if (p) g_allocated += n;
    return p;
}

/* ---- marking ---- */

static void push(uintptr_t p, uintptr_t n) {
    if (g_sp == MARK_STACK) {
        g_overflow = 1; /* the object stays marked; mark_overflow will scan it */
        return;
    }
    g_stack[g_sp].p = p;
    g_stack[g_sp].n = n;
    g_sp++;
}

/* A word that may point into an object: mark the object. */
static void mark_word(uintptr_t w) {
    if (w < g_lo || w >= g_lo + ((uintptr_t)g_blocks << BLOCK_SHIFT)) return;
    uint32_t i = (uint32_t)((w - g_lo) >> BLOCK_SHIFT);
    i -= g_tail[i];
    block *b = blk(i);
    if (b->kind == K_SMALL) {
        uintptr_t off = w - (g_lo + ((uintptr_t)i << BLOCK_SHIFT));
        if (off < FIRST_CELL) return;
        uint32_t c = (uint32_t)((off - FIRST_CELL) / b->cell);
        if (c >= b->ncells || !bit(b->alloc, c) || bit(b->mark, c)) return;
        set_bit(b->mark, c);
        if (!b->atomic) push(cells_of(i) + (uintptr_t)c * b->cell, b->cell);
    } else if (b->kind == K_LARGE) {
        if (w < cells_of(i) || bit(b->mark, 0)) return;
        set_bit(b->mark, 0);
        if (!b->atomic) push(cells_of(i), b->cell);
    }
}

static void scan_range(uintptr_t lo, uintptr_t hi) {
    lo = (lo + sizeof(void *) - 1) & ~(uintptr_t)(sizeof(void *) - 1);
    for (; lo + sizeof(void *) <= hi; lo += sizeof(void *)) mark_word(*(const uintptr_t *)lo);
}

static void drain(void) {
    while (g_sp > 0) {
        g_sp--;
        scan_range(g_stack[g_sp].p, g_stack[g_sp].p + g_stack[g_sp].n);
    }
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
                        drain();
                    }
            } else if (b->kind == K_LARGE && !b->atomic && bit(b->mark, 0)) {
                scan_range(cells_of(i), cells_of(i) + b->cell);
                drain();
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
                        if (!b->atomic) push(cells_of(i) + (uintptr_t)k * b->cell, b->cell);
                    }
            }
        } else if (b->kind == K_LARGE && bit(b->root, 0) && !bit(b->mark, 0)) {
            set_bit(b->mark, 0);
            if (!b->atomic) push(cells_of(i), b->cell);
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
            for (uint32_t c = 0; c < b->ncells; c++) {
                if (!bit(b->alloc, c)) continue;
                if (bit(b->mark, c)) {
                    used++;
                } else {
                    clr_bit(b->alloc, c);
                    clr_bit(b->root, c);
                }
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

static void collect_now(void) {
    if (!g_started || g_collecting) return;
    g_collecting = 1;
    g_sp = 0;
    g_overflow = 0;
    mark_roots();
    mark_overflow();
    sweep();
    g_allocated = 0;
    g_collecting = 0;
}

/* ---- the interface ---- */

void zevic_gc_init(void) {
    if (g_started) return;
    if (!plat_start()) return;
    g_started = 1;
}

void *zevic_gc_alloc(size_t n) { return allocate(n, 0, 0); }
void *zevic_gc_alloc_atomic(size_t n) { return allocate(n, 1, 0); }
void *zevic_gc_alloc_root(size_t n) { return allocate(n, 0, 1); }

void zevic_gc_free_root(void *p) {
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

#ifdef __wasm__
__attribute__((export_name("zevic_gc_collect")))
#endif
void zevic_gc_collect(void) { collect_now(); }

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
