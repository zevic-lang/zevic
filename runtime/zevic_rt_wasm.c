/* The Zevic runtime for WebAssembly (`zevicc --target wasm32`): no C library, no operating system. It has what the
 * programs that print, compute and build strings need; the rest (files, processes, sockets, threads, the clock
 * beyond what the host gives) is not there, and a program that uses it fails to link with "undefined symbol".
 *
 * The host (a JavaScript loader, Node, wasmtime ...) gives the module these imports, all in the module "zevic":
 *     write(fd, ptr, len)   bytes for standard output (fd 1) or standard error (fd 2)
 *     exit(code)            the program is over; does not return
 *     time_ns() -> i64      the clock in nanoseconds (only needed if the program asks for the time)
 * and the functions of the module "math" that wasm_math.c lists (sin, cos, pow ...: `{ math: Math }` in JavaScript).
 *
 * The memory manager is runtime/gc_own.c. The numbers and printf come from zevic_num.h.
 * Names follow zevic_rt.c: the compiler calls them in the same way (see the rules at the top of that file).
 */
#include "zevic_rt.h"

#include "zevic_gc.h"
#include "zevic_num.h"
#include "zevic_bin.h"

#define API __attribute__((visibility("hidden")))

#define IMPORT(name) __attribute__((import_module("zevic"), import_name(name)))

IMPORT("write") void zevic_host_write(int32_t fd, const char *p, int32_t n);
IMPORT("exit") void zevic_host_exit(int32_t code);
IMPORT("time_ns") int64_t zevic_host_time_ns(void);

/* ---- what the compiler's code and the C code expect from a C library ---- */

API void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

API void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

API void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

API int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}

API size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

/* malloc and friends, for C code that is linked in: the memory is a root until freed, so the collector keeps it */
API void *malloc(size_t n) {
    size_t *p = zevic_gc_alloc_root(n + 16);
    if (!p) return 0;
    p[0] = n;
    return p + 2;
}

API void *calloc(size_t n, size_t size) {
    return malloc(n * size); /* zeroed already */
}

API void free(void *p) {
    if (p) zevic_gc_free_root((size_t *)p - 2);
}

API void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    size_t old = ((size_t *)p)[-2];
    void *q = malloc(n);
    if (q) memcpy(q, p, old < n ? old : n);
    free(p);
    return q;
}

/* ---- start, memory, panic ---- */

static int g_started;

API void zevic_init(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (g_started) return;
    g_started = 1;
    zevic_gc_init();
}

static void out_all(int32_t fd, const char *p, int64_t n) {
    while (n > 0) { /* the host takes an i32 count */
        int32_t k = n > 0x40000000 ? 0x40000000 : (int32_t)n;
        zevic_host_write(fd, p, k);
        p += k;
        n -= k;
    }
}

static void oom(void) {
    static const char m[] = "panic: out of memory\n";
    zevic_host_write(2, m, (int32_t)(sizeof m - 1));
    zevic_host_exit(101);
    __builtin_trap();
}

API void *zevic_calloc(int64_t n, int64_t size) {
    if (n < 0 || size < 0) return 0;
    return calloc((size_t)n, (size_t)size);
}

API void *zevic_alloc(int64_t size) {
    if (size <= 0) size = 1;
    if (!g_started) zevic_init(0, 0); /* a library module has no `main` to start it */
    void *p = zevic_gc_alloc((size_t)size);
    if (!p) oom();
    return p;
}

API void *zevic_alloc_atomic(int64_t size) {
    if (size <= 0) size = 1;
    if (!g_started) zevic_init(0, 0);
    void *p = zevic_gc_alloc_atomic((size_t)size);
    if (!p) oom();
    return p;
}

API void zevic_panic(const char *msg, int64_t len, const char *file, int32_t line) {
    char num[16];
    int n = num_u64_to_dec(num, (uint64_t)(uint32_t)line);
    out_all(2, "panic: ", 7);
    out_all(2, msg, len);
    out_all(2, "\n  at ", 6);
    out_all(2, file, (int64_t)strlen(file));
    out_all(2, ":", 1);
    out_all(2, num, n);
    out_all(2, "\n", 1);
    zevic_host_exit(101);
    __builtin_trap();
}

API void zevic_exit(int32_t code) {
    zevic_host_exit(code);
    __builtin_trap();
}

/* ---- output ---- */

API void zevic_print(const char *p, int64_t n) { out_all(1, p, n); }

API void zevic_println(const char *p, int64_t n) {
    out_all(1, p, n);
    out_all(1, "\n", 1);
}

API void zevic_eprint(const char *p, int64_t n) { out_all(2, p, n); }

API void zevic_eprintln(const char *p, int64_t n) {
    out_all(2, p, n);
    out_all(2, "\n", 1);
}

/* ---- Printf pieces (stream 1: out, 2: error, 3: collected by Text.Format) ---- */

static char *g_fmt_buf;
static int64_t g_fmt_len, g_fmt_cap;

static void fmt_reserve(int64_t extra) {
    if (g_fmt_len + extra + 1 <= g_fmt_cap) return;
    int64_t cap = g_fmt_cap ? g_fmt_cap : 256;
    while (cap < g_fmt_len + extra + 1) cap *= 2;
    char *p = zevic_gc_alloc_root((size_t)cap); /* a root: no pointer in a local keeps it */
    if (!p) oom();
    if (g_fmt_len) memcpy(p, g_fmt_buf, (size_t)g_fmt_len);
    if (g_fmt_buf) zevic_gc_free_root(g_fmt_buf);
    g_fmt_buf = p;
    g_fmt_cap = cap;
}

static void out_bytes(int32_t s, const char *p, int64_t n) {
    if (s == 3) {
        fmt_reserve(n);
        if (n > 0) memcpy(g_fmt_buf + g_fmt_len, p, (size_t)n);
        g_fmt_len += n;
        return;
    }
    out_all(s == 2 ? 2 : 1, p, n);
}

static void str_set(zevic_str *out, const char *src, int64_t n) {
    char *p = zevic_alloc_atomic(n + 1);
    if (n > 0) memcpy(p, src, (size_t)n);
    p[n] = 0;
    out->p = p;
    out->n = n;
}

API void zevic_fmt_begin(void) { g_fmt_len = 0; }

API void zevic_fmt_end(zevic_str *out) {
    str_set(out, g_fmt_buf, g_fmt_len);
    g_fmt_len = 0;
}

API void zevic_printf_lit(int32_t s, const char *p, int64_t n) { out_bytes(s, p, n); }

API void zevic_printf_i(int32_t s, const char *fmt, int64_t v) {
    char *buf = zevic_alloc_atomic(num_fmt_room(fmt, 0));
    out_bytes(s, buf, num_fmt_int(buf, fmt, (long long)v));
}

API void zevic_printf_b(int32_t s, const char *fmt, int64_t v) {
    char buf[ZEVIC_BIN_MAX];
    out_bytes(s, buf, zevic_bin_format(buf, fmt, (uint64_t)v));
}

API void zevic_printf_f(int32_t s, const char *fmt, double v) {
    char *buf = zevic_alloc_atomic(num_fmt_room(fmt, 0));
    out_bytes(s, buf, num_fmt_float(buf, fmt, v));
}

API void zevic_printf_s(int32_t s, const char *fmt, const char *p, int64_t n) {
    char *buf = zevic_alloc_atomic(num_fmt_room(fmt, n));
    out_bytes(s, buf, num_fmt_str(buf, fmt, p, n));
}

static int utf8_encode(uint32_t cp, char *out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

API void zevic_printf_c(int32_t s, const char *fmt, uint32_t cp) {
    char b[5];
    int n = utf8_encode(cp, b);
    b[n] = 0;
    zevic_printf_s(s, fmt, b, n);
}

/* ---- strings ---- */

API void zevic_str_concat(zevic_str *out, const char *a, int64_t an, const char *b, int64_t bn) {
    char *p = zevic_alloc_atomic(an + bn + 1);
    if (an > 0) memcpy(p, a, (size_t)an);
    if (bn > 0) memcpy(p + an, b, (size_t)bn);
    p[an + bn] = 0;
    out->p = p;
    out->n = an + bn;
}

API int32_t zevic_str_eq(const char *a, int64_t an, const char *b, int64_t bn) {
    return an == bn && (an == 0 || memcmp(a, b, (size_t)an) == 0);
}

API int32_t zevic_str_cmp(const char *a, int64_t an, const char *b, int64_t bn) {
    int64_t m = an < bn ? an : bn;
    int c = m > 0 ? memcmp(a, b, (size_t)m) : 0;
    if (c != 0) return c < 0 ? -1 : 1;
    return an < bn ? -1 : an > bn ? 1 : 0;
}

API int64_t zevic_str_char_count(const char *p, int64_t n) {
    int64_t c = 0;
    for (int64_t i = 0; i < n; i++)
        if (((unsigned char)p[i] & 0xC0) != 0x80) c++;
    return c;
}

API void zevic_i64_to_str(zevic_str *out, int64_t v) {
    char buf[32];
    str_set(out, buf, num_i64_to_dec(buf, v));
}

API void zevic_u64_to_str(zevic_str *out, int64_t v) {
    char buf[32];
    str_set(out, buf, num_u64_to_dec(buf, (uint64_t)v));
}

API void zevic_f64_to_str(zevic_str *out, double v) {
    char buf[64];
    str_set(out, buf, num_f64_to_str(buf, v));
}

API void zevic_bool_to_str(zevic_str *out, int32_t v) {
    if (v) str_set(out, "true", 4);
    else str_set(out, "false", 5);
}

API void zevic_char_to_str(zevic_str *out, uint32_t cp) {
    char buf[5];
    str_set(out, buf, utf8_encode(cp, buf));
}

API int32_t zevic_f64_valid(const char *p, int64_t n) {
    int64_t i = 0, digits = 0;
    if (i < n && (p[i] == '+' || p[i] == '-')) i++;
    while (i < n && p[i] >= '0' && p[i] <= '9') { i++; digits++; }
    if (i < n && p[i] == '.') {
        i++;
        int64_t frac = 0;
        while (i < n && p[i] >= '0' && p[i] <= '9') { i++; frac++; }
        if (frac == 0) return 0;
    }
    if (digits == 0) return 0;
    if (i < n && (p[i] == 'e' || p[i] == 'E')) {
        i++;
        if (i < n && (p[i] == '+' || p[i] == '-')) i++;
        int64_t ed = 0;
        while (i < n && p[i] >= '0' && p[i] <= '9') { i++; ed++; }
        if (ed == 0) return 0;
    }
    return i == n;
}

API uint64_t zevic_f64_bits(double x) { return f64_bits_of(x); }

API double zevic_f64_parse(const char *p, int64_t n) { return num_parse(p, n); }

/* ---- the string builder behind "${...}" and StringBuilder ---- */

typedef struct {
    char *p;
    int64_t n, cap;
} sbuf;

API void *zevic_sb_new(void) { return zevic_alloc(sizeof(sbuf)); }

API void zevic_sb_add(void *h, const char *p, int64_t n) {
    sbuf *b = h;
    if (b->n + n + 1 > b->cap) {
        int64_t nc = b->cap ? b->cap : 32;
        while (nc < b->n + n + 1) nc *= 2;
        char *np = zevic_alloc_atomic(nc);
        if (b->n) memcpy(np, b->p, (size_t)b->n);
        b->p = np;
        b->cap = nc;
    }
    if (n > 0) memcpy(b->p + b->n, p, (size_t)n);
    b->n += n;
    b->p[b->n] = 0;
}

API void zevic_sb_finish(zevic_str *out, void *h) {
    sbuf *b = h;
    if (!b->p) {
        str_set(out, "", 0);
        return;
    }
    out->p = b->p;
    out->n = b->n;
}

API void *zevic_strbuf_new(void) { return zevic_sb_new(); }

API void zevic_strbuf_add(void *h, const char *p, int64_t n) { zevic_sb_add(h, p, n); }

API int64_t zevic_strbuf_len(void *h) { return ((sbuf *)h)->n; }

API void zevic_strbuf_truncate(void *h, int64_t n) {
    sbuf *b = h;
    b->n = n;
    if (b->p) b->p[n] = 0;
}

API void zevic_strbuf_snapshot(zevic_str *out, void *h) {
    sbuf *b = h;
    str_set(out, b->p, b->n);
}

/* ---- text helpers ---- */

API int32_t zevic_str_slice_ok(const char *p, int64_t n, int64_t from, int64_t to) {
    if (from < 0 || to < from || to > n) return 0;
    if (from < n && ((unsigned char)p[from] & 0xC0) == 0x80) return 0;
    if (to < n && ((unsigned char)p[to] & 0xC0) == 0x80) return 0;
    return 1;
}

API void zevic_str_slice(zevic_str *out, const char *p, int64_t n, int64_t from, int64_t to) {
    (void)n;
    str_set(out, p + from, to - from);
}

API int64_t zevic_str_index(const char *p, int64_t n, const char *q, int64_t m, int64_t from) {
    if (from < 0) from = 0;
    if (m == 0) return from <= n ? from : -1;
    for (int64_t i = from; i + m <= n; i++)
        if (p[i] == q[0] && memcmp(p + i, q, (size_t)m) == 0) return i;
    return -1;
}

API int32_t zevic_str_has_at(const char *p, int64_t n, const char *q, int64_t m, int64_t at) {
    if (at < 0 || at + m > n) return 0;
    return m == 0 || memcmp(p + at, q, (size_t)m) == 0;
}

API void zevic_str_upper(zevic_str *out, const char *p, int64_t n) {
    char *b = zevic_alloc_atomic(n + 1);
    for (int64_t i = 0; i < n; i++) b[i] = (p[i] >= 'a' && p[i] <= 'z') ? (char)(p[i] - 32) : p[i];
    b[n] = 0;
    out->p = b;
    out->n = n;
}

API void zevic_str_lower(zevic_str *out, const char *p, int64_t n) {
    char *b = zevic_alloc_atomic(n + 1);
    for (int64_t i = 0; i < n; i++) b[i] = (p[i] >= 'A' && p[i] <= 'Z') ? (char)(p[i] + 32) : p[i];
    b[n] = 0;
    out->p = b;
    out->n = n;
}

API uint64_t zevic_hash_u64(uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
}

API uint64_t zevic_str_hash(const char *p, int64_t n) {
    uint64_t h = 0xcbf29ce484222325ULL; /* FNV-1a */
    for (int64_t i = 0; i < n; i++) {
        h ^= (unsigned char)p[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}

static int utf8_seq(const unsigned char *p, int64_t left) {
    unsigned c = p[0];
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c <= 0xDF) return left >= 2 && (p[1] & 0xC0) == 0x80 ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        if (left < 3 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) return 0;
        if (c == 0xE0 && p[1] < 0xA0) return 0;
        if (c == 0xED && p[1] >= 0xA0) return 0;
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if (left < 4 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return 0;
        if (c == 0xF0 && p[1] < 0x90) return 0;
        if (c == 0xF4 && p[1] >= 0x90) return 0;
        return 4;
    }
    return 0;
}

API int32_t zevic_utf8_valid(const uint8_t *p, int64_t n) {
    for (int64_t i = 0; i < n;) {
        int k = utf8_seq(p + i, n - i);
        if (!k) return 0;
        i += k;
    }
    return 1;
}

API void zevic_bytes_to_str(zevic_str *out, const uint8_t *p, int64_t n, int32_t lossy) {
    char *b = zevic_alloc_atomic(n * (lossy ? 3 : 1) + 1);
    int64_t m = 0;
    if (!lossy) {
        if (n) memcpy(b, p, (size_t)n);
        m = n;
    } else {
        for (int64_t i = 0; i < n;) {
            int k = utf8_seq(p + i, n - i);
            if (k) {
                memcpy(b + m, p + i, (size_t)k);
                m += k;
                i += k;
            } else {
                b[m] = (char)0xEF;
                b[m + 1] = (char)0xBF;
                b[m + 2] = (char)0xBD;
                m += 3;
                i++;
            }
        }
    }
    b[m] = 0;
    out->p = b;
    out->n = m;
}

API void zevic_bytes_from_str(uint8_t *dst, const char *p, int64_t n) {
    if (n > 0) memcpy(dst, p, (size_t)n);
}

/* ---- handles: a table that lets the host hold a number instead of a Zevic object ----
 * The table is memory that the collector scans and never frees: an object stays alive while it is listed. */

static void **g_handles;
static uint64_t g_handle_n, g_handle_cap;
static uint64_t *g_handle_free;
static uint64_t g_handle_nfree, g_handle_freecap;

/* the id is a Zevic CULong: 32 bits on wasm32 */
API unsigned long zevic_handle_new(void *obj) {
    if (g_handle_nfree > 0) {
        uint64_t id = g_handle_free[--g_handle_nfree];
        g_handles[id - 1] = obj;
        return id;
    }
    if (g_handle_n == g_handle_cap) {
        uint64_t nc = g_handle_cap ? g_handle_cap * 2 : 64;
        void **nt = zevic_gc_alloc_root((size_t)nc * sizeof(void *));
        if (!nt) oom();
        if (g_handles) {
            memcpy(nt, g_handles, (size_t)g_handle_n * sizeof(void *));
            zevic_gc_free_root(g_handles);
        }
        g_handles = nt;
        g_handle_cap = nc;
    }
    g_handles[g_handle_n++] = obj;
    return g_handle_n;
}

API void *zevic_handle_get(unsigned long id) {
    if (id == 0 || id > g_handle_n) return 0;
    return g_handles[id - 1];
}

API void zevic_handle_release(unsigned long id) {
    if (id == 0 || id > g_handle_n || !g_handles[id - 1]) return;
    g_handles[id - 1] = 0;
    if (g_handle_nfree == g_handle_freecap) {
        g_handle_freecap = g_handle_freecap ? g_handle_freecap * 2 : 64;
        g_handle_free = realloc(g_handle_free, (size_t)g_handle_freecap * sizeof(uint64_t));
        if (!g_handle_free) oom();
    }
    g_handle_free[g_handle_nfree++] = id;
}

/* ---- the program's surroundings: none ---- */

API int32_t zevic_argc(void) { return 0; }

API void zevic_arg(zevic_str *out, int32_t i) {
    (void)i;
    str_set(out, "", 0);
}

API int32_t zevic_env_has(const char *k, int64_t n) {
    (void)k;
    (void)n;
    return 0;
}

/* ---- time (from the host) ---- */

API int64_t zevic_time_monotonic_ns(void) { return zevic_host_time_ns(); }

API int64_t zevic_time_unix_ns(void) { return zevic_host_time_ns(); }
