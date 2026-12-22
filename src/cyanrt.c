/* Cyan runtime library implementation — freestanding (no system headers).
 * Shared by cyanvm (interpreter + JIT) and AOT-compiled programs.
 *
 * Runtime model (v1.0.1):
 *  - integers: 64-bit, wrapping arithmetic
 *  - strings : handle to a shared mutable byte buffer (CStr).  `+=` appends
 *              in place (amortised O(1)); `+` allocates a new buffer.
 *  - arrays  : int64 array with the length stored in slot [-1]; out-of-range
 *              access and division by zero are fatal runtime errors (exit 70).
 */
#include "cyanrt.h"
#include "cyan_libc.h"

static int g_argc = 0;
static char **g_argv = 0;
static int g_eof = 0;

const unsigned char cyanrt_argc[NAT_COUNT] = {
    /*  0 PRINT        */ 1,
    /*  1 PRINT_INT    */ 1,
    /*  2 PRINT_STR    */ 1,
    /*  3 PUTS         */ 1,
    /*  4 READ_LINE    */ 0,
    /*  5 STR_LEN      */ 1,
    /*  6 STR_CONCAT   */ 2,
    /*  7 STR_EQ       */ 2,
    /*  8 STR_CMP      */ 2,
    /*  9 STR_SUB      */ 3,
    /* 10 STR_FIND     */ 2,
    /* 11 STR_UPPER    */ 1,
    /* 12 STR_LOWER    */ 1,
    /* 13 STR_REPLACE  */ 3,
    /* 14 STR_TRIM     */ 1,
    /* 15 STR_SPLIT    */ 2,
    /* 16 CHAR_AT      */ 2,
    /* 17 CHR          */ 1,
    /* 18 TO_INT       */ 1,
    /* 19 TO_STR       */ 1,
    /* 20 ABS          */ 1,
    /* 21 MIN          */ 2,
    /* 22 MAX          */ 2,
    /* 23 POW_I        */ 2,
    /* 24 ISQRT        */ 1,
    /* 25 GCD          */ 2,
    /* 26 TIME_MS      */ 0,
    /* 27 RAND         */ 0,
    /* 28 SLEEP_MS     */ 1,
    /* 29 EXIT         */ 1,
    /* 30 FILE_READ    */ 1,
    /* 31 FILE_WRITE   */ 2,
    /* 32 GETENV       */ 1,
    /* 33 ARG_COUNT    */ 0,
    /* 34 ARG_GET      */ 1,
    /* 35 STR_APPEND   */ 2,
    /* 36 STR_COPY     */ 1,
    /* 37 EOF          */ 0,
    /* 38 FILE_EXISTS  */ 1,
};

void cyanrt_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
}

static void *xmalloc(rt_size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "cyan: runtime error: out of memory\n");
        _exit(127);
    }
    return p;
}

void cyanrt_trap(const char *msg) {
    fflush(stdout);
    fprintf(stderr, "cyan: runtime error: %s\n", msg);
    _exit(70);
}

/* ---------------- arrays ---------------- */
int64_t *rt_newarr(int64_t n) {
    if (n < 0) cyanrt_trap("negative array size");
    int64_t *raw = (int64_t *)xmalloc((rt_size_t)(n + 1) * sizeof(int64_t));
    raw[0] = n;
    for (int64_t i = 1; i <= n; i++) raw[i] = 0;
    return raw + 1;
}
int64_t rt_arr_len(const int64_t *a) { return a ? a[-1] : 0; }
int64_t rt_arr_get(const int64_t *a, int64_t i) {
    if (!a) cyanrt_trap("null array dereference");
    if (i < 0 || i >= a[-1]) cyanrt_trap("array index out of bounds");
    return a[i];
}
void rt_arr_set(int64_t *a, int64_t i, int64_t v) {
    if (!a) cyanrt_trap("null array dereference");
    if (i < 0 || i >= a[-1]) cyanrt_trap("array index out of bounds");
    a[i] = v;
}

/* ---------------- strings (shared mutable buffers) ---------------- */
typedef struct CStr {
    int64_t len;
    int64_t cap;
    char *data;
} CStr;

static CStr *S(int64_t h) { return (CStr *)(intptr_t)h; }
static const char *sdata(int64_t h) {
    CStr *s = S(h);
    return (s && s->data) ? s->data : "";
}
static int64_t s_len(int64_t h) {
    CStr *s = S(h);
    return (s && s->data) ? s->len : 0;
}
static int64_t cstr_alloc(int64_t len, int64_t cap) {
    CStr *s = (CStr *)xmalloc(sizeof(CStr));
    if (cap < len + 1) cap = len + 1;
    s->len = len;
    s->cap = cap;
    s->data = (char *)xmalloc((rt_size_t)cap);
    s->data[len] = 0;
    return (int64_t)(intptr_t)s;
}
static void cstr_reserve(CStr *s, int64_t need) {
    if (need <= s->cap) return;
    int64_t nc = s->cap ? s->cap : 16;
    while (nc < need) nc *= 2;
    s->data = (char *)realloc(s->data, (rt_size_t)nc);
    if (!s->data) cyanrt_trap("out of memory");
    s->cap = nc;
}
static int64_t str_from_buf(const char *p, rt_size_t n) {
    int64_t h = cstr_alloc((int64_t)n, (int64_t)n * 2 + 16);
    CStr *s = S(h);
    if (n) memcpy(s->data, p, n);
    s->data[n] = 0;
    return h;
}
int64_t rt_str_from_literal(const char *cstr) {
    if (!cstr) cstr = "";
    return str_from_buf(cstr, strlen(cstr));
}
int64_t rt_str_concat(int64_t a, int64_t b) {
    int64_t la = s_len(a), lb = s_len(b);
    int64_t h = cstr_alloc(la + lb, (la + lb) * 2 + 16);
    CStr *r = S(h);
    if (la) memcpy(r->data, sdata(a), (rt_size_t)la);
    if (lb) memcpy(r->data + la, sdata(b), (rt_size_t)lb);
    r->data[la + lb] = 0;
    return h;
}
/* Append b to a IN PLACE and return a.  Aliases of a observe the change. */
static int64_t str_append(int64_t a, int64_t b) {
    CStr *sa = S(a);
    if (!sa || !sa->data) {
        rt_size_t nb = (rt_size_t)s_len(b);
        return str_from_buf(sdata(b), nb);
    }
    if (sa == S(b)) {
        int64_t n = sa->len;
        cstr_reserve(sa, n * 2 + 1);
        memcpy(sa->data + n, sa->data, (rt_size_t)n);
        sa->data[n * 2] = 0;
        sa->len = n * 2;
        return a;
    }
    int64_t lb = s_len(b);
    if (lb) {
        cstr_reserve(sa, sa->len + lb + 1);
        memcpy(sa->data + sa->len, sdata(b), (rt_size_t)lb);
        sa->len += lb;
        sa->data[sa->len] = 0;
    }
    return a;
}
int64_t rt_str_eq(int64_t a, int64_t b) {
    return strcmp(sdata(a), sdata(b)) == 0 ? 1 : 0;
}
static int64_t rt_i64_to_str(int64_t v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return str_from_buf(buf, strlen(buf));
}
static int64_t rt_str_to_i64(int64_t h) {
    return (int64_t)strtoll(sdata(h), (char **)0, 10);
}
static int64_t rt_str_sub(int64_t h, int64_t pos, int64_t len) {
    const char *s = sdata(h);
    int64_t n = s_len(h);
    if (pos < 0) pos = 0;
    if (pos > n) pos = n;
    if (len < 0) len = 0;
    if (pos + len > n) len = n - pos;
    return str_from_buf(s + pos, (rt_size_t)len);
}
static int64_t rt_str_find(int64_t h, int64_t nh) {
    const char *s = sdata(h), *needle = sdata(nh), *p;
    if (!*needle) return 0;
    p = strstr(s, needle);
    return p ? (int64_t)(p - s) : -1;
}
static int64_t rt_str_case(int64_t h, int upper) {
    const char *s = sdata(h);
    int64_t n = s_len(h);
    int64_t r = cstr_alloc(n, n + 1);
    char *d = S(r)->data;
    for (int64_t i = 0; i < n; i++) {
        char c = s[i];
        if (upper) { if (c >= 'a' && c <= 'z') c = (char)(c - 32); }
        else { if (c >= 'A' && c <= 'Z') c = (char)(c + 32); }
        d[i] = c;
    }
    d[n] = 0;
    return r;
}
static int64_t rt_str_replace(int64_t h, int64_t fh, int64_t th) {
    const char *s = sdata(h), *from = sdata(fh), *to = sdata(th);
    int64_t fl = s_len(fh), tl = s_len(th), n = s_len(h);
    if (!fl) return rt_str_concat(h, 0);
    const char *p = s, *hit;
    int64_t count = 0;
    while ((hit = strstr(p, from))) { count++; p = hit + fl; }
    int64_t r = cstr_alloc(0, n + count * tl + 1);
    CStr *out = S(r);
    p = s;
    while ((hit = strstr(p, from))) {
        int64_t chunk = (int64_t)(hit - p);
        cstr_reserve(out, out->len + chunk + tl + 1);
        if (chunk) memcpy(out->data + out->len, p, (rt_size_t)chunk);
        out->len += chunk;
        if (tl) memcpy(out->data + out->len, to, (rt_size_t)tl);
        out->len += tl;
        p = hit + fl;
    }
    {
        int64_t tail = n - (int64_t)(p - s);
        cstr_reserve(out, out->len + tail + 1);
        if (tail) memcpy(out->data + out->len, p, (rt_size_t)tail);
        out->len += tail;
    }
    out->data[out->len] = 0;
    return r;
}
static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static int64_t rt_str_trim(int64_t h) {
    const char *s = sdata(h);
    int64_t n = s_len(h), a = 0;
    while (n > 0 && is_ws(s[n - 1])) n--;
    while (a < n && is_ws(s[a])) a++;
    return str_from_buf(s + a, (rt_size_t)(n - a));
}
static int64_t rt_str_split(int64_t h, int64_t sh) {
    const char *s = sdata(h), *sep = sdata(sh);
    int64_t n = s_len(h), sl = s_len(sh);
    if (!sl) {
        int64_t *arr = rt_newarr(n);
        for (int64_t i = 0; i < n; i++) arr[i] = str_from_buf(s + i, 1);
        return (int64_t)(intptr_t)arr;
    }
    int64_t count = 1;
    const char *p = s, *hit, *end = s + n;
    while (p <= end && (hit = strstr(p, sep))) { count++; p = hit + sl; }
    int64_t *arr = rt_newarr(count);
    p = s;
    int64_t idx = 0;
    for (;;) {
        hit = strstr(p, sep);
        if (!hit) { arr[idx++] = str_from_buf(p, (rt_size_t)(end - p)); break; }
        arr[idx++] = str_from_buf(p, (rt_size_t)(hit - p));
        p = hit + sl;
    }
    return (int64_t)(intptr_t)arr;
}
static int64_t rt_char_at(int64_t h, int64_t i) {
    if (i < 0 || i >= s_len(h)) return -1;
    return (int64_t)(unsigned char)sdata(h)[i];
}
static int64_t rt_chr(int64_t code) {
    char c = (char)(code & 0xff);
    return str_from_buf(&c, 1);
}

/* ---------------- math ---------------- */
static int64_t rt_abs(int64_t v);
static int64_t rt_abs(int64_t v) {
    if (v < 0) return (int64_t)(-(uint64_t)v);
    return v;
}
static int64_t rt_pow_i(int64_t base, int64_t exp) {
    if (exp < 0) return 0;
    int64_t r = 1;
    while (exp > 0) {
        if (exp & 1) r = (int64_t)((uint64_t)r * (uint64_t)base);
        base = (int64_t)((uint64_t)base * (uint64_t)base);
        exp >>= 1;
    }
    return r;
}
static int64_t rt_isqrt(int64_t n) {
    if (n < 0) return -1;
    uint64_t x = (uint64_t)n, r = 0, bit = (uint64_t)1 << 62;
    while (bit > x) bit >>= 2;
    while (bit) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (int64_t)r;
}
static int64_t rt_gcd(int64_t a, int64_t b) {
    uint64_t x = (uint64_t)rt_abs(a), y = (uint64_t)rt_abs(b);
    while (y) { uint64_t t = x % y; x = y; y = t; }
    return (int64_t)x;
}

/* ---------------- native dispatcher ---------------- */
int64_t cyanrt_native(int idx, const int64_t *a, int argc) {
    (void)argc;
    switch (idx) {
    case NAT_PRINT_INT:
        printf("%lld\n", (long long)a[0]);
        fflush(stdout);
        return 0;
    case NAT_PRINT_STR:
        printf("%s\n", sdata(a[0]));
        fflush(stdout);
        return 0;
    case NAT_PUTS:
        printf("%s", sdata(a[0]));
        fflush(stdout);
        return 0;
    case NAT_STR_LEN:
        return s_len(a[0]);
    case NAT_STR_CONCAT:
        return rt_str_concat(a[0], a[1]);
    case NAT_STR_APPEND:
        return str_append(a[0], a[1]);
    case NAT_STR_COPY: {
        CStr *s = S(a[0]);
        if (!s || !s->data) return str_from_buf("", 0);
        return str_from_buf(s->data, (rt_size_t)s->len);
    }
    case NAT_STR_EQ:
        return rt_str_eq(a[0], a[1]);
    case NAT_STR_CMP: {
        int c = strcmp(sdata(a[0]), sdata(a[1]));
        return c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    case NAT_READ_LINE: {
        char buf[4096];
        rt_size_t n;
        if (!fgets(buf, sizeof(buf), stdin)) { g_eof = 1; return str_from_buf("", 0); }
        g_eof = 0;
        n = strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        return str_from_buf(buf, n);
    }
    case NAT_EOF:
        return g_eof;
    case NAT_EXIT:
        fflush(stdout);
        _exit((int)(a[0] & 0xff));
        return 0;
    case NAT_TIME_MS: {
        struct rt_timespec ts;
        clock_gettime(RT_CLOCK_MONOTONIC, &ts);
        return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
    }
    case NAT_RAND:
        return (int64_t)(rand() & 0x7fff);
    case NAT_SLEEP_MS:
        if (a[0] > 0) usleep((unsigned int)(a[0] * 1000));
        return 0;
    case NAT_FILE_READ: {
        const char *path = sdata(a[0]);
        FILE *f = *path ? fopen(path, "rb") : (FILE *)0;
        long sz;
        rt_size_t rd;
        int64_t h;
        CStr *s;
        if (!f) return str_from_buf("", 0);
        fseek(f, 0, RT_SEEK_END);
        sz = ftell(f);
        fseek(f, 0, RT_SEEK_SET);
        if (sz < 0) sz = 0;
        if (sz > 256L * 1024L * 1024L) cyanrt_trap("file too large (limit 256 MiB)");
        h = cstr_alloc(0, (int64_t)sz + 1);
        s = S(h);
        rd = fread(s->data, 1, (rt_size_t)sz, f);
        s->len = (int64_t)rd;
        s->data[rd] = 0;
        fclose(f);
        return h;
    }
    case NAT_FILE_WRITE: {
        const char *path = sdata(a[0]);
        const char *data = sdata(a[1]);
        FILE *f = *path ? fopen(path, "wb") : (FILE *)0;
        if (!f) return 0;
        if (data) fwrite(data, 1, (rt_size_t)s_len(a[1]), f);
        fclose(f);
        return 1;
    }
    case NAT_FILE_EXISTS: {
        const char *path = sdata(a[0]);
        FILE *f = *path ? fopen(path, "rb") : (FILE *)0;
        if (!f) return 0;
        fclose(f);
        return 1;
    }
    case NAT_GETENV: {
        const char *v = getenv(sdata(a[0]));
        return str_from_buf(v ? v : "", v ? strlen(v) : 0);
    }
    case NAT_ARG_COUNT:
        return g_argc;
    case NAT_ARG_GET: {
        int i = (int)a[0];
        const char *s = (i >= 0 && i < g_argc && g_argv[i]) ? g_argv[i] : "";
        return str_from_buf(s, strlen(s));
    }
    case NAT_TO_INT:
        return rt_str_to_i64(a[0]);
    case NAT_TO_STR:
        return rt_i64_to_str(a[0]);
    case NAT_STR_SUB:
        return rt_str_sub(a[0], a[1], a[2]);
    case NAT_STR_FIND:
        return rt_str_find(a[0], a[1]);
    case NAT_STR_UPPER:
        return rt_str_case(a[0], 1);
    case NAT_STR_LOWER:
        return rt_str_case(a[0], 0);
    case NAT_STR_REPLACE:
        return rt_str_replace(a[0], a[1], a[2]);
    case NAT_STR_TRIM:
        return rt_str_trim(a[0]);
    case NAT_STR_SPLIT:
        return rt_str_split(a[0], a[1]);
    case NAT_CHAR_AT:
        return rt_char_at(a[0], a[1]);
    case NAT_CHR:
        return rt_chr(a[0]);
    case NAT_ABS:
        return rt_abs(a[0]);
    case NAT_MIN:
        return a[0] < a[1] ? a[0] : a[1];
    case NAT_MAX:
        return a[0] > a[1] ? a[0] : a[1];
    case NAT_POW_I:
        return rt_pow_i(a[0], a[1]);
    case NAT_ISQRT:
        return rt_isqrt(a[0]);
    case NAT_GCD:
        return rt_gcd(a[0], a[1]);
    default:
        fprintf(stderr, "cyanrt: unknown native %d\n", idx);
        return 0;
    }
}
