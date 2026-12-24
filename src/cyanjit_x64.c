/* jit_x64.c — Cyan native machine-code JIT backend for x86_64.
 *
 * Each CYAN bytecode function is translated on first use into real x86_64 machine
 * code (mmap RW -> emit -> mprotect RX) and then called directly. Values live in a
 * C-side frame (locals[256], stack[1024]) addressed through callee-saved registers:
 *   r12 = JitCtx*   rbx = sp (value stack depth)
 *   r13 = st[]      r14 = locals[]
 * Complex operations (calls back into the VM, native builtins, array helpers,
 * integer div/mod) call small C helpers with normal SysV ABI.
 * Functions that fail to compile fall back to the interpreter transparently.
 * Disable with CYAN_JIT=0. Non-x86_64 builds: interpreter only.
 */
#include "cyanjit.h"
#include "cyanrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

#if defined(__x86_64__)

int jit_available(void) { return 1; }

#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>

#define JVM_STACK CYAN_STACK_CAP
#define JVM_LOCALS 256
#define JVM_MAX_DEPTH 2000

typedef struct JitCtx JitCtx;
typedef int64_t (*JitFn)(JitCtx *ctx, const int64_t *args);
struct JitCtx {
    int64_t *globals;  /* offset 0  */
    char **consts;     /* offset 8  */
    int64_t depth;     /* offset 16 */
    JitFn *cache;      /* offset 24 */
};

static CybProgram *g_p;
static JitInterpFn g_interp;
static int g_depth;
static JitFn *g_cache;      /* per-function compiled entry (NULL if not compiled) */
static uint8_t *g_state;    /* 0 = not tried, 1 = ok, 2 = failed */
static int *g_stmax;        /* per-function max expression-stack slots (from verifier) */


/* ---- C helpers called from JIT code ---- */
static int64_t jit_divmod(int64_t a, int64_t b, int64_t mod) {
    if (!b) cyanrt_trap(mod ? "modulo by zero" : "division by zero");
    if (b == -1 && a == INT64_MIN) return mod ? 0 : INT64_MIN;
    return mod ? a % b : a / b;
}

static int64_t jit_call_slow(JitCtx *ctx, uint32_t fidx, const int64_t *args);
static int64_t jit_call_indirect(JitCtx *ctx, int64_t fidx, const int64_t *args, int64_t argc);

static int64_t jit_do_native(uint32_t idx, const int64_t *args) {
    if (idx >= NAT_COUNT) return 0;
    return cyanrt_native((int)idx, args, cyanrt_argc[idx]);
}

/* ---- byte buffer emitter ---- */
typedef struct {
    uint8_t *b;
    size_t n, cap;
    int err;
} Buf;

static void eb(Buf *b, uint8_t v) {
    if (b->n >= b->cap) { b->err = 1; return; }
    b->b[b->n++] = v;
}
static void e32(Buf *b, uint32_t v) {
    eb(b, (uint8_t)(v & 0xff)); eb(b, (uint8_t)((v >> 8) & 0xff));
    eb(b, (uint8_t)((v >> 16) & 0xff)); eb(b, (uint8_t)((v >> 24) & 0xff));
}
static void e64(Buf *b, uint64_t v) {
    for (int i = 0; i < 8; i++) eb(b, (uint8_t)((v >> (8 * i)) & 0xff));
}
static void rex(Buf *b, int w, int r, int x, int bb) {
    uint8_t v = (uint8_t)(0x40 | (w ? 8 : 0) | (r ? 4 : 0) | (x ? 2 : 0) | (bb ? 1 : 0));
    if (v != 0x40) eb(b, v);
}

static void mov_r_imm64(Buf *b, int reg, uint64_t imm) {
    rex(b, 1, 0, 0, reg >= 8);
    eb(b, (uint8_t)(0xB8 + (reg & 7)));
    e64(b, imm);
}
static void patch_rel32(Buf *b, size_t pos) {
    int32_t rel = (int32_t)((int64_t)b->n - (int64_t)(pos + 4));
    memcpy(b->b + pos, &rel, 4);
}

static void jcc_rel32(Buf *b, uint8_t cc);
static void call_helper(Buf *b, void *fn);
static void emit_gc_poll(Buf *b) {
    mov_r_imm64(b, 11, (uint64_t)(uintptr_t)&cyanrt_gc_pending_flag);
    eb(b, 0x41); eb(b, 0x83); eb(b, 0x3B); eb(b, 0x00); /* cmp dword [r11], 0 */
    jcc_rel32(b, 0x84);                                  /* jz skip */
    size_t skip = b->n - 4;
    call_helper(b, (void *)cyanrt_gc_poll);
    int32_t rel = (int32_t)(b->n - (skip + 4));
    memcpy(b->b + skip, &rel, 4);
}
static void call_helper(Buf *b, void *fn) {
    mov_r_imm64(b, 11, (uint64_t)(uintptr_t)fn);
    eb(b, 0x41); eb(b, 0xFF); eb(b, 0xD3);            /* call r11 */
}
/* Record trap location (function name, bytecode pc, source line) in the runtime
 * globals.  Only emitted on rare trap/slow paths, so the hot path pays nothing.
 * Clobbers rax and r11. */
static uint32_t jit_line_of(const CybFunc *fn, uint32_t pc) {
    uint32_t ln = 0;
    if (fn->nlines) {
        uint32_t lo = 0, hi = fn->nlines;
        while (lo < hi) {
            uint32_t m = (lo + hi) / 2;
            if (fn->line_pc[m] <= pc) lo = m + 1; else hi = m;
        }
        if (lo > 0) ln = fn->line_ln[lo - 1];
    }
    return ln;
}
static void jit_set_trap_loc(Buf *b, const CybFunc *fn, uint32_t pc) {
    mov_r_imm64(b, 11, (uint64_t)(uintptr_t)&cyanrt_trap_func);
    mov_r_imm64(b, 0, (uint64_t)(uintptr_t)fn->name);
    eb(b, 0x49); eb(b, 0x89); eb(b, 0x03);
    mov_r_imm64(b, 11, (uint64_t)(uintptr_t)&cyanrt_trap_pc);
    mov_r_imm64(b, 0, (uint64_t)pc);
    eb(b, 0x49); eb(b, 0x89); eb(b, 0x03);
    mov_r_imm64(b, 11, (uint64_t)(uintptr_t)&cyanrt_trap_line);
    mov_r_imm64(b, 0, (uint64_t)jit_line_of(fn, pc));
    eb(b, 0x49); eb(b, 0x89); eb(b, 0x03);
}

/* mov reg, [r12 + disp8] */
static void load_ctx(Buf *b, int reg, int disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x8B);
    eb(b, (uint8_t)(0x44 | ((reg & 7) << 3)));
    eb(b, 0x24);
    eb(b, (uint8_t)disp);
}
/* mov reg, [rax + disp32] */
static void load_rax_off(Buf *b, int reg, int32_t disp) {
    rex(b, 1, reg >= 8, 0, 0);
    eb(b, 0x8B);
    eb(b, (uint8_t)(0x80 | ((reg & 7) << 3)));
    e32(b, (uint32_t)disp);
}
/* mov reg, [rdx + disp32] */
static void load_rdx_off(Buf *b, int reg, int32_t disp) {
    rex(b, 1, reg >= 8, 0, 0);
    eb(b, 0x8B);
    eb(b, (uint8_t)(0x80 | ((reg & 7) << 3) | 2));
    e32(b, (uint32_t)disp);
}
/* mov [rdx + disp32], rax */
static void store_rdx_off(Buf *b, int32_t disp) {
    rex(b, 1, 0, 0, 0);
    eb(b, 0x89);
    eb(b, 0x82);
    e32(b, (uint32_t)disp);
}
/* mov reg, [r14 + disp32] / mov [r14 + disp32], reg */
static void load_locals(Buf *b, int reg, int32_t disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x8B);
    eb(b, (uint8_t)(0x80 | ((reg & 7) << 3) | 6));
    e32(b, (uint32_t)disp);
}
static void store_locals(Buf *b, int reg, int32_t disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x89);
    eb(b, (uint8_t)(0x80 | ((reg & 7) << 3) | 6));
    e32(b, (uint32_t)disp);
}
/* mov reg, [r13 + rbx*8 + disp8] / mov [r13 + rbx*8 + disp8], reg */
static void st_load(Buf *b, int reg, int disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x8B);
    eb(b, (uint8_t)(0x44 | ((reg & 7) << 3)));
    eb(b, 0xDD);
    eb(b, (uint8_t)disp);
}
static void st_store(Buf *b, int reg, int disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x89);
    eb(b, (uint8_t)(0x44 | ((reg & 7) << 3)));
    eb(b, 0xDD);
    eb(b, (uint8_t)disp);
}
static void st_loadsd(Buf *b, int xmm, int disp) {
    eb(b, 0xF2); rex(b, 1, xmm >= 8, 0, 1);
    eb(b, 0x0F); eb(b, 0x10);
    eb(b, (uint8_t)(0x44 | ((xmm & 7) << 3))); eb(b, 0xDD); eb(b, (uint8_t)disp);
}
static void st_storesd(Buf *b, int xmm, int disp) {
    eb(b, 0xF2); rex(b, 1, xmm >= 8, 0, 1);
    eb(b, 0x0F); eb(b, 0x11);
    eb(b, (uint8_t)(0x44 | ((xmm & 7) << 3))); eb(b, 0xDD); eb(b, (uint8_t)disp);
}
/* op rax, [r13 + rbx*8] */
static void alu_st(Buf *b, uint8_t op) {
    rex(b, 1, 0, 0, 1);
    eb(b, op);
    eb(b, 0x44);
    eb(b, 0xDD);
    eb(b, 0);
}
static void inc_rbx(Buf *b) { rex(b, 1, 0, 0, 0); eb(b, 0xFF); eb(b, 0xC3); }
static void dec_rbx(Buf *b) { rex(b, 1, 0, 0, 0); eb(b, 0xFF); eb(b, 0xCB); }
static void sub_rbx_imm(Buf *b, uint32_t v) {
    if (!v) return;
    rex(b, 1, 0, 0, 0); eb(b, 0x81); eb(b, 0xEB); e32(b, v);
}
/* lea reg, [r13 + rbx*8 + disp32] */
static void lea_st(Buf *b, int reg, int32_t disp) {
    rex(b, 1, reg >= 8, 0, 1);
    eb(b, 0x8D);
    eb(b, (uint8_t)(0x80 | ((reg & 7) << 3) | 4));
    eb(b, 0xDD);
    e32(b, (uint32_t)disp);
}
static void jmp_rel32(Buf *b) { eb(b, 0xE9); e32(b, 0); }
static void jcc_rel32(Buf *b, uint8_t cc) { eb(b, 0x0F); eb(b, cc); e32(b, 0); }
/* Patch the rel32 field of a branch previously emitted at byte offset `pos` to
 * jump to the current end of the buffer. */
static void patch_jump_here(Buf *b, size_t pos) {
    int32_t rel = (int32_t)((int64_t)b->n - (int64_t)(pos + 4));
    memcpy(b->b + pos, &rel, 4);
}

/* ---- jump fixups ---- */
typedef struct {
    size_t pos;     /* offset of rel32 field */
    int native;     /* 0: target is bytecode pc, 1: target is native offset */
    uint32_t tpc;
    size_t nat;
} Fixup;

typedef struct {
    Fixup *f;
    size_t n, cap;
} Fixups;

static void add_fix(Fixups *fx, size_t pos, int native, uint32_t tpc, size_t nat) {
    if (fx->n >= fx->cap) return;
    fx->f[fx->n].pos = pos;
    fx->f[fx->n].native = native;
    fx->f[fx->n].tpc = tpc;
    fx->f[fx->n].nat = nat;
    fx->n++;
}

static uint16_t rd_u16(const uint8_t *c) { return (uint16_t)(c[0] | (c[1] << 8)); }
static int32_t rd_i32(const uint8_t *c) {
    return (int32_t)((uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24));
}
static uint32_t rd_u32(const uint8_t *c) { return (uint32_t)rd_i32(c); }

/* instruction size (0 = illegal) */
static int inst_size(uint8_t op) {
    switch (op) {
    case OP_PUSH: case OP_PUSHS: case OP_GLOAD: case OP_GSTORE:
    case OP_JMP: case OP_JZ: case OP_JNZ: case OP_CALL: case OP_CALLN: case OP_CALLI:
        return 5;
    case OP_LOAD: case OP_STORE: case OP_FGET: case OP_FSET: case OP_ADDR_LOCAL:
        return 3;
    case OP_ADDR_GLOB:
        return 5;
    default:
        return 1;
    }
}

static int op_known(uint8_t op) {
    switch (op) {
    case OP_NOP: case OP_PUSH: case OP_PUSHS: case OP_LOAD: case OP_STORE:
    case OP_GLOAD: case OP_GSTORE: case OP_POP: case OP_DUP:
    case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_NEG:
    case OP_BAND: case OP_BOR: case OP_BNOT: case OP_BXOR: case OP_SHL: case OP_SHR:
    case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: case OP_LNOT:
    case OP_JMP: case OP_JZ: case OP_JNZ: case OP_CALL: case OP_CALLN: case OP_CALLI: case OP_RET:
    case OP_NEWARR: case OP_ALOAD: case OP_ASTORE: case OP_ALEN: case OP_HALT:
    case OP_NEWOBJ: case OP_FGET: case OP_FSET: case OP_ADDR_LOCAL: case OP_ADDR_GLOB:
    case OP_PLOAD: case OP_PSTORE:
        return 1;
    default:
        return 0;
    }
}

/* Compile one bytecode function to native code. Returns NULL if unsupported/bad. */
static JitFn compile_func(uint32_t fidx) {
    CybFunc *fn = &g_p->funcs[fidx];
    const uint8_t *c = fn->code;
    uint32_t n = fn->code_len;
    if (!c || n == 0) return NULL;

    /* pass 1: decode + validate boundaries */
    size_t *off = (size_t *)calloc((size_t)n + 1, sizeof(size_t));
    uint8_t *is_bound = (uint8_t *)calloc((size_t)n + 1, 1);
    if (!off || !is_bound) { free(off); free(is_bound); return NULL; }
    for (uint32_t i = 0; i <= n; i++) off[i] = (size_t)-1;

    uint32_t pc = 0;
    int ok = 1;
    while (pc < n) {
        is_bound[pc] = 1;
        uint8_t op = c[pc];
        int sz = inst_size(op);
        if (!op_known(op) || sz == 0 || pc + (uint32_t)sz > n) { ok = 0; break; }
        pc += (uint32_t)sz;
    }
    is_bound[n] = 1;
    if (!ok || pc != n) { free(off); free(is_bound); return NULL; }

    /* validate operand indices and jump targets */
    for (pc = 0; ok && pc < n; pc += (uint32_t)inst_size(c[pc])) {
        uint8_t op = c[pc];
        if (op == OP_PUSHS && rd_u32(c + pc + 1) >= g_p->nconst) ok = 0;
        else if ((op == OP_GLOAD || op == OP_GSTORE) && rd_u32(c + pc + 1) >= g_p->nglob) ok = 0;
        else if ((op == OP_LOAD || op == OP_STORE) && (rd_u16(c + pc + 1) >= JVM_LOCALS || rd_u16(c + pc + 1) >= fn->nlocals)) ok = 0;
        else if (op == OP_CALL && rd_u32(c + pc + 1) >= g_p->nfunc) ok = 0;
        else if (op == OP_ADDR_GLOB && rd_u32(c + pc + 1) >= g_p->nglob) ok = 0;
        else if (op == OP_ADDR_LOCAL && (rd_u16(c + pc + 1) >= JVM_LOCALS || rd_u16(c + pc + 1) >= fn->nlocals)) ok = 0;
        else if (op == OP_CALLN && rd_u32(c + pc + 1) >= NAT_COUNT) ok = 0;
        else if (op == OP_JMP || op == OP_JZ || op == OP_JNZ) {
            int64_t tgt = (int64_t)(pc + 5) + rd_i32(c + pc + 1);
            if (tgt < 0 || tgt > (int64_t)n || !is_bound[(uint32_t)tgt]) ok = 0;
        }
    }
    if (!ok) { free(off); free(is_bound); return NULL; }

    /* pass 1b: verify stack depth is consistent and in bounds at every pc, so the
     * generated code (which omits per-instruction bounds checks) is memory-safe. */
    int maxout_all = 0;
    {
        int *sp_in = (int *)malloc(((size_t)n + 1) * sizeof(int));
        uint32_t *queue = (uint32_t *)malloc(((size_t)n + 1) * sizeof(uint32_t));
        if (!sp_in || !queue) { free(sp_in); free(queue); free(off); free(is_bound); return NULL; }
        for (uint32_t i2 = 0; i2 <= n; i2++) sp_in[i2] = -2;
        uint32_t qh = 0, qt = 0;
        sp_in[0] = 0; queue[qt++] = 0;
        int maxout = 0;
        while (ok && qh < qt) {
            uint32_t at = queue[qh++];
            int s = sp_in[at];
            uint8_t op = c[at];
            int sz2 = inst_size(op);
            int out = s, need = 0;
            int have_succ = 1;
            uint32_t succ0 = 0, succ1 = 0; int nsucc = 0;
            int64_t tgt = -1;
            switch (op) {
            case OP_PUSH: case OP_PUSHS: case OP_LOAD: case OP_GLOAD: out = s + 1; break;
            case OP_DUP: need = 1; out = s + 1; break;
            case OP_POP: case OP_STORE: case OP_GSTORE: need = 1; out = s - 1; break;
            case OP_NEG: case OP_BNOT: case OP_LNOT: case OP_NEWARR: case OP_ALEN:
            case OP_NEWOBJ: case OP_FGET: case OP_PLOAD: need = 1; break;
            case OP_FSET: case OP_PSTORE: need = 2; out = s - 2; break;
            case OP_ADDR_LOCAL: case OP_ADDR_GLOB: out = s + 1; break;
            case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
            case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR:
            case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
                need = 2; out = s - 1; break;
            case OP_ALOAD: need = 2; out = s - 1; break;
            case OP_ASTORE: need = 3; out = s - 3; break;
            case OP_JZ: case OP_JNZ:
                need = 1; out = s - 1;
                tgt = (int64_t)(at + 5) + rd_i32(c + at + 1);
                succ0 = (uint32_t)tgt; succ1 = at + (uint32_t)sz2; nsucc = 2; have_succ = 0;
                break;
            case OP_JMP:
                tgt = (int64_t)(at + 5) + rd_i32(c + at + 1);
                succ0 = (uint32_t)tgt; nsucc = 1; have_succ = 0;
                break;
            case OP_CALL: {
                uint32_t fi2 = rd_u32(c + at + 1);
                uint32_t ac2 = g_p->funcs[fi2].nparams;
                if (s < (int)ac2) ok = 0;
                out = s - (int)ac2 + 1;
                break;
            }
            case OP_CALLN: {
                uint32_t ni2 = rd_u32(c + at + 1);
                uint32_t ac2 = cyanrt_argc[ni2];
                if (s < (int)ac2) ok = 0;
                out = s - (int)ac2 + 1;
                break;
            }
            case OP_CALLI: {
                uint32_t ac2 = rd_u32(c + at + 1);
                if (s < (int)ac2 + 1) ok = 0;
                out = s - (int)ac2;
                break;
            }
            case OP_RET: case OP_HALT: have_succ = 0; nsucc = 0; break;
            default: break; /* NOP */
            }
            if (need && s < need) ok = 0;
            if (out < 0 || out > JVM_STACK) ok = 0;
            if (!ok) break;
            if (out > maxout) maxout = out;
            if (have_succ) { succ0 = at + (uint32_t)sz2; nsucc = 1; }
            for (int k = 0; k < nsucc && ok; k++) {
                uint32_t s2 = (k == 0) ? succ0 : succ1;
                if (sp_in[s2] == -2) { sp_in[s2] = out; queue[qt++] = s2; }
                else if (sp_in[s2] != out) ok = 0;
            }
        }
        if (ok && g_stmax) g_stmax[fidx] = maxout + 1;
        maxout_all = maxout + 1;
        free(sp_in); free(queue);
    }
    if (!ok) { free(off); free(is_bound); return NULL; }

    /* allocate code buffer */
    size_t cap = (size_t)n * 64 + 512;
    uint8_t *mem = (uint8_t *)mmap(NULL, cap, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { free(off); free(is_bound); return NULL; }
    Buf b = { mem, 0, cap, 0 };

    Fixups fx;
    fx.cap = (size_t)n + 8;
    fx.f = (Fixup *)calloc(fx.cap, sizeof(Fixup));
    fx.n = 0;
    if (!fx.f) { munmap(mem, cap); free(off); free(is_bound); return NULL; }

    /* prologue: each JIT frame lives on the native stack (locals + value stack),
     * so JIT-to-JIT calls are plain native calls with no C helper or heap frame. */
    int nl = fn->nlocals;
    if (nl > JVM_LOCALS) nl = JVM_LOCALS;
    int stsz = maxout_all + 4;
    if (stsz < 8) stsz = 8;
    size_t frame_bytes = (size_t)nl * 8 + (size_t)stsz * 8;
    size_t frame = ((frame_bytes + 15u) & ~(size_t)15u) + 8u; /* keep rsp 16-byte aligned after 4 pushes */
    eb(&b, 0x53);                                   /* push rbx */
    eb(&b, 0x41); eb(&b, 0x54);                     /* push r12 */
    eb(&b, 0x41); eb(&b, 0x55);                     /* push r13 */
    eb(&b, 0x41); eb(&b, 0x56);                     /* push r14 */
    eb(&b, 0x48); eb(&b, 0x81); eb(&b, 0xEC); e32(&b, (uint32_t)frame); /* sub rsp, frame */
    eb(&b, 0x49); eb(&b, 0x89); eb(&b, 0xFC);       /* mov r12, rdi */
    eb(&b, 0x49); eb(&b, 0x89); eb(&b, 0xE6);       /* mov r14, rsp  (locals base) */
    eb(&b, 0x4D); eb(&b, 0x8D); eb(&b, 0xAE); e32(&b, (uint32_t)(nl * 8)); /* lea r13, [r14 + nl*8] (value stack) */
    /* depth guard: if (ctx->depth >= JVM_MAX_DEPTH) trap; ctx->depth++ */
    eb(&b, 0x49); eb(&b, 0x8B); eb(&b, 0x44); eb(&b, 0x24); eb(&b, (int)(int8_t)offsetof(JitCtx, depth)); /* mov rax, [r12+depth] */
    eb(&b, 0x48); eb(&b, 0x3D); e32(&b, JVM_MAX_DEPTH);  /* cmp rax, JVM_MAX_DEPTH */
    eb(&b, 0x72); size_t okj = b.n; eb(&b, 0);      /* jb ok */
    jit_set_trap_loc(&b, fn, 0);                    /* only when overflow */
    mov_r_imm64(&b, 7, (uint64_t)(uintptr_t)"stack overflow (recursion too deep)");
    call_helper(&b, (void *)cyanrt_trap);
    b.b[okj] = (uint8_t)(b.n - (okj + 1));
    eb(&b, 0x48); eb(&b, 0xFF); eb(&b, 0xC0);       /* inc rax */
    eb(&b, 0x49); eb(&b, 0x89); eb(&b, 0x44); eb(&b, 0x24); eb(&b, (int)(int8_t)offsetof(JitCtx, depth)); /* mov [r12+depth], rax */
    eb(&b, 0x31); eb(&b, 0xDB);                     /* xor ebx, ebx */
    /* clear locals (slots that are not parameters stay zero) */
    eb(&b, 0x31); eb(&b, 0xC0);                     /* xor eax, eax */
    for (int i = 0; i < nl; i++) store_locals(&b, 0, i * 8);
    /* copy params from rsi (skip if NULL) */
    int np = fn->nparams;
    if (np > JVM_LOCALS) np = JVM_LOCALS;
    if (np > 0) {
        eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xF6);   /* test rsi, rsi */
        jcc_rel32(&b, 0x84);                        /* jz past copy */
        size_t jzpos = b.n - 4;
        for (int i = 0; i < np; i++) {
            rex(&b, 1, 0, 0, 0); eb(&b, 0x8B);
            eb(&b, 0x86); e32(&b, (uint32_t)(i * 8)); /* mov rax, [rsi+8*i] */
            store_locals(&b, 0, i * 8);              /* mov [r14+8*i], rax */
        }
        int32_t rel = (int32_t)(b.n - (jzpos + 4));
        memcpy(b.b + jzpos, &rel, 4);
    }

    /* pass 2: emit */
    for (pc = 0; pc < n; ) {
        off[pc] = b.n;
        uint8_t op = c[pc];
        int sz = inst_size(op);
        switch (op) {
        case OP_NOP: break;
        case OP_PUSH: {
            int64_t v = (int64_t)rd_i32(c + pc + 1);
            mov_r_imm64(&b, 0, (uint64_t)v);
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_PUSHS: {
            uint32_t idx = rd_u32(c + pc + 1);
            load_ctx(&b, 0, (int)offsetof(JitCtx, consts));
            load_rax_off(&b, 0, (int32_t)(idx * 8));
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_LOAD: {
            uint16_t slot = rd_u16(c + pc + 1);
            load_locals(&b, 0, (int32_t)(slot * 8));
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_STORE: {
            uint16_t slot = rd_u16(c + pc + 1);
            dec_rbx(&b); st_load(&b, 0, 0);
            store_locals(&b, 0, (int32_t)(slot * 8));
            break;
        }
        case OP_GLOAD: {
            uint32_t idx = rd_u32(c + pc + 1);
            load_ctx(&b, 2, (int)offsetof(JitCtx, globals));
            load_rdx_off(&b, 0, (int32_t)(idx * 8));
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_GSTORE: {
            uint32_t idx = rd_u32(c + pc + 1);
            dec_rbx(&b); st_load(&b, 0, 0);
            load_ctx(&b, 2, (int)offsetof(JitCtx, globals));
            /* mov [rdx+8*idx], rax */
            store_rdx_off(&b, (int32_t)(idx * 8));
            break;
        }
        case OP_POP: dec_rbx(&b); break;
        case OP_DUP:
            st_load(&b, 0, -8); st_store(&b, 0, 0); inc_rbx(&b);
            break;
        case OP_ADD: dec_rbx(&b); st_load(&b, 0, -8); alu_st(&b, 0x03); st_store(&b, 0, -8); break;
        case OP_SUB: dec_rbx(&b); st_load(&b, 0, -8); alu_st(&b, 0x2B); st_store(&b, 0, -8); break;
        case OP_MUL:
            dec_rbx(&b); st_load(&b, 0, -8);
            rex(&b, 1, 0, 0, 1); eb(&b, 0x0F); eb(&b, 0xAF); eb(&b, 0x44); eb(&b, 0xDD); eb(&b, 0);
            st_store(&b, 0, -8);
            break;
        case OP_DIV: case OP_MOD: {
            dec_rbx(&b);
            st_load(&b, 7, -8);        /* rdi = a */
            st_load(&b, 6, 0);         /* rsi = b */
            /* fast path: b != 0 && b != -1 -> native idiv (no helper call) */
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xF6);          /* test rsi, rsi */
            jcc_rel32(&b, 0x84); size_t slow1 = b.n - 4;        /* jz  slow */
            eb(&b, 0x48); eb(&b, 0x83); eb(&b, 0xFE); eb(&b, 0xFF); /* cmp rsi, -1 */
            jcc_rel32(&b, 0x84); size_t slow2 = b.n - 4;        /* je  slow */
            eb(&b, 0x48); eb(&b, 0x89); eb(&b, 0xF8);           /* mov rax, rdi */
            eb(&b, 0x48); eb(&b, 0x99);                          /* cqo */
            eb(&b, 0x48); eb(&b, 0xF7); eb(&b, 0xFE);           /* idiv rsi */
            if (op == OP_MOD) { eb(&b, 0x48); eb(&b, 0x89); eb(&b, 0xD0); } /* mov rax, rdx */
            jmp_rel32(&b); size_t donej = b.n - 4;
            patch_jump_here(&b, slow1);
            patch_jump_here(&b, slow2);
            jit_set_trap_loc(&b, fn, pc);                        /* only on b==0 or -1 */
            eb(&b, 0xBA); e32(&b, op == OP_MOD ? 1u : 0u);      /* mov edx, mod */
            call_helper(&b, (void *)jit_divmod);
            patch_jump_here(&b, donej);
            st_store(&b, 0, -8);
            break;
        }
        case OP_NEG:
            st_load(&b, 0, -8);
            eb(&b, 0x48); eb(&b, 0xF7); eb(&b, 0xD8); /* neg rax */
            st_store(&b, 0, -8);
            break;
        case OP_BAND: dec_rbx(&b); st_load(&b, 0, -8); alu_st(&b, 0x23); st_store(&b, 0, -8); break;
        case OP_BOR:  dec_rbx(&b); st_load(&b, 0, -8); alu_st(&b, 0x0B); st_store(&b, 0, -8); break;
        case OP_BNOT:
            st_load(&b, 0, -8);
            eb(&b, 0x48); eb(&b, 0xF7); eb(&b, 0xD0); /* not rax */
            st_store(&b, 0, -8);
            break;
        case OP_BXOR: dec_rbx(&b); st_load(&b, 0, -8); alu_st(&b, 0x33); st_store(&b, 0, -8); break;
        case OP_SHL: case OP_SHR:
            dec_rbx(&b);
            st_load(&b, 0, -8);               /* rax = a */
            st_load(&b, 1, 0);                /* rcx = b */
            if (op == OP_SHL) { eb(&b, 0x48); eb(&b, 0xD3); eb(&b, 0xE0); } /* shl rax, cl */
            else { eb(&b, 0x48); eb(&b, 0xD3); eb(&b, 0xF8); }              /* sar rax, cl */
            st_store(&b, 0, -8);
            break;
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            uint8_t cc = 0x94; /* sete */
            if (op == OP_NE) cc = 0x95;
            else if (op == OP_LT) cc = 0x9C;
            else if (op == OP_LE) cc = 0x9E;
            else if (op == OP_GT) cc = 0x9F;
            else if (op == OP_GE) cc = 0x9D;
            dec_rbx(&b);
            st_load(&b, 0, -8);
            alu_st(&b, 0x3B);          /* cmp rax, [st+0] */
            eb(&b, 0x0F); eb(&b, cc); eb(&b, 0xC0); /* setcc al (must not clobber flags) */
            eb(&b, 0x0F); eb(&b, 0xB6); eb(&b, 0xC8); /* movzx ecx, al */
            st_store(&b, 1, -8);       /* store rcx */
            break;
        }
        case OP_LNOT:
            st_load(&b, 0, -8);
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xC0); /* test rax, rax */
            eb(&b, 0x0F); eb(&b, 0x94); eb(&b, 0xC0); /* sete al */
            eb(&b, 0x0F); eb(&b, 0xB6); eb(&b, 0xC8); /* movzx ecx, al */
            st_store(&b, 1, -8);
            break;
        case OP_JMP: {
            int64_t tgt = (int64_t)(pc + 5) + rd_i32(c + pc + 1);
            jmp_rel32(&b);
            add_fix(&fx, b.n - 4, 0, (uint32_t)tgt, 0);
            break;
        }
        case OP_JZ: case OP_JNZ: {
            int64_t tgt = (int64_t)(pc + 5) + rd_i32(c + pc + 1);
            dec_rbx(&b); st_load(&b, 0, 0);
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xC0); /* test rax, rax */
            jcc_rel32(&b, op == OP_JZ ? 0x84 : 0x85);
            add_fix(&fx, b.n - 4, 0, (uint32_t)tgt, 0);
            break;
        }
        case OP_CALL: {
            uint32_t fi = rd_u32(c + pc + 1);
            uint32_t ac = g_p->funcs[fi].nparams;
            /* fast path: indirect native call through ctx->cache[fi] */
            load_ctx(&b, 0, (int)offsetof(JitCtx, cache)); /* rax = cache */
            eb(&b, 0x4C); eb(&b, 0x8B); eb(&b, 0x98); e32(&b, fi * 8); /* mov r11, [rax+fi*8] */
            eb(&b, 0x4D); eb(&b, 0x85); eb(&b, 0xDB);     /* test r11, r11 */
            jcc_rel32(&b, 0x84); size_t slow = b.n - 4; /* jz slow */
            eb(&b, 0x4C); eb(&b, 0x89); eb(&b, 0xE7);     /* mov rdi, r12 (ctx) */
            lea_st(&b, 6, -(int32_t)(ac * 8));            /* lea rsi, [st + rbx*8 - ac*8] */
            eb(&b, 0x41); eb(&b, 0xFF); eb(&b, 0xD3);     /* call r11 */
            jmp_rel32(&b); size_t done = b.n - 4;         /* jmp done */
            patch_rel32(&b, slow);
            eb(&b, 0x4C); eb(&b, 0x89); eb(&b, 0xE7);     /* mov rdi, r12 (ctx) */
            eb(&b, 0xBE); e32(&b, fi);                    /* mov esi, fi */
            lea_st(&b, 2, -(int32_t)(ac * 8));            /* lea rdx, [st + rbx*8 - ac*8] */
            call_helper(&b, (void *)jit_call_slow);
            patch_rel32(&b, done);
            sub_rbx_imm(&b, ac);
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_CALLN: {
            uint32_t ni = rd_u32(c + pc + 1);
            /* Pure double arithmetic/comparison: emit SSE2 directly. */
            if (ni >= NAT_FADD && ni <= NAT_FDIV) {
                uint8_t sop = 0x58; /* addsd */
                if (ni == NAT_FSUB) sop = 0x5C;
                else if (ni == NAT_FMUL) sop = 0x59;
                else if (ni == NAT_FDIV) sop = 0x5E;
                dec_rbx(&b);
                st_loadsd(&b, 0, -8);
                st_loadsd(&b, 1, 0);
                eb(&b, 0xF2); eb(&b, 0x0F); eb(&b, sop); eb(&b, 0xC1);
                st_storesd(&b, 0, -8);
                break;
            }
            if (ni == NAT_FNEG) {
                st_load(&b, 0, -8);
                mov_r_imm64(&b, 11, 0x8000000000000000ULL);
                rex(&b, 1, 1, 0, 0); eb(&b, 0x31); eb(&b, 0xD8); /* xor rax, r11 */
                st_store(&b, 0, -8);
                break;
            }
            if (ni >= NAT_FLT && ni <= NAT_FNE) {
                static const int ccs[6] = { 0x92, 0x96, 0x97, 0x93, 0x94, 0x95 };
                int cc = ccs[ni - NAT_FLT];
                int need_np = (ni == NAT_FLT || ni == NAT_FLE || ni == NAT_FEQ || ni == NAT_FNE);
                int is_or = (ni == NAT_FNE);
                dec_rbx(&b);
                st_loadsd(&b, 0, -8);
                st_loadsd(&b, 1, 0);
                eb(&b, 0x66); eb(&b, 0x0F); eb(&b, 0x2E); eb(&b, 0xC1); /* ucomisd xmm0, xmm1 */
                eb(&b, 0x0F); eb(&b, cc); eb(&b, 0xC0);                 /* setcc al */
                if (need_np) {
                    eb(&b, 0x0F); eb(&b, is_or ? 0x9A : 0x9B); eb(&b, 0xC1); /* setp/setnp cl */
                    eb(&b, is_or ? 0x08 : 0x20); eb(&b, 0xC8);              /* or/and al, cl */
                }
                eb(&b, 0x0F); eb(&b, 0xB6); eb(&b, 0xC0);               /* movzx eax, al */
                st_store(&b, 0, -8);
                break;
            }
            if (ni == NAT_TO_DOUBLE) {
                st_load(&b, 0, -8);
                eb(&b, 0xF2); eb(&b, 0x48); eb(&b, 0x0F); eb(&b, 0x2A); eb(&b, 0xC0); /* cvtsi2sd xmm0, rax */
                st_storesd(&b, 0, -8);
                break;
            }
            if (ni == NAT_DOUBLE_TO_INT) {
                st_loadsd(&b, 0, -8);
                eb(&b, 0xF2); eb(&b, 0x48); eb(&b, 0x0F); eb(&b, 0x2C); eb(&b, 0xC0); /* cvttsd2si rax, xmm0 */
                st_store(&b, 0, -8);
                break;
            }
            uint32_t ac = cyanrt_argc[ni];
            jit_set_trap_loc(&b, fn, pc);                        /* natives may trap */
            eb(&b, 0xBF); e32(&b, ni);               /* mov edi, ni */
            lea_st(&b, 6, -(int32_t)(ac * 8));       /* lea rsi, [st + rbx*8 - ac*8] */
            call_helper(&b, (void *)jit_do_native);
            sub_rbx_imm(&b, ac);
            st_store(&b, 0, 0); inc_rbx(&b);
            emit_gc_poll(&b); /* result already stored; ABI preserves rbx/r12-r14 */
            break;
        }
        case OP_CALLI: {
            uint32_t ac = rd_u32(c + pc + 1);
            jit_set_trap_loc(&b, fn, pc);
            eb(&b, 0x4C); eb(&b, 0x89); eb(&b, 0xE7);     /* mov rdi, r12 (ctx) */
            st_load(&b, 6, -8);                           /* mov rsi, [st+rbx*8-8] = fi */
            lea_st(&b, 2, -(int32_t)((ac + 1) * 8));      /* lea rdx, [st + rbx*8 - (ac+1)*8] */
            eb(&b, 0xB9); e32(&b, ac);                    /* mov ecx, ac */
            call_helper(&b, (void *)jit_call_indirect);
            sub_rbx_imm(&b, ac + 1);
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_RET: {
            eb(&b, 0x31); eb(&b, 0xC0);              /* xor eax, eax */
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xDB);/* test rbx, rbx */
            jcc_rel32(&b, 0x84);
            size_t jzpos = b.n - 4;
            dec_rbx(&b); st_load(&b, 0, 0);
            /* patch jz to here */
            {
                int32_t rel = (int32_t)(b.n - (jzpos + 4));
                memcpy(b.b + jzpos, &rel, 4);
            }
            jmp_rel32(&b);
            add_fix(&fx, b.n - 4, 1, 0, 0); /* patched to epilogue below */
            break;
        }
        case OP_HALT: {
            eb(&b, 0x31); eb(&b, 0xC0);
            jmp_rel32(&b);
            add_fix(&fx, b.n - 4, 1, 0, 0);
            break;
        }
        case OP_NEWARR:
            st_load(&b, 7, -8);
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xFF);           /* test rdi, rdi */
            jcc_rel32(&b, 0x89); size_t nok = b.n - 4;           /* jns ok */
            jit_set_trap_loc(&b, fn, pc);
            patch_jump_here(&b, nok);
            call_helper(&b, (void *)rt_newarr);
            st_store(&b, 0, -8);
            emit_gc_poll(&b);
            break;
        case OP_ALOAD: {
            st_load(&b, 7, -16);  /* arr */
            st_load(&b, 6, -8);   /* idx */
            /* fast path: arr != NULL && (uint64)idx < len -> direct load */
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xFF);           /* test rdi, rdi */
            jcc_rel32(&b, 0x84); size_t slow = b.n - 4;          /* jz slow */
            eb(&b, 0x48); eb(&b, 0x8B); eb(&b, 0x57); eb(&b, 0xF8); /* mov rdx, [rdi-8] */
            eb(&b, 0x48); eb(&b, 0x39); eb(&b, 0xD6);            /* cmp rsi, rdx */
            jcc_rel32(&b, 0x83); size_t slow2 = b.n - 4;         /* jae slow */
            eb(&b, 0x48); eb(&b, 0x8B); eb(&b, 0x04); eb(&b, 0xF7); /* mov rax, [rdi+rsi*8] */
            jmp_rel32(&b); size_t donej = b.n - 4;
            patch_jump_here(&b, slow);
            patch_jump_here(&b, slow2);
            jit_set_trap_loc(&b, fn, pc);
            call_helper(&b, (void *)rt_arr_get);
            patch_jump_here(&b, donej);
            dec_rbx(&b);
            st_store(&b, 0, -8);
            break;
        }
        case OP_ASTORE: {
            st_load(&b, 7, -24);  /* arr */
            st_load(&b, 6, -16);  /* idx */
            st_load(&b, 2, -8);   /* val */
            /* fast path: arr != NULL && (uint64)idx < len -> direct store */
            eb(&b, 0x48); eb(&b, 0x85); eb(&b, 0xFF);           /* test rdi, rdi */
            jcc_rel32(&b, 0x84); size_t slow = b.n - 4;          /* jz slow */
            eb(&b, 0x48); eb(&b, 0x8B); eb(&b, 0x4F); eb(&b, 0xF8); /* mov rcx, [rdi-8] */
            eb(&b, 0x48); eb(&b, 0x39); eb(&b, 0xCE);            /* cmp rsi, rcx */
            jcc_rel32(&b, 0x83); size_t slow2 = b.n - 4;         /* jae slow */
            eb(&b, 0x48); eb(&b, 0x89); eb(&b, 0x14); eb(&b, 0xF7); /* mov [rdi+rsi*8], rdx */
            jmp_rel32(&b); size_t donej = b.n - 4;
            patch_jump_here(&b, slow);
            patch_jump_here(&b, slow2);
            jit_set_trap_loc(&b, fn, pc);
            call_helper(&b, (void *)rt_arr_set);
            patch_jump_here(&b, donej);
            sub_rbx_imm(&b, 3);
            break;
        }
        case OP_ALEN:
            st_load(&b, 7, -8);
            call_helper(&b, (void *)rt_arr_len);
            st_store(&b, 0, -8);
            break;
        case OP_NEWOBJ:
            st_load(&b, 7, -8);
            call_helper(&b, (void *)rt_newobj);
            st_store(&b, 0, -8);
            emit_gc_poll(&b);
            break;
        case OP_FGET: {
            uint32_t fi = rd_u16(c + pc + 1);
            st_load(&b, 7, -8);
            eb(&b, 0xBE); e32(&b, fi);                 /* mov esi, field */
            call_helper(&b, (void *)rt_fget);
            st_store(&b, 0, -8);
            break;
        }
        case OP_FSET: {
            uint32_t fi = rd_u16(c + pc + 1);
            st_load(&b, 7, -16);                       /* rdi = handle */
            eb(&b, 0xBE); e32(&b, fi);                 /* esi = field */
            st_load(&b, 2, -8);                        /* rdx = value */
            call_helper(&b, (void *)rt_fset);
            sub_rbx_imm(&b, 2);
            break;
        }
        case OP_ADDR_LOCAL: {
            uint32_t slot = rd_u16(c + pc + 1);
            rex(&b, 1, 0, 0, 1); eb(&b, 0x8D); eb(&b, 0x86); e32(&b, slot * 8); /* lea rax,[r14+disp32] */
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_ADDR_GLOB: {
            uint32_t gi = rd_u32(c + pc + 1);
            load_ctx(&b, 2, (int)offsetof(JitCtx, globals));
            rex(&b, 1, 0, 0, 0); eb(&b, 0x8D); eb(&b, 0x82); e32(&b, gi * 8);   /* lea rax,[rdx+disp32] */
            st_store(&b, 0, 0); inc_rbx(&b);
            break;
        }
        case OP_PLOAD:
            st_load(&b, 7, -8);
            call_helper(&b, (void *)rt_pload);
            st_store(&b, 0, -8);
            break;
        case OP_PSTORE:
            st_load(&b, 7, -16);                       /* rdi = addr */
            st_load(&b, 6, -8);                        /* rsi = value */
            call_helper(&b, (void *)rt_pstore);
            sub_rbx_imm(&b, 2);
            break;
        default:
            b.err = 1;
            break;
        }
        if (b.err) break;
        pc += (uint32_t)sz;
    }

    /* fall-through end of code: return 0 */
    off[n] = b.n;
    eb(&b, 0x31); eb(&b, 0xC0);                      /* xor eax, eax */
    /* epilogue */
    size_t epi = b.n;
    eb(&b, 0x49); eb(&b, 0xFF); eb(&b, 0x4C); eb(&b, 0x24); eb(&b, (int)(int8_t)offsetof(JitCtx, depth)); /* dec qword [r12+depth] */
    eb(&b, 0x48); eb(&b, 0x81); eb(&b, 0xC4); e32(&b, (uint32_t)frame); /* add rsp, frame */
    eb(&b, 0x41); eb(&b, 0x5E);                      /* pop r14 */
    eb(&b, 0x41); eb(&b, 0x5D);                      /* pop r13 */
    eb(&b, 0x41); eb(&b, 0x5C);                      /* pop r12 */
    eb(&b, 0x5B);                                    /* pop rbx */
    eb(&b, 0xC3);                                    /* ret */

    /* resolve fixups */
    if (!b.err) {
        for (size_t i = 0; i < fx.n; i++) {
            Fixup *f = &fx.f[i];
            size_t target = f->native ? (f->nat ? f->nat : epi) : off[f->tpc];
            if (!f->native && target == (size_t)-1) { b.err = 1; break; }
            int32_t rel = (int32_t)((int64_t)target - (int64_t)(f->pos + 4));
            memcpy(b.b + f->pos, &rel, 4);
        }
    }

    free(fx.f); free(off); free(is_bound);
    if (b.err) { munmap(mem, cap); return NULL; }
    if (mprotect(mem, cap, PROT_READ | PROT_EXEC) != 0) { munmap(mem, cap); return NULL; }
    if (getenv("CYAN_JIT_DUMP")) {
        char dp[64]; snprintf(dp, sizeof(dp), "/tmp/jit-f%u.bin", fidx);
        FILE *df = fopen(dp, "wb"); if (df) { fwrite(mem, 1, b.n, df); fclose(df); }
    }
    return (JitFn)(void *)mem;
}

static JitFn get_fn(uint32_t fidx) {
    if (!g_cache || fidx >= g_p->nfunc) return NULL;
    if (g_state[fidx] == 1) return g_cache[fidx];
    if (g_state[fidx] == 2) return NULL;
    JitFn f = compile_func(fidx);
    if (f) { g_cache[fidx] = f; g_state[fidx] = 1; }
    else g_state[fidx] = 2;
    return f;
}

static int64_t jit_call_indirect(JitCtx *ctx, int64_t fidx, const int64_t *args, int64_t argc) {
    if (!g_p || fidx < 0 || (uint64_t)fidx >= g_p->nfunc) cyanrt_trap("indirect call: bad function pointer");
    if ((int64_t)g_p->funcs[fidx].nparams != argc) cyanrt_trap("indirect call: argument count mismatch");
    return jit_call_slow(ctx, (uint32_t)fidx, args);
}
static int64_t jit_call_slow(JitCtx *ctx, uint32_t fidx, const int64_t *args) {
    if (!g_p || fidx >= g_p->nfunc) { fprintf(stderr, "cyanvm: bad function index %u\n", fidx); return 0; }
    JitFn f = ctx->cache[fidx];
    if (!f) {
        f = get_fn(fidx);
        if (!f) {
            if (g_interp) {
                int64_t ir = g_interp(fidx, args);
                cyanrt_trap_func = 0; cyanrt_trap_pc = -1; cyanrt_trap_line = -1; cyanrt_trap_line = -1;
                return ir;
            }
            return 0;
        }
        ctx->cache[fidx] = f;
    }
    return f(ctx, args);
}

int64_t *jit_globals_ptr;

void jit_set_interp(JitInterpFn fn) { g_interp = fn; }

int jit_run(CybProgram *p, int64_t *globals, uint32_t entry, int64_t *out) {
    const char *jit = getenv("CYAN_JIT");
    if (jit && strcmp(jit, "0") == 0) return 0;
    if (!p || p->nfunc == 0) return 0;
    g_p = p;
    jit_globals_ptr = globals;
    g_depth = 0;
    cyanrt_trap_func = 0; cyanrt_trap_pc = -1;
    g_cache = (JitFn *)calloc(p->nfunc, sizeof(JitFn));
    g_state = (uint8_t *)calloc(p->nfunc, 1);
    g_stmax = (int *)calloc(p->nfunc, sizeof(int));
    if (!g_cache || !g_state || !g_stmax) { free(g_cache); free(g_state); free(g_stmax); return 0; }
    JitFn f = get_fn(entry);
    if (!f) { free(g_cache); free(g_state); free(g_stmax); g_cache = NULL; g_state = NULL; g_stmax = NULL; return 0; }
    JitCtx ctx;
    ctx.globals = globals;
    ctx.consts = p->consts;
    ctx.depth = 0;
    ctx.cache = g_cache;
    int64_t r = f(&ctx, NULL);
    if (out) *out = r;
    return 1;
}

#endif /* __x86_64__ */
