/* What the collector written in Zevic (Gc.zev) cannot do by itself yet: the platform. This file finds the stacks, the
 * registers and the static data, keeps the table of threads and stops them for a collection (Linux). A collection calls
 * zevic_gc_stop_world, then zevic_gc_scan_native, which calls back zevic_gc_scan_range for each range, then
 * zevic_gc_start_world. The registers of this thread are spilled with setjmp for now; they will be written out by
 * assembly (Raicho's) when Raicho assembly is used here. The registers of the other threads are in the signal frame
 * that stopped them. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

extern void zevic_gc_scan_range(void *lo, void *hi);
extern void zevic_gc_init(void);
extern char __data_start, _end;
extern void *__libc_stack_end;

#define MAX_THREADS 256
#define SIG_SUSPEND SIGPWR

typedef struct {
    int active;
    pthread_t id;
    uintptr_t lo, hi; /* the stack: its far end (hi) is where scanning stops */
    uintptr_t sp;     /* where a stopped thread was */
} gthread;

static gthread g_threads[MAX_THREADS];
static int g_nthreads; /* slots in use: the highest active slot + 1 */
static _Thread_local int tl_slot = -1;
static pthread_mutex_t g_tlock = PTHREAD_MUTEX_INITIALIZER; /* the thread table, held while the world is stopped */
static volatile int g_stopped;
static volatile int g_acks;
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
    if (!g_handler_set) {
        struct sigaction sa;
        sa.sa_sigaction = suspend_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigaction(SIG_SUSPEND, &sa, 0);
        g_handler_set = 1;
    }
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
    if (s >= g_nthreads) g_nthreads = s + 1;
    tl_slot = s;
    pthread_mutex_unlock(&g_tlock);
    return 1;
}

int zevic_gc_thread_attach(void) {
    zevic_gc_init();
    if (tl_slot >= 0) return 0; /* already known */
    return register_self();
}

void zevic_gc_thread_detach(void) {
    if (tl_slot < 0) return;
    pthread_mutex_lock(&g_tlock);
    g_threads[tl_slot].active = 0;
    while (g_nthreads > 0 && !g_threads[g_nthreads - 1].active) g_nthreads--;
    tl_slot = -1;
    pthread_mutex_unlock(&g_tlock);
}

/* Stop the other threads. The thread table stays locked until the world is started again. */
void zevic_gc_stop_world(void) {
    pthread_mutex_lock(&g_tlock);
    __atomic_store_n(&g_stopped, 1, __ATOMIC_SEQ_CST);
    int want = 0;
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].active || i == tl_slot) continue;
        if (pthread_kill(g_threads[i].id, SIG_SUSPEND) == 0) want++;
    }
    while (__atomic_load_n(&g_acks, __ATOMIC_SEQ_CST) < want) sched_yield();
}

void zevic_gc_start_world(void) {
    __atomic_store_n(&g_stopped, 0, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&g_acks, __ATOMIC_SEQ_CST) > 0) sched_yield();
    pthread_mutex_unlock(&g_tlock);
}

__attribute__((noinline)) void zevic_gc_scan_native(void) {
    jmp_buf jb;
    setjmp(jb);
    /* this thread: from its registers up to the far end of its stack (the main thread's is __libc_stack_end) */
    uintptr_t hi = tl_slot >= 0 ? g_threads[tl_slot].hi : (uintptr_t)__libc_stack_end;
    zevic_gc_scan_range(&jb, (void *)hi);
    /* the others: from where they stopped */
    for (int i = 0; i < g_nthreads; i++) {
        if (!g_threads[i].active || i == tl_slot) continue;
        uintptr_t lo = g_threads[i].sp;
        if (lo < g_threads[i].lo || lo > g_threads[i].hi) lo = g_threads[i].lo;
        zevic_gc_scan_range((void *)(lo & ~(uintptr_t)(sizeof(void *) - 1)), (void *)g_threads[i].hi);
    }
    zevic_gc_scan_range(&__data_start, &_end);
}

/* the main thread is known from the start: a collection that another thread starts must stop it and read its stack */
__attribute__((constructor)) static void zevic_gc_main_thread(void) {
    register_self();
}
