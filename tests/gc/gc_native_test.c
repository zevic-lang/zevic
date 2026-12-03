/* The native collector (runtime/gc_own.c without ZEVIC_GC_HOSTED) on this machine: roots in the stack, in the registers,
 * in static data and in other threads; interior pointers; a heap that stays small when most of what is allocated dies. */
#include "zevic_gc.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fail;
#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);           \
            g_fail = 1;                                                   \
        }                                                                 \
    } while (0)

typedef struct node {
    struct node *next;
    int64_t v;
} node;

static node *g_global_list;

static node *build(int n) {
    node *h = 0;
    for (int i = 0; i < n; i++) {
        node *x = zevic_gc_alloc(sizeof *x);
        x->v = i;
        x->next = h;
        h = x;
    }
    return h;
}

static int check_list(node *h, int n) {
    for (int i = n - 1; i >= 0; i--) {
        if (!h || h->v != i) return 0;
        h = h->next;
    }
    return h == 0;
}

static void churn(size_t bytes) {
    for (size_t done = 0; done < bytes; done += 64) {
        char *p = zevic_gc_alloc(64);
        p[0] = 1;
    }
}

static void test_stack_and_global(void) {
    node *keep = build(200000);
    g_global_list = build(100000);
    churn((size_t)200 << 20); /* many automatic collections */
    zevic_gc_collect();
    CHECK(check_list(keep, 200000));
    CHECK(check_list(g_global_list, 100000));
    size_t blocks, freeb, bytes;
    zevic_gc_stats(&blocks, &freeb, &bytes);
    CHECK(bytes < ((size_t)64 << 20));    /* the garbage was given back */
    CHECK(blocks * 8192 < ((size_t)256 << 20)); /* and the heap did not grow with it */
    g_global_list = 0;
    zevic_gc_collect();
    size_t after;
    zevic_gc_stats(0, 0, &after);
    CHECK(after < bytes);
}

static void test_interior(void) {
    char *a = zevic_gc_alloc(1000);
    for (int i = 0; i < 1000; i++) a[i] = (char)i;
    volatile char *inner = a + 500, *end = a + 1000; /* the middle, and just after the end */
    a = 0;
    churn((size_t)40 << 20);
    zevic_gc_collect();
    CHECK(inner[0] == (char)500);
    char *b = zevic_gc_alloc(1000); /* must not have been given the memory of the first one */
    b[0] = 99;
    CHECK(inner[-500] == 0 && (char)end[-1] == (char)999);
}

static void test_large(void) {
    size_t n = (size_t)50 << 20;
    char *big = zevic_gc_alloc(n);
    big[0] = 7;
    big[n - 1] = 9;
    churn((size_t)60 << 20);
    zevic_gc_collect();
    CHECK(big[0] == 7 && big[n - 1] == 9);
    big = 0;
    zevic_gc_collect();
}

static void *worker(void *arg) {
    int id = (int)(intptr_t)arg;
    zevic_gc_thread_attach();
    int ok = 1;
    for (int round = 0; round < 30; round++) {
        node *l = build(20000 + id);
        churn((size_t)4 << 20);
        if (!check_list(l, 20000 + id)) ok = 0;
    }
    zevic_gc_thread_detach();
    return (void *)(intptr_t)ok;
}

static void test_threads(void) {
    node *mine = build(50000); /* the main thread's own data must survive the others' collections */
    pthread_t t[6];
    for (int i = 0; i < 6; i++) pthread_create(&t[i], 0, worker, (void *)(intptr_t)i);
    for (int i = 0; i < 6; i++) {
        void *r;
        pthread_join(t[i], &r);
        CHECK((intptr_t)r == 1);
    }
    CHECK(check_list(mine, 50000));
}

/* much alive: the collections are marked by several threads (when the machine has them) */
static void test_parallel(void) {
    node *big = build(4000000);
    node *tree[64];
    for (int i = 0; i < 64; i++) tree[i] = build(20000 + i);
    size_t before = zevic_gc_parallel_collections();
    churn((size_t)300 << 20);
    zevic_gc_collect();
    CHECK(check_list(big, 4000000));
    for (int i = 0; i < 64; i++) CHECK(check_list(tree[i], 20000 + i));
    CHECK(zevic_gc_parallel_collections() > before);
}

#ifdef __linux__
static size_t rss_bytes(void) {
    FILE *f = fopen("/proc/self/statm", "r");
    long a = 0, b = 0;
    if (f) {
        if (fscanf(f, "%ld %ld", &a, &b) != 2) b = 0;
        fclose(f);
    }
    return (size_t)b * 4096;
}

/* much memory was needed and is free: after a collection it goes back to the system */
static void test_release(void) {
    char **keep = zevic_gc_alloc(300 * sizeof(char *));
    for (int i = 0; i < 300; i++) {
        keep[i] = zevic_gc_alloc((size_t)1 << 20);
        keep[i][0] = 1;
        keep[i][(1 << 20) - 1] = 1;
    }
    size_t high = rss_bytes();
    CHECK(high > ((size_t)300 << 20)); /* it was needed */
    for (int i = 0; i < 300; i++) keep[i] = 0;
    keep = 0;
    zevic_gc_collect();
    zevic_gc_collect();
    CHECK(rss_bytes() < high / 2);
}
#endif

/* free runs of odd sizes between live objects: giving the free memory back must not touch the live one */
static void test_release_neighbours(void) {
    enum { N = 3000, SIZE = 20000 };
    unsigned char **all = zevic_gc_alloc(N * sizeof(char *));
    for (int i = 0; i < N; i++) {
        all[i] = zevic_gc_alloc(SIZE + (i % 7) * 8192);
        for (int k = 0; k < SIZE; k += 97) all[i][k] = (unsigned char)(i + k);
    }
    for (int i = 0; i < N; i++)
        if (i % 5 != 0 && i % 5 != 1) all[i] = 0; /* runs of 3 free objects between pairs of live ones */
    zevic_gc_collect();
    zevic_gc_collect();
    for (int r = 0; r < 3; r++) { /* the memory is used again, and collected again */
        for (int i = 0; i < 500; i++) {
            unsigned char *t = zevic_gc_alloc(SIZE);
            t[0] = 1;
        }
        zevic_gc_collect();
    }
    for (int i = 0; i < N; i++) {
        if (!all[i]) continue;
        for (int k = 0; k < SIZE; k += 97) CHECK(all[i][k] == (unsigned char)(i + k));
    }
}

static void test_root_objects(void) {
    void **r = zevic_gc_alloc_root(sizeof(void *));
    *r = build(1000);
    churn((size_t)30 << 20);
    zevic_gc_collect();
    CHECK(check_list(*r, 1000));
    zevic_gc_free_root(r);
}

int main(void) {
    setenv("ZEVIC_GC_MARKERS", "3", 1); /* the helpers are used, whatever this machine has */
    zevic_gc_init();
    test_stack_and_global();
    test_interior();
    test_large();
#ifdef __linux__
    test_release();
#endif
    test_release_neighbours();
    test_root_objects();
    test_parallel();
    test_threads();
    if (g_fail) return 1;
    printf("gc_native: all tests passed\n");
    return 0;
}
