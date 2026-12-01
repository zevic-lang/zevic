/* zevic_num.h against the C library: cc -O1 -I runtime tests/gc/num_test.c -o num_test -lm && ./num_test */
#include "../../runtime/zevic_num.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed, checked;

static uint64_t rng = 88172645463325252ull;
static uint64_t rnd(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

/* the text that the C runtime makes (zevic_f64_to_str in zevic_rt.c) */
static int ref_f64(char *buf, double v) {
    if (isnan(v)) return sprintf(buf, "NaN");
    if (isinf(v)) return sprintf(buf, v < 0 ? "-Infinity" : "Infinity");
    int n = 0, prec = 1;
    for (prec = 1; prec <= 17; prec++) {
        n = snprintf(buf, 64, "%.*g", prec, v);
        if (strtod(buf, NULL) == v) break;
    }
    char *ep = strchr(buf, 'e');
    if (ep) {
        int e = atoi(ep + 1);
        if (e >= -5 && e < 16) {
            int decimals = prec - 1 - e;
            if (decimals < 0) decimals = 0;
            n = snprintf(buf, 64, "%.*f", decimals, v);
        }
    }
    if (!strpbrk(buf, ".e")) {
        buf[n++] = '.';
        buf[n++] = '0';
        buf[n] = 0;
    }
    return n;
}

static double random_double(void) {
    switch (rnd() % 6) {
    case 0: return (double)(int64_t)(rnd() % 2000000) / 1000.0 - 1000.0;
    case 1: return (double)(rnd() % 100000) / 100.0;
    case 2: { /* any bit pattern */
        double d = f64_from_bits(rnd());
        return d;
    }
    case 3: return ldexp((double)(rnd() % 1000 + 1), (int)(rnd() % 200) - 100);
    case 4: return (double)(int64_t)(rnd() >> (rnd() % 60)) * ((rnd() & 1) ? 1 : -1);
    default: return pow(10.0, (double)((int)(rnd() % 60) - 30)) * (double)(rnd() % 9 + 1);
    }
}

static void test_to_str(void) {
    double special[] = {0.0, -0.0, 1.0, 0.1, 0.5, 1e15, 1e16, 1e17, 123456789012345678.0, 1e-5, 1e-6, 1e21, 1e22,
                        5e-324, 1.7976931348623157e308, 2.2250738585072014e-308, 3.14159, 100.0, 1e100, 4.35, 0.3,
                        9007199254740993.0, 2.5e-7, 123456.789e3};
    for (size_t i = 0; i < sizeof special / sizeof special[0]; i++) {
        char a[64], b[64];
        int na = num_f64_to_str(a, special[i]);
        a[na] = 0;
        ref_f64(b, special[i]);
        checked++;
        if (strcmp(a, b)) {
            printf("FAIL to_str %.17g: got %s want %s\n", special[i], a, b);
            failed++;
        }
    }
    for (int i = 0; i < 300000; i++) {
        double v = random_double();
        char a[64], b[64];
        int na = num_f64_to_str(a, v);
        a[na] = 0;
        ref_f64(b, v);
        checked++;
        if (strcmp(a, b) && !(isnan(v))) {
            printf("FAIL to_str %.17g: got %s want %s\n", v, a, b);
            if (++failed > 20) return;
        }
    }
}

static void test_parse(void) {
    const char *fixed[] = {"0", "0.0", "1", "-1", "0.1", "1e308", "1e309", "1.7976931348623157e308", "1.7976931348623159e308",
                           "4.9e-324", "2.4703282292062327e-324", "2.4703282292062328e-324", "1e-400", "123456789012345678901234567890",
                           "0.000000000000000000000000000001", "9007199254740993", "9007199254740992.5", "2.2250738585072011e-308",
                           "2.2250738585072012e-308", "1e23", "8.5e-5", "+5", "00012", "1.0000000000000002", "1.00000000000000011102230246251565404236316680908203125",
                           "1.00000000000000011102230246251565404236316680908203126", "123e-2", "5e-324", "1e22", "1e-22"};
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        double a = num_parse(fixed[i], (int64_t)strlen(fixed[i])), b = strtod(fixed[i], NULL);
        checked++;
        if (f64_bits_of(a) != f64_bits_of(b)) {
            printf("FAIL parse %s: got %.17g want %.17g\n", fixed[i], a, b);
            failed++;
        }
    }
    for (int i = 0; i < 300000; i++) {
        char buf[400];
        int n = 0;
        int kind = (int)(rnd() % 4);
        if (kind == 0) { /* what printf writes for a double: it must read back */
            n = snprintf(buf, sizeof buf, "%.*e", (int)(rnd() % 25), random_double());
            if (strstr(buf, "nan") || strstr(buf, "inf")) continue;
        } else if (kind == 1) { /* random digits */
            int nd = (int)(rnd() % 40) + 1;
            for (int k = 0; k < nd; k++) buf[n++] = (char)('0' + rnd() % 10);
            if (rnd() % 2) {
                buf[n++] = '.';
                int fd = (int)(rnd() % 30) + 1;
                for (int k = 0; k < fd; k++) buf[n++] = (char)('0' + rnd() % 10);
            }
            if (rnd() % 2) n += snprintf(buf + n, 20, "e%d", (int)(rnd() % 700) - 350);
        } else if (kind == 2) { /* long: more digits than a double needs */
            int nd = (int)(rnd() % 300) + 20;
            for (int k = 0; k < nd; k++) buf[n++] = (char)('0' + rnd() % 10);
            n += snprintf(buf + n, 20, "e%d", -nd - (int)(rnd() % 30) + 5);
        } else { /* near halfway: a double's neighbours' midpoint, as written by %.30e */
            double v = random_double();
            if (!isfinite(v)) continue;
            double w = nextafter(v, INFINITY);
            if (!isfinite(w)) continue;
            double mid = v / 2 + w / 2;
            if (!isfinite(mid)) continue;
            n = snprintf(buf, sizeof buf, "%.40e", mid);
            if (rnd() % 2) { /* a digit more or less */
                buf[n - 1 - (rnd() % 3 == 0 ? 4 : 0)] = (char)('0' + rnd() % 10);
            }
        }
        buf[n] = 0;
        double a = num_parse(buf, n), b = strtod(buf, NULL);
        checked++;
        if (f64_bits_of(a) != f64_bits_of(b)) {
            printf("FAIL parse %s: got %.17g want %.17g\n", buf, a, b);
            if (++failed > 20) return;
        }
    }
}

static void test_format_float(void) {
    const char *convs = "feEgGF";
    for (int i = 0; i < 200000; i++) {
        double v = random_double();
        if (!isfinite(v) && rnd() % 4) continue;
        char fmt[40];
        int n = 0;
        fmt[n++] = '%';
        if (rnd() % 3 == 0) fmt[n++] = "-+ 0#"[rnd() % 5];
        if (rnd() % 4 == 0) fmt[n++] = "-+ 0#"[rnd() % 5];
        if (rnd() % 2) n += sprintf(fmt + n, "%d", (int)(rnd() % 30));
        if (rnd() % 2) n += sprintf(fmt + n, ".%d", (int)(rnd() % 20));
        fmt[n++] = convs[rnd() % 6];
        fmt[n] = 0;
        char want[2000], got[4000];
        int nw = snprintf(want, sizeof want, fmt, v);
        int64_t ng = num_fmt_float(got, fmt, v);
        got[ng] = 0;
        checked++;
        if (nw != ng || memcmp(want, got, (size_t)nw)) {
            printf("FAIL float %s of %.17g: got [%s] want [%s]\n", fmt, v, got, want);
            if (++failed > 20) return;
        }
    }
}

static void test_format_int_str(void) {
    for (int i = 0; i < 200000; i++) {
        long long v = (long long)(rnd() >> (rnd() % 64));
        if (rnd() % 2) v = -v;
        char fmt[40];
        int n = 0;
        fmt[n++] = '%';
        if (rnd() % 3 == 0) fmt[n++] = "-+ 0#"[rnd() % 5];
        if (rnd() % 4 == 0) fmt[n++] = "-+ 0#"[rnd() % 5];
        if (rnd() % 2) n += sprintf(fmt + n, "%d", (int)(rnd() % 30));
        if (rnd() % 2) n += sprintf(fmt + n, ".%d", (int)(rnd() % 25));
        fmt[n++] = 'l';
        fmt[n++] = 'l';
        fmt[n++] = "dduoxX"[rnd() % 6];
        fmt[n] = 0;
        char want[2000], got[4000];
        int nw = snprintf(want, sizeof want, fmt, v);
        int64_t ng = num_fmt_int(got, fmt, v);
        got[ng] = 0;
        checked++;
        if (nw != ng || memcmp(want, got, (size_t)nw)) {
            printf("FAIL int %s of %lld: got [%s] want [%s]\n", fmt, v, got, want);
            if (++failed > 20) return;
        }
    }
    for (int i = 0; i < 100000; i++) {
        char s[60];
        int len = (int)(rnd() % 20);
        for (int k = 0; k < len; k++) s[k] = (char)('a' + rnd() % 26);
        s[len] = 0;
        char fmt[40];
        int n = 0;
        fmt[n++] = '%';
        if (rnd() % 3 == 0) fmt[n++] = '-';
        if (rnd() % 2) n += sprintf(fmt + n, "%d", (int)(rnd() % 30));
        if (rnd() % 2) n += sprintf(fmt + n, ".%d", (int)(rnd() % 25));
        fmt[n++] = 's';
        fmt[n] = 0;
        char want[2000], got[4000];
        int nw = snprintf(want, sizeof want, fmt, s);
        int64_t ng = num_fmt_str(got, fmt, s, len);
        got[ng] = 0;
        checked++;
        if (nw != ng || memcmp(want, got, (size_t)nw)) {
            printf("FAIL str %s of %s: got [%s] want [%s]\n", fmt, s, got, want);
            if (++failed > 20) return;
        }
    }
}

int main(void) {
    test_to_str();
    test_parse();
    test_format_float();
    test_format_int_str();
    if (failed) printf("%d FAILED of %d\n", failed, checked);
    else printf("num: all %d checks passed\n", checked);
    return failed ? 1 : 0;
}
