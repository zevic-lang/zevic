/* The C math functions that Zevic.Math calls, for WebAssembly (no libm here).
 *  - sqrt, floor, ceil, trunc, round, hypot are exact: WebAssembly has instructions for the first four
 *  - sin, cos, tan, asin, acos, atan, atan2, pow, log, log2, log10, exp come from the host, from the module "math"
 *    with these names. In JavaScript that is `{ math: Math }`.
 */
#define API __attribute__((visibility("hidden")))
#define MATH(name) __attribute__((import_module("math"), import_name(name)))

MATH("sin") double zevic_host_sin(double);
MATH("cos") double zevic_host_cos(double);
MATH("tan") double zevic_host_tan(double);
MATH("asin") double zevic_host_asin(double);
MATH("acos") double zevic_host_acos(double);
MATH("atan") double zevic_host_atan(double);
MATH("atan2") double zevic_host_atan2(double, double);
MATH("pow") double zevic_host_pow(double, double);
MATH("log") double zevic_host_log(double);
MATH("log2") double zevic_host_log2(double);
MATH("log10") double zevic_host_log10(double);
MATH("exp") double zevic_host_exp(double);

API double sqrt(double x) { return __builtin_sqrt(x); }
API double floor(double x) { return __builtin_floor(x); }
API double ceil(double x) { return __builtin_ceil(x); }
API double trunc(double x) { return __builtin_trunc(x); }
API double fabs(double x) { return __builtin_fabs(x); }

/* halves go away from zero */
API double round(double x) {
    double r = __builtin_trunc(x);
    if (__builtin_fabs(x - r) >= 0.5) r += __builtin_copysign(1.0, x);
    return r;
}

API double hypot(double x, double y) {
    x = __builtin_fabs(x);
    y = __builtin_fabs(y);
    if (x < y) {
        double t = x;
        x = y;
        y = t;
    }
    if (x == 0.0 || x != x || y != y) return x + y;
    if (__builtin_isinf(x)) return x;
    double r = y / x;
    return x * __builtin_sqrt(1.0 + r * r);
}

API double sin(double x) { return zevic_host_sin(x); }
API double cos(double x) { return zevic_host_cos(x); }
API double tan(double x) { return zevic_host_tan(x); }
API double asin(double x) { return zevic_host_asin(x); }
API double acos(double x) { return zevic_host_acos(x); }
API double atan(double x) { return zevic_host_atan(x); }
API double atan2(double y, double x) { return zevic_host_atan2(y, x); }
API double pow(double x, double y) { return zevic_host_pow(x, y); }
API double log(double x) { return zevic_host_log(x); }
API double log2(double x) { return zevic_host_log2(x); }
API double log10(double x) { return zevic_host_log10(x); }
API double exp(double x) { return zevic_host_exp(x); }
