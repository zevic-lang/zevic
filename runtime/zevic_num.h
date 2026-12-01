/* Numbers and text without a C library (used by zevic_rt_wasm.c; tested against the C library on an ordinary machine,
 * see tests/gc/num_test.c).
 *
 *  - the exact decimal expansion of a double (every double has a finite one), rounded half to even where a
 *    number of digits is asked for: the digits of %f, %e, %g and the shortest text that reads back as the same double
 *  - the correctly rounded double of a decimal text (like strtod)
 *  - zevic_vformat: the part of printf that the compiler's formats use (flags - + space 0 #, width, precision,
 *    d i u o x X c s f F e E g G %)
 *
 * Only static functions: include this file once.
 */
#ifndef ZEVIC_NUM_H
#define ZEVIC_NUM_H

#include <stdint.h>

#define NUM_LIMBS 128
#define NUM_DIGITS 1400

typedef struct {
    uint32_t w[NUM_LIMBS]; /* little endian, base 2^32 */
    int n;
} num_big;

typedef struct {
    char d[NUM_DIGITS]; /* digits '0'..'9', no leading zero, no trailing zero */
    int n;              /* how many; 0 means zero */
    int dp;             /* the value is 0.d1d2d3... * 10^dp */
} num_dec;

static void big_from_u64(num_big *b, uint64_t v) {
    b->n = 0;
    while (v) {
        b->w[b->n++] = (uint32_t)v;
        v >>= 32;
    }
}

static void big_mul_small(num_big *b, uint32_t m) {
    uint64_t c = 0;
    for (int i = 0; i < b->n; i++) {
        uint64_t t = (uint64_t)b->w[i] * m + c;
        b->w[i] = (uint32_t)t;
        c = t >> 32;
    }
    if (c && b->n < NUM_LIMBS) b->w[b->n++] = (uint32_t)c;
}

static void big_add_small(num_big *b, uint32_t a) {
    uint64_t c = a;
    for (int i = 0; c && i < b->n; i++) {
        uint64_t t = (uint64_t)b->w[i] + c;
        b->w[i] = (uint32_t)t;
        c = t >> 32;
    }
    if (c && b->n < NUM_LIMBS) b->w[b->n++] = (uint32_t)c;
}

static uint32_t big_divmod_small(num_big *b, uint32_t d) {
    uint64_t r = 0;
    for (int i = b->n - 1; i >= 0; i--) {
        uint64_t cur = (r << 32) | b->w[i];
        b->w[i] = (uint32_t)(cur / d);
        r = cur % d;
    }
    while (b->n && b->w[b->n - 1] == 0) b->n--;
    return (uint32_t)r;
}

static void big_shl(num_big *b, int s) {
    if (!b->n || s <= 0) return;
    int words = s >> 5, bits = s & 31;
    if (bits) {
        uint32_t c = 0;
        for (int i = 0; i < b->n; i++) {
            uint32_t v = b->w[i];
            b->w[i] = (v << bits) | c;
            c = v >> (32 - bits);
        }
        if (c && b->n < NUM_LIMBS) b->w[b->n++] = c;
    }
    if (words) {
        if (b->n + words > NUM_LIMBS) words = NUM_LIMBS - b->n;
        for (int i = b->n - 1; i >= 0; i--) b->w[i + words] = b->w[i];
        for (int i = 0; i < words; i++) b->w[i] = 0;
        b->n += words;
    }
}

static int big_bitlen(const num_big *b) {
    if (!b->n) return 0;
    uint32_t top = b->w[b->n - 1];
    int l = 0;
    while (top) {
        l++;
        top >>= 1;
    }
    return (b->n - 1) * 32 + l;
}

static int big_bit(const num_big *b, int i) {
    int wi = i >> 5;
    if (i < 0 || wi >= b->n) return 0;
    return (b->w[wi] >> (i & 31)) & 1;
}

/* any bit below position i set? */
static int big_low_nonzero(const num_big *b, int i) {
    if (i <= 0) return 0;
    int words = i >> 5;
    for (int k = 0; k < words && k < b->n; k++)
        if (b->w[k]) return 1;
    if ((i & 31) && words < b->n && (b->w[words] & (((uint32_t)1 << (i & 31)) - 1))) return 1;
    return 0;
}

/* the bits [lo, lo+64) as a number */
static uint64_t big_bits(const num_big *b, int lo, int count) {
    uint64_t v = 0;
    for (int i = count - 1; i >= 0; i--) v = (v << 1) | (uint64_t)big_bit(b, lo + i);
    return v;
}

static void big_pow5(num_big *b, int k) {
    while (k >= 13) {
        big_mul_small(b, 1220703125u);
        k -= 13;
    }
    uint32_t m = 1;
    while (k-- > 0) m *= 5;
    big_mul_small(b, m);
}

/* ---- the exact decimal expansion ---- */

/* the value q * 2^e2 */
static void dec_from_mant_exp(num_dec *r, uint64_t q, int e2) {
    num_big b;
    big_from_u64(&b, q);
    r->n = 0;
    r->dp = 0;
    if (!b.n) return;
    int k = 0;
    if (e2 >= 0) {
        big_shl(&b, e2);
    } else {
        k = -e2;
        big_pow5(&b, k); /* q / 2^k = q * 5^k / 10^k */
    }
    char tmp[NUM_DIGITS];
    int pos = NUM_DIGITS;
    while (b.n) {
        uint32_t chunk = big_divmod_small(&b, 1000000000u);
        for (int i = 0; i < 9; i++) {
            if (pos <= 0) break;
            tmp[--pos] = (char)('0' + chunk % 10);
            chunk /= 10;
        }
    }
    while (pos < NUM_DIGITS && tmp[pos] == '0') pos++;
    int len = NUM_DIGITS - pos;
    int end = NUM_DIGITS;
    while (end > pos && tmp[end - 1] == '0') end--;
    r->n = end - pos;
    for (int i = 0; i < r->n; i++) r->d[i] = tmp[pos + i];
    r->dp = len - k;
}

/* Round to nd significant digits, half to even (the digits are exact). nd >= 1. */
static void dec_round(num_dec *r, int nd) {
    if (r->n <= nd) return;
    int up;
    char c = r->d[nd];
    if (c > '5') up = 1;
    else if (c < '5') up = 0;
    else if (r->n > nd + 1) up = 1;
    else up = (r->d[nd - 1] - '0') & 1;
    r->n = nd;
    if (up) {
        int i = nd - 1;
        while (i >= 0 && r->d[i] == '9') i--;
        if (i < 0) {
            r->d[0] = '1';
            r->n = 1;
            r->dp++;
        } else {
            r->d[i]++;
            r->n = i + 1;
        }
    }
    while (r->n && r->d[r->n - 1] == '0') r->n--;
    if (!r->n) r->dp = 0;
}

/* Round to `decimals` digits after the decimal point. */
static void dec_round_frac(num_dec *r, int decimals) {
    int keep = r->dp + decimals;
    if (r->n == 0) return;
    if (keep > 0) {
        dec_round(r, keep);
    } else if (keep == 0) {
        int up = r->d[0] > '5' || (r->d[0] == '5' && r->n > 1);
        if (up) {
            r->d[0] = '1';
            r->n = 1;
            r->dp = 1 - decimals;
        } else {
            r->n = 0;
            r->dp = 0;
        }
    } else {
        r->n = 0;
        r->dp = 0;
    }
}

static int dec_cmp(const num_dec *a, const num_dec *b) {
    if (a->n == 0 || b->n == 0) return (a->n == 0 ? 0 : 1) - (b->n == 0 ? 0 : 1);
    if (a->dp != b->dp) return a->dp < b->dp ? -1 : 1;
    int m = a->n > b->n ? a->n : b->n;
    for (int i = 0; i < m; i++) {
        char x = i < a->n ? a->d[i] : '0', y = i < b->n ? b->d[i] : '0';
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

static uint64_t f64_bits_of(double v) {
    union {
        double d;
        uint64_t u;
    } x;
    x.d = v;
    return x.u;
}

static double f64_from_bits(uint64_t u) {
    union {
        double d;
        uint64_t u;
    } x;
    x.u = u;
    return x.d;
}

/* the exact digits of |v|; v is finite */
static void dec_of_double(num_dec *r, double v) {
    uint64_t u = f64_bits_of(v);
    int ex = (int)((u >> 52) & 0x7FF);
    uint64_t m = u & (((uint64_t)1 << 52) - 1);
    if (ex == 0) {
        dec_from_mant_exp(r, m, -1074);
    } else {
        dec_from_mant_exp(r, m | ((uint64_t)1 << 52), ex - 1075);
    }
}

/* The shortest digits that read back as |v| (v finite, not zero). Gives the same digits as the smallest %.*g that
 * round-trips through strtod. */
static void dec_shortest(num_dec *r, double v) {
    uint64_t u = f64_bits_of(v);
    int ex = (int)((u >> 52) & 0x7FF);
    uint64_t frac = u & (((uint64_t)1 << 52) - 1);
    uint64_t m;
    int e;
    if (ex == 0) {
        m = frac;
        e = -1074;
    } else {
        m = frac | ((uint64_t)1 << 52);
        e = ex - 1075;
    }
    num_dec exact, low, high;
    dec_from_mant_exp(&exact, m, e);
    dec_from_mant_exp(&high, 2 * m + 1, e - 1);
    if (frac == 0 && ex > 1) dec_from_mant_exp(&low, 4 * m - 1, e - 2);
    else dec_from_mant_exp(&low, 2 * m - 1, e - 1);
    int inclusive = (m & 1) == 0; /* a tie reads back to the even mantissa */
    for (int p = 1; p <= 17; p++) {
        num_dec c = exact;
        dec_round(&c, p);
        int cl = dec_cmp(&c, &low), ch = dec_cmp(&c, &high);
        if ((cl > 0 || (inclusive && cl == 0)) && (ch < 0 || (inclusive && ch == 0))) {
            *r = c;
            return;
        }
    }
    *r = exact;
    dec_round(r, 17);
}

/* ---- text to a double ---- */

/* q * 2^b2 (+ a little more if sticky), rounded to a double. q is not changed in a way that matters. */
static double num_make_double(num_big *q, int b2, int sticky) {
    int len = big_bitlen(q);
    if (len == 0) return 0.0;
    int shift = len - 53; /* the bits to drop to keep 53 */
    if (b2 + shift < -1074) shift = -1074 - b2; /* a subnormal keeps fewer */
    uint64_t mant;
    int e; /* the exponent of the lowest bit of mant */
    if (shift <= 0) {
        mant = big_bits(q, 0, len);
        e = b2;
    } else {
        int guard = big_bit(q, shift - 1);
        int rest = big_low_nonzero(q, shift - 1) || sticky;
        mant = shift >= len ? 0 : big_bits(q, shift, len - shift);
        if (guard && (rest || (mant & 1))) mant++;
        e = b2 + shift;
    }
    if (mant >> 53) { /* the rounding carried */
        mant >>= 1;
        e++;
    }
    if (mant == 0) return 0.0;
    while (mant < ((uint64_t)1 << 52) && e > -1074) {
        mant <<= 1;
        e--;
    }
    if (mant < ((uint64_t)1 << 52)) return f64_from_bits(mant); /* subnormal */
    int biased = e + 1075;
    if (biased >= 0x7FF) return f64_from_bits((uint64_t)0x7FF << 52);
    return f64_from_bits(((uint64_t)biased << 52) | (mant & (((uint64_t)1 << 52) - 1)));
}

/* A decimal number: the digits d[0..n) and the exponent such that the value is digits * 10^e10. */
static double num_parse_digits(const char *d, int64_t n, int64_t e10) {
    /* leading zeros */
    int64_t i = 0;
    while (i < n && d[i] == '0') i++;
    d += i;
    n -= i;
    if (n == 0) return 0.0;
    int sticky = 0;
    if (n > 800) { /* a tie needs at most 767 digits: the rest only says "a little more" */
        for (int64_t k = 800; k < n; k++)
            if (d[k] != '0') sticky = 1;
        e10 += n - 800;
        n = 800;
    }
    while (n > 0 && d[n - 1] == '0') {
        n--;
        e10++;
    }
    if (e10 + n > 310) return f64_from_bits((uint64_t)0x7FF << 52);
    if (e10 + n < -330) return 0.0;
    num_big q;
    q.n = 0;
    for (int64_t k = 0; k < n; k++) {
        big_mul_small(&q, 10);
        big_add_small(&q, (uint32_t)(d[k] - '0'));
    }
    if (e10 >= 0) {
        big_pow5(&q, (int)e10);
        return num_make_double(&q, (int)e10, sticky);
    }
    int k = (int)(-e10);
    /* q / 10^k = q * 2^s / 5^k * 2^-(s+k) */
    num_big p5;
    p5.n = 0;
    big_from_u64(&p5, 1);
    big_pow5(&p5, k);
    int want = big_bitlen(&p5) + 56;
    int s = want - big_bitlen(&q);
    if (s < 0) s = 0;
    big_shl(&q, s);
    /* the division by 5^k is a division by 5, k times */
    int rem = 0;
    int left = k;
    while (left >= 13) {
        if (big_divmod_small(&q, 1220703125u)) rem = 1;
        left -= 13;
    }
    uint32_t m5 = 1;
    for (int j = 0; j < left; j++) m5 *= 5;
    if (m5 > 1 && big_divmod_small(&q, m5)) rem = 1;
    return num_make_double(&q, -(s + k), sticky || rem);
}

/* [+-] digits [. digits] [e [+-] digits]: like strtod for a text that zevic_f64_valid accepts */
static double num_parse(const char *p, int64_t n) {
    int64_t i = 0;
    int neg = 0;
    if (i < n && (p[i] == '+' || p[i] == '-')) neg = p[i++] == '-';
    char digits[1600];
    int64_t nd = 0, e10 = 0;
    int seen_dot = 0;
    for (; i < n; i++) {
        char c = p[i];
        if (c >= '0' && c <= '9') {
            if (nd < (int64_t)sizeof digits) {
                digits[nd++] = c;
                if (seen_dot) e10--;
            } else {
                if (!seen_dot) e10++;
                if (c != '0' && digits[nd - 1] == '0') digits[nd - 1] = '1'; /* something nonzero was cut off */
            }
        } else if (c == '.') {
            seen_dot = 1;
        } else {
            break;
        }
    }
    if (i < n && (p[i] == 'e' || p[i] == 'E')) {
        i++;
        int eneg = 0;
        if (i < n && (p[i] == '+' || p[i] == '-')) eneg = p[i++] == '-';
        int64_t ev = 0;
        for (; i < n && p[i] >= '0' && p[i] <= '9'; i++)
            if (ev < 100000) ev = ev * 10 + (p[i] - '0');
        e10 += eneg ? -ev : ev;
    }
    double v = num_parse_digits(digits, nd, e10);
    return neg ? -v : v;
}

/* ---- text from numbers ---- */

static int num_u64_to_dec(char *out, uint64_t v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

__attribute__((unused)) static int num_i64_to_dec(char *out, int64_t v) {
    if (v < 0) {
        out[0] = '-';
        return 1 + num_u64_to_dec(out + 1, (uint64_t)0 - (uint64_t)v);
    }
    return num_u64_to_dec(out, (uint64_t)v);
}

/* the text that zevic_f64_to_str makes: the shortest digits, plain up to 1e16, otherwise like 1.5e-07 */
static int num_f64_to_str(char *out, double v) {
    uint64_t u = f64_bits_of(v);
    int neg = (int)(u >> 63);
    int ex = (int)((u >> 52) & 0x7FF);
    int pos = 0;
    if (ex == 0x7FF) {
        const char *t = (u & (((uint64_t)1 << 52) - 1)) ? "NaN" : (neg ? "-Infinity" : "Infinity");
        while (*t) out[pos++] = *t++;
        return pos;
    }
    if (neg) out[pos++] = '-';
    if ((u << 1) == 0) {
        out[pos++] = '0';
        out[pos++] = '.';
        out[pos++] = '0';
        return pos;
    }
    num_dec r;
    dec_shortest(&r, v);
    int x = r.dp - 1; /* the exponent of the first digit */
    /* %g itself writes plain digits when the exponent is below the number of digits; beyond that the C runtime keeps
     * plain digits for exponents from -5 to 15 */
    if (x >= -5 && (x < 16 || x < r.n)) {
        if (x >= 0) {
            for (int i = 0; i <= x; i++) out[pos++] = i < r.n ? r.d[i] : '0';
            out[pos++] = '.';
            if (r.n > x + 1) {
                for (int i = x + 1; i < r.n; i++) out[pos++] = r.d[i];
            } else {
                out[pos++] = '0';
            }
        } else {
            out[pos++] = '0';
            out[pos++] = '.';
            for (int i = 0; i < -x - 1; i++) out[pos++] = '0';
            for (int i = 0; i < r.n; i++) out[pos++] = r.d[i];
        }
        return pos;
    }
    out[pos++] = r.d[0];
    if (r.n > 1) {
        out[pos++] = '.';
        for (int i = 1; i < r.n; i++) out[pos++] = r.d[i];
    }
    out[pos++] = 'e';
    out[pos++] = x < 0 ? '-' : '+';
    int ax = x < 0 ? -x : x;
    if (ax < 10) out[pos++] = '0';
    pos += num_u64_to_dec(out + pos, (uint64_t)ax);
    return pos;
}

/* ---- printf ---- */

typedef struct {
    int minus, plus, space, zero, alt;
    int width;
    int prec; /* -1: none */
} num_spec;

/* The sign-less body of a float conversion into out; returns its length. conv: f e g (lower or upper case) */
static int num_float_body(char *out, double v, char conv, const num_spec *sp) {
    int upper = conv == 'F' || conv == 'E' || conv == 'G';
    char c = (char)(conv | 0x20);
    uint64_t u = f64_bits_of(v);
    int pos = 0;
    if (((u >> 52) & 0x7FF) == 0x7FF) {
        const char *t = (u & (((uint64_t)1 << 52) - 1)) ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        while (*t) out[pos++] = *t++;
        return pos;
    }
    int prec = sp->prec < 0 ? 6 : sp->prec;
    if (prec > 1000) prec = 1000;
    num_dec r;
    dec_of_double(&r, v);
    if (c == 'f') {
        dec_round_frac(&r, prec);
        if (r.n == 0 || r.dp <= 0) {
            out[pos++] = '0';
        } else {
            for (int i = 0; i < r.dp; i++) out[pos++] = i < r.n ? r.d[i] : '0';
        }
        if (prec > 0 || sp->alt) out[pos++] = '.';
        for (int k = 0; k < prec; k++) {
            int idx = r.dp + k; /* the digit at 10^-(k+1) is d[dp + k] */
            out[pos++] = (r.n && idx >= 0 && idx < r.n) ? r.d[idx] : '0';
        }
        return pos;
    }
    int P = c == 'e' ? prec + 1 : (prec == 0 ? 1 : prec);
    if (r.n) dec_round(&r, P);
    int x = r.n ? r.dp - 1 : 0;
    int sci = c == 'e' || x < -4 || x >= P;
    if (sci) {
        int digits = c == 'e' ? prec + 1 : P;
        int shown = digits;
        if (c == 'g' && !sp->alt) shown = r.n ? r.n : 1; /* %g drops the trailing zeros */
        out[pos++] = r.n ? r.d[0] : '0';
        if (shown > 1 || sp->alt) out[pos++] = '.';
        for (int i = 1; i < shown; i++) out[pos++] = (i < r.n) ? r.d[i] : '0';
        out[pos++] = upper ? 'E' : 'e';
        out[pos++] = x < 0 ? '-' : '+';
        int ax = x < 0 ? -x : x;
        if (ax < 10) out[pos++] = '0';
        pos += num_u64_to_dec(out + pos, (uint64_t)ax);
        return pos;
    }
    /* %g in plain notation: P significant digits, P-1-x after the point, trailing zeros dropped */
    int decimals = P - 1 - x;
    int last = decimals;
    if (!sp->alt) { /* the last digit that is not zero */
        int have = r.n ? r.n - r.dp : 0; /* digits after the point that exist */
        last = have < 0 ? 0 : (have < decimals ? have : decimals);
    }
    if (r.n == 0 || r.dp <= 0) {
        out[pos++] = '0';
    } else {
        for (int i = 0; i < r.dp; i++) out[pos++] = i < r.n ? r.d[i] : '0';
    }
    if (last > 0 || sp->alt) out[pos++] = '.';
    for (int k = 0; k < last; k++) {
        int idx = r.dp + k;
        out[pos++] = (r.n && idx >= 0 && idx < r.n) ? r.d[idx] : '0';
    }
    return pos;
}

/* Parses "%[flags][width][.prec][ll|l|h...]conv" at f (f[0] == '%'); returns the position after conv. */
static const char *num_parse_spec(const char *f, num_spec *sp, char *conv) {
    f++;
    sp->minus = sp->plus = sp->space = sp->zero = sp->alt = 0;
    sp->width = 0;
    sp->prec = -1;
    for (;; f++) {
        if (*f == '-') sp->minus = 1;
        else if (*f == '+') sp->plus = 1;
        else if (*f == ' ') sp->space = 1;
        else if (*f == '0') sp->zero = 1;
        else if (*f == '#') sp->alt = 1;
        else break;
    }
    while (*f >= '0' && *f <= '9') sp->width = sp->width * 10 + (*f++ - '0');
    if (*f == '.') {
        f++;
        sp->prec = 0;
        while (*f >= '0' && *f <= '9') sp->prec = sp->prec * 10 + (*f++ - '0');
    }
    while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't' || *f == 'L') f++;
    *conv = *f;
    return *f ? f + 1 : f;
}

/* ---- the complete conversions of printf: the text goes to out, which holds num_fmt_room(fmt, extra) bytes ---- */

__attribute__((unused)) static int64_t num_fmt_room(const char *fmt, int64_t extra) {
    num_spec sp;
    char conv;
    num_parse_spec(fmt, &sp, &conv);
    int64_t prec = sp.prec > 1000 ? 1000 : (sp.prec < 0 ? 0 : sp.prec);
    return sp.width + prec + extra + 1600;
}

static int64_t num_pad(char *out, const num_spec *sp, const char *head, int hn, const char *body, int64_t bn,
                       int zero_ok) {
    int64_t pos = 0;
    int64_t total = hn + bn;
    int64_t fill = sp->width > total ? sp->width - total : 0;
    if (sp->minus) {
        for (int i = 0; i < hn; i++) out[pos++] = head[i];
        for (int64_t i = 0; i < bn; i++) out[pos++] = body[i];
        for (int64_t i = 0; i < fill; i++) out[pos++] = ' ';
    } else if (sp->zero && zero_ok) {
        for (int i = 0; i < hn; i++) out[pos++] = head[i];
        for (int64_t i = 0; i < fill; i++) out[pos++] = '0';
        for (int64_t i = 0; i < bn; i++) out[pos++] = body[i];
    } else {
        for (int64_t i = 0; i < fill; i++) out[pos++] = ' ';
        for (int i = 0; i < hn; i++) out[pos++] = head[i];
        for (int64_t i = 0; i < bn; i++) out[pos++] = body[i];
    }
    return pos;
}

static int64_t num_fmt_int(char *out, const char *fmt, long long v) {
    num_spec sp;
    char conv;
    num_parse_spec(fmt, &sp, &conv);
    char head[4];
    int hn = 0;
    uint64_t u;
    int base = 10, upper = 0;
    if (conv == 'd' || conv == 'i') {
        if (v < 0) {
            head[hn++] = '-';
            u = (uint64_t)0 - (uint64_t)v;
        } else {
            u = (uint64_t)v;
            if (sp.plus) head[hn++] = '+';
            else if (sp.space) head[hn++] = ' ';
        }
    } else {
        u = (uint64_t)v;
        if (conv == 'o') base = 8;
        else if (conv == 'x') base = 16;
        else if (conv == 'X') base = 16, upper = 1;
    }
    char digits[72];
    int dn = 0;
    if (!(u == 0 && sp.prec == 0)) {
        char tmp[72];
        int tn = 0;
        do {
            int d = (int)(u % (uint64_t)base);
            tmp[tn++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
            u /= (uint64_t)base;
        } while (u);
        while (tn) digits[dn++] = tmp[--tn];
    }
    int zeros = sp.prec > dn ? sp.prec - dn : 0;
    if (zeros > 1000) zeros = 1000;
    if (sp.alt && base == 8 && zeros == 0 && (dn == 0 || digits[0] != '0')) zeros = 1;
    if (sp.alt && base == 16 && (uint64_t)v != 0) {
        head[hn++] = '0';
        head[hn++] = upper ? 'X' : 'x';
    }
    char body[1100];
    for (int i = 0; i < zeros; i++) body[i] = '0';
    for (int i = 0; i < dn; i++) body[zeros + i] = digits[i];
    return num_pad(out, &sp, head, hn, body, zeros + dn, sp.prec < 0);
}

static int64_t num_fmt_float(char *out, const char *fmt, double v) {
    num_spec sp;
    char conv;
    num_parse_spec(fmt, &sp, &conv);
    char head[2];
    int hn = 0;
    uint64_t u = f64_bits_of(v);
    int nonfinite = ((u >> 52) & 0x7FF) == 0x7FF;
    if (u >> 63) head[hn++] = '-';
    else if (sp.plus) head[hn++] = '+';
    else if (sp.space) head[hn++] = ' ';
    if (conv != 'f' && conv != 'F' && conv != 'e' && conv != 'E' && conv != 'g' && conv != 'G') conv = 'f';
    char body[1700];
    int bn = num_float_body(body, v, conv, &sp);
    return num_pad(out, &sp, head, hn, body, bn, !nonfinite);
}

static int64_t num_fmt_str(char *out, const char *fmt, const char *s, int64_t n) {
    num_spec sp;
    char conv;
    num_parse_spec(fmt, &sp, &conv);
    if (sp.prec >= 0 && n > sp.prec) n = sp.prec;
    return num_pad(out, &sp, "", 0, s, n, 0);
}

#endif
