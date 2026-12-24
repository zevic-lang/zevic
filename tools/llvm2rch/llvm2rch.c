/* llvm2rch: translates the LLVM IR that zevicc writes (a small subset of the textual IR) into Raicho IR text.
 *
 *   llvm2rch in.ll -o out.rcht
 *
 * Lowering rules
 *   - i1 is held in an i8 (0 or 1); comparisons give i8.
 *   - A first-class aggregate value ({ ptr, i64 }, [N x T], ...) is the address of a private stack slot that holds
 *     it. Loads and stores of aggregates copy bytes; extractvalue is an offset; insertvalue copies and then writes.
 *   - A defined function takes an aggregate parameter as a pointer to the caller's copy. It returns an aggregate through
 *     a hidden first parameter (the address of the caller's slot) and returns void.
 *   - A declared (external) function takes the scalar fields of an aggregate argument one by one, as a C compiler does.
 *   - llvm.*.with.overflow.* gives a pair (value, flag) that only extractvalue may use.
 * Written in plain C99 with no dependency, so that it builds with any C compiler (and with rcc).
 */
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ utilities */

static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "llvm2rch: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static void *xalloc(size_t n) {
    void *p = calloc(1, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = xalloc(n + 1);
    memcpy(p, s, n);
    return p;
}

typedef struct {
    char *p;
    size_t n, cap;
} Buf;

static void bput(Buf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) {
        b->cap = (b->n + n + 1) * 2;
        b->p = realloc(b->p, b->cap);
        if (!b->p) die("out of memory");
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void bstr(Buf *b, const char *s) { bput(b, s, strlen(s)); }

static void bf(Buf *b, const char *fmt, ...) {
    char tmp[4096];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n < 0) die("format error");
    if ((size_t)n < sizeof tmp) {
        bput(b, tmp, (size_t)n);
    } else {
        char *big = xalloc((size_t)n + 1);
        va_start(ap, fmt);
        vsnprintf(big, (size_t)n + 1, fmt, ap);
        va_end(ap);
        bput(b, big, (size_t)n);
        free(big);
    }
}

/* ------------------------------------------------------------------ types */

typedef enum { T_VOID, T_I1, T_I8, T_I16, T_I32, T_I64, T_FLOAT, T_DOUBLE, T_PTR, T_STRUCT, T_ARRAY } TKind;

typedef struct Type Type;
struct Type {
    TKind kind;
    int n;        /* fields or array length */
    Type **elems; /* struct fields; array: elems[0] */
    int64_t size, align;
    int64_t *offs; /* struct field offsets */
};

static Type *mk(TKind k) {
    Type *t = xalloc(sizeof *t);
    t->kind = k;
    t->size = -1;
    return t;
}

static Type *tvoid, *ti1, *ti8, *ti16, *ti32, *ti64, *tfloat, *tdouble, *tptr;

static int is_agg(const Type *t) { return t->kind == T_STRUCT || t->kind == T_ARRAY; }
static int is_int(const Type *t) { return t->kind >= T_I1 && t->kind <= T_I64; }
static int is_float(const Type *t) { return t->kind == T_FLOAT || t->kind == T_DOUBLE; }

static int64_t align_up(int64_t v, int64_t a) { return (v + a - 1) / a * a; }

static void layout(Type *t) {
    if (t->size >= 0) return;
    switch (t->kind) {
        case T_VOID: t->size = 0; t->align = 1; break;
        case T_I1: case T_I8: t->size = 1; t->align = 1; break;
        case T_I16: t->size = 2; t->align = 2; break;
        case T_I32: case T_FLOAT: t->size = 4; t->align = 4; break;
        case T_I64: case T_DOUBLE: case T_PTR: t->size = 8; t->align = 8; break;
        case T_ARRAY:
            layout(t->elems[0]);
            t->size = t->elems[0]->size * t->n;
            t->align = t->elems[0]->align;
            break;
        case T_STRUCT: {
            int64_t off = 0, al = 1;
            t->offs = xalloc(sizeof(int64_t) * (size_t)(t->n + 1));
            for (int i = 0; i < t->n; i++) {
                layout(t->elems[i]);
                off = align_up(off, t->elems[i]->align);
                t->offs[i] = off;
                off += t->elems[i]->size;
                if (t->elems[i]->align > al) al = t->elems[i]->align;
            }
            t->size = align_up(off, al);
            t->align = al;
            break;
        }
    }
}

static int64_t tsize(Type *t) { layout(t); return t->size; }
static int64_t talign(Type *t) { layout(t); return t->align; }

/* the Raicho type of a scalar */
static const char *rt_name(const Type *t) {
    switch (t->kind) {
        case T_I1: case T_I8: return "i8";
        case T_I16: return "i16";
        case T_I32: return "i32";
        case T_I64: return "i64";
        case T_FLOAT: return "f32";
        case T_DOUBLE: return "f64";
        case T_PTR: return "ptr";
        default: return NULL;
    }
}

/* the scalar fields of a type, in memory order, with their offsets */
typedef struct {
    Type *t;
    int64_t off;
} Leaf;

static void leaves(Type *t, int64_t base, Leaf **out, int *n, int *cap) {
    layout(t);
    if (t->kind == T_STRUCT) {
        for (int i = 0; i < t->n; i++) leaves(t->elems[i], base + t->offs[i], out, n, cap);
    } else if (t->kind == T_ARRAY) {
        for (int i = 0; i < t->n; i++) leaves(t->elems[0], base + (int64_t)i * t->elems[0]->size, out, n, cap);
    } else if (t->kind != T_VOID) {
        if (*n == *cap) {
            *cap = *cap ? *cap * 2 : 8;
            *out = realloc(*out, sizeof(Leaf) * (size_t)*cap);
        }
        (*out)[*n].t = t;
        (*out)[*n].off = base;
        (*n)++;
    }
}

/* ------------------------------------------------------------------ lexer */

typedef struct {
    const char *s;
    size_t pos, len;
    int line;
} Lex;

static Lex L;

static void skip_ws(void) {
    for (;;) {
        while (L.pos < L.len && (L.s[L.pos] == ' ' || L.s[L.pos] == '\t' || L.s[L.pos] == '\r' || L.s[L.pos] == '\n')) {
            if (L.s[L.pos] == '\n') L.line++;
            L.pos++;
        }
        if (L.pos < L.len && L.s[L.pos] == ';') {
            while (L.pos < L.len && L.s[L.pos] != '\n') L.pos++;
            continue;
        }
        return;
    }
}

static void fail_at(const char *msg) {
    size_t e = L.pos + 40 > L.len ? L.len : L.pos + 40;
    char *ctx = xstrndup(L.s + L.pos, e - L.pos);
    for (char *c = ctx; *c; c++) if (*c == '\n') *c = ' ';
    die("line %d: %s, at `%s`", L.line, msg, ctx);
}

static int peekc(void) { skip_ws(); return L.pos < L.len ? (unsigned char)L.s[L.pos] : -1; }

static int at_word(const char *w) {
    skip_ws();
    size_t n = strlen(w);
    if (L.pos + n > L.len || memcmp(L.s + L.pos, w, n) != 0) return 0;
    if (L.pos + n < L.len) {
        unsigned char c = (unsigned char)L.s[L.pos + n];
        if (isalnum(c) || c == '_' || c == '.') return 0;
    }
    return 1;
}

static int eat_word(const char *w) {
    if (!at_word(w)) return 0;
    L.pos += strlen(w);
    return 1;
}

static void need_word(const char *w) {
    if (!eat_word(w)) { char m[80]; snprintf(m, sizeof m, "expected `%s`", w); fail_at(m); }
}

static int eat_ch(char c) {
    if (peekc() != c) return 0;
    L.pos++;
    return 1;
}

static void need_ch(char c) {
    if (!eat_ch(c)) { char m[40]; snprintf(m, sizeof m, "expected `%c`", c); fail_at(m); }
}

/* a bare word: letters, digits, `_`, `.`, `-` */
static char *read_word(void) {
    skip_ws();
    size_t s = L.pos;
    while (L.pos < L.len) {
        unsigned char c = (unsigned char)L.s[L.pos];
        if (isalnum(c) || c == '_' || c == '.' || c == '-' || c == '$') L.pos++;
        else break;
    }
    if (L.pos == s) fail_at("expected a word");
    return xstrndup(L.s + s, L.pos - s);
}

/* a name after `%` or `@` (the sigil already seen): bare or quoted */
static char *read_name(void) {
    if (L.pos < L.len && L.s[L.pos] == '"') {
        size_t s = ++L.pos;
        while (L.pos < L.len && L.s[L.pos] != '"') L.pos++;
        char *r = xstrndup(L.s + s, L.pos - s);
        L.pos++;
        return r;
    }
    return read_word();
}

static int64_t read_int(void) {
    skip_ws();
    int neg = 0;
    if (L.pos < L.len && L.s[L.pos] == '-') { neg = 1; L.pos++; }
    if (L.pos >= L.len || !isdigit((unsigned char)L.s[L.pos])) fail_at("expected a number");
    uint64_t v = 0;
    while (L.pos < L.len && isdigit((unsigned char)L.s[L.pos])) v = v * 10 + (uint64_t)(L.s[L.pos++] - '0');
    return neg ? -(int64_t)v : (int64_t)v;
}

/* ------------------------------------------------------------------ types: parsing */

static Type *parse_type(void) {
    skip_ws();
    Type *t = NULL;
    if (eat_ch('{')) {
        t = mk(T_STRUCT);
        Type *tmp[256];
        int n = 0;
        if (!eat_ch('}')) {
            do {
                if (n == 256) fail_at("struct too large");
                tmp[n++] = parse_type();
            } while (eat_ch(','));
            need_ch('}');
        }
        t->n = n;
        t->elems = xalloc(sizeof(Type *) * (size_t)(n + 1));
        memcpy(t->elems, tmp, sizeof(Type *) * (size_t)n);
    } else if (eat_ch('[')) {
        t = mk(T_ARRAY);
        t->n = (int)read_int();
        need_word("x");
        t->elems = xalloc(sizeof(Type *));
        t->elems[0] = parse_type();
        need_ch(']');
    } else if (eat_word("void")) t = tvoid;
    else if (eat_word("i1")) t = ti1;
    else if (eat_word("i8")) t = ti8;
    else if (eat_word("i16")) t = ti16;
    else if (eat_word("i32")) t = ti32;
    else if (eat_word("i64")) t = ti64;
    else if (eat_word("float")) t = tfloat;
    else if (eat_word("double")) t = tdouble;
    else if (eat_word("ptr")) t = tptr;
    else fail_at("expected a type");
    return t;
}

/* ------------------------------------------------------------------ operands */

typedef enum { V_LOCAL, V_GLOBAL, V_INT, V_FP, V_NULL, V_UNDEF, V_ZERO, V_AGG } VKind;

typedef struct Val Val;
struct Val {
    VKind kind;
    Type *type;
    char *name;     /* local / global name */
    int64_t ival;   /* V_INT (also true/false) */
    uint64_t bits;  /* V_FP: the bit pattern */
    Val **elems;    /* V_AGG */
    int nelems;
    char *gep;      /* unused */
};

static Val *mkval(VKind k, Type *t) {
    Val *v = xalloc(sizeof *v);
    v->kind = k;
    v->type = t;
    return v;
}

static Val *parse_value(Type *t);

static Val *parse_agg(Type *t) {
    Val *v = mkval(V_AGG, t);
    layout(t);
    v->nelems = t->n;
    v->elems = xalloc(sizeof(Val *) * (size_t)(t->n + 1));
    int close = t->kind == T_STRUCT ? '}' : ']';
    need_ch(t->kind == T_STRUCT ? '{' : '[');
    for (int i = 0; i < t->n; i++) {
        if (i) need_ch(',');
        Type *et = parse_type();
        v->elems[i] = parse_value(et);
    }
    need_ch((char)close);
    return v;
}

static uint64_t hexval(const char *s) { return strtoull(s, NULL, 16); }

static Val *parse_value(Type *t) {
    int c = peekc();
    if (c == '%') {
        L.pos++;
        Val *v = mkval(V_LOCAL, t);
        v->name = read_name();
        return v;
    }
    if (c == '@') {
        L.pos++;
        Val *v = mkval(V_GLOBAL, t);
        v->name = read_name();
        return v;
    }
    if (c == '{' || c == '[') return parse_agg(t);
    if (c == '-' || isdigit(c)) {
        skip_ws();
        if (is_float(t)) {
            size_t s = L.pos;
            while (L.pos < L.len && (isalnum((unsigned char)L.s[L.pos]) || L.s[L.pos] == '.' || L.s[L.pos] == '-' ||
                                      L.s[L.pos] == '+')) L.pos++;
            char *w = xstrndup(L.s + s, L.pos - s);
            Val *v = mkval(V_FP, t);
            if (w[0] == '0' && w[1] == 'x') v->bits = hexval(w + 2);
            else {
                double d = strtod(w, NULL);
                if (t->kind == T_FLOAT) { float f = (float)d; uint32_t b; memcpy(&b, &f, 4); v->bits = b; }
                else memcpy(&v->bits, &d, 8);
            }
            return v;
        }
        Val *v = mkval(V_INT, t);
        v->ival = read_int();
        return v;
    }
    char *w = read_word();
    Val *v;
    if (!strcmp(w, "true")) { v = mkval(V_INT, t); v->ival = 1; }
    else if (!strcmp(w, "false")) { v = mkval(V_INT, t); v->ival = 0; }
    else if (!strcmp(w, "null")) v = mkval(V_NULL, t);
    else if (!strcmp(w, "undef") || !strcmp(w, "poison")) v = mkval(V_UNDEF, t);
    else if (!strcmp(w, "zeroinitializer")) v = mkval(V_ZERO, t);
    else die("line %d: unsupported operand `%s`", L.line, w);
    return v;
}

/* optional parameter attributes before an operand */
static void skip_attrs(void) {
    for (;;) {
        if (eat_word("noundef") || eat_word("nonnull") || eat_word("signext") || eat_word("zeroext") ||
            eat_word("inreg") || eat_word("readonly") || eat_word("nocapture") || eat_word("noalias") || eat_word("immarg") || eat_word("noundef"))
            continue;
        return;
    }
}

/* ------------------------------------------------------------------ module */

typedef struct {
    char *name;
    Type *ret;
    Type **ptypes;
    int nparams;
    int vararg;
    int defined;
} FuncInfo;

static FuncInfo *funcs;
static int nfuncs, capfuncs;

static FuncInfo *find_func(const char *n) {
    for (int i = 0; i < nfuncs; i++) if (!strcmp(funcs[i].name, n)) return &funcs[i];
    return NULL;
}

static FuncInfo *add_func(const char *n) {
    FuncInfo *f = find_func(n);
    if (f) return f;
    if (nfuncs == capfuncs) {
        capfuncs = capfuncs ? capfuncs * 2 : 256;
        funcs = realloc(funcs, sizeof(FuncInfo) * (size_t)capfuncs);
    }
    f = &funcs[nfuncs++];
    memset(f, 0, sizeof *f);
    f->name = xstrndup(n, strlen(n));
    return f;
}

static Buf out_globals, out_funcs, out_decls;

/* names: quoted when they are not plain identifiers */
static void put_sym(Buf *b, const char *n) {
    int plain = n[0] != 0;
    for (const char *c = n; *c; c++) {
        if (!(isalnum((unsigned char)*c) || *c == '_' || *c == '.' || *c == '$')) plain = 0;
    }
    if (n[0] && isdigit((unsigned char)n[0])) plain = 0;
    bstr(b, "@");
    if (plain) {
        bstr(b, n);
    } else {
        bstr(b, "\"");
        for (const char *c = n; *c; c++) {
            if (*c == '"' || *c == '\\') bf(b, "\\%02x", (unsigned char)*c);
            else bput(b, c, 1);
        }
        bstr(b, "\"");
    }
}

/* ---- global data ---- */

typedef struct {
    uint8_t *bytes;
    int64_t size;
    struct Reloc {
        int64_t off;
        char *sym;
    } *relocs;
    int nrelocs, caprelocs;
} Image;

static void img_reloc(Image *im, int64_t off, const char *sym) {
    if (im->nrelocs == im->caprelocs) {
        im->caprelocs = im->caprelocs ? im->caprelocs * 2 : 8;
        im->relocs = realloc(im->relocs, sizeof(struct Reloc) * (size_t)im->caprelocs);
    }
    im->relocs[im->nrelocs].off = off;
    im->relocs[im->nrelocs].sym = xstrndup(sym, strlen(sym));
    im->nrelocs++;
}

static void img_put(Image *im, int64_t off, uint64_t v, int n) {
    for (int i = 0; i < n; i++) im->bytes[off + i] = (uint8_t)(v >> (8 * i));
}

static void fill_const(Image *im, int64_t off, Val *v) {
    Type *t = v->type;
    layout(t);
    switch (v->kind) {
        case V_ZERO: case V_UNDEF: case V_NULL: return;
        case V_INT: img_put(im, off, (uint64_t)v->ival, (int)t->size); return;
        case V_FP: img_put(im, off, v->bits, (int)t->size); return;
        case V_GLOBAL: img_reloc(im, off, v->name); return;
        case V_AGG:
            for (int i = 0; i < v->nelems; i++) {
                int64_t eo = t->kind == T_STRUCT ? t->offs[i] : (int64_t)i * t->elems[0]->size;
                fill_const(im, off + eo, v->elems[i]);
            }
            return;
        default: die("unsupported constant in a global");
    }
}

/* c"..." string constant */
static int parse_cstring(Image *im, Type *t) {
    skip_ws();
    if (!(L.pos + 1 < L.len && L.s[L.pos] == 'c' && L.s[L.pos + 1] == '"')) return 0;
    L.pos += 2;
    int64_t n = 0;
    while (L.pos < L.len && L.s[L.pos] != '"') {
        unsigned char c = (unsigned char)L.s[L.pos];
        if (c == '\\') {
            char h[3] = {L.s[L.pos + 1], L.s[L.pos + 2], 0};
            if (L.s[L.pos + 1] == '\\') { im->bytes[n++] = '\\'; L.pos += 2; continue; }
            im->bytes[n++] = (uint8_t)strtol(h, NULL, 16);
            L.pos += 3;
        } else {
            im->bytes[n++] = c;
            L.pos++;
        }
        if (n > t->size) die("line %d: string longer than its type", L.line);
    }
    L.pos++;
    return 1;
}

static void emit_global(const char *name, Type *t, int is_const, int has_init) {
    layout(t);
    Image im;
    memset(&im, 0, sizeof im);
    im.size = t->size;
    im.bytes = xalloc((size_t)(t->size ? t->size : 1));
    int nonzero = 0;
    if (has_init) {
        if (!parse_cstring(&im, t)) {
            Val *v = parse_value(t);
            fill_const(&im, 0, v);
        }
        for (int64_t i = 0; i < im.size; i++) if (im.bytes[i]) nonzero = 1;
        if (im.nrelocs) nonzero = 1;
    }
    int64_t al = talign(t);
    if (t->kind == T_ARRAY && t->size >= 16 && al < 16 && t->elems[0]->kind == T_I8) al = 1;
    bstr(&out_globals, "global ");
    put_sym(&out_globals, name);
    bf(&out_globals, ": [%lld x i8]%s align=%lld", (long long)(t->size ? t->size : 1), is_const ? " const" : "",
       (long long)al);
    if (has_init && nonzero) {
        bstr(&out_globals, " = bytes(\"");
        for (int64_t i = 0; i < (t->size ? t->size : 1); i++) bf(&out_globals, "%02x", i < im.size ? im.bytes[i] : 0);
        bstr(&out_globals, "\")");
        for (int i = 0; i < im.nrelocs; i++) {
            bf(&out_globals, " reloc(%lld, ", (long long)im.relocs[i].off);
            put_sym(&out_globals, im.relocs[i].sym);
            bstr(&out_globals, ", 0)");
        }
    }
    bstr(&out_globals, "\n");
    free(im.bytes);
}

/* ------------------------------------------------------------------ function bodies */

typedef struct Ins Ins;
typedef struct Block Block;

typedef struct {
    Val *val;
    char *label;
} Incoming;

struct Ins {
    char *op;      /* mnemonic */
    char *res;     /* result name or NULL */
    Type *type;    /* the type given with the instruction */
    Type *type2;   /* second type: cast target, gep source element */
    Val **ops;
    int nops;
    char *pred;    /* icmp / fcmp predicate */
    char **labels; /* branch targets (br, switch) */
    int nlabels;
    int64_t *cases;
    Incoming *inc; /* phi */
    int ninc;
    int64_t *idx; /* extractvalue / insertvalue indices */
    int nidx;
    char *callee; /* direct call */
    int indirect;
    int flags;    /* 1 volatile */
    int64_t align;
    Type **argtypes;
    Type *fnret;
};

struct Block {
    char *name;
    Ins **ins;
    int nins, capins;
    int id;
};

typedef struct {
    char *name;
    Type *ret;
    Type **ptypes;
    char **pnames;
    int nparams;
    Block **blocks;
    int nblocks, capblocks;
} FuncBody;

static void add_ins(Block *b, Ins *i) {
    if (b->nins == b->capins) {
        b->capins = b->capins ? b->capins * 2 : 16;
        b->ins = realloc(b->ins, sizeof(Ins *) * (size_t)b->capins);
    }
    b->ins[b->nins++] = i;
}

static char *read_label_ref(void) {
    need_word("label");
    need_ch('%');
    return read_name();
}

static void ins_push_op(Ins *i, Val *v) {
    i->ops = realloc(i->ops, sizeof(Val *) * (size_t)(i->nops + 1));
    i->ops[i->nops++] = v;
}

static void skip_flags(void) {
    for (;;) {
        if (eat_word("nsw") || eat_word("nuw") || eat_word("exact") || eat_word("inbounds") || eat_word("fast") ||
            eat_word("nnan") || eat_word("ninf") || eat_word("tail") || eat_word("notail") || eat_word("disjoint"))
            continue;
        return;
    }
}

static int64_t read_idx_list(Ins *i) {
    /* , 0, 1 ... until the end of the instruction */
    while (eat_ch(',')) {
        int64_t v = read_int();
        i->idx = realloc(i->idx, sizeof(int64_t) * (size_t)(i->nidx + 1));
        i->idx[i->nidx++] = v;
    }
    return 0;
}

static void parse_call(Ins *i) {
    skip_flags();
    skip_attrs();
    i->fnret = parse_type();
    /* a function type with varargs: `(ptr, ...)` */
    if (peekc() == '(') {
        int depth = 0;
        do {
            int c = L.s[L.pos];
            if (c == '(') depth++;
            if (c == ')') depth--;
            L.pos++;
        } while (depth > 0 && L.pos < L.len);
    }
    if (eat_ch('@')) {
        i->callee = read_name();
    } else {
        need_ch('%');
        i->indirect = 1;
        Val *f = mkval(V_LOCAL, tptr);
        f->name = read_name();
        ins_push_op(i, f);
    }
    need_ch('(');
    int n = 0;
    Type *at[64];
    if (!eat_ch(')')) {
        do {
            if (n == 64) fail_at("too many arguments");
            Type *t = parse_type();
            skip_attrs();
            Val *v = parse_value(t);
            at[n++] = t;
            ins_push_op(i, v);
        } while (eat_ch(','));
        need_ch(')');
    }
    i->argtypes = xalloc(sizeof(Type *) * (size_t)(n + 1));
    memcpy(i->argtypes, at, sizeof(Type *) * (size_t)n);
    /* trailing function attributes */
    while (peekc() != -1 && peekc() != '\n') {
        size_t save = L.pos;
        int line = L.line;
        char *w = NULL;
        if (isalpha(peekc()) || peekc() == '#') {
            if (peekc() == '#') { L.pos++; read_word(); continue; }
            w = read_word();
            if (!strcmp(w, "nounwind") || !strcmp(w, "noreturn") || !strcmp(w, "readnone") || !strcmp(w, "willreturn") ||
                !strcmp(w, "nocallback") || !strcmp(w, "nosync") || !strcmp(w, "readonly") || !strcmp(w, "noinline"))
                continue;
        }
        L.pos = save;
        L.line = line;
        break;
    }
}

/* parses one instruction after its optional `%res =` */
static Ins *parse_instruction(char *res) {
    Ins *i = xalloc(sizeof *i);
    i->res = res;
    i->op = read_word();
    const char *op = i->op;
    if (!strcmp(op, "alloca")) {
        i->type = parse_type();
        i->align = 0;
        i->idx = NULL;
        while (eat_ch(',')) {
            if (eat_word("align")) i->align = read_int();
            else if (peekc() != -1) { Type *ct = parse_type(); Val *c = parse_value(ct); ins_push_op(i, c); }
        }
    } else if (!strcmp(op, "load")) {
        if (eat_word("volatile")) i->flags |= 1;
        eat_word("atomic");
        i->type = parse_type();
        need_ch(',');
        Type *pt = parse_type();
        ins_push_op(i, parse_value(pt));
        while (eat_ch(',')) { if (eat_word("align")) i->align = read_int(); else fail_at("unsupported load option"); }
    } else if (!strcmp(op, "store")) {
        if (eat_word("volatile")) i->flags |= 1;
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        Type *pt = parse_type();
        ins_push_op(i, parse_value(pt));
        while (eat_ch(',')) { if (eat_word("align")) i->align = read_int(); else fail_at("unsupported store option"); }
    } else if (!strcmp(op, "getelementptr")) {
        skip_flags();
        i->type = parse_type();
        need_ch(',');
        Type *pt = parse_type();
        ins_push_op(i, parse_value(pt));
        while (eat_ch(',')) {
            Type *it = parse_type();
            ins_push_op(i, parse_value(it));
        }
    } else if (!strcmp(op, "add") || !strcmp(op, "sub") || !strcmp(op, "mul") || !strcmp(op, "sdiv") ||
               !strcmp(op, "udiv") || !strcmp(op, "srem") || !strcmp(op, "urem") || !strcmp(op, "and") ||
               !strcmp(op, "or") || !strcmp(op, "xor") || !strcmp(op, "shl") || !strcmp(op, "lshr") ||
               !strcmp(op, "ashr") || !strcmp(op, "fadd") || !strcmp(op, "fsub") || !strcmp(op, "fmul") ||
               !strcmp(op, "fdiv") || !strcmp(op, "frem")) {
        skip_flags();
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        ins_push_op(i, parse_value(i->type));
    } else if (!strcmp(op, "fneg")) {
        skip_flags();
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
    } else if (!strcmp(op, "icmp") || !strcmp(op, "fcmp")) {
        skip_flags();
        i->pred = read_word();
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        ins_push_op(i, parse_value(i->type));
    } else if (!strcmp(op, "select")) {
        skip_flags();
        Type *ct = parse_type();
        ins_push_op(i, parse_value(ct));
        need_ch(',');
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        Type *t2 = parse_type();
        ins_push_op(i, parse_value(t2));
    } else if (!strcmp(op, "zext") || !strcmp(op, "sext") || !strcmp(op, "trunc") || !strcmp(op, "sitofp") ||
               !strcmp(op, "uitofp") || !strcmp(op, "fptosi") || !strcmp(op, "fptoui") || !strcmp(op, "fpext") ||
               !strcmp(op, "fptrunc") || !strcmp(op, "bitcast") || !strcmp(op, "ptrtoint") || !strcmp(op, "inttoptr")) {
        skip_flags();
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_word("to");
        i->type2 = parse_type();
    } else if (!strcmp(op, "phi")) {
        i->type = parse_type();
        do {
            need_ch('[');
            Val *v = parse_value(i->type);
            need_ch(',');
            need_ch('%');
            char *lb = read_name();
            need_ch(']');
            i->inc = realloc(i->inc, sizeof(Incoming) * (size_t)(i->ninc + 1));
            i->inc[i->ninc].val = v;
            i->inc[i->ninc].label = lb;
            i->ninc++;
        } while (eat_ch(','));
    } else if (!strcmp(op, "br")) {
        if (at_word("label")) {
            i->labels = xalloc(sizeof(char *));
            i->labels[0] = read_label_ref();
            i->nlabels = 1;
        } else {
            Type *ct = parse_type();
            ins_push_op(i, parse_value(ct));
            need_ch(',');
            i->labels = xalloc(sizeof(char *) * 2);
            i->labels[0] = read_label_ref();
            need_ch(',');
            i->labels[1] = read_label_ref();
            i->nlabels = 2;
        }
    } else if (!strcmp(op, "switch")) {
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        i->labels = xalloc(sizeof(char *) * 4096);
        i->cases = xalloc(sizeof(int64_t) * 4096);
        i->labels[i->nlabels++] = read_label_ref();
        need_ch('[');
        while (!eat_ch(']')) {
            parse_type();
            int64_t c = read_int();
            need_ch(',');
            i->cases[i->nlabels] = c;
            i->labels[i->nlabels++] = read_label_ref();
        }
    } else if (!strcmp(op, "ret")) {
        if (eat_word("void")) i->type = tvoid;
        else {
            i->type = parse_type();
            ins_push_op(i, parse_value(i->type));
        }
    } else if (!strcmp(op, "unreachable")) {
    } else if (!strcmp(op, "call")) {
        parse_call(i);
    } else if (!strcmp(op, "extractvalue")) {
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        read_idx_list(i);
    } else if (!strcmp(op, "insertvalue")) {
        i->type = parse_type();
        ins_push_op(i, parse_value(i->type));
        need_ch(',');
        Type *et = parse_type();
        ins_push_op(i, parse_value(et));
        read_idx_list(i);
    } else {
        die("line %d: unsupported instruction `%s`", L.line, op);
    }
    /* trailing `, !tag ...` or debug info */
    while (peekc() == ',') {
        size_t save = L.pos;
        L.pos++;
        if (peekc() == '!') {
            while (L.pos < L.len && L.s[L.pos] != '\n') L.pos++;
        } else {
            L.pos = save;
            break;
        }
    }
    return i;
}

static FuncBody *parse_body(const char *name, Type *ret, Type **ptypes, char **pnames, int np) {
    FuncBody *f = xalloc(sizeof *f);
    f->name = xstrndup(name, strlen(name));
    f->ret = ret;
    f->ptypes = ptypes;
    f->pnames = pnames;
    f->nparams = np;
    Block *cur = NULL;
    int unnamed = 0;
    need_ch('{');
    for (;;) {
        int c = peekc();
        if (c == '}') { L.pos++; break; }
        if (c == -1) fail_at("unexpected end of the function");
        /* a label: word followed by ':' */
        size_t save = L.pos;
        int line = L.line;
        int is_label = 0;
        char *lbl = NULL;
        if (c == '"') {
            L.pos++;
            size_t s = L.pos;
            while (L.pos < L.len && L.s[L.pos] != '"') L.pos++;
            lbl = xstrndup(L.s + s, L.pos - s);
            L.pos++;
            if (L.pos < L.len && L.s[L.pos] == ':') is_label = 1;
        } else if (isalnum(c) || c == '_' || c == '.' || c == '$') {
            lbl = read_word();
            if (L.pos < L.len && L.s[L.pos] == ':') is_label = 1;
        }
        if (is_label) {
            L.pos++;
            cur = xalloc(sizeof *cur);
            cur->name = lbl;
            if (f->nblocks == f->capblocks) {
                f->capblocks = f->capblocks ? f->capblocks * 2 : 16;
                f->blocks = realloc(f->blocks, sizeof(Block *) * (size_t)f->capblocks);
            }
            cur->id = f->nblocks;
            f->blocks[f->nblocks++] = cur;
            continue;
        }
        L.pos = save;
        L.line = line;
        if (!cur) {
            cur = xalloc(sizeof *cur);
            char nb[32];
            snprintf(nb, sizeof nb, "%%entry.%d", unnamed++);
            cur->name = xstrndup(nb, strlen(nb));
            f->capblocks = 16;
            f->blocks = xalloc(sizeof(Block *) * 16);
            cur->id = 0;
            f->blocks[f->nblocks++] = cur;
        }
        char *res = NULL;
        if (c == '%') {
            L.pos++;
            res = read_name();
            need_ch('=');
        }
        add_ins(cur, parse_instruction(res));
    }
    return f;
}

/* ------------------------------------------------------------------ code generation */

typedef struct {
    char *llname;   /* LLVM local name */
    Type *type;     /* LLVM type */
    char *rname;    /* Raicho value (without %) ; for aggregates the address of the slot */
    char *rname2;   /* overflow pair: the flag */
    int pair;
} Local;

typedef struct {
    FuncBody *fb;
    Buf body;
    Local *locals;
    int nlocals, caplocals;
    int tmp;
    int nslots;
    Buf slots;
    int sret; /* the function returns an aggregate: parameter %sret */
    int phi_count;
} Gen;

static Gen *G;

static char *fmt_dup(const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    return xstrndup(tmp, strlen(tmp));
}

static char *fresh(void) { return fmt_dup("t%d", G->tmp++); }

static Local *find_local(const char *n) {
    for (int i = G->nlocals - 1; i >= 0; i--) if (!strcmp(G->locals[i].llname, n)) return &G->locals[i];
    return NULL;
}

static Local *def_local(const char *llname, Type *t, const char *rname) {
    if (G->nlocals == G->caplocals) {
        G->caplocals = G->caplocals ? G->caplocals * 2 : 256;
        G->locals = realloc(G->locals, sizeof(Local) * (size_t)G->caplocals);
    }
    Local *l = &G->locals[G->nlocals++];
    memset(l, 0, sizeof *l);
    l->llname = xstrndup(llname, strlen(llname));
    l->type = t;
    l->rname = xstrndup(rname, strlen(rname));
    return l;
}

#define EMIT(...) bf(&G->body, __VA_ARGS__)

static char *new_slot(int64_t size, int64_t align) {
    if (size < 1) size = 1;
    if (align < 1) align = 1;
    if (align > 16) align = 16;
    int k = G->nslots++;
    bf(&G->slots, "  slot %d: size=%lld align=%lld\n", k, (long long)size, (long long)align);
    char *r = fresh();
    EMIT("  %%%s = slotaddr %d\n", r, k);
    return r;
}

static char *iconst(const char *ty, int64_t v) {
    char *r = fresh();
    EMIT("  %%%s = iconst.%s %lld\n", r, ty, (long long)v);
    return r;
}

static char *ptr_add(const char *base, int64_t off) {
    if (off == 0) return xstrndup(base, strlen(base));
    char *c = iconst("i64", off);
    char *r = fresh();
    EMIT("  %%%s = ptradd %%%s, %%%s\n", r, base, c);
    return r;
}

static char *mat_value(Val *v);

/* a plain scalar constant as a Raicho value */
static char *mat_scalar_const(Val *v) {
    Type *t = v->type;
    switch (v->kind) {
        case V_INT: {
            if (t->kind == T_PTR) {
                char *i = iconst("i64", v->ival);
                char *r = fresh();
                EMIT("  %%%s = inttoptr.ptr %%%s\n", r, i);
                return r;
            }
            return iconst(rt_name(t), t->kind == T_I1 ? (v->ival & 1) : v->ival);
        }
        case V_FP: {
            char *r = fresh();
            EMIT("  %%%s = fconst.%s 0x%llx\n", r, rt_name(t), (unsigned long long)v->bits);
            return r;
        }
        case V_NULL: {
            char *i = iconst("i64", 0);
            char *r = fresh();
            EMIT("  %%%s = inttoptr.ptr %%%s\n", r, i);
            return r;
        }
        case V_UNDEF: case V_ZERO: {
            if (t->kind == T_PTR) {
                char *i = iconst("i64", 0);
                char *r = fresh();
                EMIT("  %%%s = inttoptr.ptr %%%s\n", r, i);
                return r;
            }
            if (is_float(t)) {
                char *r = fresh();
                EMIT("  %%%s = fconst.%s 0x0\n", r, rt_name(t));
                return r;
            }
            return iconst(rt_name(t), 0);
        }
        case V_GLOBAL: {
            char *r = fresh();
            EMIT("  %%%s = globaladdr ", r);
            put_sym(&G->body, v->name);
            EMIT("\n");
            return r;
        }
        default: die("internal: not a scalar constant");
    }
    return NULL;
}

static void store_scalar(Type *t, const char *addr, const char *val, int vol) {
    EMIT("  store.%s %%%s, %%%s%s\n", rt_name(t), addr, val, vol ? " volatile" : "");
}

static char *load_scalar(Type *t, const char *addr, int vol) {
    char *r = fresh();
    EMIT("  %%%s = load.%s %%%s%s\n", r, rt_name(t), addr, vol ? " volatile" : "");
    return r;
}

static void copy_bytes(const char *dst, const char *src, int64_t n) {
    if (n <= 0) return;
    char *c = iconst("i64", n);
    EMIT("  memcpy %%%s, %%%s, %%%s\n", dst, src, c);
}

/* writes a constant aggregate into memory at addr */
static void store_const_agg(Val *v, const char *addr) {
    Type *t = v->type;
    layout(t);
    if (v->kind == V_ZERO || v->kind == V_UNDEF) {
        if (v->kind == V_ZERO) {
            char *z = iconst("i8", 0);
            char *n = iconst("i64", t->size);
            EMIT("  memset %%%s, %%%s, %%%s\n", addr, z, n);
        }
        return;
    }
    if (v->kind != V_AGG) die("internal: not an aggregate constant");
    for (int i = 0; i < v->nelems; i++) {
        int64_t eo = t->kind == T_STRUCT ? t->offs[i] : (int64_t)i * t->elems[0]->size;
        Val *e = v->elems[i];
        char *ea = ptr_add(addr, eo);
        if (is_agg(e->type)) store_const_agg(e, ea);
        else {
            char *x = mat_scalar_const(e);
            store_scalar(e->type, ea, x, 0);
        }
    }
}

/* the Raicho name of an operand; an aggregate is the address of its slot */
static char *mat_value(Val *v) {
    if (v->kind == V_LOCAL) {
        Local *l = find_local(v->name);
        if (!l) die("unknown local %%%s in @%s", v->name, G->fb->name);
        return l->rname;
    }
    if (is_agg(v->type)) {
        char *s = new_slot(tsize(v->type), talign(v->type));
        store_const_agg(v, s);
        return s;
    }
    return mat_scalar_const(v);
}

/* the slot address of an aggregate operand; a pair is not an aggregate */
static Local *as_pair(Val *v) {
    if (v->kind != V_LOCAL) return NULL;
    Local *l = find_local(v->name);
    return l && l->pair ? l : NULL;
}

static int64_t gep_offset_const(Type *t, Val **idx, int n, int *dynamic, char **dynname) {
    /* returns the constant byte offset; the first index may be dynamic */
    int64_t off = 0;
    *dynamic = 0;
    Type *cur = t;
    for (int k = 0; k < n; k++) {
        Val *ix = idx[k];
        if (k == 0) {
            if (ix->kind == V_INT) off += ix->ival * tsize(t);
            else {
                *dynamic = 1;
                *dynname = mat_value(ix);
            }
            continue;
        }
        if (cur->kind == T_STRUCT) {
            if (ix->kind != V_INT) die("a struct index must be constant");
            layout(cur);
            off += cur->offs[ix->ival];
            cur = cur->elems[ix->ival];
        } else if (cur->kind == T_ARRAY) {
            if (ix->kind != V_INT) die("dynamic array index in getelementptr is not supported");
            off += ix->ival * tsize(cur->elems[0]);
            cur = cur->elems[0];
        } else die("bad getelementptr");
    }
    return off;
}

static const char *int_type_for_width(Type *t) { return rt_name(t); }

static char *to_i64(Val *v, const char *r) {
    Type *t = v->type;
    if (t->kind == T_I64) return xstrndup(r, strlen(r));
    char *x = fresh();
    if (t->kind == T_I1) EMIT("  %%%s = zext.i64 %%%s\n", x, r);
    else EMIT("  %%%s = sext.i64 %%%s\n", x, r);
    return x;
}

/* ---- edges: branch arguments for the phis of the target ---- */

typedef struct {
    Block *blk;
} BlkRef;

static Block *find_block(const char *name) {
    for (int i = 0; i < G->fb->nblocks; i++) if (!strcmp(G->fb->blocks[i]->name, name)) return G->fb->blocks[i];
    die("unknown block %s in @%s", name, G->fb->name);
    return NULL;
}

static char *block_rname(Block *b) {
    if (b->id == 0) return fmt_dup("entry");
    return fmt_dup("b%d", b->id);
}

/* Value names of the phi inputs coming from block `from` into `to` are computed before the branch; `argsout` is
   the text of the edge ("b3(%a, %b)") */
static char *make_edge(Block *from, const char *to_name) {
    Block *to = find_block(to_name);
    Buf e = {0};
    bf(&e, "%s(", block_rname(to));
    int first = 1;
    for (int k = 0; k < to->nins; k++) {
        Ins *p = to->ins[k];
        if (strcmp(p->op, "phi")) break;
        Incoming *in = NULL;
        for (int j = 0; j < p->ninc; j++) if (!strcmp(p->inc[j].label, from->name)) { in = &p->inc[j]; break; }
        if (!in) die("phi %%%s in %s has no input for %s", p->res, to->name, from->name);
        char *v = mat_value(in->val);
        if (!first) bstr(&e, ", ");
        first = 0;
        bf(&e, "%%%s", v);
    }
    bstr(&e, ")");
    return e.p;
}

/* ---- calls ---- */

static void emit_sig_params(Buf *b, Type *ret, Type **pt, int n, int declared) {
    int first = 1;
    if (is_agg(ret) && !declared) { bstr(b, "ptr"); first = 0; }
    for (int i = 0; i < n; i++) {
        Type *t = pt[i];
        if (is_agg(t)) {
            if (declared) {
                Leaf *lv = NULL;
                int nl = 0, cap = 0;
                leaves(t, 0, &lv, &nl, &cap);
                for (int k = 0; k < nl; k++) {
                    if (!first) bstr(b, ", ");
                    first = 0;
                    bstr(b, rt_name(lv[k].t));
                }
            } else {
                if (!first) bstr(b, ", ");
                first = 0;
                bstr(b, "ptr");
            }
        } else {
            if (!first) bstr(b, ", ");
            first = 0;
            bstr(b, rt_name(t));
        }
    }
}

static const char *ret_rname(Type *ret, int declared_agg) {
    (void)declared_agg;
    if (ret->kind == T_VOID || is_agg(ret)) return "void";
    return rt_name(ret);
}

static void gen_call(Ins *i) {
    /* intrinsics */
    if (i->callee && !strncmp(i->callee, "llvm.", 5)) {
        const char *n = i->callee + 5;
        const char *ovf = strstr(n, ".with.overflow.");
        if (ovf) {
            char kind[16];
            size_t kl = (size_t)(ovf - n);
            memcpy(kind, n, kl);
            kind[kl] = 0; /* sadd, uadd, ssub, usub, smul, umul */
            Type *t = i->argtypes[0];
            char *a = mat_value(i->ops[0]), *b = mat_value(i->ops[1]);
            const char *tn = rt_name(t);
            char *v = fresh(), *f = fresh();
            const char *base = kind[1] == 'a' ? "add" : kind[1] == 's' ? "sub" : "mul";
            EMIT("  %%%s = %s.%s %%%s, %%%s\n", v, base, tn, a, b);
            EMIT("  %%%s = %s_ovf.%s %%%s, %%%s\n", f, kind, tn, a, b);
            Local *l = def_local(i->res, i->fnret, v);
            l->rname2 = f;
            l->pair = 1;
            return;
        }
        if (!strncmp(n, "memmove", 7) || !strncmp(n, "memcpy", 6)) {
            char *d = mat_value(i->ops[0]), *s = mat_value(i->ops[1]), *c = mat_value(i->ops[2]);
            EMIT("  %s %%%s, %%%s, %%%s\n", n[3] == 'm' ? "memmove" : "memcpy", d, s, c);
            return;
        }
        if (!strncmp(n, "memset", 6)) {
            char *d = mat_value(i->ops[0]), *s = mat_value(i->ops[1]), *c = mat_value(i->ops[2]);
            EMIT("  memset %%%s, %%%s, %%%s\n", d, s, c);
            return;
        }
        if (!strncmp(n, "trap", 4)) {
            EMIT("  trap 0\n");
            return;
        }
        if (!strncmp(n, "sqrt.f64", 8) || !strncmp(n, "fabs.f64", 8) || !strncmp(n, "floor.f64", 9) ||
            !strncmp(n, "ceil.f64", 8) || !strncmp(n, "trunc.f64", 9)) {
            char *a = mat_value(i->ops[0]);
            char *r = fresh();
            const char *m = n[0] == 's' ? "fsqrt" : n[0] == 'f' ? "fabs" : n[0] == 'c' ? "fceil" : n[1] == 'l' ? "ffloor" : "ftrunc";
            if (!strncmp(n, "floor", 5)) m = "ffloor";
            if (!strncmp(n, "trunc", 5)) m = "ftrunc";
            EMIT("  %%%s = %s.f64 %%%s\n", r, m, a);
            def_local(i->res, i->fnret, r);
            return;
        }
        if (!strncmp(n, "lifetime", 8) || !strncmp(n, "dbg", 3) || !strncmp(n, "assume", 6)) return;
        die("unsupported intrinsic @%s", i->callee);
    }
    FuncInfo *fi = i->callee ? find_func(i->callee) : NULL;
    int declared = fi ? !fi->defined : 0;
    Type *ret = i->fnret;
    Buf args = {0};
    int na = 0;
    char *sretslot = NULL;
    int first = 1;
    if (is_agg(ret) && !declared) {
        sretslot = new_slot(tsize(ret), talign(ret));
        bf(&args, "%%%s", sretslot);
        first = 0;
        na++;
    }
    int firstop = i->indirect ? 1 : 0;
    Buf sigp = {0};
    int sigfirst = 1;
    if (is_agg(ret) && !declared) { bstr(&sigp, "ptr"); sigfirst = 0; }
    for (int k = firstop; k < i->nops; k++) {
        Val *v = i->ops[k];
        Type *t = i->argtypes[k - firstop];
        char *r = mat_value(v);
        if (is_agg(t) && declared) {
            Leaf *lv = NULL;
            int nl = 0, cap = 0;
            leaves(t, 0, &lv, &nl, &cap);
            for (int j = 0; j < nl; j++) {
                char *a = ptr_add(r, lv[j].off);
                char *x = load_scalar(lv[j].t, a, 0);
                if (!first) bstr(&args, ", ");
                first = 0;
                bf(&args, "%%%s", x);
                if (!sigfirst) bstr(&sigp, ", ");
                sigfirst = 0;
                bstr(&sigp, rt_name(lv[j].t));
            }
        } else {
            if (!first) bstr(&args, ", ");
            first = 0;
            bf(&args, "%%%s", r);
            if (!sigfirst) bstr(&sigp, ", ");
            sigfirst = 0;
            bstr(&sigp, is_agg(t) ? "ptr" : rt_name(t));
        }
    }
    const char *rtn = is_agg(ret) ? "void" : ret->kind == T_VOID ? "void" : rt_name(ret);
    char *res = NULL;
    if (i->indirect) {
        Local *fp = find_local(i->ops[0]->name);
        if (!fp) die("unknown function pointer %%%s", i->ops[0]->name);
        if (strcmp(rtn, "void")) { res = fresh(); EMIT("  %%%s = call_indirect %%%s, sig(%s) -> %s cc=c(%s)\n", res, fp->rname, sigp.p ? sigp.p : "", rtn, args.p ? args.p : ""); }
        else EMIT("  call_indirect %%%s, sig(%s) -> void cc=c(%s)\n", fp->rname, sigp.p ? sigp.p : "", args.p ? args.p : "");
    } else {
        if (!fi) die("call of the unknown function @%s", i->callee);
        if (strcmp(rtn, "void")) {
            res = fresh();
            EMIT("  %%%s = call ", res);
        } else EMIT("  call ");
        put_sym(&G->body, i->callee);
        EMIT("(%s)\n", args.p ? args.p : "");
    }
    if (i->res) {
        if (is_agg(ret)) {
            if (declared) die("a declared function @%s returns an aggregate", i->callee);
            def_local(i->res, ret, sretslot);
        } else if (res) def_local(i->res, ret, res);
    }
}

/* ---- instructions ---- */

static void gen_icmp(Ins *i) {
    const char *p = i->pred;
    Type *t = i->type;
    char *a = mat_value(i->ops[0]), *b = mat_value(i->ops[1]);
    const char *tn = t->kind == T_PTR ? "i64" : rt_name(t);
    if (t->kind == T_PTR) {
        char *a2 = fresh(), *b2 = fresh();
        EMIT("  %%%s = ptrtoint.i64 %%%s\n", a2, a);
        EMIT("  %%%s = ptrtoint.i64 %%%s\n", b2, b);
        a = a2;
        b = b2;
    }
    const char *m = NULL;
    int swap = 0;
    if (!strcmp(p, "eq")) m = "eq";
    else if (!strcmp(p, "ne")) m = "ne";
    else if (!strcmp(p, "ult")) m = "ult";
    else if (!strcmp(p, "ule")) m = "ule";
    else if (!strcmp(p, "slt")) m = "slt";
    else if (!strcmp(p, "sle")) m = "sle";
    else if (!strcmp(p, "ugt")) { m = "ult"; swap = 1; }
    else if (!strcmp(p, "uge")) { m = "ule"; swap = 1; }
    else if (!strcmp(p, "sgt")) { m = "slt"; swap = 1; }
    else if (!strcmp(p, "sge")) { m = "sle"; swap = 1; }
    else die("unsupported icmp predicate %s", p);
    char *r = fresh();
    EMIT("  %%%s = %s.%s %%%s, %%%s\n", r, m, tn, swap ? b : a, swap ? a : b);
    def_local(i->res, ti1, r);
}

static void gen_fcmp(Ins *i) {
    const char *p = i->pred;
    Type *t = i->type;
    char *a = mat_value(i->ops[0]), *b = mat_value(i->ops[1]);
    const char *tn = rt_name(t);
    char *r = fresh();
    if (!strcmp(p, "oeq")) EMIT("  %%%s = fcmp.eq.%s %%%s, %%%s\n", r, tn, a, b);
    else if (!strcmp(p, "olt")) EMIT("  %%%s = fcmp.lt.%s %%%s, %%%s\n", r, tn, a, b);
    else if (!strcmp(p, "ole")) EMIT("  %%%s = fcmp.le.%s %%%s, %%%s\n", r, tn, a, b);
    else if (!strcmp(p, "ogt")) EMIT("  %%%s = fcmp.lt.%s %%%s, %%%s\n", r, tn, b, a);
    else if (!strcmp(p, "oge")) EMIT("  %%%s = fcmp.le.%s %%%s, %%%s\n", r, tn, b, a);
    else if (!strcmp(p, "uno")) EMIT("  %%%s = fcmp.uno.%s %%%s, %%%s\n", r, tn, a, b);
    else if (!strcmp(p, "ord")) {
        char *u = fresh();
        EMIT("  %%%s = fcmp.uno.%s %%%s, %%%s\n", u, tn, a, b);
        EMIT("  %%%s = xor.i8 %%%s, %%%s\n", r, u, iconst("i8", 1));
    } else if (!strcmp(p, "une")) {
        char *e = fresh();
        EMIT("  %%%s = fcmp.eq.%s %%%s, %%%s\n", e, tn, a, b);
        EMIT("  %%%s = xor.i8 %%%s, %%%s\n", r, e, iconst("i8", 1));
    } else die("unsupported fcmp predicate %s", p);
    def_local(i->res, ti1, r);
}

static void gen_cast(Ins *i) {
    const char *op = i->op;
    Type *from = i->type, *to = i->type2;
    char *a = mat_value(i->ops[0]);
    char *r;
    if (!strcmp(op, "bitcast") && from->kind == to->kind) { def_local(i->res, to, a); return; }
    if (!strcmp(op, "zext")) {
        if (from->kind == T_I1 && to->kind == T_I8) { def_local(i->res, to, a); return; }
        r = fresh();
        EMIT("  %%%s = zext.%s %%%s\n", r, rt_name(to), a);
    } else if (!strcmp(op, "sext")) {
        if (from->kind == T_I1) {
            char *z = a;
            if (to->kind != T_I8) { z = fresh(); EMIT("  %%%s = zext.%s %%%s\n", z, rt_name(to), a); }
            r = fresh();
            EMIT("  %%%s = neg.%s %%%s\n", r, rt_name(to), z);
        } else {
            r = fresh();
            EMIT("  %%%s = sext.%s %%%s\n", r, rt_name(to), a);
        }
    } else if (!strcmp(op, "trunc")) {
        if (to->kind == T_I1) {
            char *t8 = a;
            if (from->kind != T_I8) { t8 = fresh(); EMIT("  %%%s = trunc.i8 %%%s\n", t8, a); }
            r = fresh();
            EMIT("  %%%s = and.i8 %%%s, %%%s\n", r, t8, iconst("i8", 1));
        } else {
            r = fresh();
            EMIT("  %%%s = trunc.%s %%%s\n", r, rt_name(to), a);
        }
    } else {
        r = fresh();
        EMIT("  %%%s = %s.%s %%%s\n", r, op, rt_name(to), a);
    }
    def_local(i->res, to, r);
}

static void gen_extract(Ins *i) {
    Val *src = i->ops[0];
    Local *pr = as_pair(src);
    if (pr) {
        def_local(i->res, i->idx[0] == 0 ? pr->type->elems[0] : ti1, i->idx[0] == 0 ? pr->rname : pr->rname2);
        return;
    }
    char *base = mat_value(src);
    Type *t = i->type;
    int64_t off = 0;
    for (int k = 0; k < i->nidx; k++) {
        layout(t);
        if (t->kind == T_STRUCT) { off += t->offs[i->idx[k]]; t = t->elems[i->idx[k]]; }
        else { off += i->idx[k] * tsize(t->elems[0]); t = t->elems[0]; }
    }
    char *a = ptr_add(base, off);
    if (is_agg(t)) {
        def_local(i->res, t, a);
    } else {
        def_local(i->res, t, load_scalar(t, a, 0));
    }
}

static void gen_insert(Ins *i) {
    Type *t = i->type;
    char *slot = new_slot(tsize(t), talign(t));
    if (i->ops[0]->kind == V_UNDEF) {
        /* nothing to copy */
    } else if (i->ops[0]->kind == V_ZERO) {
        store_const_agg(i->ops[0], slot);
    } else {
        char *src = mat_value(i->ops[0]);
        copy_bytes(slot, src, tsize(t));
    }
    Type *ct = t;
    int64_t off = 0;
    for (int k = 0; k < i->nidx; k++) {
        layout(ct);
        if (ct->kind == T_STRUCT) { off += ct->offs[i->idx[k]]; ct = ct->elems[i->idx[k]]; }
        else { off += i->idx[k] * tsize(ct->elems[0]); ct = ct->elems[0]; }
    }
    char *a = ptr_add(slot, off);
    char *v = mat_value(i->ops[1]);
    if (is_agg(ct)) copy_bytes(a, v, tsize(ct));
    else store_scalar(ct, a, v, 0);
    def_local(i->res, t, slot);
}

static void gen_ins(Block *blk, Ins *i) {
    const char *op = i->op;
    if (!strcmp(op, "alloca")) {
        int64_t al = i->align ? i->align : talign(i->type);
        int64_t n = 1;
        if (i->nops && i->ops[0]->kind == V_INT) n = i->ops[0]->ival;
        char *s = new_slot(tsize(i->type) * n, al);
        def_local(i->res, tptr, s);
    } else if (!strcmp(op, "load")) {
        char *p = mat_value(i->ops[0]);
        if (is_agg(i->type)) {
            char *s = new_slot(tsize(i->type), talign(i->type));
            copy_bytes(s, p, tsize(i->type));
            def_local(i->res, i->type, s);
        } else {
            def_local(i->res, i->type, load_scalar(i->type, p, i->flags & 1));
        }
    } else if (!strcmp(op, "store")) {
        char *p = mat_value(i->ops[1]);
        if (is_agg(i->type)) {
            if (i->ops[0]->kind == V_AGG || i->ops[0]->kind == V_ZERO) store_const_agg(i->ops[0], p);
            else if (i->ops[0]->kind != V_UNDEF) copy_bytes(p, mat_value(i->ops[0]), tsize(i->type));
        } else {
            store_scalar(i->type, p, mat_value(i->ops[0]), i->flags & 1);
        }
    } else if (!strcmp(op, "getelementptr")) {
        char *base = mat_value(i->ops[0]);
        int dyn = 0;
        char *dn = NULL;
        int64_t off = gep_offset_const(i->type, i->ops + 1, i->nops - 1, &dyn, &dn);
        char *r = base;
        if (dyn) {
            char *ix = to_i64(i->ops[1], dn);
            char *sz = iconst("i64", tsize(i->type));
            char *m = fresh();
            EMIT("  %%%s = mul.i64 %%%s, %%%s\n", m, ix, sz);
            char *a = fresh();
            EMIT("  %%%s = ptradd %%%s, %%%s\n", a, base, m);
            r = a;
        }
        r = ptr_add(r, off);
        def_local(i->res, tptr, r);
    } else if (!strcmp(op, "add") || !strcmp(op, "sub") || !strcmp(op, "mul") || !strcmp(op, "sdiv") ||
               !strcmp(op, "udiv") || !strcmp(op, "srem") || !strcmp(op, "urem") || !strcmp(op, "and") ||
               !strcmp(op, "or") || !strcmp(op, "xor") || !strcmp(op, "shl") || !strcmp(op, "lshr") ||
               !strcmp(op, "ashr") || !strcmp(op, "fadd") || !strcmp(op, "fsub") || !strcmp(op, "fmul") ||
               !strcmp(op, "fdiv")) {
        char *a = mat_value(i->ops[0]), *b = mat_value(i->ops[1]);
        char *r = fresh();
        EMIT("  %%%s = %s.%s %%%s, %%%s\n", r, op, rt_name(i->type), a, b);
        def_local(i->res, i->type, r);
    } else if (!strcmp(op, "fneg")) {
        char *a = mat_value(i->ops[0]);
        char *r = fresh();
        EMIT("  %%%s = fneg.%s %%%s\n", r, rt_name(i->type), a);
        def_local(i->res, i->type, r);
    } else if (!strcmp(op, "icmp")) gen_icmp(i);
    else if (!strcmp(op, "fcmp")) gen_fcmp(i);
    else if (!strcmp(op, "select")) {
        char *c = mat_value(i->ops[0]), *a = mat_value(i->ops[1]), *b = mat_value(i->ops[2]);
        char *r = fresh();
        EMIT("  %%%s = select.%s %%%s, %%%s, %%%s\n", r, is_agg(i->type) ? "ptr" : rt_name(i->type), c, a, b);
        def_local(i->res, i->type, r);
    } else if (!strcmp(op, "zext") || !strcmp(op, "sext") || !strcmp(op, "trunc") || !strcmp(op, "sitofp") ||
               !strcmp(op, "uitofp") || !strcmp(op, "fptosi") || !strcmp(op, "fptoui") || !strcmp(op, "fpext") ||
               !strcmp(op, "fptrunc") || !strcmp(op, "bitcast") || !strcmp(op, "ptrtoint") || !strcmp(op, "inttoptr")) {
        gen_cast(i);
    } else if (!strcmp(op, "call")) gen_call(i);
    else if (!strcmp(op, "extractvalue")) gen_extract(i);
    else if (!strcmp(op, "insertvalue")) gen_insert(i);
    else if (!strcmp(op, "br")) {
        if (i->nlabels == 1) {
            char *e = make_edge(blk, i->labels[0]);
            EMIT("  br %s\n", e);
        } else {
            char *c = mat_value(i->ops[0]);
            char *e0 = make_edge(blk, i->labels[0]);
            char *e1 = make_edge(blk, i->labels[1]);
            EMIT("  brif %%%s, %s, %s\n", c, e0, e1);
        }
    } else if (!strcmp(op, "switch")) {
        char *v = mat_value(i->ops[0]);
        Buf s = {0};
        char *e = make_edge(blk, i->labels[0]);
        bf(&s, "default %s", e);
        for (int k = 1; k < i->nlabels; k++) {
            char *ek = make_edge(blk, i->labels[k]);
            bf(&s, ", case %lld: %s", (long long)i->cases[k], ek);
        }
        EMIT("  switch.%s %%%s, %s\n", rt_name(i->type), v, s.p);
    } else if (!strcmp(op, "ret")) {
        if (i->type->kind == T_VOID) EMIT("  ret\n");
        else if (is_agg(i->type)) {
            char *v = mat_value(i->ops[0]);
            copy_bytes("sret", v, tsize(i->type));
            EMIT("  ret\n");
        } else {
            EMIT("  ret %%%s\n", mat_value(i->ops[0]));
        }
    } else if (!strcmp(op, "unreachable")) {
        EMIT("  unreachable\n");
    } else {
        die("cannot generate `%s`", op);
    }
}

static void copy_param(Buf *pre, const char *dst, const char *src, const char *ty) {
    if (!strcmp(ty, "ptr")) bf(pre, "  %%%s = ptradd %%%s, 0\n", dst, src);
    else if (!strcmp(ty, "f32") || !strcmp(ty, "f64")) {
        bf(pre, "  %%%s_n = fneg.%s %%%s\n", dst, ty, src);
        bf(pre, "  %%%s = fneg.%s %%%s_n\n", dst, ty, dst);
    } else bf(pre, "  %%%s = or.%s %%%s, 0\n", dst, ty, src);
}

static void gen_function(FuncBody *fb) {
    Gen g;
    memset(&g, 0, sizeof g);
    G = &g;
    g.fb = fb;
    FuncInfo *fi = find_func(fb->name);
    (void)fi;
    /* the entry block: parameters */
    Buf head = {0};
    bstr(&head, "func ");
    put_sym(&head, fb->name);
    bstr(&head, "(");
    emit_sig_params(&head, fb->ret, fb->ptypes, fb->nparams, 0);
    bf(&head, ") -> %s cc=c {\n", is_agg(fb->ret) ? "void" : fb->ret->kind == T_VOID ? "void" : rt_name(fb->ret));
    /* pre-scan: names of phi results become block parameters */
    Buf blocks = {0};
    for (int bi = 0; bi < fb->nblocks; bi++) {
        Block *b = fb->blocks[bi];
        g.body.n = 0;
        if (g.body.p) g.body.p[0] = 0;
        char *bn = block_rname(b);
        Buf params = {0};
        Buf pre = {0};
        int first = 1;
        if (bi == 0) {
            if (is_agg(fb->ret)) {
                bstr(&params, "%in_sret: ptr");
                copy_param(&pre, "sret", "in_sret", "ptr");
                first = 0;
            }
            for (int p = 0; p < fb->nparams; p++) {
                if (!first) bstr(&params, ", ");
                first = 0;
                Type *t = fb->ptypes[p];
                const char *tn = is_agg(t) ? "ptr" : rt_name(t);
                char *rn = fmt_dup("p%d", p);
                bf(&params, "%%in_%s: %s", rn, tn);
                char *in = fmt_dup("in_%s", rn);
                copy_param(&pre, rn, in, tn);
                def_local(fb->pnames[p], t, rn);
            }
        }
        for (int k = 0; k < b->nins; k++) {
            Ins *p = b->ins[k];
            if (strcmp(p->op, "phi")) break;
            if (!first) bstr(&params, ", ");
            first = 0;
            char *rn = fmt_dup("ph%d", g.phi_count++);
            {
                const char *pty = is_agg(p->type) ? "ptr" : rt_name(p->type);
                bf(&params, "%%in_%s: %s", rn, pty);
                char *in = fmt_dup("in_%s", rn);
                copy_param(&pre, rn, in, pty);
            }
            def_local(p->res, p->type, rn);
        }
        bf(&blocks, "%s(%s):\n", bn, params.p ? params.p : "");
        bput(&blocks, pre.p ? pre.p : "", pre.n);
        int start = 0;
        while (start < b->nins && !strcmp(b->ins[start]->op, "phi")) start++;
        for (int k = start; k < b->nins; k++) gen_ins(b, b->ins[k]);
        bput(&blocks, g.body.p ? g.body.p : "", g.body.n);
    }
    bput(&out_funcs, head.p, head.n);
    bput(&out_funcs, g.slots.p ? g.slots.p : "", g.slots.n);
    bput(&out_funcs, blocks.p ? blocks.p : "", blocks.n);
    bstr(&out_funcs, "}\n\n");
    G = NULL;
}

/* ------------------------------------------------------------------ top level */

static void skip_to_eol(void) {
    while (L.pos < L.len && L.s[L.pos] != '\n') L.pos++;
}

static void parse_params(Type ***pt, char ***pn, int *n, int *vararg, int named) {
    Type *tmp[256];
    char *nm[256];
    int k = 0;
    *vararg = 0;
    need_ch('(');
    if (!eat_ch(')')) {
        do {
            if (eat_word("...")) { *vararg = 1; continue; }
            if (peekc() == '.') { L.pos += 3; *vararg = 1; continue; }
            Type *t = parse_type();
            skip_attrs();
            char *name = NULL;
            if (named && peekc() == '%') { L.pos++; name = read_name(); }
            if (k == 256) fail_at("too many parameters");
            tmp[k] = t;
            nm[k] = name;
            k++;
        } while (eat_ch(','));
        need_ch(')');
    }
    *pt = xalloc(sizeof(Type *) * (size_t)(k + 1));
    *pn = xalloc(sizeof(char *) * (size_t)(k + 1));
    memcpy(*pt, tmp, sizeof(Type *) * (size_t)k);
    memcpy(*pn, nm, sizeof(char *) * (size_t)k);
    *n = k;
}

static void emit_decl(FuncInfo *f) {
    bstr(&out_decls, "func ");
    put_sym(&out_decls, f->name);
    bstr(&out_decls, "(");
    emit_sig_params(&out_decls, f->ret, f->ptypes, f->nparams, 1);
    bf(&out_decls, ") -> %s cc=c%s link=extern_decl\n", ret_rname(f->ret, 1), "");
}

static void skip_fn_attrs(void) {
    for (;;) {
        int c = peekc();
        if (c == '{' || c == -1) return;
        if (c == '#') { L.pos++; read_word(); continue; }
        if (c == '!') { skip_to_eol(); return; }
        size_t save = L.pos;
        char *w = read_word();
        (void)save;
        (void)w;
    }
}

static int prescan;

static void skip_body(void) {
    int depth = 0;
    do {
        int c = L.s[L.pos];
        if (c == '{') depth++;
        if (c == '}') depth--;
        if (c == '\n') L.line++;
        L.pos++;
    } while (depth > 0 && L.pos < L.len);
}

static void translate(void) {
    for (;;) {
        int c = peekc();
        if (c == -1) break;
        if (c == '@') {
            L.pos++;
            char *name = read_name();
            need_ch('=');
            if (prescan) { skip_to_eol(); continue; }
            int is_const = 0;
            for (;;) {
                if (eat_word("private") || eat_word("internal") || eat_word("external") || eat_word("linkonce_odr") ||
                    eat_word("weak") || eat_word("hidden") || eat_word("dso_local") || eat_word("unnamed_addr") ||
                    eat_word("local_unnamed_addr") || eat_word("common"))
                    continue;
                break;
            }
            if (eat_word("constant")) is_const = 1;
            else need_word("global");
            Type *t = parse_type();
            int has_init = 1;
            if (peekc() == ',' || peekc() == '\n') has_init = 0;
            /* an initializer is on the same line: a value starts with a digit, c", [, {, or a word */
            emit_global(name, t, is_const, has_init);
            /* skip `, align N` */
            while (eat_ch(',')) { skip_ws(); read_word(); if (isdigit(peekc())) read_int(); }
            continue;
        }
        if (eat_word("declare")) {
            skip_attrs();
            Type *ret = parse_type();
            need_ch('@');
            char *name = read_name();
            Type **pt;
            char **pn;
            int n, va;
            parse_params(&pt, &pn, &n, &va, 0);
            skip_to_eol();
            FuncInfo *f = add_func(name);
            f->ret = ret;
            f->ptypes = pt;
            f->nparams = n;
            f->vararg = va;
            continue;
        }
        if (eat_word("define")) {
            while (eat_word("internal") || eat_word("private") || eat_word("dso_local") || eat_word("linkonce_odr") ||
                   eat_word("noundef") || eat_word("hidden"))
                ;
            Type *ret = parse_type();
            need_ch('@');
            char *name = read_name();
            Type **pt;
            char **pn;
            int n, va;
            parse_params(&pt, &pn, &n, &va, 1);
            skip_fn_attrs();
            FuncInfo *f = add_func(name);
            f->ret = ret;
            f->ptypes = pt;
            f->nparams = n;
            f->defined = 1;
            if (prescan) { skip_ws(); skip_body(); continue; }
            FuncBody *fb = parse_body(name, ret, pt, pn, n);
            gen_function(fb);
            continue;
        }
        if (eat_word("source_filename") || eat_word("target") || eat_word("attributes") || c == '!' || c == '%') {
            skip_to_eol();
            continue;
        }
        fail_at("unexpected top-level item");
    }
}

int main(int argc, char **argv) {
    const char *in = NULL, *outp = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (!in) in = argv[i];
        else die("usage: llvm2rch in.ll -o out.rcht");
    }
    if (!in || !outp) die("usage: llvm2rch in.ll -o out.rcht");
    FILE *f = fopen(in, "rb");
    if (!f) die("cannot read %s", in);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *src = xalloc((size_t)sz + 1);
    if (fread(src, 1, (size_t)sz, f) != (size_t)sz) die("read error");
    fclose(f);
    L.s = src;
    L.len = (size_t)sz;
    L.line = 1;
    tvoid = mk(T_VOID); ti1 = mk(T_I1); ti8 = mk(T_I8); ti16 = mk(T_I16); ti32 = mk(T_I32); ti64 = mk(T_I64);
    tfloat = mk(T_FLOAT); tdouble = mk(T_DOUBLE); tptr = mk(T_PTR);
    prescan = 1;
    translate();
    prescan = 0;
    L.pos = 0;
    L.line = 1;
    translate();
    /* declarations of the functions that are called but not defined here */
    for (int i = 0; i < nfuncs; i++) {
        if (!funcs[i].defined && strncmp(funcs[i].name, "llvm.", 5)) emit_decl(&funcs[i]);
    }
    FILE *o = fopen(outp, "wb");
    if (!o) die("cannot write %s", outp);
    fwrite(out_decls.p ? out_decls.p : "", 1, out_decls.n, o);
    fwrite("\n", 1, 1, o);
    fwrite(out_globals.p ? out_globals.p : "", 1, out_globals.n, o);
    fwrite("\n", 1, 1, o);
    fwrite(out_funcs.p ? out_funcs.p : "", 1, out_funcs.n, o);
    fclose(o);
    return 0;
}
