/* %b of Printf and Text.Format: the digits of an unsigned number in base 2, with the flags, the width and the precision of
 * the format (`%#010b`, `%-8b`, `%.8b`). Shared by zevic_rt.c and zevic_rt_wasm.c; no C library is needed. */
#ifndef ZEVIC_BIN_H
#define ZEVIC_BIN_H
#include <stdint.h>

#define ZEVIC_BIN_MAX 320

/* fmt is "%" flags width ["." precision] "b". Writes at most ZEVIC_BIN_MAX bytes to out; returns how many. */
static int zevic_bin_format(char *out, const char *fmt, uint64_t v) {
    int left = 0, zero = 0, alt = 0, plus = 0, space = 0;
    const char *p = fmt + 1;
    for (;; p++) {
        if (*p == '-') left = 1;
        else if (*p == '0') zero = 1;
        else if (*p == '#') alt = 1;
        else if (*p == '+') plus = 1;
        else if (*p == ' ') space = 1;
        else break;
    }
    (void)plus;
    (void)space;
    int width = 0, prec = -1;
    while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
    if (*p == '.') {
        p++;
        prec = 0;
        while (*p >= '0' && *p <= '9') prec = prec * 10 + (*p++ - '0');
    }
    if (width > 256) width = 256;
    if (prec > 256) prec = 256;
    char digits[64];
    int nd = 0;
    if (v == 0) {
        if (prec != 0) digits[nd++] = '0';
    } else {
        for (uint64_t x = v; x; x >>= 1) digits[nd++] = (char)('0' + (x & 1));
    }
    int zeros = prec > nd ? prec - nd : 0; /* the precision is the least number of digits */
    int prefix = alt && v != 0 ? 2 : 0;
    int len = prefix + zeros + nd;
    int pad = width > len ? width - len : 0;
    int n = 0;
    if (!left && !(zero && prec < 0)) for (int i = 0; i < pad; i++) out[n++] = ' ';
    if (prefix) { out[n++] = '0'; out[n++] = 'b'; }
    if (!left && zero && prec < 0) for (int i = 0; i < pad; i++) out[n++] = '0';
    for (int i = 0; i < zeros; i++) out[n++] = '0';
    while (nd) out[n++] = digits[--nd];
    if (left) for (int i = 0; i < pad; i++) out[n++] = ' ';
    return n;
}
#endif
