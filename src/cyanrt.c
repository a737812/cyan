/* Cyan runtime library implementation — freestanding (no system headers).
 * Shared by cyanvm (interpreter + JIT) and AOT-compiled programs. */
#include "cyanrt.h"
#include "cyan_libc.h"

static int g_argc = 0;
static char **g_argv = 0;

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
};

void cyanrt_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
}

static void *xmalloc(rt_size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "cyanrt: out of memory\n");
        _exit(127);
    }
    return p;
}

/* ---------------- arrays ---------------- */
int64_t *rt_newarr(int64_t n) {
    if (n < 0) n = 0;
    int64_t *raw = (int64_t *)xmalloc((rt_size_t)(n + 1) * sizeof(int64_t));
    raw[0] = n;
    for (int64_t i = 1; i <= n; i++) raw[i] = 0;
    return raw + 1;
}
int64_t rt_arr_len(const int64_t *a) { return a ? a[-1] : 0; }
int64_t rt_arr_get(const int64_t *a, int64_t i) {
    if (!a || i < 0 || i >= a[-1]) return 0;
    return a[i];
}
void rt_arr_set(int64_t *a, int64_t i, int64_t v) {
    if (!a || i < 0 || i >= a[-1]) return;
    a[i] = v;
}

/* ---------------- strings ---------------- */
static char *str_dup(const char *s) {
    if (!s) s = "";
    rt_size_t n = strlen(s);
    char *r = (char *)xmalloc(n + 1);
    memcpy(r, s, n + 1);
    return r;
}
static char *str_ndup(const char *s, rt_size_t n) {
    char *r = (char *)xmalloc(n + 1);
    if (n) memcpy(r, s, n);
    r[n] = 0;
    return r;
}
char *rt_str_concat(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    rt_size_t la = strlen(a), lb = strlen(b);
    char *r = (char *)xmalloc(la + lb + 1);
    memcpy(r, a, la);
    memcpy(r + la, b, lb + 1);
    return r;
}
int64_t rt_str_eq(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    return strcmp(a, b) == 0 ? 1 : 0;
}
static char *rt_i64_to_str(int64_t v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return str_dup(buf);
}
static int64_t rt_str_to_i64(const char *s) {
    if (!s) return 0;
    return (int64_t)strtoll(s, (char **)0, 10);
}
static char *rt_str_sub(const char *s, int64_t pos, int64_t len) {
    if (!s) s = "";
    int64_t n = (int64_t)strlen(s);
    if (pos < 0) pos = 0;
    if (pos > n) pos = n;
    if (len < 0) len = 0;
    if (pos + len > n) len = n - pos;
    return str_ndup(s + pos, (rt_size_t)len);
}
static int64_t rt_str_find(const char *s, const char *needle) {
    const char *p;
    if (!s) s = "";
    if (!needle) needle = "";
    if (!*needle) return 0;
    p = strstr(s, needle);
    return p ? (int64_t)(p - s) : -1;
}
static char *rt_str_case(const char *s, int upper) {
    if (!s) s = "";
    rt_size_t n = strlen(s);
    char *r = (char *)xmalloc(n + 1);
    for (rt_size_t i = 0; i < n; i++) {
        char c = s[i];
        if (upper) { if (c >= 'a' && c <= 'z') c = (char)(c - 32); }
        else { if (c >= 'A' && c <= 'Z') c = (char)(c + 32); }
        r[i] = c;
    }
    r[n] = 0;
    return r;
}
static char *rt_str_replace(const char *s, const char *from, const char *to) {
    if (!s) s = "";
    if (!from) from = "";
    if (!to) to = "";
    rt_size_t fl = strlen(from);
    if (!fl) return str_dup(s);
    rt_size_t tl = strlen(to);
    const char *p = s;
    const char *hit;
    rt_size_t count = 0;
    while ((hit = strstr(p, from))) { count++; p = hit + fl; }
    rt_size_t sl = strlen(s);
    char *r = (char *)xmalloc(sl + count * tl + 2);
    rt_size_t o = 0;
    p = s;
    while ((hit = strstr(p, from))) {
        rt_size_t chunk = (rt_size_t)(hit - p);
        memcpy(r + o, p, chunk); o += chunk;
        memcpy(r + o, to, tl); o += tl;
        p = hit + fl;
    }
    rt_size_t tail = strlen(p);
    memcpy(r + o, p, tail); o += tail;
    r[o] = 0;
    return r;
}
static char *rt_str_trim(const char *s) {
    if (!s) s = "";
    const char *a = s;
    rt_size_t n = strlen(s);
    while (n > 0 && (a[n - 1] == ' ' || a[n - 1] == '\t' || a[n - 1] == '\n' ||
                     a[n - 1] == '\r' || a[n - 1] == '\f' || a[n - 1] == '\v')) n--;
    while (n > 0 && (*a == ' ' || *a == '\t' || *a == '\n' ||
                     *a == '\r' || *a == '\f' || *a == '\v')) { a++; n--; }
    return str_ndup(a, n);
}
static int64_t *rt_str_split(const char *s, const char *sep) {
    if (!s) s = "";
    if (!sep) sep = "";
    rt_size_t sl = strlen(s), sepl = strlen(sep);
    if (!sepl) {
        int64_t *arr = rt_newarr((int64_t)sl);
        for (rt_size_t i = 0; i < sl; i++) arr[i] = (int64_t)(intptr_t)str_ndup(s + i, 1);
        return arr;
    }
    rt_size_t count = 1;
    const char *p = s;
    const char *hit;
    while ((hit = strstr(p, sep))) { count++; p = hit + sepl; }
    int64_t *arr = rt_newarr((int64_t)count);
    p = s;
    rt_size_t idx = 0;
    for (;;) {
        hit = strstr(p, sep);
        if (!hit) { arr[idx++] = (int64_t)(intptr_t)str_dup(p); break; }
        arr[idx++] = (int64_t)(intptr_t)str_ndup(p, (rt_size_t)(hit - p));
        p = hit + sepl;
    }
    return arr;
}
static int64_t rt_char_at(const char *s, int64_t i) {
    if (!s) return -1;
    int64_t n = (int64_t)strlen(s);
    if (i < 0 || i >= n) return -1;
    return (int64_t)(unsigned char)s[i];
}
static char *rt_chr(int64_t code) {
    char *r = (char *)xmalloc(2);
    r[0] = (char)(code & 0xff);
    r[1] = 0;
    return r;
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
        printf("%s\n", a[0] ? (const char *)(intptr_t)a[0] : "");
        fflush(stdout);
        return 0;
    case NAT_PUTS:
        printf("%s", a[0] ? (const char *)(intptr_t)a[0] : "");
        fflush(stdout);
        return 0;
    case NAT_STR_LEN:
        return a[0] ? (int64_t)strlen((const char *)(intptr_t)a[0]) : 0;
    case NAT_STR_CONCAT:
        return (int64_t)(intptr_t)rt_str_concat((const char *)(intptr_t)a[0], (const char *)(intptr_t)a[1]);
    case NAT_STR_EQ:
        return rt_str_eq((const char *)(intptr_t)a[0], (const char *)(intptr_t)a[1]);
    case NAT_STR_CMP: {
        const char *x = a[0] ? (const char *)(intptr_t)a[0] : "";
        const char *y = a[1] ? (const char *)(intptr_t)a[1] : "";
        int c = strcmp(x, y);
        return c < 0 ? -1 : c > 0 ? 1 : 0;
    }
    case NAT_READ_LINE: {
        char buf[4096];
        rt_size_t n;
        if (!fgets(buf, sizeof(buf), stdin)) return (int64_t)(intptr_t)str_dup("");
        n = strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        return (int64_t)(intptr_t)str_dup(buf);
    }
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
        const char *path = (const char *)(intptr_t)a[0];
        FILE *f = path ? fopen(path, "rb") : (FILE *)0;
        long sz;
        rt_size_t rd;
        char *buf;
        if (!f) return (int64_t)(intptr_t)str_dup("");
        fseek(f, 0, RT_SEEK_END);
        sz = ftell(f);
        fseek(f, 0, RT_SEEK_SET);
        if (sz < 0) sz = 0;
        if (sz > 4 * 1024 * 1024) sz = 4 * 1024 * 1024;
        buf = (char *)xmalloc((rt_size_t)sz + 1);
        rd = fread(buf, 1, (rt_size_t)sz, f);
        buf[rd] = 0;
        fclose(f);
        return (int64_t)(intptr_t)buf;
    }
    case NAT_FILE_WRITE: {
        const char *path = (const char *)(intptr_t)a[0];
        const char *data = (const char *)(intptr_t)a[1];
        FILE *f = path ? fopen(path, "wb") : (FILE *)0;
        if (!f) return 0;
        if (data) fwrite(data, 1, strlen(data), f);
        fclose(f);
        return 1;
    }
    case NAT_GETENV: {
        const char *v = getenv(a[0] ? (const char *)(intptr_t)a[0] : "");
        return (int64_t)(intptr_t)str_dup(v ? v : "");
    }
    case NAT_ARG_COUNT:
        return g_argc;
    case NAT_ARG_GET: {
        int i = (int)a[0];
        const char *s = (i >= 0 && i < g_argc && g_argv[i]) ? g_argv[i] : "";
        return (int64_t)(intptr_t)str_dup(s);
    }
    case NAT_TO_INT:
        return rt_str_to_i64((const char *)(intptr_t)a[0]);
    case NAT_TO_STR:
        return (int64_t)(intptr_t)rt_i64_to_str(a[0]);
    case NAT_STR_SUB:
        return (int64_t)(intptr_t)rt_str_sub((const char *)(intptr_t)a[0], a[1], a[2]);
    case NAT_STR_FIND:
        return rt_str_find((const char *)(intptr_t)a[0], (const char *)(intptr_t)a[1]);
    case NAT_STR_UPPER:
        return (int64_t)(intptr_t)rt_str_case((const char *)(intptr_t)a[0], 1);
    case NAT_STR_LOWER:
        return (int64_t)(intptr_t)rt_str_case((const char *)(intptr_t)a[0], 0);
    case NAT_STR_REPLACE:
        return (int64_t)(intptr_t)rt_str_replace((const char *)(intptr_t)a[0],
                                                 (const char *)(intptr_t)a[1],
                                                 (const char *)(intptr_t)a[2]);
    case NAT_STR_TRIM:
        return (int64_t)(intptr_t)rt_str_trim((const char *)(intptr_t)a[0]);
    case NAT_STR_SPLIT:
        return (int64_t)(intptr_t)rt_str_split((const char *)(intptr_t)a[0],
                                               (const char *)(intptr_t)a[1]);
    case NAT_CHAR_AT:
        return rt_char_at((const char *)(intptr_t)a[0], a[1]);
    case NAT_CHR:
        return (int64_t)(intptr_t)rt_chr(a[0]);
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
