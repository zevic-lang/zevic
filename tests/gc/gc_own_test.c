/* The unit tests of runtime/gc_own.c on an ordinary machine (ZEVIC_GC_HOSTED).
 * cc -O1 -DZEVIC_GC_OWN -DZEVIC_GC_HOSTED -I runtime tests/gc/gc_own_test.c -o gc_own_test && ./gc_own_test */
#include "../../runtime/gc_own.c"

#include <stdio.h>
#include <stdlib.h>

static int failed;
#define CHECK(c, msg)                                                         \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg);              \
            failed++;                                                         \
        }                                                                     \
    } while (0)

static void *g_roots[200000]; /* registered as roots */

static size_t live_bytes(void) {
    size_t b;
    zevic_gc_stats(0, 0, &b);
    return b;
}

static void test_survive_and_free(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    for (int i = 0; i < 1000; i++) {
        unsigned char *p = zevic_gc_alloc(48);
        for (int k = 0; k < 48; k++) CHECK(p[k] == 0, "alloc is zeroed");
        for (int k = 0; k < 48; k++) p[k] = (unsigned char)(i + k);
        if (i % 2 == 0) g_roots[i / 2] = p;
    }
    zevic_gc_collect();
    CHECK(live_bytes() == base + 500 * 48, "only what the roots hold survives");
    for (int i = 0; i < 1000; i += 2) {
        unsigned char *p = g_roots[i / 2];
        for (int k = 0; k < 48; k++) CHECK(p[k] == (unsigned char)(i + k), "contents kept");
    }
    for (int i = 0; i < 500; i++) g_roots[i] = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "all freed once the roots are gone");
}

typedef struct node { struct node *next; long v; } node;

static void test_list(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    node *head = 0;
    for (long i = 0; i < 100000; i++) {
        node *n = zevic_gc_alloc(sizeof *n);
        n->next = head;
        n->v = i;
        head = n;
        g_roots[0] = head;
    }
    zevic_gc_collect();
    long count = 0;
    for (node *n = head; n; n = n->next) {
        CHECK(n->v == 99999 - count, "list intact");
        count++;
    }
    CHECK(count == 100000, "the whole list survives");
    g_roots[0] = 0;
    head = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "the list is freed");
}

static void test_wide(void) { /* more objects found at once than the mark stack holds */
    zevic_gc_collect();
    size_t base = live_bytes();
    void **arr = zevic_gc_alloc(sizeof(void *) * 100000);
    g_roots[1] = arr;
    for (int i = 0; i < 100000; i++) {
        long *o = zevic_gc_alloc(sizeof(long) * 2);
        o[0] = i;
        arr[i] = o;
    }
    zevic_gc_collect();
    for (int i = 0; i < 100000; i++) CHECK(((long *)arr[i])[0] == i, "wide: object kept");
    CHECK(live_bytes() >= base + 100000 * 16, "wide: objects counted");
    g_roots[1] = 0;
    arr = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "wide: all freed");
}

static void test_interior_and_atomic(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    char *a = zevic_gc_alloc(100);
    g_roots[2] = a + 57; /* a pointer into the middle keeps it */
    zevic_gc_collect();
    CHECK(live_bytes() == base + 112, "an interior pointer keeps an object");
    g_roots[2] = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "and then it is freed");

    void **holder = zevic_gc_alloc_atomic(sizeof(void *));
    void *target = zevic_gc_alloc(64);
    *holder = target;
    g_roots[3] = holder;
    target = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base + 16, "atomic memory is not scanned");
    g_roots[3] = 0;
    holder = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "atomic freed");
}

static void test_large(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    size_t blocks0, free0;
    zevic_gc_stats(&blocks0, &free0, 0);
    unsigned char *big = zevic_gc_alloc(1000000);
    for (size_t i = 0; i < 1000000; i++) { if (big[i] != 0) { CHECK(0, "large is zeroed"); break; } }
    for (size_t i = 0; i < 1000000; i++) big[i] = (unsigned char)i;
    g_roots[4] = big + 999999; /* a pointer to the last byte */
    zevic_gc_collect();
    CHECK(live_bytes() == base + 1000000, "large survives through a pointer into its end");
    for (size_t i = 0; i < 1000000; i += 997) CHECK(big[i] == (unsigned char)i, "large contents");
    g_roots[4] = 0;
    big = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "large freed");
    size_t blocks1, free1;
    zevic_gc_stats(&blocks1, &free1, 0);
    unsigned char *again = zevic_gc_alloc(1000000);
    size_t blocks2;
    zevic_gc_stats(&blocks2, 0, 0);
    CHECK(blocks2 == blocks1, "the blocks of a freed large object are reused");
    (void)again;
    (void)free0;
    (void)blocks0;
    (void)free1;
    zevic_gc_collect();
}

static void test_roots(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    char *r = zevic_gc_alloc_root(40);
    r[0] = 7;
    zevic_gc_collect();
    CHECK(live_bytes() == base + 48 && r[0] == 7, "a root object survives with no pointer to it");
    char *inner = zevic_gc_alloc(20);
    *(char **)r = inner; /* what a root holds is reachable */
    inner = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base + 48 + 32, "what a root points to survives");
    zevic_gc_free_root(r);
    r = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "freed root, freed objects");
    void *rl = zevic_gc_alloc_root(100000);
    zevic_gc_collect();
    CHECK(live_bytes() == base + 100000, "a large root survives");
    zevic_gc_free_root(rl);
    zevic_gc_collect();
    CHECK(live_bytes() == base, "a large root is freed");
}

static void test_stress(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    enum { N = 20000 };
    static unsigned char *slot[N];
    static size_t len[N];
    zevic_gc_add_roots(slot, slot + N);
    srand(12345);
    for (int round = 0; round < 40; round++) {
        for (int k = 0; k < 5000; k++) {
            int i = rand() % N;
            if (slot[i]) {
                for (size_t j = 0; j < len[i]; j++)
                    if (slot[i][j] != (unsigned char)(i + j)) {
                        CHECK(0, "stress: contents corrupted");
                        return;
                    }
                slot[i] = 0;
            } else {
                size_t n = (size_t)(rand() % 6 == 0 ? rand() % 30000 + 1 : rand() % 300 + 1);
                int atomic = rand() % 3 == 0;
                unsigned char *p = atomic ? zevic_gc_alloc_atomic(n) : zevic_gc_alloc(n);
                if (!p) {
                    CHECK(0, "stress: out of memory");
                    return;
                }
                for (size_t j = 0; j < n; j++) p[j] = (unsigned char)(i + j);
                len[i] = n;
                slot[i] = p;
            }
        }
        zevic_gc_collect();
    }
    for (int i = 0; i < N; i++) slot[i] = 0;
    zevic_gc_collect();
    CHECK(live_bytes() == base, "stress: everything freed at the end");
    zevic_gc_remove_roots(slot);
}

static void test_threshold(void) {
    zevic_gc_collect();
    size_t base = live_bytes();
    size_t before;
    zevic_gc_stats(&before, 0, 0);
    zevic_gc_set_threshold(1 << 20);
    for (int i = 0; i < 200000; i++) zevic_gc_alloc(100); /* 20 MB of garbage in a heap of a few MB */
    zevic_gc_set_threshold(0);
    size_t blocks;
    zevic_gc_stats(&blocks, 0, 0);
    CHECK((blocks - before) * BLOCK_SIZE < 3u << 20, "the heap does not grow with the garbage when the threshold is set");
    zevic_gc_collect();
    CHECK(live_bytes() == base, "threshold: garbage gone");
}

int main(void) {
    zevic_gc_init();
    zevic_gc_add_roots(g_roots, g_roots + 200000);
    test_survive_and_free();
    test_list();
    test_wide();
    test_interior_and_atomic();
    test_large();
    test_roots();
    test_stress();
    test_threshold();
    printf(failed ? "%d FAILED\n" : "gc_own: all tests passed\n", failed);
    return failed ? 1 : 0;
}
