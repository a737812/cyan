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

/* Shared mutable string handle: see docs/language.md. Defined up here because
 * the garbage collector (below) needs its layout when sweeping. */
typedef struct CStr {
    int64_t len;
    int64_t cap;
    char *data;
    int64_t ro;     /* 1 for string literals: never mutated in place (copy-on-write on +=) */
} CStr;

static void gc_register_obj(void *ptr, int kind, rt_size_t bytes, int64_t len);
static uintptr_t g_gc_stack_top;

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
    /* 39 GC           */ 0,
    /* 40 SRAND        */ 1,
    /* 41 TIME         */ 0,
    /* 42 ARR_SORT     */ 1,
    /* 43 STR_SORT     */ 1,
    /* 44 DIR_LIST     */ 1,
    /* 45 MAKE_DIR     */ 1,
    /* 46 REMOVE_FILE  */ 1,
    /* 47 CWD          */ 0,
    /* 48 REMOVE_DIR   */ 1,
    /* 49 FILE_APPEND  */ 2,
    /* 50 FADD         */ 2,
    /* 51 FSUB         */ 2,
    /* 52 FMUL         */ 2,
    /* 53 FDIV         */ 2,
    /* 54 FNEG         */ 1,
    /* 55 FLT          */ 2,
    /* 56 FLE          */ 2,
    /* 57 FGT          */ 2,
    /* 58 FGE          */ 2,
    /* 59 FEQ          */ 2,
    /* 60 FNE          */ 2,
    /* 61 PRINT_DOUBLE */ 1,
    /* 62 TO_DOUBLE    */ 1,
    /* 63 DOUBLE_TO_INT*/ 1,
    /* 64 LIST_NEW     */ 0,
    /* 65 LIST_PUSH    */ 2,
    /* 66 LIST_POP     */ 1,
    /* 67 LIST_GET     */ 2,
    /* 68 LIST_SET     */ 3,
    /* 69 LIST_LEN     */ 1,
    /* 70 LIST_INSERT  */ 3,
    /* 71 LIST_REMOVE  */ 2,
    /* 72 LIST_CLEAR   */ 1,
    /* 73 LIST_REVERSE */ 1,
    /* 74 LIST_SORT    */ 1,
    /* 75 LIST_CONTAINS*/ 2,
    /* 76 LIST_GET_STR */ 2,
    /* 77 LIST_JOIN    */ 2,
    /* 78 LIST_CLONE   */ 1,
    /* 79 ERR_GET      */ 0,
    /* 80 ERR_MSG      */ 0,
    /* 81 ERR_CLEAR    */ 0,
    /* 82 THROW        */ 1,
    /* 83 OBJ_COPY     */ 1,
    /* 84 FFI_OPEN     */ 1,
    /* 85 FFI_SYM      */ 2,
    /* 86 FFI_CALL     */ 7,
    /* 87 FFI_TO_CSTR  */ 1,
    /* 88 FFI_FROM_CSTR*/ 1,
    /* 89 FFI_FREE     */ 1,
    /* 90 FFI_CALL_I32 */ 7,
    /* 91 GUI_OPEN     */ 3,
    /* 92 GUI_CLOSE    */ 0,
    /* 93 GUI_POLL     */ 0,
    /* 94 GUI_CLEAR    */ 1,
    /* 95 GUI_RECT     */ 5,
    /* 96 GUI_TEXT     */ 4,
    /* 97 GUI_FLUSH    */ 0,
    /* 98 GUI_ALERT    */ 2,
    /* 99 ERR_DIE      */ 0,
    /* 100 FORMAT       */ 2,
    /* 101 STR_SET       */ 3,
    /* 102 FFI_INVOKE    */ 3,
    /* 103 MAP_NEW       */ 0,
    /* 104 MAP_SET       */ 3,
    /* 105 MAP_GET       */ 2,
    /* 106 MAP_HAS       */ 2,
    /* 107 MAP_DEL       */ 2,
    /* 108 MAP_LEN       */ 1,
    /* 109 MAP_KEYS      */ 1,
    /* 110 MAP_CLEAR     */ 1,
};

void cyanrt_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
    /* argv points into the initial process stack, above every program frame:
     * it is a safe upper bound for the conservative stack scan. */
    if (argv) {
        uintptr_t top = (uintptr_t)(argv + argc + 1) + 64u;
        if (top > g_gc_stack_top) g_gc_stack_top = top;
    }
}

static void *xmalloc(rt_size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "cyan: runtime error: out of memory\n");
        _exit(127);
    }
    return p;
}

const char *cyanrt_trap_func = 0;
long cyanrt_trap_pc = -1;
long cyanrt_trap_line = -1;
const uint32_t *cyanrt_trap_lpcs = 0;
const uint32_t *cyanrt_trap_llns = 0;
uint32_t cyanrt_trap_nlines = 0;
static long cyanrt_trap_line_lookup(long pc) {
    if (!cyanrt_trap_lpcs || !cyanrt_trap_nlines || pc < 0) return -1;
    long lo = 0, hi = (long)cyanrt_trap_nlines - 1, best = -1;
    while (lo <= hi) {
        long m = (lo + hi) / 2;
        if ((long)cyanrt_trap_lpcs[m] <= pc) { best = m; lo = m + 1; }
        else hi = m - 1;
    }
    return best >= 0 ? (long)cyanrt_trap_llns[best] : -1;
}
void cyanrt_trap(const char *msg) {
    fflush(stdout);
    long ln = cyanrt_trap_line >= 0 ? cyanrt_trap_line : cyanrt_trap_line_lookup(cyanrt_trap_pc);
    if (cyanrt_trap_func && cyanrt_trap_pc >= 0 && ln > 0)
        fprintf(stderr, "cyan: runtime error: %s (in %s, line %ld, pc %ld)\n", msg, cyanrt_trap_func, ln, cyanrt_trap_pc);
    else if (cyanrt_trap_func && cyanrt_trap_pc >= 0)
        fprintf(stderr, "cyan: runtime error: %s (in %s, pc %ld)\n", msg, cyanrt_trap_func, cyanrt_trap_pc);
    else if (cyanrt_trap_func)
        fprintf(stderr, "cyan: runtime error: %s (in %s)\n", msg, cyanrt_trap_func);
    else
        fprintf(stderr, "cyan: runtime error: %s\n", msg);
    _exit(70);
}

/* ---------------- arrays ---------------- */
int64_t *rt_newarr(int64_t n) {
    if (n < 0) cyanrt_trap("negative array size");
    int64_t *raw = (int64_t *)xmalloc((rt_size_t)(n + 1) * sizeof(int64_t));
    raw[0] = n;
    for (int64_t i = 1; i <= n; i++) raw[i] = 0;
    int64_t *a = raw + 1;
    gc_register_obj(a, 2, (rt_size_t)(n + 1) * sizeof(int64_t), n);
    return a;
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

/* ---------------- structs (flat objects) and raw pointers ---------------- */
/* A struct object has the same layout as an array (length in slot [-1]), so
 * the GC marks its fields as roots and frees it like any other array block. */
int64_t *rt_newobj(int64_t nfields) { return rt_newarr(nfields); }
/* Struct copy: allocate a fresh object with the same length and copy every
 * field slot.  Used by struct initialisation and assignment so `P b = a;`
 * gives b its own object (C value semantics). */
int64_t rt_obj_copy(int64_t hh) {
    int64_t *o = (int64_t *)(intptr_t)hh;
    if (!o) cyanrt_trap("null struct dereference");
    int64_t n = o[-1];
    int64_t *c = rt_newarr(n);
    for (int64_t i = 0; i < n; i++) c[i] = o[i];
    return (int64_t)(intptr_t)c;
}
int64_t rt_fget(int64_t h, int64_t idx) {
    const int64_t *o = (const int64_t *)(intptr_t)h;
    if (!o) cyanrt_trap("null struct dereference");
    if (idx < 0 || idx >= o[-1]) cyanrt_trap("bad struct field index");
    return o[idx];
}
void rt_fset(int64_t h, int64_t idx, int64_t v) {
    int64_t *o = (int64_t *)(intptr_t)h;
    if (!o) cyanrt_trap("null struct dereference");
    if (idx < 0 || idx >= o[-1]) cyanrt_trap("bad struct field index");
    o[idx] = v;
}
int64_t rt_pload(int64_t addr) {
    if (!addr) cyanrt_trap("null pointer dereference");
    return *(const int64_t *)(intptr_t)addr;
}
void rt_pstore(int64_t addr, int64_t v) {
    if (!addr) cyanrt_trap("null pointer dereference");
    *(int64_t *)(intptr_t)addr = v;
}

/* ---------------- strings (shared mutable buffers) ---------------- */

/* ---------------- conservative mark/sweep GC ----------------
 * Strings (CStr handles) and arrays (data pointers returned by rt_newarr) are
 * tracked in a linked list + pointer hash set.  Collection only happens at
 * explicit safe points (cyanrt_gc_poll after allocating bytecodes / explicit
 * gc()), scans registered roots (globals, constant pools, VM/JIT heap frames)
 * plus the native C stack and callee-saved registers conservatively for AOT
 * frames, and frees every unreachable object. */
#define GC_KIND_STR 1
#define GC_KIND_ARR 2
#define GC_KIND_MAP 3
#define GC_MAX_REGIONS CYAN_GC_MAX_REGIONS
typedef struct CMap {
    int64_t len, cap, fill;
    char **keys;
    int64_t *klens;
    int64_t *vals;
    unsigned char *state; /* 0 empty, 1 used, 2 tombstone */
} CMap;
typedef struct GcObj {
    struct GcObj *next;
    void *ptr;
    rt_size_t bytes;
    int64_t len;
    int kind, mark;
} GcObj;
static GcObj *g_gc_list = 0;
static GcObj **g_gc_ht = 0;
static rt_size_t g_gc_htcap = 0, g_gc_htcount = 0;
static rt_size_t g_gc_bytes = 0, g_gc_live = 0;
static rt_size_t g_gc_limit = 8u * 1024u * 1024u;
static int g_gc_pending = 0;
int cyanrt_gc_pending_flag = 0;
const int64_t *cyanrt_gc_regions[GC_MAX_REGIONS];
unsigned long cyanrt_gc_region_n[GC_MAX_REGIONS];
int cyanrt_gc_nregions = 0;
static int64_t *g_gc_globals = 0;
static rt_size_t g_gc_nglobals = 0;
static GcObj **g_mark_stack = 0;
static rt_size_t g_mark_cap = 0, g_mark_n = 0;

static rt_size_t gc_hash_ptr(const void *p) {
    uint64_t x = (uint64_t)(uintptr_t)p;
    x >>= 4;
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33;
    return (rt_size_t)x;
}
static void gc_ht_insert(GcObj *o) {
    rt_size_t m = g_gc_htcap - 1, i = gc_hash_ptr(o->ptr) & m;
    while (g_gc_ht[i]) i = (i + 1) & m;
    g_gc_ht[i] = o;
    g_gc_htcount++;
}
static void gc_ht_build(rt_size_t cap) {
    GcObj **nt = (GcObj **)xmalloc(cap * sizeof(GcObj *));
    memset(nt, 0, cap * sizeof(GcObj *));
    if (g_gc_ht) free(g_gc_ht);
    g_gc_ht = nt; g_gc_htcap = cap; g_gc_htcount = 0;
    for (GcObj *o = g_gc_list; o; o = o->next) gc_ht_insert(o);
}
static GcObj *gc_ht_find(const void *p) {
    if (!g_gc_ht) return 0;
    rt_size_t m = g_gc_htcap - 1, i = gc_hash_ptr(p) & m;
    while (g_gc_ht[i]) {
        if (g_gc_ht[i]->ptr == p) return g_gc_ht[i];
        i = (i + 1) & m;
    }
    return 0;
}
static void gc_register_obj(void *ptr, int kind, rt_size_t bytes, int64_t len) {
    GcObj *o = (GcObj *)malloc(sizeof(GcObj));
    if (!o) return; /* untracked object: leaked, never crashes */
    o->ptr = ptr; o->kind = kind; o->bytes = bytes; o->len = len; o->mark = 0;
    o->next = g_gc_list; g_gc_list = o;
    g_gc_bytes += bytes; g_gc_live++;
    if (!g_gc_ht || (g_gc_htcount + 1) * 10 >= g_gc_htcap * 7) {
        rt_size_t nc = g_gc_htcap ? g_gc_htcap * 2 : 1024;
        while ((g_gc_live + 1) * 10 >= nc * 7) nc *= 2;
        gc_ht_build(nc);
    } else gc_ht_insert(o);
    if (g_gc_bytes > g_gc_limit) { g_gc_pending = 1; cyanrt_gc_pending_flag = 1; }
}
static void gc_mark_obj(GcObj *o) {
    if (!o || o->mark) return;
    o->mark = 1;
    if (g_mark_n == g_mark_cap) {
        rt_size_t nc = g_mark_cap ? g_mark_cap * 2 : 1024;
        GcObj **ns = (GcObj **)realloc(g_mark_stack, nc * sizeof(GcObj *));
        if (!ns) return;
        g_mark_stack = ns; g_mark_cap = nc;
    }
    g_mark_stack[g_mark_n++] = o;
}
static void gc_mark_word(int64_t w) {
    if (!w) return;
    GcObj *o = gc_ht_find((const void *)(intptr_t)w);
    if (o) gc_mark_obj(o);
}
static void gc_scan_range(const int64_t *p, rt_size_t n) {
    for (rt_size_t i = 0; i < n; i++) gc_mark_word(p[i]);
}
#if (defined(__x86_64__) || defined(__amd64__)) && defined(__GNUC__) && !defined(__TINYC__)
extern void cyan_gc_capture_regs(uintptr_t *out);
__asm__(".text\n.globl cyan_gc_capture_regs\n.type cyan_gc_capture_regs,@function\n"
        "cyan_gc_capture_regs:\n\tmovq %rbx, 0(%rdi)\n\tmovq %rbp, 8(%rdi)\n\t"
        "movq %r12, 16(%rdi)\n\tmovq %r13, 24(%rdi)\n\tmovq %r14, 32(%rdi)\n\t"
        "movq %r15, 40(%rdi)\n\tret\n");
#elif defined(__aarch64__) && defined(__GNUC__) && !defined(__TINYC__)
extern void cyan_gc_capture_regs(uintptr_t *out);
__asm__(".text\n.globl cyan_gc_capture_regs\n.type cyan_gc_capture_regs,%function\n"
        "cyan_gc_capture_regs:\n\tstp x19, x20, [x0, #0]\n\tstp x21, x22, [x0, #16]\n\t"
        "stp x23, x24, [x0, #32]\n\tstp x25, x26, [x0, #48]\n\tstp x27, x28, [x0, #64]\n\t"
        "stp x29, x30, [x0, #80]\n\tret\n");
#else
static void cyan_gc_capture_regs(uintptr_t *out) { out[0] = 0; }
#endif
static void gc_scan_stack_and_regs(void) {
    uintptr_t regs[16];
    memset(regs, 0, sizeof(regs));
    cyan_gc_capture_regs(regs);
    for (int i = 0; i < 16; i++) gc_mark_word((int64_t)(intptr_t)regs[i]);
    if (g_gc_stack_top) {
        volatile int64_t anchor = 0;
        uintptr_t lo = (uintptr_t)&anchor, hi = g_gc_stack_top;
        if (lo > hi) { uintptr_t t = lo; lo = hi; hi = t; }
        lo = (lo + 7u) & ~(uintptr_t)7u;
        for (uintptr_t a = lo; a + 8 <= hi; a += 8) {
            int64_t w;
            memcpy(&w, (const void *)a, 8);
            gc_mark_word(w);
        }
    }
}
void cyanrt_gc_set_stack(void *anchor) {
    if ((uintptr_t)anchor > g_gc_stack_top) g_gc_stack_top = (uintptr_t)anchor;
}
void cyanrt_gc_set_globals(void *p, unsigned long n) {
    g_gc_globals = (int64_t *)p; g_gc_nglobals = (rt_size_t)n;
}
void cyanrt_gc_add_root(const void *p, unsigned long n) {
    if (cyanrt_gc_nregions < GC_MAX_REGIONS) {
        cyanrt_gc_regions[cyanrt_gc_nregions] = (const int64_t *)p;
        cyanrt_gc_region_n[cyanrt_gc_nregions] = (rt_size_t)n;
        cyanrt_gc_nregions++;
    }
}
void cyanrt_gc_push_frame(const void *p, unsigned long n) {
    if (cyanrt_gc_nregions < GC_MAX_REGIONS) {
        cyanrt_gc_regions[cyanrt_gc_nregions] = (const int64_t *)p;
        cyanrt_gc_region_n[cyanrt_gc_nregions] = (rt_size_t)n;
        cyanrt_gc_nregions++;
    }
}
void cyanrt_gc_pop_frame(void) { if (cyanrt_gc_nregions > 0) cyanrt_gc_nregions--; }
void cyanrt_gc_update_top(const void *p, unsigned long n) {
    if (cyanrt_gc_nregions > 0) {
        cyanrt_gc_regions[cyanrt_gc_nregions - 1] = (const int64_t *)p;
        cyanrt_gc_region_n[cyanrt_gc_nregions - 1] = (rt_size_t)n;
    }
}
int64_t cyanrt_gc_collect(void) {
    g_gc_pending = 0; cyanrt_gc_pending_flag = 0;
    g_mark_n = 0;
    for (int i = 0; i < cyanrt_gc_nregions; i++)
        if (cyanrt_gc_regions[i]) gc_scan_range(cyanrt_gc_regions[i], cyanrt_gc_region_n[i]);
    if (g_gc_globals) gc_scan_range(g_gc_globals, g_gc_nglobals);
    gc_scan_stack_and_regs();
    while (g_mark_n > 0) {
        GcObj *o = g_mark_stack[--g_mark_n];
        if (o->kind == GC_KIND_ARR) {
            const int64_t *a = (const int64_t *)o->ptr;
            for (int64_t i = 0; i < o->len; i++) gc_mark_word(a[i]);
        } else if (o->kind == GC_KIND_MAP) {
            CMap *m = (CMap *)o->ptr;
            for (int64_t i = 0; i < m->cap; i++) if (m->state[i] == 1) gc_mark_word(m->vals[i]);
        }
    }
    int64_t freed = 0;
    GcObj **pp = &g_gc_list;
    g_gc_bytes = 0; g_gc_live = 0;
    while (*pp) {
        GcObj *o = *pp;
        if (o->mark) {
            o->mark = 0;
            g_gc_bytes += o->bytes; g_gc_live++;
            pp = &o->next;
        } else {
            *pp = o->next;
            if (o->kind == GC_KIND_STR) {
                CStr *s = (CStr *)o->ptr;
                if (s) { free(s->data); free(s); }
            } else if (o->kind == GC_KIND_MAP) {
                CMap *m = (CMap *)o->ptr;
                if (m) {
                    for (int64_t i = 0; i < m->cap; i++) if (m->state[i] == 1) free(m->keys[i]);
                    free(m->keys); free(m->klens); free(m->vals); free(m->state); free(m);
                }
            } else {
                free((char *)o->ptr - sizeof(int64_t));
            }
            free(o);
            freed++;
        }
    }
    if (g_gc_ht) { free(g_gc_ht); g_gc_ht = 0; g_gc_htcap = 0; g_gc_htcount = 0; }
    if (g_gc_live) {
        rt_size_t nc = 1024;
        while ((g_gc_live + 1) * 10 >= nc * 7) nc *= 2;
        gc_ht_build(nc);
    }
    g_gc_limit = g_gc_bytes * 2;
    if (g_gc_limit < 8u * 1024u * 1024u) g_gc_limit = 8u * 1024u * 1024u;
    return freed;
}
void cyanrt_gc_poll(void) {
    if (g_gc_pending) (void)cyanrt_gc_collect();
}
static void gc_register_str(CStr *s, int64_t cap) {
    gc_register_obj(s, GC_KIND_STR, (rt_size_t)sizeof(CStr) + (rt_size_t)cap, 0);
}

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
    s->ro = 0;
    s->data = (char *)xmalloc((rt_size_t)cap);
    s->data[len] = 0;
    gc_register_str(s, cap);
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
    int64_t h = str_from_buf(cstr, strlen(cstr));
    S(h)->ro = 1;   /* literals live in the constant pool: shared between all uses */
    return h;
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
/* ---- hash map: string keys -> int64 values (NAT_MAP_*) ---- */
static uint64_t map_hash(const char *s, int64_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (int64_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return h;
}
static CMap *map_head(int64_t hh) {
    CMap *m = (CMap *)(intptr_t)hh;
    if (!m) cyanrt_trap("null map dereference");
    return m;
}
static int map_keyeq(const CMap *m, int64_t slot, const char *k, int64_t n) {
    if (m->klens[slot] != n) return 0;
    for (int64_t i = 0; i < n; i++) if (m->keys[slot][i] != k[i]) return 0;
    return 1;
}
static void map_rehash(CMap *m, int64_t ncap) {
    char **nk = (char **)xmalloc((rt_size_t)ncap * sizeof(char *));
    int64_t *nl = (int64_t *)xmalloc((rt_size_t)ncap * sizeof(int64_t));
    int64_t *nv = (int64_t *)xmalloc((rt_size_t)ncap * sizeof(int64_t));
    unsigned char *ns = (unsigned char *)xmalloc((rt_size_t)ncap);
    if (!nk || !nl || !nv || !ns) cyanrt_trap("out of memory");
    for (int64_t i = 0; i < ncap; i++) ns[i] = 0;
    for (int64_t i = 0; i < m->cap; i++) {
        if (m->state[i] != 1) continue;
        int64_t j = (int64_t)(map_hash(m->keys[i], m->klens[i]) & (uint64_t)(ncap - 1));
        while (ns[j]) j = (j + 1) & (ncap - 1);
        ns[j] = 1; nk[j] = m->keys[i]; nl[j] = m->klens[i]; nv[j] = m->vals[i];
    }
    free(m->keys); free(m->klens); free(m->vals); free(m->state);
    m->keys = nk; m->klens = nl; m->vals = nv; m->state = ns;
    m->cap = ncap; m->fill = m->len;
}
static int64_t map_find(CMap *m, const char *k, int64_t n, int64_t *slot_out) {
    if (m->cap == 0) return 0;
    int64_t j = (int64_t)(map_hash(k, n) & (uint64_t)(m->cap - 1));
    for (int64_t probes = 0; probes < m->cap; probes++) {
        if (m->state[j] == 0) { *slot_out = j; return 0; }
        if (m->state[j] == 1 && map_keyeq(m, j, k, n)) { *slot_out = j; return 1; }
        j = (j + 1) & (m->cap - 1);
    }
    *slot_out = j;
    return 0;
}
int64_t rt_map_new(void) {
    CMap *m = (CMap *)xmalloc(sizeof(CMap));
    if (!m) cyanrt_trap("out of memory");
    memset(m, 0, sizeof(CMap));
    gc_register_obj(m, GC_KIND_MAP, (rt_size_t)sizeof(CMap), 0);
    return (int64_t)(intptr_t)m;
}
int64_t rt_map_len(int64_t hh) { return map_head(hh)->len; }
int64_t rt_map_set(int64_t hh, int64_t kh, int64_t val) {
    CMap *m = map_head(hh);
    const char *k = sdata(kh);
    int64_t n = s_len(kh);
    int64_t slot = 0;
    if (m->cap && map_find(m, k, n, &slot)) { m->vals[slot] = val; return 1; }
    if (m->cap == 0 || (m->fill + 1) * 10 >= m->cap * 7) {
        int64_t nc = m->cap ? m->cap * 2 : 16;
        map_rehash(m, nc);
        map_find(m, k, n, &slot);
    }
    char *kc = (char *)xmalloc((rt_size_t)n + 1);
    if (!kc) cyanrt_trap("out of memory");
    for (int64_t i = 0; i < n; i++) kc[i] = k[i];
    kc[n] = 0;
    if (m->state[slot] != 1) m->fill++;
    m->state[slot] = 1;
    m->keys[slot] = kc;
    m->klens[slot] = n;
    m->vals[slot] = val;
    m->len++;
    return 1;
}
int64_t rt_map_get(int64_t hh, int64_t kh) {
    CMap *m = map_head(hh);
    int64_t slot = 0;
    if (!m->cap) return 0;
    if (!map_find(m, sdata(kh), s_len(kh), &slot)) return 0;
    return m->vals[slot];
}
int64_t rt_map_has(int64_t hh, int64_t kh) {
    CMap *m = map_head(hh);
    int64_t slot = 0;
    if (!m->cap) return 0;
    return map_find(m, sdata(kh), s_len(kh), &slot) ? 1 : 0;
}
int64_t rt_map_del(int64_t hh, int64_t kh) {
    CMap *m = map_head(hh);
    int64_t slot = 0;
    if (!m->cap) return 0;
    if (!map_find(m, sdata(kh), s_len(kh), &slot)) return 0;
    free(m->keys[slot]);
    m->keys[slot] = 0;
    m->state[slot] = 2;
    m->len--;
    return 1;
}
int64_t rt_map_clear(int64_t hh) {
    CMap *m = map_head(hh);
    for (int64_t i = 0; i < m->cap; i++) if (m->state[i] == 1) free(m->keys[i]);
    if (m->state) memset(m->state, 0, (rt_size_t)m->cap);
    m->len = 0; m->fill = 0;
    return 0;
}
int64_t rt_map_keys(int64_t hh) {
    CMap *m = map_head(hh);
    int64_t lst = rt_list_new();
    for (int64_t i = 0; i < m->cap; i++) {
        if (m->state[i] != 1) continue;
        int64_t ks = str_from_buf(m->keys[i], (rt_size_t)m->klens[i]);
        rt_list_push(lst, ks);
    }
    return lst;
}

/* Append b to a IN PLACE and return a.  Aliases of a observe the change.
 * A string literal is immutable: appending to a literal (or to an alias that
 * still points at a literal) first makes a private mutable copy, so the
 * constant pool is never modified by user code. */
static int64_t str_append(int64_t a, int64_t b) {
    CStr *sa = S(a);
    if (!sa || !sa->data) {
        rt_size_t nb = (rt_size_t)s_len(b);
        return str_from_buf(sdata(b), nb);
    }
    if (sa->ro) {
        int64_t nh = str_from_buf(sa->data, (rt_size_t)sa->len);
        return str_append(nh, b);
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
static void rt_sort_i64(int64_t *a, int64_t n) {
    for (int64_t gap = n / 2; gap > 0; gap /= 2)
        for (int64_t i = gap; i < n; i++) {
            int64_t v = a[i], j = i;
            while (j >= gap && a[j - gap] > v) { a[j] = a[j - gap]; j -= gap; }
            a[j] = v;
        }
}
static void rt_sort_str(int64_t *a, int64_t n) {
    for (int64_t gap = n / 2; gap > 0; gap /= 2)
        for (int64_t i = gap; i < n; i++) {
            int64_t v = a[i], j = i;
            while (j >= gap && strcmp(sdata(a[j - gap]), sdata(v)) > 0) { a[j] = a[j - gap]; j -= gap; }
            a[j] = v;
        }
}
static int64_t rt_dir_list(int64_t ph) {
    const char *path = sdata(ph);
    int64_t *vec = 0;
    int64_t n = 0, cap = 0;
    void *d = opendir((path && *path) ? path : ".");
    if (d) {
        struct rt_dirent *e;
        while ((e = readdir(d))) {
            const char *nm = e->d_name;
            if (strcmp(nm, ".") == 0 || strcmp(nm, "..") == 0) continue;
            if (n == cap) {
                cap = cap ? cap * 2 : 32;
                vec = (int64_t *)realloc(vec, (rt_size_t)cap * sizeof(int64_t));
                if (!vec) cyanrt_trap("out of memory");
            }
            vec[n++] = str_from_buf(nm, strlen(nm));
        }
        closedir(d);
    }
    int64_t *arr = rt_newarr(n);
    for (int64_t i = 0; i < n; i++) arr[i] = vec[i];
    free(vec);
    return (int64_t)(intptr_t)arr;
}
static int64_t rt_cwd(void) {
    char buf[4096];
    if (!getcwd(buf, sizeof(buf))) return str_from_buf("", 0);
    return str_from_buf(buf, strlen(buf));
}

static double rt_dbits_to_d(int64_t b) { double d; memcpy(&d, &b, sizeof(d)); return d; }
static int64_t rt_d_to_bits(double d) { int64_t b; memcpy(&b, &d, sizeof(b)); return b; }

/* ---------------- dynamic lists ----------------
 * A list handle points at a 3-slot GC array header h:
 *   h[0] = length, h[1] = capacity, h[2] = data (rt_newarr block of cap slots).
 * The header never moves, so list handles stay valid across growth; a grow
 * allocates a fresh data block and the collector reclaims the old one. */
static int64_t *list_head(int64_t hh) {
    int64_t *h = (int64_t *)(intptr_t)hh;
    if (!h) cyanrt_trap("null list dereference");
    return h;
}
static int64_t *list_data(int64_t *h) { return (int64_t *)(intptr_t)h[2]; }
static void list_reserve(int64_t *h, int64_t need) {
    if (need <= h[1]) return;
    int64_t nc = h[1] ? h[1] : 8;
    while (nc < need) nc *= 2;
    int64_t *nd = rt_newarr(nc);
    int64_t *od = list_data(h);
    for (int64_t i = 0; i < h[0]; i++) nd[i] = od[i];
    h[1] = nc;
    h[2] = (int64_t)(intptr_t)nd;
}
int64_t rt_list_new(void) {
    int64_t *h = rt_newarr(3);
    h[0] = 0; h[1] = 0; h[2] = 0;
    return (int64_t)(intptr_t)h;
}
int64_t rt_list_push(int64_t hh, int64_t v) {
    int64_t *h = list_head(hh);
    list_reserve(h, h[0] + 1);
    list_data(h)[h[0]++] = v;
    return h[0];
}
int64_t rt_list_pop(int64_t hh) {
    int64_t *h = list_head(hh);
    if (h[0] <= 0) cyanrt_trap("pop from empty list");
    return list_data(h)[--h[0]];
}
int64_t rt_list_get(int64_t hh, int64_t i) {
    int64_t *h = list_head(hh);
    if (i < 0 || i >= h[0]) cyanrt_trap("list index out of bounds");
    return list_data(h)[i];
}
int64_t rt_list_set(int64_t hh, int64_t i, int64_t v) {
    int64_t *h = list_head(hh);
    if (i < 0 || i >= h[0]) cyanrt_trap("list index out of bounds");
    list_data(h)[i] = v;
    return 0;
}
int64_t rt_list_len(int64_t hh) { return list_head(hh)[0]; }
int64_t rt_list_insert(int64_t hh, int64_t i, int64_t v) {
    int64_t *h = list_head(hh);
    if (i < 0 || i > h[0]) cyanrt_trap("list index out of bounds");
    list_reserve(h, h[0] + 1);
    int64_t *d = list_data(h);
    for (int64_t k = h[0]; k > i; k--) d[k] = d[k - 1];
    d[i] = v; h[0]++;
    return h[0];
}
int64_t rt_list_remove(int64_t hh, int64_t i) {
    int64_t *h = list_head(hh);
    if (i < 0 || i >= h[0]) cyanrt_trap("list index out of bounds");
    int64_t *d = list_data(h);
    int64_t v = d[i];
    for (int64_t k = i; k + 1 < h[0]; k++) d[k] = d[k + 1];
    h[0]--;
    return v;
}
int64_t rt_list_clear(int64_t hh) { list_head(hh)[0] = 0; return 0; }
int64_t rt_list_reverse(int64_t hh) {
    int64_t *h = list_head(hh);
    int64_t *d = list_data(h);
    for (int64_t i = 0, j = h[0] - 1; i < j; i++, j--) { int64_t t = d[i]; d[i] = d[j]; d[j] = t; }
    return 0;
}
int64_t rt_list_sort(int64_t hh) {
    int64_t *h = list_head(hh);
    int64_t *d = list_data(h);
    /* insertion sort for small lists, shell sort otherwise (O(n^1.3)) */
    int64_t n = h[0];
    if (n < 2) return 0;
    for (int64_t gap = n / 2; gap > 0; gap /= 2) {
        for (int64_t i = gap; i < n; i++) {
            int64_t v = d[i], j = i;
            while (j >= gap && d[j - gap] > v) { d[j] = d[j - gap]; j -= gap; }
            d[j] = v;
        }
    }
    return 0;
}
int64_t rt_list_contains(int64_t hh, int64_t v) {
    int64_t *h = list_head(hh);
    int64_t *d = list_data(h);
    for (int64_t i = 0; i < h[0]; i++) if (d[i] == v) return 1;
    return 0;
}
int64_t rt_list_join(int64_t hh, int64_t seph) {
    int64_t *h = list_head(hh);
    int64_t *d = list_data(h);
    const char *sp = sdata(seph);
    int64_t sl = s_len(seph);
    int64_t total = 0;
    for (int64_t i = 0; i < h[0]; i++) total += s_len(d[i]);
    if (h[0] > 1) total += sl * (h[0] - 1);
    int64_t sh = cstr_alloc(total, total + 1);
    CStr *s = S(sh);
    char *p = s->data;
    for (int64_t i = 0; i < h[0]; i++) {
        int64_t l = s_len(d[i]);
        if (l) memcpy(p, sdata(d[i]), (rt_size_t)l);
        p += l;
        if (i + 1 < h[0]) { if (sl) memcpy(p, sp, (rt_size_t)sl); p += sl; }
    }
    *p = 0;
    s->len = total;
    return sh;
}
int64_t rt_list_clone(int64_t hh) {
    int64_t *h = list_head(hh);
    int64_t nh = rt_list_new();
    int64_t *n = (int64_t *)(intptr_t)nh;
    list_reserve(n, h[0]);
    int64_t *od = list_data(h), *nd = list_data(n);
    for (int64_t i = 0; i < h[0]; i++) nd[i] = od[i];
    n[0] = h[0];
    return nh;
}

/* ---------------- recoverable error state ----------------
 * `throw(msg)` and failing I/O builtins set a pending error instead of
 * aborting.  Compiler-emitted checks after each statement inside a try block
 * jump to the catch handler when err_get() is non-zero; catch clears it. */
static int g_err_flag = 0;
static char g_err_text[512];
static void rt_set_err(const char *msg) {
    g_err_flag = 1;
    if (!msg) msg = "";
    rt_size_t n = strlen(msg);
    if (n >= sizeof(g_err_text)) n = sizeof(g_err_text) - 1;
    memcpy(g_err_text, msg, n);
    g_err_text[n] = 0;
}

/* ---------------- FFI (dlopen / dlsym / generic call) ----------------
 * Supported ABI: up to 6 integer/pointer arguments passed in the platform's
 * general-purpose argument registers, returning an integer/pointer.  (No
 * floating-point argument or return, no struct by value.) */
int64_t rt_ffi_open(int64_t pathh) {
    const char *path = pathh ? sdata(pathh) : 0;
    if (path && !*path) path = 0;
    dlerror();
    void *h = dlopen(path, 2 | 0x100); /* RTLD_NOW | RTLD_GLOBAL */
    if (!h) {
        const char *e = dlerror();
        rt_set_err(e && *e ? e : "dlopen failed");
        return 0;
    }
    return (int64_t)(intptr_t)h;
}
int64_t rt_ffi_sym(int64_t h, int64_t nameh) {
    if (!h) { rt_set_err("ffi_sym: null library handle"); return 0; }
    dlerror();
    void *p = dlsym((void *)(intptr_t)h, sdata(nameh));
    if (!p) {
        const char *e = dlerror();
        rt_set_err(e && *e ? e : "dlsym failed");
        return 0;
    }
    return (int64_t)(intptr_t)p;
}
int64_t rt_ffi_call(int64_t fn, int64_t a0, int64_t a1, int64_t a2,
                    int64_t a3, int64_t a4, int64_t a5) {
    if (!fn) { rt_set_err("ffi_call: null function pointer"); return 0; }
    int64_t (*f)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t) =
        (int64_t (*)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t))(intptr_t)fn;
    return f(a0, a1, a2, a3, a4, a5);
}
int64_t rt_ffi_call_i32(int64_t fn, int64_t a0, int64_t a1, int64_t a2,
                        int64_t a3, int64_t a4, int64_t a5) {
    if (!fn) { rt_set_err("ffi_call_i32: null function pointer"); return 0; }
    int32_t (*f)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t) =
        (int32_t (*)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t))(intptr_t)fn;
    return (int64_t)f(a0, a1, a2, a3, a4, a5);
}
int64_t rt_ffi_to_cstr(int64_t sh) {
    const char *src = sdata(sh);
    rt_size_t n = strlen(src);
    char *p = (char *)malloc(n + 1);
    if (!p) cyanrt_trap("out of memory");
    memcpy(p, src, n + 1);
    return (int64_t)(intptr_t)p;
}
int64_t rt_ffi_from_cstr(int64_t p) {
    if (!p) return str_from_buf("", 0);
    const char *str = (const char *)(intptr_t)p;
    return str_from_buf(str, strlen(str));
}
int64_t rt_ffi_free(int64_t p) {
    if (p) free((void *)(intptr_t)p);
    return 0;
}

/* ---------------- GUI: minimal immediate-mode single window ----------------
 * Linux/BSD: X11 via dlopen("libX11.so.6") (no build-time headers needed).
 * Windows:   user32.dll / gdi32.dll via LoadLibraryA/GetProcAddress.
 * macOS:     Cocoa window via dynamic Objective-C runtime (AppKit); gui_alert via CoreFoundation.
 * No display / unsupported platform: gui_open returns 0, draw calls are no-ops.
 * Colors are 0xRRGGBB. */
#if defined(_WIN32)
#define GUI_PLATFORM 1
#elif defined(__APPLE__)
#define GUI_PLATFORM 2
#else
#define GUI_PLATFORM 0
#endif

#if GUI_PLATFORM == 0
typedef void *(*gui_XOpenDisplay)(const char *);
typedef unsigned long (*gui_XCreateSimpleWindow)(void *, unsigned long, int, int, unsigned int, unsigned int, unsigned int, unsigned long, unsigned long);
typedef int (*gui_XSelectInput)(void *, unsigned long, long);
typedef int (*gui_XMapWindow)(void *, unsigned long);
typedef int (*gui_XStoreName)(void *, unsigned long, const char *);
typedef void *(*gui_XCreateGC)(void *, unsigned long, unsigned long, void *);
typedef int (*gui_XFlush)(void *);
typedef int (*gui_XPending)(void *);
typedef int (*gui_XNextEvent)(void *, void *);
typedef int (*gui_XDefaultScreen)(void *);
typedef unsigned long (*gui_XRootWindow)(void *, int);
typedef unsigned long (*gui_XBlackPixel)(void *, int);
typedef unsigned long (*gui_XWhitePixel)(void *, int);
typedef int (*gui_XSetForeground)(void *, void *, unsigned long);
typedef int (*gui_XFillRectangle)(void *, unsigned long, void *, int, int, unsigned int, unsigned int);
typedef int (*gui_XDrawString)(void *, unsigned long, void *, int, int, const char *, int);
typedef int (*gui_XDestroyWindow)(void *, unsigned long);
typedef int (*gui_XFreeGC)(void *, void *);
typedef int (*gui_XCloseDisplay)(void *);
static void *g_x11 = 0, *g_xdpy = 0;
static unsigned long g_xwin = 0, g_xgc = 0;
static int g_xw = 0, g_xh = 0;
static gui_XOpenDisplay p_XOpenDisplay;
static gui_XCreateSimpleWindow p_XCreateSimpleWindow;
static gui_XSelectInput p_XSelectInput;
static gui_XMapWindow p_XMapWindow;
static gui_XStoreName p_XStoreName;
static gui_XCreateGC p_XCreateGC;
static gui_XFlush p_XFlush;
static gui_XPending p_XPending;
static gui_XNextEvent p_XNextEvent;
static gui_XDefaultScreen p_XDefaultScreen;
static gui_XRootWindow p_XRootWindow;
static gui_XBlackPixel p_XBlackPixel;
static gui_XWhitePixel p_XWhitePixel;
static gui_XSetForeground p_XSetForeground;
static gui_XFillRectangle p_XFillRectangle;
static gui_XDrawString p_XDrawString;
static gui_XDestroyWindow p_XDestroyWindow;
static gui_XFreeGC p_XFreeGC;
static gui_XCloseDisplay p_XCloseDisplay;

static int gui_x11_load(void) {
    if (g_x11) return 1;
    void *h = dlopen("libX11.so.6", 2 | 0x100);
    if (!h) h = dlopen("libX11.so", 2 | 0x100);
    if (!h) return 0;
#define GX(var, name) *(void **)(&var) = dlsym(h, name)
    GX(p_XOpenDisplay, "XOpenDisplay");
    GX(p_XCreateSimpleWindow, "XCreateSimpleWindow");
    GX(p_XSelectInput, "XSelectInput");
    GX(p_XMapWindow, "XMapWindow");
    GX(p_XStoreName, "XStoreName");
    GX(p_XCreateGC, "XCreateGC");
    GX(p_XFlush, "XFlush");
    GX(p_XPending, "XPending");
    GX(p_XNextEvent, "XNextEvent");
    GX(p_XDefaultScreen, "XDefaultScreen");
    GX(p_XRootWindow, "XRootWindow");
    GX(p_XBlackPixel, "XBlackPixel");
    GX(p_XWhitePixel, "XWhitePixel");
    GX(p_XSetForeground, "XSetForeground");
    GX(p_XFillRectangle, "XFillRectangle");
    GX(p_XDrawString, "XDrawString");
    GX(p_XDestroyWindow, "XDestroyWindow");
    GX(p_XFreeGC, "XFreeGC");
    GX(p_XCloseDisplay, "XCloseDisplay");
#undef GX
    if (!p_XOpenDisplay || !p_XCreateSimpleWindow || !p_XFlush || !p_XPending || !p_XNextEvent ||
        !p_XDefaultScreen || !p_XRootWindow || !p_XBlackPixel || !p_XWhitePixel ||
        !p_XSetForeground || !p_XFillRectangle || !p_XDrawString || !p_XCreateGC ||
        !p_XMapWindow || !p_XSelectInput || !p_XStoreName || !p_XDestroyWindow ||
        !p_XFreeGC || !p_XCloseDisplay) { g_x11 = 0; return 0; }
    g_x11 = h;
    return 1;
}
#elif GUI_PLATFORM == 1
extern void *LoadLibraryA(const char *);
extern void *GetProcAddress(void *, const char *);
typedef void *(*gui_w_RegisterClassA)(const void *);
typedef void *(*gui_w_CreateWindowExA)(uint32_t, const char *, const char *, uint32_t, int, int, int, int, void *, void *, void *, void *);
typedef int (*gui_w_ShowWindow)(void *, int);
typedef int (*gui_w_UpdateWindow)(void *);
typedef int (*gui_w_PeekMessageA)(void *, void *, uint32_t, uint32_t, uint32_t);
typedef int (*gui_w_TranslateMessage)(const void *);
typedef long long (*gui_w_DispatchMessageA)(const void *);
typedef long long (*gui_w_DefWindowProcA)(void *, uint32_t, unsigned long long, long long);
typedef void *(*gui_w_GetDC)(void *);
typedef int (*gui_w_ReleaseDC)(void *, void *);
typedef int (*gui_w_GetClientRect)(void *, void *);
typedef int (*gui_w_FillRect)(void *, const void *, void *);
typedef int (*gui_w_TextOutA)(void *, int, int, const char *, int);
typedef uint32_t (*gui_w_SetTextColor)(void *, uint32_t);
typedef int (*gui_w_SetBkMode)(void *, int);
typedef uint32_t (*gui_w_CreateSolidBrush)(uint32_t);
typedef int (*gui_w_DeleteObject)(void *);
typedef int (*gui_w_MessageBoxA)(void *, const char *, const char *, uint32_t);
static void *g_win_user = 0, *g_win_gdi = 0, *g_whwnd = 0;
static int g_ww = 0, g_wh = 0;
static gui_w_RegisterClassA p_RegisterClassA;
static gui_w_CreateWindowExA p_CreateWindowExA;
static gui_w_ShowWindow p_ShowWindow;
static gui_w_UpdateWindow p_UpdateWindow;
static gui_w_PeekMessageA p_PeekMessageA;
static gui_w_TranslateMessage p_TranslateMessage;
static gui_w_DispatchMessageA p_DispatchMessageA;
static gui_w_DefWindowProcA p_DefWindowProcA;
static gui_w_GetDC p_GetDC;
static gui_w_ReleaseDC p_ReleaseDC;
static gui_w_GetClientRect p_GetClientRect;
static gui_w_FillRect p_FillRect;
static gui_w_TextOutA p_TextOutA;
static gui_w_SetTextColor p_SetTextColor;
static gui_w_SetBkMode p_SetBkMode;
static gui_w_CreateSolidBrush p_CreateSolidBrush;
static gui_w_DeleteObject p_DeleteObject;
static gui_w_MessageBoxA p_MessageBoxA;

typedef struct { uint32_t style; void *wndproc; int cbClsExtra; int cbWndExtra; void *hInstance;
                 void *hIcon; void *hCursor; void *hbrBackground; const char *menu; const char *cls; } gui_WNDCLASSA;
typedef struct { int left, top, right, bottom; } gui_RECT;

static long long gui_win_proc(void *hwnd, uint32_t msg, unsigned long long wp, long long lp) {
    return p_DefWindowProcA(hwnd, msg, wp, lp);
}
static int gui_win_load(void) {
    if (g_win_user) return 1;
    void *u = LoadLibraryA("user32.dll");
    void *g = LoadLibraryA("gdi32.dll");
    if (!u || !g) return 0;
#define GW(var, name) *(void **)(&var) = GetProcAddress(u, name)
    GW(p_RegisterClassA, "RegisterClassA");
    GW(p_CreateWindowExA, "CreateWindowExA");
    GW(p_ShowWindow, "ShowWindow");
    GW(p_UpdateWindow, "UpdateWindow");
    GW(p_PeekMessageA, "PeekMessageA");
    GW(p_TranslateMessage, "TranslateMessage");
    GW(p_DispatchMessageA, "DispatchMessageA");
    GW(p_DefWindowProcA, "DefWindowProcA");
    GW(p_GetDC, "GetDC");
    GW(p_ReleaseDC, "ReleaseDC");
    GW(p_GetClientRect, "GetClientRect");
    GW(p_MessageBoxA, "MessageBoxA");
    GW(p_SetTextColor, "SetTextColor");
    GW(p_SetBkMode, "SetBkMode");
#undef GW
#define GG(var, name) *(void **)(&var) = GetProcAddress(g, name)
    GG(p_FillRect, "FillRect");
    GG(p_TextOutA, "TextOutA");
    GG(p_CreateSolidBrush, "CreateSolidBrush");
    GG(p_DeleteObject, "DeleteObject");
#undef GG
    if (!p_RegisterClassA || !p_CreateWindowExA || !p_ShowWindow || !p_UpdateWindow ||
        !p_PeekMessageA || !p_TranslateMessage || !p_DispatchMessageA || !p_DefWindowProcA ||
        !p_GetDC || !p_ReleaseDC || !p_GetClientRect || !p_FillRect || !p_TextOutA ||
        !p_SetTextColor || !p_SetBkMode || !p_CreateSolidBrush || !p_DeleteObject || !p_MessageBoxA) return 0;
    g_win_user = u; g_win_gdi = g;
    return 1;
}
#endif

#if GUI_PLATFORM == 2
/* macOS: Cocoa window through the dynamic Objective-C runtime (no headers). */
typedef void *gui_id;
typedef struct { double x, y; } gui_CGPoint;
typedef struct { double w, h; } gui_CGSize;
typedef struct { gui_CGPoint origin; gui_CGSize size; } gui_CGRect;
static void (*g_mac_osend)(void) = 0;
static gui_id (*g_mac_sel)(const char *) = 0;
static gui_id (*g_mac_cls)(const char *) = 0;
static gui_id (*g_mac_allocpair)(gui_id, gui_id, const char *) = 0;
static int (*g_mac_addmethod)(gui_id, gui_id, void (*)(void), const char *) = 0;
static void (*g_mac_regpair)(gui_id) = 0;
static gui_id g_mac_app = 0, g_mac_win = 0, g_mac_view = 0, g_mac_mode = 0;
static int g_mac_w = 0, g_mac_h = 0;
#define MAC_MAX_ITEMS 1024
static struct { int kind; int x, y, w, h; int color; char text[128]; } g_mac_items[MAC_MAX_ITEMS];
static int g_mac_nitems = 0;
static int g_mac_bg = 0xffffff;
static void mac_pump(void) {
    if (!g_mac_win) return;
    gui_id rl = ((gui_id (*)(gui_id, gui_id))g_mac_osend)(g_mac_cls("NSRunLoop"), g_mac_sel("currentRunLoop"));
    gui_id date = ((gui_id (*)(gui_id, gui_id, double))g_mac_osend)(g_mac_cls("NSDate"), g_mac_sel("dateWithTimeIntervalSinceNow:"), 0.001);
    ((long (*)(gui_id, gui_id, gui_id, gui_id))g_mac_osend)(rl, g_mac_sel("runMode:beforeDate:"), g_mac_mode, date);
}
static void mac_view_draw(gui_id self, gui_id cmd, gui_CGRect rect) {
    (void)self; (void)cmd; (void)rect;
    gui_id nscolor = g_mac_cls("NSColor");
    gui_id nsstr = g_mac_cls("NSString");
    /* background */
    double br = ((g_mac_bg >> 16) & 255) / 255.0, bg = ((g_mac_bg >> 8) & 255) / 255.0, bb = (g_mac_bg & 255) / 255.0;
    gui_id bgc = ((gui_id (*)(gui_id, gui_id, double, double, double, double))g_mac_osend)(nscolor, g_mac_sel("colorWithCalibratedRed:green:blue:alpha:"), br, bg, bb, 1.0);
    ((void (*)(gui_id, gui_id))g_mac_osend)(bgc, g_mac_sel("setFill"));
    gui_CGRect full; full.origin.x = 0; full.origin.y = 0; full.size.w = g_mac_w; full.size.h = g_mac_h;
    ((void (*)(gui_id, gui_id, gui_CGRect))g_mac_osend)(g_mac_cls("NSBezierPath"), g_mac_sel("fillRect:"), full);
    for (int i = 0; i < g_mac_nitems; i++) {
        int k = g_mac_items[i].kind, x = g_mac_items[i].x, y = g_mac_items[i].y;
        int w = g_mac_items[i].w, h = g_mac_items[i].h, c = g_mac_items[i].color;
        if (k == 0) {
            double r = ((c >> 16) & 255) / 255.0, gg = ((c >> 8) & 255) / 255.0, b = (c & 255) / 255.0;
            gui_id col = ((gui_id (*)(gui_id, gui_id, double, double, double, double))g_mac_osend)(nscolor, g_mac_sel("colorWithCalibratedRed:green:blue:alpha:"), r, gg, b, 1.0);
            ((void (*)(gui_id, gui_id))g_mac_osend)(col, g_mac_sel("setFill"));
            gui_CGRect rc; rc.origin.x = x; rc.origin.y = g_mac_h - y - h; rc.size.w = w; rc.size.h = h;
            ((void (*)(gui_id, gui_id, gui_CGRect))g_mac_osend)(g_mac_cls("NSBezierPath"), g_mac_sel("fillRect:"), rc);
        } else {
            gui_id st = ((gui_id (*)(gui_id, gui_id, const char *))g_mac_osend)(nsstr, g_mac_sel("stringWithUTF8String:"), g_mac_items[i].text);
            gui_CGPoint pt; pt.x = x; pt.y = g_mac_h - y - 14;
            ((void (*)(gui_id, gui_id, gui_CGPoint, gui_id))g_mac_osend)(st, g_mac_sel("drawAtPoint:withAttributes:"), pt, 0);
        }
    }
}
static int gui_mac_load(void) {
    if (g_mac_osend) return 1;
    void *objc = dlopen("/usr/lib/libobjc.A.dylib", 2 | 0x100);
    if (!objc) return 0;
    void *appkit = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", 2 | 0x100);
    if (!appkit) return 0;
    g_mac_osend = (void (*)(void))dlsym(objc, "objc_msgSend");
    g_mac_sel = (gui_id (*)(const char *))dlsym(objc, "sel_registerName");
    g_mac_cls = (gui_id (*)(const char *))dlsym(objc, "objc_getClass");
    g_mac_allocpair = (gui_id (*)(gui_id, gui_id, const char *))dlsym(objc, "objc_allocateClassPair");
    g_mac_addmethod = (int (*)(gui_id, gui_id, void (*)(void), const char *))dlsym(objc, "class_addMethod");
    g_mac_regpair = (void (*)(gui_id))dlsym(objc, "objc_registerClassPair");
    gui_id *pm = (gui_id *)dlsym(appkit, "NSDefaultRunLoopMode");
    g_mac_mode = pm ? *pm : 0;
    if (!g_mac_osend || !g_mac_sel || !g_mac_cls || !g_mac_allocpair || !g_mac_addmethod || !g_mac_regpair) return 0;
    return 1;
}
#endif

int64_t rt_gui_open(int64_t titleh, int64_t w, int64_t h) {
    const char *title = sdata(titleh);
    if (w <= 0) w = 320;
    if (h <= 0) h = 240;
#if GUI_PLATFORM == 0
    if (!gui_x11_load()) return 0;
    void *dpy = p_XOpenDisplay(0);
    if (!dpy) return 0;
    int scr = p_XDefaultScreen(dpy);
    unsigned long root = p_XRootWindow(dpy, scr);
    unsigned long win = p_XCreateSimpleWindow(dpy, root, 0, 0, (unsigned)w, (unsigned)h, 1,
                                             p_XBlackPixel(dpy, scr), p_XWhitePixel(dpy, scr));
    if (!win) { p_XCloseDisplay(dpy); return 0; }
    g_xdpy = dpy; g_xwin = win; g_xw = (int)w; g_xh = (int)h;
    p_XSelectInput(dpy, win, (long)((1L << 15) | (1L << 17) | (1L << 2))); /* Exposure | StructureNotify | KeyPress */
    p_XStoreName(dpy, win, title);
    g_xgc = (unsigned long)(intptr_t)p_XCreateGC(dpy, win, 0, 0);
    p_XMapWindow(dpy, win);
    p_XFlush(dpy);
    return 1;
#elif GUI_PLATFORM == 1
    if (!gui_win_load()) return 0;
    if (g_whwnd) return 1;
    static const char *cls = "CyanWindowClass";
    gui_WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = 3; /* CS_HREDRAW | CS_VREDRAW */
    wc.wndproc = (void *)gui_win_proc;
    wc.cls = cls;
    p_RegisterClassA(&wc);
    void *hw = p_CreateWindowExA(0, cls, title, 0x00CF0000u /* WS_OVERLAPPEDWINDOW */,
                                 100, 100, (int)w, (int)h, 0, 0, 0, 0);
    if (!hw) return 0;
    g_whwnd = hw; g_ww = (int)w; g_wh = (int)h;
    p_ShowWindow(hw, 5); /* SW_SHOW */
    p_UpdateWindow(hw);
    return 1;
#elif GUI_PLATFORM == 2
    if (!gui_mac_load()) return 0;
    if (g_mac_win) return 1;
    g_mac_app = ((gui_id (*)(gui_id, gui_id))g_mac_osend)(g_mac_cls("NSApplication"), g_mac_sel("sharedApplication"));
    if (!g_mac_app) return 0;
    ((int (*)(gui_id, gui_id, long))g_mac_osend)(g_mac_app, g_mac_sel("setActivationPolicy:"), 0);
    gui_CGRect rc; rc.origin.x = 120; rc.origin.y = 120; rc.size.w = (double)w; rc.size.h = (double)h;
    gui_id wcls = g_mac_cls("NSWindow");
    gui_id walloc = ((gui_id (*)(gui_id, gui_id))g_mac_osend)(wcls, g_mac_sel("alloc"));
    g_mac_win = ((gui_id (*)(gui_id, gui_id, gui_CGRect, unsigned long, unsigned long, int))g_mac_osend)(
        walloc, g_mac_sel("initWithContentRect:styleMask:backing:defer:"), rc, 15UL, 2UL, 0);
    if (!g_mac_win) return 0;
    gui_id vcls = g_mac_allocpair(g_mac_cls("NSView"), g_mac_sel("CyanView"), 0);
    if (!vcls) vcls = g_mac_cls("CyanView");
    else {
        g_mac_addmethod(vcls, g_mac_sel("drawRect:"), (void (*)(void))mac_view_draw, "v@:{CGRect={CGPoint=dd}{CGSize=dd}}");
        g_mac_addmethod(vcls, g_mac_sel("isFlipped"), (void (*)(void))0, "c@:");
        g_mac_regpair(vcls);
    }
    gui_id valloc = ((gui_id (*)(gui_id, gui_id))g_mac_osend)(vcls, g_mac_sel("alloc"));
    g_mac_view = ((gui_id (*)(gui_id, gui_id, gui_CGRect))g_mac_osend)(valloc, g_mac_sel("initWithFrame:"), rc);
    ((void (*)(gui_id, gui_id, gui_id))g_mac_osend)(g_mac_win, g_mac_sel("setContentView:"), g_mac_view);
    gui_id titleo = ((gui_id (*)(gui_id, gui_id, const char *))g_mac_osend)(g_mac_cls("NSString"), g_mac_sel("stringWithUTF8String:"), title);
    ((void (*)(gui_id, gui_id, gui_id))g_mac_osend)(g_mac_win, g_mac_sel("setTitle:"), titleo);
    ((void (*)(gui_id, gui_id, gui_id))g_mac_osend)(g_mac_win, g_mac_sel("makeKeyAndOrderFront:"), 0);
    ((void (*)(gui_id, gui_id, int))g_mac_osend)(g_mac_app, g_mac_sel("activateIgnoringOtherApps:"), 1);
    g_mac_w = (int)w; g_mac_h = (int)h; g_mac_nitems = 0;
    return 1;
#else
    (void)title;
    return 0;
#endif
}
int64_t rt_gui_close(void) {
#if GUI_PLATFORM == 0
    if (g_xdpy) {
        if (g_xgc) p_XFreeGC(g_xdpy, (void *)(intptr_t)g_xgc);
        if (g_xwin) p_XDestroyWindow(g_xdpy, g_xwin);
        p_XCloseDisplay(g_xdpy);
    }
    g_xdpy = 0; g_xwin = 0; g_xgc = 0;
#elif GUI_PLATFORM == 1
    g_whwnd = 0;
#elif GUI_PLATFORM == 2
    if (g_mac_win) {
        ((void (*)(gui_id, gui_id))g_mac_osend)(g_mac_win, g_mac_sel("orderOut:"));
        ((void (*)(gui_id, gui_id))g_mac_osend)(g_mac_win, g_mac_sel("close"));
    }
    g_mac_win = 0; g_mac_view = 0; g_mac_nitems = 0;
#endif
    return 0;
}
int64_t rt_gui_flush(void) {
#if GUI_PLATFORM == 0
    if (g_xdpy) { p_XFlush(g_xdpy); return 0; }
#elif GUI_PLATFORM == 2
    if (g_mac_view) {
        ((void (*)(gui_id, gui_id))g_mac_osend)(g_mac_view, g_mac_sel("setNeedsDisplay:"));
        ((void (*)(gui_id, gui_id))g_mac_osend)(g_mac_view, g_mac_sel("displayIfNeeded"));
        mac_pump();
    }
#endif
    return 0;
}
int64_t rt_gui_poll(void) {
#if GUI_PLATFORM == 0
    if (!g_xdpy) return 0;
    int closed = 0;
    while (p_XPending(g_xdpy) > 0) {
        char ev[256];
        memset(ev, 0, sizeof(ev));
        p_XNextEvent(g_xdpy, ev);
        int type = *(int *)ev;
        if (type == 17) closed = 1; /* DestroyNotify */
    }
    return closed;
#elif GUI_PLATFORM == 1
    if (!g_whwnd) return 0;
    int closed = 0;
    unsigned char msg[96];
    while (p_PeekMessageA(msg, 0, 0, 0, 1 /* PM_REMOVE */)) {
        uint32_t m = *(uint32_t *)(msg + 8);
        if (m == 0x0010 || m == 0x0002) closed = 1; /* WM_CLOSE / WM_DESTROY */
        p_TranslateMessage(msg);
        p_DispatchMessageA(msg);
    }
    return closed;
#elif GUI_PLATFORM == 2
    if (!g_mac_win) return 0;
    mac_pump();
    return 0;
#else
    return 0;
#endif
}
static int64_t gui_fill(int x, int y, int w, int h, int64_t color) {
#if GUI_PLATFORM == 0
    if (!g_xdpy || !g_xwin) return 0;
    p_XSetForeground(g_xdpy, (void *)(intptr_t)g_xgc, (unsigned long)color);
    p_XFillRectangle(g_xdpy, g_xwin, (void *)(intptr_t)g_xgc, x, y, (unsigned)w, (unsigned)h);
    return 0;
#elif GUI_PLATFORM == 1
    if (!g_whwnd) return 0;
    void *dc = p_GetDC(g_whwnd);
    if (!dc) return 0;
    gui_RECT r; r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    void *br = (void *)(intptr_t)p_CreateSolidBrush((uint32_t)color);
    p_FillRect(dc, &r, br);
    p_DeleteObject(br);
    p_ReleaseDC(g_whwnd, dc);
    return 0;
#elif GUI_PLATFORM == 2
    if (!g_mac_win) return 0;
    if (g_mac_nitems < MAC_MAX_ITEMS) {
        int i = g_mac_nitems++;
        g_mac_items[i].kind = 0; g_mac_items[i].x = x; g_mac_items[i].y = y;
        g_mac_items[i].w = w; g_mac_items[i].h = h; g_mac_items[i].color = (int)color;
    }
    return 0;
#else
    (void)x; (void)y; (void)w; (void)h; (void)color;
    return 0;
#endif
}
int64_t rt_gui_clear(int64_t color) {
#if GUI_PLATFORM == 0
    if (!g_xdpy) return 0;
    return gui_fill(0, 0, g_xw, g_xh, color);
#elif GUI_PLATFORM == 1
    if (!g_whwnd) return 0;
    void *dc = p_GetDC(g_whwnd);
    if (!dc) return 0;
    gui_RECT r; r.left = 0; r.top = 0; r.right = g_ww; r.bottom = g_wh;
    p_GetClientRect(g_whwnd, &r);
    void *br = (void *)(intptr_t)p_CreateSolidBrush((uint32_t)color);
    p_FillRect(dc, &r, br);
    p_DeleteObject(br);
    p_ReleaseDC(g_whwnd, dc);
    return 0;
#elif GUI_PLATFORM == 2
    if (!g_mac_win) return 0;
    g_mac_bg = (int)color;
    g_mac_nitems = 0;
    return 0;
#else
    (void)color;
    return 0;
#endif
}
int64_t rt_gui_rect(int64_t x, int64_t y, int64_t w, int64_t h, int64_t color) {
    return gui_fill((int)x, (int)y, (int)w, (int)h, color);
}
int64_t rt_gui_text(int64_t x, int64_t y, int64_t sh, int64_t color) {
    const char *s = sdata(sh);
#if GUI_PLATFORM == 0
    if (!g_xdpy || !g_xwin) return 0;
    p_XSetForeground(g_xdpy, (void *)(intptr_t)g_xgc, (unsigned long)color);
    p_XDrawString(g_xdpy, g_xwin, (void *)(intptr_t)g_xgc, (int)x, (int)y, s, (int)strlen(s));
    return 0;
#elif GUI_PLATFORM == 1
    if (!g_whwnd) return 0;
    void *dc = p_GetDC(g_whwnd);
    if (!dc) return 0;
    p_SetBkMode(dc, 1 /* TRANSPARENT */);
    p_SetTextColor(dc, (uint32_t)color);
    p_TextOutA(dc, (int)x, (int)y, s, (int)strlen(s));
    p_ReleaseDC(g_whwnd, dc);
    return 0;
#elif GUI_PLATFORM == 2
    if (!g_mac_win) return 0;
    if (g_mac_nitems < MAC_MAX_ITEMS) {
        int i = g_mac_nitems++;
        g_mac_items[i].kind = 1; g_mac_items[i].x = (int)x; g_mac_items[i].y = (int)y;
        g_mac_items[i].color = (int)color;
        long n = (long)strlen(s); if (n >= (long)sizeof(g_mac_items[i].text)) n = (long)sizeof(g_mac_items[i].text) - 1;
        memcpy(g_mac_items[i].text, s, (rt_size_t)n); g_mac_items[i].text[n] = 0;
    }
    return 0;
#else
    (void)x; (void)y; (void)s; (void)color;
    return 0;
#endif
}
/* Uncaught-error exit: called by the compiler after main() returns.  If a
 * pending error (throw / failing I/O builtin) is still set, report it on
 * stderr and exit with status 1 instead of silently exiting 0. */
int64_t rt_err_die(void) {
    if (g_err_flag) {
        fflush(stdout);
        fprintf(stderr, "cyan: uncaught error: %s\n", g_err_text);
        exit(1);
    }
    return 0;
}
int64_t rt_gui_alert(int64_t titleh, int64_t msgh) {
    const char *title = sdata(titleh);
    const char *msg = sdata(msgh);
#if GUI_PLATFORM == 1
    if (!gui_win_load()) return 0;
    p_MessageBoxA(0, msg, title, 0);
    return 1;
#elif GUI_PLATFORM == 2
    void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2 | 0x100);
    if (!cf) return 0;
    void *(*mk)(void *, const char *, uint32_t) = (void *(*)(void *, const char *, uint32_t))dlsym(cf, "CFStringCreateWithCString");
    long (*alert)(double, unsigned long, void *, void *, void *, void *, void *, void *, void *, void *) =
        (long (*)(double, unsigned long, void *, void *, void *, void *, void *, void *, void *, void *))dlsym(cf, "CFUserNotificationDisplayAlert");
    void (*rel)(void *) = (void (*)(void *))dlsym(cf, "CFRelease");
    if (!mk || !alert || !rel) return 0;
    void *ts = mk(0, title, 0x08000100u);
    void *ms = mk(0, msg, 0x08000100u);
    alert(0.0, 0, 0, 0, 0, ts, ms, 0, 0, 0);
    rel(ts); rel(ms);
    return 1;
#elif GUI_PLATFORM == 0
    /* Linux/BSD: show the message with xmessage/zenity when a display is available.
     * The dialog is launched detached (never blocks the program), so headless
     * and scripted runs return immediately. */
    if (!getenv("DISPLAY")) return 0;
    char cmd[1024];
    int n = snprintf(cmd, sizeof(cmd),
        "if command -v xmessage >/dev/null 2>&1; then (xmessage -center -timeout 5 -title \"%s\" \"%s\" >/dev/null 2>&1 &); "
        "elif command -v zenity >/dev/null 2>&1; then (zenity --info --title=\"%s\" --text=\"%s\" >/dev/null 2>&1 &); fi",
        title, msg, title, msg);
    if (n <= 0 || n >= (int)sizeof(cmd)) return 0;
    (void)system(cmd);
    return 0;
#else
    (void)title; (void)msg;
    return 0;
#endif
}

/* format(): compiler builds a list of (tag, value) pairs (tag 1=int, 2=string,
 * 3=double) and passes it with the format string. Supports %d %s %f %g %x %c %%. */
int64_t rt_format(int64_t fmth, int64_t bufh) {
    const char *f = sdata(fmth);
    int64_t *h = list_head(bufh);
    int64_t *d = list_data(h);
    int64_t np = h[0] / 2;
    rt_size_t cap = 256, n = 0;
    char stackbuf[256];
    char *out = stackbuf;
    int heap = 0;
    int64_t pi = 0;
#define FMT_APPEND(str, len) do { \
        rt_size_t _l = (rt_size_t)(len); \
        while (n + _l + 1 > cap) { \
            rt_size_t ncap = cap * 2; \
            if (heap) { out = (char *)realloc(out, ncap); if (!out) cyanrt_trap("out of memory"); } \
            else { char *_nb = (char *)malloc(ncap); if (!_nb) cyanrt_trap("out of memory"); memcpy(_nb, out, n); out = _nb; heap = 1; } \
            cap = ncap; } \
        memcpy(out + n, (str), _l); n += _l; } while (0)
#define FMT_NEXT(t, v) do { if (pi < np) { t = d[2 * pi]; v = d[2 * pi + 1]; pi++; } else { t = 0; v = 0; } } while (0)
#define FMT_EMIT(spec, arg) do { \
        char _t[256]; \
        int _el = snprintf(_t, sizeof(_t), (spec), (arg)); \
        if (_el >= (int)sizeof(_t)) { \
            char *_eb = (char *)xmalloc((rt_size_t)_el + 1); \
            snprintf(_eb, (rt_size_t)_el + 1, (spec), (arg)); \
            FMT_APPEND(_eb, (rt_size_t)_el); free(_eb); \
        } else if (_el > 0) FMT_APPEND(_t, (rt_size_t)_el); \
    } while (0)
    for (const char *p = f; *p; p++) {
        if (*p != '%') { FMT_APPEND(p, 1); continue; }
        p++;
        if (*p == '%') { FMT_APPEND("%", 1); continue; }
        if (*p == 0) break;
        char spec[64];
        int si = 0;
        spec[si++] = '%';
        /* flags: - + space # 0 */
        while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0') {
            if (si < 48) spec[si++] = *p;
            p++;
        }
        /* width: digits or '*' (consumes an int argument) */
        if (*p == '*') {
            int64_t wt, wv; FMT_NEXT(wt, wv); p++;
            int w = (wt == 1) ? (int)wv : 0;
            si += snprintf(spec + si, sizeof(spec) - (rt_size_t)si, "%d", w);
        } else {
            while (*p >= '0' && *p <= '9') { if (si < 48) spec[si++] = *p; p++; }
        }
        /* precision: '.' digits or '.*' (consumes an int argument) */
        if (*p == '.') {
            p++;
            int prec = -1;
            if (*p == '*') { int64_t pt, pv; FMT_NEXT(pt, pv); p++; prec = (pt == 1) ? (int)pv : 0; }
            else if (*p >= '0' && *p <= '9') {
                prec = 0;
                while (*p >= '0' && *p <= '9') { prec = prec * 10 + (*p - '0'); p++; if (prec > 100000) prec = 100000; }
            } else prec = 0;
            if (prec >= 0) si += snprintf(spec + si, sizeof(spec) - (rt_size_t)si, ".%d", prec);
        }
        /* length modifiers are accepted and ignored (Cyan values are 64-bit) */
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'j' || *p == 't' || *p == 'L') p++;
        char conv = *p;
        if (!conv) break;
        int64_t tag = 0, val = 0;
        if (conv != '%') FMT_NEXT(tag, val);
        (void)tag;
        if (conv == 'd' || conv == 'i') {
            spec[si++] = 'l'; spec[si++] = 'l'; spec[si++] = 'd'; spec[si] = 0;
            FMT_EMIT(spec, (long long)val);
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
            spec[si++] = 'l'; spec[si++] = 'l'; spec[si++] = conv; spec[si] = 0;
            FMT_EMIT(spec, (unsigned long long)val);
        } else if (conv == 'c') {
            spec[si++] = 'c'; spec[si] = 0;
            FMT_EMIT(spec, (int)val);
        } else if (conv == 's') {
            spec[si++] = 's'; spec[si] = 0;
            const char *sv = sdata(val);
            /* strings may be longer than the fixed buffer: format directly when huge */
            int sl = (int)strlen(sv);
            if (sl > 200) {
                /* honour precision manually when it was specified */
                int maxn = -1;
                const char *dot = 0;
                for (const char *q = spec; *q; q++) if (*q == '.') dot = q;
                if (dot) { maxn = 0; for (const char *q = dot + 1; *q && *q != 's'; q++) if (*q >= '0' && *q <= '9') maxn = maxn * 10 + (*q - '0'); }
                int plen = maxn >= 0 && maxn < sl ? maxn : sl;
                int w = 0, left = 0;
                for (const char *q = spec + 1; *q && *q != '.'; q++) {
                    if (*q == '-') left = 1;
                    else if (*q >= '0' && *q <= '9') w = w * 10 + (*q - '0');
                }
                if (w > plen && !left) for (int k = 0; k < w - plen; k++) FMT_APPEND(" ", 1);
                FMT_APPEND(sv, (rt_size_t)plen);
                if (w > plen && left) for (int k = 0; k < w - plen; k++) FMT_APPEND(" ", 1);
            } else {
                FMT_EMIT(spec, sv);
            }
        } else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' || conv == 'g' || conv == 'G' || conv == 'a' || conv == 'A') {
            spec[si++] = conv; spec[si] = 0;
            FMT_EMIT(spec, rt_dbits_to_d(val));
        } else if (conv == 'p') {
            spec[si++] = 'p'; spec[si] = 0;
            FMT_EMIT(spec, (void *)(intptr_t)val);
        } else {
            char ub[3]; ub[0] = '%'; ub[1] = conv; ub[2] = 0;
            FMT_APPEND(ub, 2);
        }
    }
#undef FMT_EMIT
#undef FMT_NEXT
#undef FMT_APPEND
    int64_t res = str_from_buf(out, n);
    if (heap) free(out);
    return res;
}

/* s[i] = ch: literal/read-only strings are copied first; the (new) handle is
 * returned so the compiler can store it back into the variable. */
int64_t rt_str_set(int64_t h, int64_t idx, int64_t ch) {
    CStr *s = S(h);
    if (!s || !s->data) cyanrt_trap("null string dereference");
    if (idx < 0 || idx >= s->len) cyanrt_trap("string index out of bounds");
    if (s->ro) { int64_t nh = str_from_buf(s->data, (rt_size_t)s->len); s = S(nh); h = nh; }
    s->data[idx] = (char)ch;
    return h;
}

/* Dynamic FFI call with mixed integer/pointer and double arguments (up to 6 GP
 * + 8 FP registers, variadic-capable).  x86_64 needs a small trampoline so
 * %al = number of vector registers (required by the SysV varargs ABI); on
 * AArch64 the plain C prototype works because GP and FP argument registers
 * are allocated independently. */
#if (defined(__x86_64__) || defined(__amd64__)) && defined(__GNUC__) && !defined(__TINYC__)
extern uint64_t cyan_ffi_call_x64(void *fn, const uint64_t *gp, const double *fp, int nfp, double *out_fp);
__asm__(".text\n.globl cyan_ffi_call_x64\n.type cyan_ffi_call_x64,@function\n"
        "cyan_ffi_call_x64:\n\t"
        "pushq %rbp\n\tmovq %rsp, %rbp\n\t"
        "pushq %r8\n\tpushq %r8\n\t"
        "movq %rdi, %r10\n\t"
        "movl %ecx, %eax\n\t"
        "movsd 0(%rdx), %xmm0\n\tmovsd 8(%rdx), %xmm1\n\t"
        "movsd 16(%rdx), %xmm2\n\tmovsd 24(%rdx), %xmm3\n\t"
        "movsd 32(%rdx), %xmm4\n\tmovsd 40(%rdx), %xmm5\n\t"
        "movsd 48(%rdx), %xmm6\n\tmovsd 56(%rdx), %xmm7\n\t"
        "movq %rsi, %r11\n\t"
        "movq 0(%r11), %rdi\n\tmovq 8(%r11), %rsi\n\t"
        "movq 16(%r11), %rdx\n\tmovq 24(%r11), %rcx\n\t"
        "movq 32(%r11), %r8\n\tmovq 40(%r11), %r9\n\t"
        "call *%r10\n\t"
        "movq -8(%rbp), %r11\n\t"
        "testq %r11, %r11\n\t"
        "jz 1f\n\t"
        "movsd %xmm0, (%r11)\n\t"
        "1:\n\t"
        "leave\n\tret\n");
static int64_t ffi_invoke_impl(uint64_t fn, const uint64_t *gp, const double *fp, int nfp, double *out_fp, int wantd) {
    (void)wantd;
    return (int64_t)cyan_ffi_call_x64((void *)(intptr_t)fn, gp, fp, nfp, out_fp);
}
#elif defined(__aarch64__) && defined(__GNUC__) && !defined(__TINYC__)
static int64_t ffi_invoke_impl(uint64_t fn, const uint64_t *gp, const double *fp, int nfp, double *out_fp, int wantd) {
    (void)nfp;
    if (wantd) {
        double (*fd)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t,
                     double, double, double, double, double, double) =
            (double (*)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t,
                        double, double, double, double, double, double))(intptr_t)fn;
        *out_fp = fd((int64_t)gp[0], (int64_t)gp[1], (int64_t)gp[2], (int64_t)gp[3], (int64_t)gp[4], (int64_t)gp[5],
                     fp[0], fp[1], fp[2], fp[3], fp[4], fp[5]);
        return 0;
    }
    uint64_t (*f)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t,
                  double, double, double, double, double, double) =
        (uint64_t (*)(int64_t, int64_t, int64_t, int64_t, int64_t, int64_t,
                      double, double, double, double, double, double))(intptr_t)fn;
    return (int64_t)f((int64_t)gp[0], (int64_t)gp[1], (int64_t)gp[2], (int64_t)gp[3], (int64_t)gp[4], (int64_t)gp[5],
                      fp[0], fp[1], fp[2], fp[3], fp[4], fp[5]);
}
#else
static int64_t ffi_invoke_impl(uint64_t fn, const uint64_t *gp, const double *fp, int nfp, double *out_fp, int wantd) {
    int64_t (*f)(int64_t, int64_t, int64_t, int64_t) = (int64_t (*)(int64_t, int64_t, int64_t, int64_t))(intptr_t)fn;
    (void)fp; (void)nfp; (void)out_fp; (void)wantd;
    return f((int64_t)gp[0], (int64_t)gp[1], (int64_t)gp[2], (int64_t)gp[3]);
}
#endif

int64_t rt_ffi_invoke(int64_t fn, int64_t listh, int64_t wantd) {
    if (!fn) { rt_set_err("ffi_invoke: null function pointer"); return 0; }
    int64_t *h = list_head(listh);
    int64_t *d = list_data(h);
    int64_t np = h[0] / 2;
    uint64_t gp[6] = {0, 0, 0, 0, 0, 0};
    double fp[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    int ni = 0, nf = 0;
    for (int64_t i = 0; i < np; i++) {
        int64_t tag = d[2 * i], val = d[2 * i + 1];
        if (tag == 3) { if (nf < 8) fp[nf++] = rt_dbits_to_d(val); }
        else if (ni < 6) gp[ni++] = (uint64_t)val;
    }
    double ret = 0.0;
    int64_t r = ffi_invoke_impl((uint64_t)fn, gp, fp, nf, &ret, (int)wantd);
    if (wantd) return rt_d_to_bits(ret);
    return r;
}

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
    case NAT_SRAND:
        srand((unsigned int)(a[0] & 0xffffffff));
        return 0;
    case NAT_TIME: {
        struct rt_timespec ts;
        clock_gettime(RT_CLOCK_REALTIME, &ts);
        return (int64_t)ts.tv_sec;
    }
    case NAT_ARR_SORT: {
        int64_t *arr = (int64_t *)(intptr_t)a[0];
        if (arr) rt_sort_i64(arr, arr[-1]);
        return 0;
    }
    case NAT_STR_SORT: {
        int64_t *arr = (int64_t *)(intptr_t)a[0];
        if (arr) rt_sort_str(arr, arr[-1]);
        return 0;
    }
    case NAT_DIR_LIST:
        return rt_dir_list(a[0]);
    case NAT_MAKE_DIR:
        if (mkdir(sdata(a[0]), 493u) == 0) return 1;
        rt_set_err("make_dir failed");
        return 0;
    case NAT_REMOVE_FILE:
        if (unlink(sdata(a[0])) == 0) return 1;
        rt_set_err("remove_file failed");
        return 0;
    case NAT_CWD:
        return rt_cwd();
    case NAT_REMOVE_DIR:
        if (rmdir(sdata(a[0])) == 0) return 1;
        rt_set_err("remove_dir failed");
        return 0;
    case NAT_FADD: return rt_d_to_bits(rt_dbits_to_d(a[0]) + rt_dbits_to_d(a[1]));
    case NAT_FSUB: return rt_d_to_bits(rt_dbits_to_d(a[0]) - rt_dbits_to_d(a[1]));
    case NAT_FMUL: return rt_d_to_bits(rt_dbits_to_d(a[0]) * rt_dbits_to_d(a[1]));
    case NAT_FDIV: return rt_d_to_bits(rt_dbits_to_d(a[0]) / rt_dbits_to_d(a[1]));
    case NAT_FNEG: return rt_d_to_bits(-rt_dbits_to_d(a[0]));
    case NAT_FLT: return rt_dbits_to_d(a[0]) < rt_dbits_to_d(a[1]);
    case NAT_FLE: return rt_dbits_to_d(a[0]) <= rt_dbits_to_d(a[1]);
    case NAT_FGT: return rt_dbits_to_d(a[0]) > rt_dbits_to_d(a[1]);
    case NAT_FGE: return rt_dbits_to_d(a[0]) >= rt_dbits_to_d(a[1]);
    case NAT_FEQ: return rt_dbits_to_d(a[0]) == rt_dbits_to_d(a[1]);
    case NAT_FNE: return rt_dbits_to_d(a[0]) != rt_dbits_to_d(a[1]);
    case NAT_PRINT_DOUBLE: {
        char dbuf[64];
        snprintf(dbuf, sizeof(dbuf), "%.15g", rt_dbits_to_d(a[0]));
        printf("%s\n", dbuf);
        return 0;
    }
    case NAT_TO_DOUBLE: return rt_d_to_bits((double)a[0]);
    case NAT_DOUBLE_TO_INT: return (int64_t)rt_dbits_to_d(a[0]);
    case NAT_LIST_NEW: return rt_list_new();
    case NAT_LIST_PUSH: return rt_list_push(a[0], a[1]);
    case NAT_LIST_POP: return rt_list_pop(a[0]);
    case NAT_LIST_GET: return rt_list_get(a[0], a[1]);
    case NAT_LIST_SET: return rt_list_set(a[0], a[1], a[2]);
    case NAT_LIST_LEN: return rt_list_len(a[0]);
    case NAT_LIST_INSERT: return rt_list_insert(a[0], a[1], a[2]);
    case NAT_LIST_REMOVE: return rt_list_remove(a[0], a[1]);
    case NAT_LIST_CLEAR: return rt_list_clear(a[0]);
    case NAT_LIST_REVERSE: return rt_list_reverse(a[0]);
    case NAT_LIST_SORT: return rt_list_sort(a[0]);
    case NAT_LIST_CONTAINS: return rt_list_contains(a[0], a[1]);
    case NAT_LIST_GET_STR: return rt_list_get(a[0], a[1]);
    case NAT_LIST_JOIN: return rt_list_join(a[0], a[1]);
    case NAT_LIST_CLONE: return rt_list_clone(a[0]);
    case NAT_ERR_GET: return g_err_flag ? 1 : 0;
    case NAT_ERR_MSG: return str_from_buf(g_err_text, strlen(g_err_text));
    case NAT_ERR_CLEAR: g_err_flag = 0; g_err_text[0] = 0; return 0;
    case NAT_THROW: rt_set_err(sdata(a[0])); return 0;
    case NAT_OBJ_COPY: return rt_obj_copy(a[0]);
    case NAT_FFI_OPEN: return rt_ffi_open(a[0]);
    case NAT_FFI_SYM: return rt_ffi_sym(a[0], a[1]);
    case NAT_FFI_CALL: return rt_ffi_call(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
    case NAT_FFI_TO_CSTR: return rt_ffi_to_cstr(a[0]);
    case NAT_FFI_FROM_CSTR: return rt_ffi_from_cstr(a[0]);
    case NAT_FFI_FREE: return rt_ffi_free(a[0]);
    case NAT_FFI_CALL_I32: return rt_ffi_call_i32(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
    case NAT_GUI_OPEN: return rt_gui_open(a[0], a[1], a[2]);
    case NAT_GUI_CLOSE: return rt_gui_close();
    case NAT_GUI_POLL: return rt_gui_poll();
    case NAT_GUI_CLEAR: return rt_gui_clear(a[0]);
    case NAT_GUI_RECT: return rt_gui_rect(a[0], a[1], a[2], a[3], a[4]);
    case NAT_GUI_TEXT: return rt_gui_text(a[0], a[1], a[2], a[3]);
    case NAT_GUI_FLUSH: return rt_gui_flush();
    case NAT_GUI_ALERT: return rt_gui_alert(a[0], a[1]);
    case NAT_ERR_DIE: return rt_err_die();
    case NAT_FORMAT: return rt_format(a[0], a[1]);
    case NAT_STR_SET: return rt_str_set(a[0], a[1], a[2]);
    case NAT_FFI_INVOKE: return rt_ffi_invoke(a[0], a[1], a[2]);
    case NAT_MAP_NEW: return rt_map_new();
    case NAT_MAP_SET: return rt_map_set(a[0], a[1], a[2]);
    case NAT_MAP_GET: return rt_map_get(a[0], a[1]);
    case NAT_MAP_HAS: return rt_map_has(a[0], a[1]);
    case NAT_MAP_DEL: return rt_map_del(a[0], a[1]);
    case NAT_MAP_LEN: return rt_map_len(a[0]);
    case NAT_MAP_KEYS: return rt_map_keys(a[0]);
    case NAT_MAP_CLEAR: return rt_map_clear(a[0]);
    case NAT_FILE_APPEND: {
        const char *path = sdata(a[0]);
        FILE *f = fopen(path, "ab");
        if (!f) { rt_set_err("file_append: cannot open file"); return 0; }
        rt_size_t n = strlen(sdata(a[1]));
        rt_size_t w = n ? fwrite(sdata(a[1]), 1, n, f) : 0;
        fclose(f);
        if (w != n) { rt_set_err("file_append: write failed"); return 0; }
        return 1;
    }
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
        if (!f) { rt_set_err("file_read: cannot open file"); return str_from_buf("", 0); }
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
        if (!f) { rt_set_err("file_write: cannot open file"); return 0; }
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
    case NAT_GC:
        return cyanrt_gc_collect();
    default:
        fprintf(stderr, "cyanrt: unknown native %d\n", idx);
        return 0;
    }
}
