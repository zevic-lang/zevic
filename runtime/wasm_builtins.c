/* Linked into WebAssembly modules (--target wasm32): the few compiler-rt routines that the generated code needs and
 * that WebAssembly has no instruction for. `i64 * i64` with an overflow check is a 128-bit multiplication. */
typedef unsigned long long u64;
typedef __int128 ti_int;

typedef union {
    ti_int all;
    struct { u64 lo; u64 hi; } s;
} twords;

static ti_int mul64(u64 a, u64 b) {
    const u64 mask = 0xFFFFFFFFull;
    u64 al = a & mask, ah = a >> 32, bl = b & mask, bh = b >> 32;
    u64 ll = al * bl;
    u64 lh = al * bh;
    u64 hl = ah * bl;
    u64 hh = ah * bh;
    u64 mid = (ll >> 32) + (lh & mask) + (hl & mask);
    twords r;
    r.s.lo = (ll & mask) | (mid << 32);
    r.s.hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    return r.all;
}

ti_int __multi3(ti_int a, ti_int b) {
    twords x, y, r;
    x.all = a;
    y.all = b;
    r.all = mul64(x.s.lo, y.s.lo);
    r.s.hi += x.s.hi * y.s.lo + x.s.lo * y.s.hi;
    return r.all;
}
