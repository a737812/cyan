/* jit_arm64.c — Cyan native machine-code JIT backend for AArch64 (ARM64).
 *
 * Mirrors jit_x64.c: every CYAN bytecode function is translated on first use into
 * real AArch64 machine code (mmap RW -> emit -> mprotect RX) and called directly.
 * VM state lives in callee-saved registers:
 *   x19 = JitCtx*   x20 = sp (value stack depth)
 *   x21 = st[]      x22 = locals[]
 * x0/x1/x2/x3/x16 are scratch; complex ops call C helpers via x16 (AAPCS64).
 * Functions that fail to compile/verify fall back to the interpreter.
 * Disable with CYAN_JIT=0. Non-AArch64 builds are compiled to stubs.
 */
#include "cyanjit.h"
#include "cyanrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

#if !defined(__aarch64__)

#if !defined(__x86_64__)
int jit_available(void) { return 0; }
void jit_set_interp(JitInterpFn fn) { (void)fn; }
int jit_run(CybProgram *p, int64_t *globals, uint32_t entry, int64_t *out) {
    (void)p; (void)globals; (void)entry; (void)out; return 0;
}
#endif

#else /* __aarch64__ */

#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>

#define JVM_STACK CYAN_STACK_CAP
#define JVM_LOCALS 256
#define JVM_MAX_DEPTH 2000

typedef struct JitCtx JitCtx;
typedef int64_t (*JitFn)(JitCtx *ctx, const int64_t *args);
struct JitCtx {
    int64_t *pad0;     /* offset 0  */
    int64_t *pad8;     /* offset 8  */
    int64_t *globals;  /* offset 16 */
    char **consts;     /* offset 24 */
    int64_t depth;     /* offset 32 */
    JitFn *cache;      /* offset 40 */
};

static CybProgram *g_p;
static JitInterpFn g_interp;
static int g_depth;
static JitFn *g_cache;
static uint8_t *g_state;
static int *g_stmax;        /* per-function max expression-stack slots (from verifier) */
int64_t *jit_globals_ptr;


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

/* ---- byte buffer emitter (little-endian 32-bit A64 words) ---- */
typedef struct {
    uint8_t *b;
    size_t n, cap;
    int err;
} Buf;

static void w32(Buf *b, uint32_t v) {
    if (b->n + 4 > b->cap) { b->err = 1; return; }
    b->b[b->n++] = (uint8_t)(v & 0xff);
    b->b[b->n++] = (uint8_t)((v >> 8) & 0xff);
    b->b[b->n++] = (uint8_t)((v >> 16) & 0xff);
    b->b[b->n++] = (uint8_t)((v >> 24) & 0xff);
}

/* ---- A64 encoders (verified against GNU as) ---- */
static void add_imm(Buf *b, int rd, int rn, uint32_t imm) {
    w32(b, 0x91000000u | ((imm & 0xfff) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
static void sub_imm(Buf *b, int rd, int rn, uint32_t imm) {
    w32(b, 0xD1000000u | ((imm & 0xfff) << 10) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
static void sub_sp(Buf *b, uint32_t imm) { sub_imm(b, 31, 31, imm); }
static void add_sp(Buf *b, uint32_t imm) { add_imm(b, 31, 31, imm); }
static void add_reg(Buf *b, int rd, int rn, int rm, int shift) {
    w32(b, 0x8B000000u | ((uint32_t)shift << 10) | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
static void sub_reg(Buf *b, int rd, int rn, int rm, int shift) {
    w32(b, 0xCB000000u | ((uint32_t)shift << 10) | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
static void mov_reg(Buf *b, int rd, int rm) { w32(b, 0xAA0003E0u | ((uint32_t)rm << 16) | (uint32_t)rd); }
static void mov_imm64(Buf *b, int rd, uint64_t v) {
    w32(b, 0xD2800000u | ((uint32_t)(v & 0xffff) << 5) | (uint32_t)rd);
    w32(b, 0xF2800000u | (1u << 21) | ((uint32_t)((v >> 16) & 0xffff) << 5) | (uint32_t)rd);
    w32(b, 0xF2800000u | (2u << 21) | ((uint32_t)((v >> 32) & 0xffff) << 5) | (uint32_t)rd);
    w32(b, 0xF2800000u | (3u << 21) | ((uint32_t)((v >> 48) & 0xffff) << 5) | (uint32_t)rd);
}
static void ldr_imm(Buf *b, int rt, int rn, uint32_t off) {
    w32(b, 0xF9400000u | (((off / 8) & 0xfff) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void str_imm(Buf *b, int rt, int rn, uint32_t off) {
    w32(b, 0xF9000000u | (((off / 8) & 0xfff) << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void ldr_reg(Buf *b, int rt, int rn, int rm) {
    w32(b, 0xF8607800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void str_reg(Buf *b, int rt, int rn, int rm) {
    w32(b, 0xF8207800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void stp(Buf *b, int rt, int rt2, int rn, uint32_t off) {
    w32(b, 0xA9000000u | (((off / 8) & 0x7f) << 15) | ((uint32_t)rt2 << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void ldp(Buf *b, int rt, int rt2, int rn, uint32_t off) {
    w32(b, 0xA9400000u | (((off / 8) & 0x7f) << 15) | ((uint32_t)rt2 << 10) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void cmp_reg(Buf *b, int rn, int rm) {
    w32(b, 0xEB00001Fu | ((uint32_t)rm << 16) | ((uint32_t)rn << 5));
}
static void alu_reg(Buf *b, uint32_t base, int rd, int rn, int rm) {
    w32(b, base | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rd);
}
/* cond: 0 EQ, 1 NE, 2 CS, 3 CC, 4 MI, 5 PL, 6 VS, 7 VC, 8 HI, 9 LS,
 * 10 GE, 11 LT, 12 GT, 13 LE; result in x0 */
static void cset_al(Buf *b, int cond) {
    /* CSINC x0, xzr, xzr, invert(cond) */
    w32(b, 0x9A9F07E0u | (((uint32_t)(cond ^ 1) & 0xFu) << 12));
}
static void b_rel(Buf *b) { w32(b, 0x14000000u); }
static void cbz_rel(Buf *b, int rt, int nz) { w32(b, (nz ? 0xB5000000u : 0xB4000000u) | (uint32_t)rt); }
static void blr_x16(Buf *b) { w32(b, 0xD63F0200u); }
static void blr_reg(Buf *b, int rm) { w32(b, 0xD63F0000u | ((uint32_t)rm << 5)); }
static void bcond_rel(Buf *b, uint32_t cond) { w32(b, 0x54000000u | (cond & 0xfu)); }
static void patch_cond_here(Buf *b, size_t pos) {
    uint32_t insn = 0; memcpy(&insn, b->b + pos, 4);
    int32_t rel = (int32_t)((int64_t)b->n - (int64_t)pos) >> 2;
    insn = (insn & 0xFF00001Fu) | (((uint32_t)rel & 0x7FFFFu) << 5);
    memcpy(b->b + pos, &insn, 4);
}
static void patch_b_here(Buf *b, size_t pos) {
    uint32_t insn = 0; memcpy(&insn, b->b + pos, 4);
    int32_t rel = (int32_t)((int64_t)b->n - (int64_t)pos) >> 2;
    insn = (insn & 0xFC000000u) | ((uint32_t)rel & 0x03FFFFFFu);
    memcpy(b->b + pos, &insn, 4);
}
static void patch_cond_here(Buf *b, size_t condpos);
static void call_helper(Buf *b, void *fn);
static void emit_gc_poll(Buf *b) {
    mov_imm64(b, 16, (uint64_t)(uintptr_t)&cyanrt_gc_pending_flag);
    w32(b, 0xB9400000u | (16u << 5) | 16u);   /* ldr w16, [x16] */
    cbz_rel(b, 16, 0);                        /* cbz w16, skip */
    size_t skip = b->n - 4;
    call_helper(b, (void *)cyanrt_gc_poll);
    patch_cond_here(b, skip);
}
static void call_helper(Buf *b, void *fn) {
    mov_imm64(b, 16, (uint64_t)(uintptr_t)fn);
    blr_x16(b);
}

static uint16_t rd_u16(const uint8_t *c) { return (uint16_t)(c[0] | (c[1] << 8)); }
static int32_t rd_i32(const uint8_t *c) {
    return (int32_t)((uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24));
}
static uint32_t rd_u32(const uint8_t *c) { return (uint32_t)rd_i32(c); }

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

static void load_st_top(Buf *b, int rt, int disp_words) {
    if (disp_words == 0) ldr_reg(b, rt, 21, 20);
    else { sub_imm(b, 16, 20, (uint32_t)disp_words); ldr_reg(b, rt, 21, 16); }
}
static void store_st_top(Buf *b, int rt, int disp_words) {
    if (disp_words == 0) str_reg(b, rt, 21, 20);
    else { sub_imm(b, 16, 20, (uint32_t)disp_words); str_reg(b, rt, 21, 16); }
}
static void ldr_d_reg(Buf *b, int rt, int rn, int rm) {
    w32(b, 0xFC607800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void str_d_reg(Buf *b, int rt, int rn, int rm) {
    w32(b, 0xFC207800u | ((uint32_t)rm << 16) | ((uint32_t)rn << 5) | (uint32_t)rt);
}
static void push_x0(Buf *b) { str_reg(b, 0, 21, 20); add_imm(b, 20, 20, 1); }
static void pop_x0(Buf *b) { sub_imm(b, 20, 20, 1); ldr_reg(b, 0, 21, 20); }

typedef struct { size_t pos; int native; uint32_t tpc; } Fixup;
typedef struct { Fixup *f; size_t n, cap; } Fixups;
static void add_fix(Fixups *fx, size_t pos, int native, uint32_t tpc) {
    if (fx->n >= fx->cap) return;
    fx->f[fx->n].pos = pos; fx->f[fx->n].native = native; fx->f[fx->n].tpc = tpc; fx->n++;
}

static uint32_t arm_line_of(const CybFunc *fn, uint32_t pc) {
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
/* Record trap location in the runtime globals.  Clobbers x2, x3 only.
 * Emitted on rare trap paths / native calls, not on hot arithmetic paths. */
static void arm_trap_loc(Buf *b, const CybFunc *fn, uint32_t pc) {
    mov_imm64(b, 2, (uint64_t)(uintptr_t)&cyanrt_trap_func);
    mov_imm64(b, 3, (uint64_t)(uintptr_t)fn->name);
    str_imm(b, 3, 2, 0);
    mov_imm64(b, 2, (uint64_t)(uintptr_t)&cyanrt_trap_pc);
    mov_imm64(b, 3, (uint64_t)pc);
    str_imm(b, 3, 2, 0);
    mov_imm64(b, 2, (uint64_t)(uintptr_t)&cyanrt_trap_line);
    mov_imm64(b, 3, (uint64_t)arm_line_of(fn, pc));
    str_imm(b, 3, 2, 0);
}

static JitFn compile_func(uint32_t fidx) {
    CybFunc *fn = &g_p->funcs[fidx];
    const uint8_t *c = fn->code;
    uint32_t n = fn->code_len;
    if (!c || n == 0) return NULL;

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

    /* stack-depth verifier (same rules as jit_x64.c) */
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
            int out = s, need = 0, have_succ = 1, nsucc = 0;
            uint32_t succ0 = 0, succ1 = 0;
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
            case OP_JZ: case OP_JNZ: {
                need = 1; out = s - 1; have_succ = 0;
                int64_t tgt = (int64_t)(at + 5) + rd_i32(c + at + 1);
                succ0 = (uint32_t)tgt; succ1 = at + (uint32_t)sz2; nsucc = 2; break;
            }
            case OP_JMP: {
                have_succ = 0; nsucc = 1;
                succ0 = (uint32_t)((int64_t)(at + 5) + rd_i32(c + at + 1)); break;
            }
            case OP_CALL: {
                uint32_t ac2 = g_p->funcs[rd_u32(c + at + 1)].nparams;
                if (s < (int)ac2) ok = 0;
                out = s - (int)ac2 + 1; break;
            }
            case OP_CALLN: {
                uint32_t ac2 = cyanrt_argc[rd_u32(c + at + 1)];
                if (s < (int)ac2) ok = 0;
                out = s - (int)ac2 + 1; break;
            }
            case OP_CALLI: {
                uint32_t ac2 = rd_u32(c + at + 1);
                if (s < (int)ac2 + 1) ok = 0;
                out = s - (int)ac2; break;
            }
            case OP_RET: case OP_HALT: have_succ = 0; nsucc = 0; break;
            default: break;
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

    size_t cap = (size_t)n * 80 + 512;
    uint8_t *mem = (uint8_t *)mmap(NULL, cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { free(off); free(is_bound); return NULL; }
    Buf b = { mem, 0, cap, 0 };
    Fixups fx; fx.cap = (size_t)n + 8; fx.f = (Fixup *)calloc(fx.cap, sizeof(Fixup)); fx.n = 0;
    if (!fx.f) { munmap(mem, cap); free(off); free(is_bound); return NULL; }

    /* prologue: locals + value stack live on the native stack */
    int nl = fn->nlocals;
    if (nl > JVM_LOCALS) nl = JVM_LOCALS;
    int stsz = maxout_all + 4;
    if (stsz < 8) stsz = 8;
    size_t frame = ((size_t)48 + (size_t)nl * 8 + (size_t)stsz * 8 + 15u) & ~(size_t)15u;
    if (frame <= 4095) sub_sp(&b, (uint32_t)frame);
    else { mov_imm64(&b, 16, frame); w32(&b, 0xCB3063FFu); /* sub sp, sp, x16 */ }
    stp(&b, 29, 30, 31, 0);
    stp(&b, 19, 20, 31, 16);
    stp(&b, 21, 22, 31, 32);
    add_imm(&b, 29, 31, 0);
    mov_reg(&b, 19, 0);
    add_imm(&b, 22, 31, 48);                  /* locals base */
    add_imm(&b, 21, 22, (uint32_t)(nl * 8));  /* value stack base */
    /* depth guard */
    ldr_imm(&b, 2, 19, 32);                   /* x2 = ctx->depth */
    mov_imm64(&b, 3, JVM_MAX_DEPTH);
    cmp_reg(&b, 2, 3);                        /* flags = depth - MAX */
    bcond_rel(&b, 0xBu);                      /* b.lt ok */
    size_t okb = b.n - 4;
    arm_trap_loc(&b, fn, 0);                  /* only on overflow */
    mov_imm64(&b, 0, (uint64_t)(uintptr_t)"stack overflow (recursion too deep)");
    call_helper(&b, (void *)cyanrt_trap);
    patch_cond_here(&b, okb);
    add_imm(&b, 2, 2, 1);
    str_imm(&b, 2, 19, 32);
    mov_imm64(&b, 20, 0);                     /* sp = 0 */
    /* clear locals */
    mov_imm64(&b, 2, 0);
    for (int i = 0; i < nl; i++) str_imm(&b, 2, 22, (uint32_t)(i * 8));
    int np = fn->nparams;
    if (np > JVM_LOCALS) np = JVM_LOCALS;
    if (np > 0) {
        cbz_rel(&b, 1, 0);
        size_t jzpos = b.n - 4;
        for (int i = 0; i < np; i++) {
            ldr_imm(&b, 2, 1, (uint32_t)(i * 8));
            str_imm(&b, 2, 22, (uint32_t)(i * 8));
        }
        patch_cond_here(&b, jzpos);
    }

    for (pc = 0; pc < n; ) {
        off[pc] = b.n;
        uint8_t op = c[pc];
        int sz = inst_size(op);
        switch (op) {
        case OP_NOP: break;
        case OP_PUSH: {
            int64_t v = (int64_t)rd_i32(c + pc + 1);
            mov_imm64(&b, 0, (uint64_t)v);
            push_x0(&b);
            break;
        }
        case OP_PUSHS: {
            uint32_t idx = rd_u32(c + pc + 1);
            ldr_imm(&b, 0, 19, 24);
            ldr_imm(&b, 0, 0, idx * 8);
            push_x0(&b);
            break;
        }
        case OP_LOAD: {
            uint16_t slot = rd_u16(c + pc + 1);
            ldr_imm(&b, 0, 22, (uint32_t)slot * 8);
            push_x0(&b);
            break;
        }
        case OP_STORE: {
            uint16_t slot = rd_u16(c + pc + 1);
            pop_x0(&b);
            str_imm(&b, 0, 22, (uint32_t)slot * 8);
            break;
        }
        case OP_GLOAD: {
            uint32_t idx = rd_u32(c + pc + 1);
            ldr_imm(&b, 1, 19, 16);
            ldr_imm(&b, 0, 1, idx * 8);
            push_x0(&b);
            break;
        }
        case OP_GSTORE: {
            uint32_t idx = rd_u32(c + pc + 1);
            pop_x0(&b);
            ldr_imm(&b, 1, 19, 16);
            str_imm(&b, 0, 1, idx * 8);
            break;
        }
        case OP_POP: sub_imm(&b, 20, 20, 1); break;
        case OP_DUP:
            load_st_top(&b, 0, 1);
            push_x0(&b);
            break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: {
            sub_imm(&b, 20, 20, 1);
            sub_imm(&b, 16, 20, 1);
            ldr_reg(&b, 0, 21, 16);
            ldr_reg(&b, 1, 21, 20);
            if (op == OP_ADD) add_reg(&b, 0, 0, 1, 0);
            else if (op == OP_SUB) sub_reg(&b, 0, 0, 1, 0);
            else if (op == OP_MUL) alu_reg(&b, 0x9B007C00u, 0, 0, 1);
            else if (op == OP_BAND) alu_reg(&b, 0x8A000000u, 0, 0, 1);
            else if (op == OP_BOR) alu_reg(&b, 0xAA000000u, 0, 0, 1);
            else if (op == OP_BXOR) alu_reg(&b, 0xCA000000u, 0, 0, 1);
            else if (op == OP_SHL) alu_reg(&b, 0x9AC02000u, 0, 0, 1);
            else if (op == OP_SHR) alu_reg(&b, 0x9AC02800u, 0, 0, 1);
            else {
                arm_trap_loc(&b, fn, pc);
                mov_imm64(&b, 2, op == OP_MOD ? 1 : 0);
                call_helper(&b, (void *)jit_divmod);
                sub_imm(&b, 16, 20, 1);   /* x16 is caller-saved: recompute slot */
            }
            str_reg(&b, 0, 21, 16);
            break;
        }
        case OP_NEG:
            load_st_top(&b, 0, 1);
            sub_reg(&b, 0, 31, 0, 0);
            store_st_top(&b, 0, 1);
            break;
        case OP_BNOT:
            load_st_top(&b, 0, 1);
            w32(&b, 0xAA2003E0u);
            store_st_top(&b, 0, 1);
            break;
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            int cond = 0;
            if (op == OP_EQ) cond = 0; else if (op == OP_NE) cond = 1;
            else if (op == OP_LT) cond = 11; else if (op == OP_LE) cond = 13;
            else if (op == OP_GT) cond = 12; else cond = 10;
            sub_imm(&b, 20, 20, 1);
            sub_imm(&b, 16, 20, 1);
            ldr_reg(&b, 0, 21, 16);
            ldr_reg(&b, 1, 21, 20);
            cmp_reg(&b, 0, 1);
            cset_al(&b, cond);
            str_reg(&b, 0, 21, 16);
            break;
        }
        case OP_LNOT:
            load_st_top(&b, 0, 1);
            cmp_reg(&b, 0, 31);
            cset_al(&b, 0);
            store_st_top(&b, 0, 1);
            break;
        case OP_JMP: {
            int64_t tgt = (int64_t)(pc + 5) + rd_i32(c + pc + 1);
            b_rel(&b);
            add_fix(&fx, b.n - 4, 0, (uint32_t)tgt);
            break;
        }
        case OP_JZ: case OP_JNZ: {
            int64_t tgt = (int64_t)(pc + 5) + rd_i32(c + pc + 1);
            sub_imm(&b, 20, 20, 1);
            ldr_reg(&b, 0, 21, 20);
            cbz_rel(&b, 0, op == OP_JNZ);
            add_fix(&fx, b.n - 4, 0, (uint32_t)tgt);
            break;
        }
        case OP_CALL: {
            uint32_t fi = rd_u32(c + pc + 1);
            uint32_t ac = g_p->funcs[fi].nparams;
            ldr_imm(&b, 2, 19, 40);          /* x2 = ctx->cache */
            ldr_imm(&b, 2, 2, fi * 8);       /* x2 = cache[fi] */
            cbz_rel(&b, 2, 0);
            size_t slowp = b.n - 4;
            mov_reg(&b, 0, 19);              /* x0 = ctx */
            sub_imm(&b, 16, 20, ac);
            add_reg(&b, 1, 21, 16, 3);       /* x1 = args */
            blr_reg(&b, 2);
            b_rel(&b); size_t donep = b.n - 4;
            patch_cond_here(&b, slowp);
            mov_reg(&b, 0, 19);              /* x0 = ctx */
            mov_imm64(&b, 1, fi);            /* x1 = fidx */
            sub_imm(&b, 16, 20, ac);
            add_reg(&b, 2, 21, 16, 3);       /* x2 = args */
            call_helper(&b, (void *)jit_call_slow);
            patch_b_here(&b, donep);
            sub_imm(&b, 20, 20, ac);
            push_x0(&b);
            break;
        }
        case OP_CALLN: {
            uint32_t ni = rd_u32(c + pc + 1);
            if (ni >= NAT_FADD && ni <= NAT_FDIV) {
                uint32_t base = 0x1E602800u; /* fadd */
                if (ni == NAT_FSUB) base = 0x1E603800u;
                else if (ni == NAT_FMUL) base = 0x1E600800u;
                else if (ni == NAT_FDIV) base = 0x1E601800u;
                sub_imm(&b, 20, 20, 1);
                sub_imm(&b, 16, 20, 1);
                ldr_d_reg(&b, 0, 21, 16);
                ldr_d_reg(&b, 1, 21, 20);
                w32(&b, base | (1u << 16));            /* d0 = d0 op d1 */
                str_d_reg(&b, 0, 21, 16);
                break;
            }
            if (ni == NAT_FNEG) {
                sub_imm(&b, 16, 20, 1);
                ldr_d_reg(&b, 0, 21, 16);
                w32(&b, 0x1E614000u);                  /* fneg d0, d0 */
                str_d_reg(&b, 0, 21, 16);
                break;
            }
            if (ni >= NAT_FLT && ni <= NAT_FNE) {
                static const int conds[6] = { 4, 9, 12, 10, 0, 1 }; /* MI LS GT GE EQ NE */
                sub_imm(&b, 20, 20, 1);
                sub_imm(&b, 16, 20, 1);
                ldr_d_reg(&b, 0, 21, 16);
                ldr_d_reg(&b, 1, 21, 20);
                w32(&b, 0x1E602000u | (1u << 16));     /* fcmp d0, d1 */
                cset_al(&b, conds[ni - NAT_FLT]);
                str_reg(&b, 0, 21, 16);
                break;
            }
            if (ni == NAT_TO_DOUBLE) {
                sub_imm(&b, 16, 20, 1);
                ldr_reg(&b, 0, 21, 16);
                w32(&b, 0x9E620000u);                  /* scvtf d0, x0 */
                str_d_reg(&b, 0, 21, 16);
                break;
            }
            if (ni == NAT_DOUBLE_TO_INT) {
                sub_imm(&b, 16, 20, 1);
                ldr_d_reg(&b, 0, 21, 16);
                w32(&b, 0x9E780000u);                  /* fcvtzs x0, d0 */
                str_reg(&b, 0, 21, 16);
                break;
            }
            uint32_t ac = cyanrt_argc[ni];
            arm_trap_loc(&b, fn, pc);
            mov_imm64(&b, 0, ni);
            sub_imm(&b, 16, 20, ac);
            add_reg(&b, 1, 21, 16, 3);
            call_helper(&b, (void *)jit_do_native);
            sub_imm(&b, 20, 20, ac);
            push_x0(&b);
            emit_gc_poll(&b);
            break;
        }
        case OP_CALLI: {
            uint32_t ac = rd_u32(c + pc + 1);
            arm_trap_loc(&b, fn, pc);
            mov_reg(&b, 0, 19);                        /* x0 = ctx */
            sub_imm(&b, 16, 20, 1);
            ldr_reg(&b, 1, 21, 16);                    /* x1 = fi (top of stack) */
            sub_imm(&b, 16, 20, ac + 1);
            add_reg(&b, 2, 21, 16, 3);                 /* x2 = args */
            w32(&b, 0xD2800000u | ((uint32_t)ac << 5) | 3u); /* movz x3, #ac */
            call_helper(&b, (void *)jit_call_indirect);
            sub_imm(&b, 20, 20, ac + 1);
            push_x0(&b);
            break;
        }
        case OP_RET: {
            mov_imm64(&b, 0, 0);
            cbz_rel(&b, 20, 0);
            size_t cpos = b.n - 4;
            sub_imm(&b, 20, 20, 1);
            ldr_reg(&b, 0, 21, 20);
            int32_t rel = (int32_t)(b.n - (cpos + 4));
            uint32_t insn = 0xB4000000u | (((uint32_t)(rel >> 2) & 0x7FFFFu) << 5) | 20u;
            memcpy(b.b + cpos, &insn, 4);
            b_rel(&b);
            add_fix(&fx, b.n - 4, 1, 0);
            break;
        }
        case OP_HALT:
            mov_imm64(&b, 0, 0);
            b_rel(&b);
            add_fix(&fx, b.n - 4, 1, 0);
            break;
        case OP_NEWARR:
            arm_trap_loc(&b, fn, pc);
            load_st_top(&b, 0, 1);
            call_helper(&b, (void *)rt_newarr);
            store_st_top(&b, 0, 1);
            emit_gc_poll(&b);
            break;
        case OP_ALOAD:
            arm_trap_loc(&b, fn, pc);
            load_st_top(&b, 0, 2);
            load_st_top(&b, 1, 1);
            call_helper(&b, (void *)rt_arr_get);
            sub_imm(&b, 20, 20, 1);
            store_st_top(&b, 0, 1);
            break;
        case OP_ASTORE:
            arm_trap_loc(&b, fn, pc);
            load_st_top(&b, 0, 3);
            load_st_top(&b, 1, 2);
            load_st_top(&b, 2, 1);
            call_helper(&b, (void *)rt_arr_set);
            sub_imm(&b, 20, 20, 3);
            break;
        case OP_ALEN:
            load_st_top(&b, 0, 1);
            call_helper(&b, (void *)rt_arr_len);
            store_st_top(&b, 0, 1);
            break;
        case OP_NEWOBJ:
            load_st_top(&b, 0, 1);
            call_helper(&b, (void *)rt_newobj);
            store_st_top(&b, 0, 1);
            emit_gc_poll(&b);
            break;
        case OP_FGET: {
            uint32_t fi = rd_u16(c + pc + 1);
            load_st_top(&b, 0, 1);
            mov_imm64(&b, 1, fi);
            call_helper(&b, (void *)rt_fget);
            store_st_top(&b, 0, 1);
            break;
        }
        case OP_FSET: {
            uint32_t fi = rd_u16(c + pc + 1);
            load_st_top(&b, 0, 2);              /* x0 = handle */
            load_st_top(&b, 2, 1);              /* x2 = value */
            mov_imm64(&b, 1, fi);               /* x1 = field */
            call_helper(&b, (void *)rt_fset);
            sub_imm(&b, 20, 20, 2);
            break;
        }
        case OP_ADDR_LOCAL: {
            uint32_t slot = rd_u16(c + pc + 1);
            add_imm(&b, 0, 22, slot * 8);
            push_x0(&b);
            break;
        }
        case OP_ADDR_GLOB: {
            uint32_t gi = rd_u32(c + pc + 1);
            ldr_imm(&b, 1, 19, 16);             /* x1 = ctx->globals */
            mov_imm64(&b, 0, (uint64_t)gi * 8);
            add_reg(&b, 0, 1, 0, 0);
            push_x0(&b);
            break;
        }
        case OP_PLOAD:
            load_st_top(&b, 0, 1);
            call_helper(&b, (void *)rt_pload);
            store_st_top(&b, 0, 1);
            break;
        case OP_PSTORE:
            load_st_top(&b, 0, 2);              /* x0 = address */
            load_st_top(&b, 1, 1);              /* x1 = value */
            call_helper(&b, (void *)rt_pstore);
            sub_imm(&b, 20, 20, 2);
            break;
        default:
            b.err = 1;
            break;
        }
        if (b.err) break;
        pc += (uint32_t)sz;
    }

    off[n] = b.n;
    mov_imm64(&b, 0, 0);
    size_t epi = b.n;
    ldr_imm(&b, 2, 19, 32);
    sub_imm(&b, 2, 2, 1);
    str_imm(&b, 2, 19, 32);
    ldp(&b, 19, 20, 31, 16);
    ldp(&b, 21, 22, 31, 32);
    ldp(&b, 29, 30, 31, 0);
    if (frame <= 4095) add_sp(&b, (uint32_t)frame);
    else { mov_imm64(&b, 16, frame); w32(&b, 0x8B3063FFu); /* add sp, sp, x16 */ }
    w32(&b, 0xD65F03C0u);

    if (!b.err) {
        for (size_t i = 0; i < fx.n; i++) {
            Fixup *f = &fx.f[i];
            size_t target = f->native ? epi : off[f->tpc];
            if (!f->native && target == (size_t)-1) { b.err = 1; break; }
            int32_t rel_ins = (int32_t)((int64_t)target - (int64_t)f->pos) >> 2;
            uint32_t insn = 0;
            memcpy(&insn, b.b + f->pos, 4);
            if ((insn & 0xFC000000u) == 0x14000000u)
                insn = (insn & 0xFC000000u) | ((uint32_t)rel_ins & 0x03FFFFFFu);
            else
                insn = (insn & 0xFF00001Fu) | (((uint32_t)rel_ins & 0x7FFFFu) << 5);
            memcpy(b.b + f->pos, &insn, 4);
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

void jit_set_interp(JitInterpFn fn) { g_interp = fn; }
int jit_available(void) { return 1; }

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

#endif /* __aarch64__ */
