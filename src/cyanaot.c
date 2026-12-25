/* cyanaot — Cyan ahead-of-time translator: .cyb -> C -> native ELF executable
 * usage: cyanaot <in.cyb> -o <out> [--emit-c] [--keep-c]
 * The runtime (cyanrt.c / cyanrt.h / cyan_libc.h) is embedded into this binary.
 */
#include "cyan.h"
#include "cyanrt.h"
#include "cyanrt_embed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>


static int32_t rd_i32(const uint8_t *c) {
    return (int32_t)((uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24));
}
static uint32_t rd_u32(const uint8_t *c) { return (uint32_t)rd_i32(c); }
static uint16_t rd_u16(const uint8_t *c) { return (uint16_t)(c[0] | (c[1] << 8)); }

static void emit_cstr(FILE *o, const char *s) {
    fputc('"', o);
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '\\') fputs("\\\\", o);
        else if (*p == '"') fputs("\\\"", o);
        else if (*p == '\n') fputs("\\n", o);
        else if (*p == '\t') fputs("\\t", o);
        else if (*p >= 32 && *p < 127) fputc(*p, o);
        else fprintf(o, "\\%03o", *p);
    }
    fputc('"', o);
}

static int aot_inst_size(uint8_t op) {
    switch (op) {
    case OP_PUSH: case OP_PUSHS: case OP_GLOAD: case OP_GSTORE:
    case OP_JMP: case OP_JZ: case OP_JNZ: case OP_CALL: case OP_CALLN: case OP_CALLI: return 5;
    case OP_LOAD: case OP_STORE: case OP_FGET: case OP_FSET: case OP_ADDR_LOCAL: return 3;
    case OP_ADDR_GLOB: return 5;
    default: return 1;
    }
}

/* Abstract stack-depth analysis: returns the maximum operand-stack depth a
 * function can reach (0 on success, -1 if the bytecode is malformed).  The
 * generated C uses an exactly-sized `st[]` array, so deeply nested
 * expressions can never smash the stack (the old fixed st[512] could). */
static int aot_stack_analyze(const CybProgram *p, uint32_t fi, int *max_out, int **depth_out) {
    const CybFunc *fn = &p->funcs[fi];
    const uint8_t *c = fn->code;
    uint32_t n = fn->code_len;
    if (depth_out) *depth_out = 0;
    if (!n) { *max_out = 0; return 0; }
    int *d = (int *)malloc(((size_t)n + 1) * sizeof(int));
    uint32_t cap = (size_t)n * 4 + 64;
    uint32_t *q = (uint32_t *)malloc(cap * sizeof(uint32_t));
    if (!d || !q) { free(d); free(q); return -1; }
    for (uint32_t i = 0; i <= n; i++) d[i] = -1;
    uint32_t qh = 0, qt = 0;
    int maxd = 0, ok = 1;
    d[0] = 0; q[qt++] = 0;
    while (ok && qh < qt) {
        uint32_t at = q[qh++];
        int s = d[at];
        if (at >= n) continue;
        uint8_t op = c[at];
        int sz = aot_inst_size(op);
        if (at + (uint32_t)sz > n) { ok = 0; break; }
        int out = s, need = 0;
        int64_t tgt = -1;
        int has_tgt = 0, falls = 1;
        switch (op) {
        case OP_PUSH: case OP_PUSHS: case OP_LOAD: case OP_GLOAD: out = s + 1; break;
        case OP_DUP: need = 1; out = s + 1; break;
        case OP_POP: case OP_STORE: case OP_GSTORE: need = 1; out = s - 1; break;
        case OP_NEG: case OP_BNOT: case OP_LNOT: case OP_NEWARR: case OP_NEWOBJ: case OP_ALEN: case OP_FGET: case OP_PLOAD: need = 1; break;
        case OP_FSET: case OP_PSTORE: need = 2; out = s - 2; break;
        case OP_ADDR_LOCAL: case OP_ADDR_GLOB: out = s + 1; break;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD:
        case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR:
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        case OP_ALOAD: need = 2; out = s - 1; break;
        case OP_ASTORE: need = 3; out = s - 3; break;
        case OP_JZ: case OP_JNZ:
            need = 1; out = s - 1;
            tgt = (int64_t)(at + 5) + rd_i32(c + at + 1); has_tgt = 1; break;
        case OP_JMP:
            tgt = (int64_t)(at + 5) + rd_i32(c + at + 1); has_tgt = 1; falls = 0; break;
        case OP_CALL: {
            uint32_t f2 = rd_u32(c + at + 1);
            if (f2 >= p->nfunc) { ok = 0; break; }
            int ac = p->funcs[f2].nparams;
            need = ac; out = s - ac + 1; break;
        }
        case OP_CALLN: {
            uint32_t ni = rd_u32(c + at + 1);
            if (ni >= NAT_COUNT) { ok = 0; break; }
            int ac = cyanrt_argc[ni];
            need = ac; out = s - ac + 1; break;
        }
        case OP_CALLI: {
            uint32_t ac = rd_u32(c + at + 1);
            need = (int)ac + 1; out = s - (int)ac; break;
        }
        case OP_RET: case OP_HALT: falls = 0; break;
        case OP_NOP: break;
        default: ok = 0; break;
        }
        if (!ok) break;
        if (need && s < need) { ok = 0; break; }
        if (out < 0) { ok = 0; break; }
        if (out > maxd) maxd = out;
        if (has_tgt) {
            if (tgt < 0 || tgt > (int64_t)n) { ok = 0; break; }
            uint32_t tt = (uint32_t)tgt;
            if (d[tt] < out) {
                if (qt == cap) {
                    cap *= 2;
                    uint32_t *nq = (uint32_t *)realloc(q, cap * sizeof(uint32_t));
                    if (!nq) { ok = 0; break; }
                    q = nq;
                }
                d[tt] = out; q[qt++] = tt;
            }
        }
        if (falls) {
            uint32_t nx = at + (uint32_t)sz;
            if (d[nx] < out) {
                if (qt == cap) {
                    cap *= 2;
                    uint32_t *nq = (uint32_t *)realloc(q, cap * sizeof(uint32_t));
                    if (!nq) { ok = 0; break; }
                    q = nq;
                }
                d[nx] = out; q[qt++] = nx;
            }
        }
    }
    free(q);
    if (!ok) { free(d); return -1; }
    *max_out = maxd;
    if (depth_out) *depth_out = d; else free(d);
    return 0;
}
static int aot_stack_max(const CybProgram *p, uint32_t fi, int *max_out) {
    return aot_stack_analyze(p, fi, max_out, 0);
}

/* Emit assignments recording this trap site (function / bytecode pc / source line). */
static void emit_trapset(FILE *o, CybFunc *fn, uint32_t pc) {
    uint32_t ln = 0;
    for (uint32_t k = 0; k < fn->nlines; k++) {
        if (fn->line_pc[k] <= pc) ln = fn->line_ln[k];
        else break;
    }
    fputs("cyanrt_trap_func = ", o);
    emit_cstr(o, fn->name);
    fprintf(o, "; cyanrt_trap_pc = %u; cyanrt_trap_line = %u;", pc, ln);
}

static uint32_t aot_line_of(const CybFunc *fn, uint32_t pc) {
    uint32_t ln = 0;
    for (uint32_t k = 0; k < fn->nlines; k++) {
        if (fn->line_pc[k] <= pc) ln = fn->line_ln[k];
        else break;
    }
    return ln;
}

/* Generate the body of one function.  The operand stack is promoted to
 * statically-indexed C slots S[0..smax-1] (each bytecode pc has a statically
 * known stack depth), so the C compiler's SRA/register allocator turns the
 * whole virtual stack into machine registers — no st[sp++] traffic. */
static int gen_func(FILE *o, CybProgram *p, uint32_t fi, const char *srcname, int dbg) {
    CybFunc *fn = &p->funcs[fi];
    const uint8_t *c = fn->code;
    uint32_t n = fn->code_len, pc = 0;
    int nl = fn->nlocals > fn->nparams ? fn->nlocals : fn->nparams;
    if (nl < 1) nl = 1;
    int smax = 0;
    int *sd = 0;
    if (aot_stack_analyze(p, fi, &smax, &sd) < 0) {
        fprintf(stderr, "cyanaot: malformed operand stack in function %s\n", fn->name);
        free(sd);
        return -1;
    }
    int ssz = smax > 0 ? smax : 1;
    fprintf(o, "static i64 fnbody_%u(", fi);
    if (fn->nparams == 0) fprintf(o, "void");
    for (int i = 0; i < fn->nparams; i++) fprintf(o, "%si64 p%d", i ? ", " : "", i);
    fprintf(o, ") {\n");
    fprintf(o, "  if (__cyan_depth >= __CYAN_MAX_DEPTH) { cyanrt_trap_func = ");
    emit_cstr(o, fn->name);
    fprintf(o, "; cyanrt_trap_pc = -1; cyanrt_trap_line = -1; cyanrt_trap(\"stack overflow (recursion too deep)\"); }\n  __cyan_depth++;\n");
    fprintf(o, "  i64 lv[%d]; i64 S[%d]; (void)lv; (void)S;\n", nl, ssz);
    for (int i = 0; i < fn->nparams; i++) fprintf(o, "  lv[%d] = p%d;\n", i, i);
    fprintf(o, "L%u_0: ;\n", fi);
    uint32_t dbg_last_ln = 0;
    while (pc < n) {
        uint32_t at = pc;
        int dep = sd[at];
        if (dep < 0) {
            /* unreachable code: keep the label, skip the instruction */
            int isz = aot_inst_size(c[at]);
            if (at + (uint32_t)isz > n) { fprintf(stderr, "cyanaot: truncated instruction\n"); free(sd); return -1; }
            pc = at + (uint32_t)isz;
            fprintf(o, "L%u_%u: ;\n", fi, pc);
            continue;
        }
        if (dbg && fn->nlines) {
            uint32_t ln = aot_line_of(fn, at);
            if (ln && ln != dbg_last_ln) { fprintf(o, "#line %u \"%s\"\n", ln, srcname); dbg_last_ln = ln; }
        }
        uint8_t op = c[pc++];
        switch (op) {
        case OP_NOP: fprintf(o, "  ;\n"); break;
        case OP_PUSH:
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated push\n"); free(sd); return -1; }
            fprintf(o, "  S[%d] = %lldLL;\n", dep, (long long)rd_i32(c + pc)); pc += 4; break;
        case OP_PUSHS: {
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated pushs\n"); free(sd); return -1; }
            uint32_t idx = rd_u32(c + pc); pc += 4;
            if (idx >= p->nconst) { fprintf(stderr, "cyanaot: bad const idx\n"); free(sd); return -1; }
            fprintf(o, "  S[%d] = (i64)(long)K[%u];\n", dep, idx); break;
        }
        case OP_LOAD:
            if (pc + 2 > n) { fprintf(stderr, "cyanaot: truncated load\n"); free(sd); return -1; }
            fprintf(o, "  S[%d] = lv[%u];\n", dep, rd_u16(c + pc)); pc += 2; break;
        case OP_STORE:
            if (pc + 2 > n) { fprintf(stderr, "cyanaot: truncated store\n"); free(sd); return -1; }
            fprintf(o, "  lv[%u] = S[%d];\n", rd_u16(c + pc), dep - 1); pc += 2; break;
        case OP_GLOAD:
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated gload\n"); free(sd); return -1; }
            fprintf(o, "  S[%d] = G[%u];\n", dep, rd_u32(c + pc)); pc += 4; break;
        case OP_GSTORE:
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated gstore\n"); free(sd); return -1; }
            fprintf(o, "  G[%u] = S[%d];\n", rd_u32(c + pc), dep - 1); pc += 4; break;
        case OP_POP: fprintf(o, "  ;\n"); break;
        case OP_DUP: fprintf(o, "  S[%d] = S[%d];\n", dep, dep - 1); break;
        case OP_ADD: fprintf(o, "  S[%d] = (i64)((u64)S[%d] + (u64)S[%d]);\n", dep - 2, dep - 2, dep - 1); break;
        case OP_SUB: fprintf(o, "  S[%d] = (i64)((u64)S[%d] - (u64)S[%d]);\n", dep - 2, dep - 2, dep - 1); break;
        case OP_MUL: fprintf(o, "  S[%d] = (i64)((u64)S[%d] * (u64)S[%d]);\n", dep - 2, dep - 2, dep - 1); break;
        case OP_DIV:
        case OP_MOD:
            fprintf(o, "  { i64 b = S[%d], a = S[%d]; if (!b) { ", dep - 1, dep - 2);
            emit_trapset(o, fn, at);
            if (op == OP_DIV) fprintf(o, "; cyanrt_trap(\"division by zero\"); } S[%d] = (b == -1) ? (i64)(-(u64)a) : a / b; }\n", dep - 2);
            else fprintf(o, "; cyanrt_trap(\"modulo by zero\"); } S[%d] = (b == -1) ? 0 : a %% b; }\n", dep - 2);
            break;
        case OP_NEG: fprintf(o, "  S[%d] = (i64)(-(u64)S[%d]);\n", dep - 1, dep - 1); break;
        case OP_BAND: fprintf(o, "  S[%d] &= S[%d];\n", dep - 2, dep - 1); break;
        case OP_BOR: fprintf(o, "  S[%d] |= S[%d];\n", dep - 2, dep - 1); break;
        case OP_BNOT: fprintf(o, "  S[%d] = ~S[%d];\n", dep - 1, dep - 1); break;
        case OP_BXOR: fprintf(o, "  S[%d] ^= S[%d];\n", dep - 2, dep - 1); break;
        case OP_SHL: fprintf(o, "  S[%d] = (i64)((u64)S[%d] << ((u64)S[%d] & 63));\n", dep - 2, dep - 2, dep - 1); break;
        case OP_SHR: fprintf(o, "  S[%d] >>= ((u64)S[%d] & 63);\n", dep - 2, dep - 1); break;
        case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            const char *sym = op == OP_EQ ? "==" : op == OP_NE ? "!=" : op == OP_LT ? "<" : op == OP_LE ? "<=" : op == OP_GT ? ">" : ">=";
            fprintf(o, "  S[%d] = (S[%d] %s S[%d]) ? 1 : 0;\n", dep - 2, dep - 2, sym, dep - 1); break;
        }
        case OP_LNOT: fprintf(o, "  S[%d] = !S[%d];\n", dep - 1, dep - 1); break;
        case OP_JMP: case OP_JZ: case OP_JNZ: {
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated jump\n"); free(sd); return -1; }
            int32_t rel = rd_i32(c + pc); pc += 4;
            int64_t tgt = (int64_t)pc + rel;
            if (tgt < 0 || tgt > (int64_t)n) { fprintf(stderr, "cyanaot: jump target out of range\n"); free(sd); return -1; }
            if (op == OP_JMP) fprintf(o, "  goto L%u_%lld;\n", fi, (long long)tgt);
            else if (op == OP_JZ) fprintf(o, "  if (!S[%d]) goto L%u_%lld;\n", dep - 1, fi, (long long)tgt);
            else fprintf(o, "  if (S[%d]) goto L%u_%lld;\n", dep - 1, fi, (long long)tgt);
            break;
        }
        case OP_CALL: {
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated call\n"); free(sd); return -1; }
            uint32_t tf = rd_u32(c + pc); pc += 4;
            if (tf >= p->nfunc) { fprintf(stderr, "cyanaot: bad call target\n"); free(sd); return -1; }
            int ac = p->funcs[tf].nparams;
            fprintf(o, "  S[%d] = fnbody_%u(", dep - ac, tf);
            for (int k = 0; k < ac; k++) fprintf(o, "%sS[%d]", k ? ", " : "", dep - ac + k);
            fprintf(o, ");\n");
            break;
        }
        case OP_CALLN: {
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated calln\n"); free(sd); return -1; }
            uint32_t ni = rd_u32(c + pc); pc += 4;
            if (ni >= NAT_COUNT) { fprintf(stderr, "cyanaot: bad native index\n"); free(sd); return -1; }
            int ac = cyanrt_argc[ni];
            if (ni >= NAT_FADD && ni <= NAT_FNE) {
                if (ni <= NAT_FDIV) {
                    const char *opstr = " + ";
                    if (ni == NAT_FSUB) opstr = " - ";
                    else if (ni == NAT_FMUL) opstr = " * ";
                    else if (ni == NAT_FDIV) opstr = " / ";
                    fprintf(o, "  { double _a = cyan_d_from(S[%d]), _b = cyan_d_from(S[%d]); S[%d] = cyan_d_to(_a%s_b); }\n", dep - 2, dep - 1, dep - 2, opstr);
                } else if (ni == NAT_FNEG) {
                    fprintf(o, "  S[%d] = cyan_d_to(-cyan_d_from(S[%d]));\n", dep - 1, dep - 1);
                } else {
                    const char *opstr = " < ";
                    if (ni == NAT_FLE) opstr = " <= ";
                    else if (ni == NAT_FGT) opstr = " > ";
                    else if (ni == NAT_FGE) opstr = " >= ";
                    else if (ni == NAT_FEQ) opstr = " == ";
                    else if (ni == NAT_FNE) opstr = " != ";
                    fprintf(o, "  { double _a = cyan_d_from(S[%d]), _b = cyan_d_from(S[%d]); S[%d] = (_a%s_b) ? 1 : 0; }\n", dep - 2, dep - 1, dep - 2, opstr);
                }
                break;
            }
            if (ni == NAT_TO_DOUBLE) {
                fprintf(o, "  S[%d] = cyan_d_to((double)S[%d]);\n", dep - 1, dep - 1);
                break;
            }
            if (ni == NAT_DOUBLE_TO_INT) {
                fprintf(o, "  S[%d] = (i64)cyan_d_from(S[%d]);\n", dep - 1, dep - 1);
                break;
            }
            fprintf(o, "  { ");
            emit_trapset(o, fn, at);
            if (ac > 0) {
                fprintf(o, "; i64 _a[%d] = {", ac);
                for (int k = 0; k < ac; k++) fprintf(o, "%sS[%d]", k ? ", " : "", dep - ac + k);
                fprintf(o, "}; i64 _r = cyanrt_native(%u, _a, %d); S[%d] = _r; if (cyanrt_gc_pending_flag) cyanrt_gc_poll(); }\n", ni, ac, dep - ac);
            } else {
                fprintf(o, "; i64 _r = cyanrt_native(%u, 0, 0); S[%d] = _r; if (cyanrt_gc_pending_flag) cyanrt_gc_poll(); }\n", ni, dep);
            }
            break;
        }
        case OP_CALLI: {
            if (pc + 4 > n) { fprintf(stderr, "cyanaot: truncated calli\n"); free(sd); return -1; }
            int ac = (int)rd_u32(c + pc); pc += 4;
            fprintf(o, "  { i64 fi = S[%d]; if (fi < 0 || fi >= %u || cyan_fntab_argc[fi] != %d) { ", dep - 1, p->nfunc, ac);
            emit_trapset(o, fn, at);
            fprintf(o, "; cyanrt_trap(\"indirect call: bad function pointer\"); } ");
            fprintf(o, "i64 _a[%d] = {", ac > 0 ? ac : 1);
            if (ac > 0) {
                for (int k = 0; k < ac; k++) fprintf(o, "%sS[%d]", k ? ", " : "", dep - 1 - ac + k);
            } else fprintf(o, "0");
            fprintf(o, "}; i64 _r = cyan_fntab[fi](_a); S[%d] = _r; }\n", dep - 1 - ac);
            break;
        }
        case OP_RET: if (dep > 0) fprintf(o, "  { i64 _rv = S[%d]; __cyan_depth--; return _rv; }\n", dep - 1); else fprintf(o, "  { __cyan_depth--; return 0; }\n"); break;
        case OP_NEWARR:
            fprintf(o, "  { i64 n_ = S[%d]; if (n_ >= 0) S[%d] = (i64)(long)rt_newarr(n_); else { ", dep - 1, dep - 1);
            emit_trapset(o, fn, at);
            fprintf(o, "; S[%d] = (i64)(long)rt_newarr(n_); } if (cyanrt_gc_pending_flag) cyanrt_gc_poll(); }\n", dep - 1);
            break;
        case OP_ALOAD:
            fprintf(o, "  { i64 idx = S[%d], arr = S[%d]; const i64 *ap = (const i64 *)(long)arr; if (ap && idx >= 0 && idx < ap[-1]) S[%d] = ap[idx]; else { ", dep - 1, dep - 2, dep - 2);
            emit_trapset(o, fn, at);
            fprintf(o, "; S[%d] = rt_arr_get(ap, idx); } }\n", dep - 2);
            break;
        case OP_ASTORE:
            fprintf(o, "  { i64 v = S[%d], idx = S[%d], arr = S[%d]; i64 *ap = (i64 *)(long)arr; if (ap && idx >= 0 && idx < ap[-1]) ap[idx] = v; else { ", dep - 1, dep - 2, dep - 3);
            emit_trapset(o, fn, at);
            fprintf(o, "; rt_arr_set(ap, idx, v); } }\n");
            break;
        case OP_ALEN: fprintf(o, "  S[%d] = rt_arr_len((const i64 *)(long)S[%d]);\n", dep - 1, dep - 1); break;
        case OP_NEWOBJ: fprintf(o, "  S[%d] = (i64)(long)rt_newobj(S[%d]); if (cyanrt_gc_pending_flag) cyanrt_gc_poll();\n", dep - 1, dep - 1); break;
        case OP_FGET: fprintf(o, "  S[%d] = rt_fget(S[%d], %u);\n", dep - 1, dep - 1, (unsigned)rd_u16(c + pc)); pc += 2; break;
        case OP_FSET: fprintf(o, "  rt_fset(S[%d], %u, S[%d]);\n", dep - 2, (unsigned)rd_u16(c + pc), dep - 1); pc += 2; break;
        case OP_ADDR_LOCAL: fprintf(o, "  S[%d] = (i64)(long)&lv[%u];\n", dep, (unsigned)rd_u16(c + pc)); pc += 2; break;
        case OP_ADDR_GLOB: fprintf(o, "  S[%d] = (i64)(long)&G[%u];\n", dep, (unsigned)rd_u32(c + pc)); pc += 4; break;
        case OP_PLOAD: fprintf(o, "  S[%d] = rt_pload(S[%d]);\n", dep - 1, dep - 1); break;
        case OP_PSTORE: fprintf(o, "  rt_pstore(S[%d], S[%d]);\n", dep - 2, dep - 1); break;
        case OP_HALT: fprintf(o, "  { __cyan_depth--; return 0; }\n"); break;
        default:
            fprintf(stderr, "cyanaot: illegal opcode 0x%02x at %u in %s\n", op, at, fn->name);
            free(sd);
            return -1;
        }
        fprintf(o, "L%u_%u: ;\n", fi, pc);
    }
    fprintf(o, "  { __cyan_depth--; return 0; }\n}\n\n");
    free(sd);
    return 0;
}

static int write_rt_file(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = strlen(data);
    size_t w = fwrite(data, 1, n, f);
    fclose(f);
    return w == n ? 0 : -1;
}

static int find_in_path(const char *name, char *out, size_t outsz) {
    out[0] = 0;
    if (strchr(name, '/')) {
        if (access(name, X_OK) == 0) { snprintf(out, outsz, "%s", name); return 1; }
        return 0;
    }
    const char *path = getenv("PATH");
    if (!path) path = "/usr/bin:/bin:/usr/local/bin";
    char buf[1024], cand[1200];
    snprintf(buf, sizeof(buf), "%s", path);
    char *save = NULL;
    for (char *dir = strtok_r(buf, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        snprintf(cand, sizeof(cand), "%s/%s", dir, name);
        if (access(cand, X_OK) == 0) {
            size_t n = strlen(cand);
            if (n >= outsz) n = outsz - 1;
            memcpy(out, cand, n);
            out[n] = 0;
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *in = NULL, *ou = NULL;
    int emit_c = 0, keep_c = 0, lib_mode = 0, dbg = 0, c_only = 0;
    const char *c_file = NULL;
    const char *target = NULL, *hdr_path = NULL, *export_list = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) ou = argv[++i];
        else if (strcmp(argv[i], "--emit-c") == 0) emit_c = 1;
        else if (strncmp(argv[i], "--emit-c=", 9) == 0) c_file = argv[i] + 9;
        else if (strcmp(argv[i], "--c-file") == 0 && i + 1 < argc) c_file = argv[++i];
        else if (strcmp(argv[i], "--c-only") == 0) c_only = 1;
        else if (strcmp(argv[i], "--keep-c") == 0) keep_c = 1;
        else if (strcmp(argv[i], "--lib") == 0) lib_mode = 1;
        else if (strcmp(argv[i], "-g") == 0 || strcmp(argv[i], "--debug") == 0) dbg = 1;
        else if (strcmp(argv[i], "--target") == 0 && i + 1 < argc) target = argv[++i];
        else if (strcmp(argv[i], "--header") == 0 && i + 1 < argc) hdr_path = argv[++i];
        else if (strcmp(argv[i], "--export") == 0 && i + 1 < argc) export_list = argv[++i];
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("usage: cyanaot <in.cyb> -o <out> [--emit-c] [--c-file <path>] [--c-only] [--keep-c] [-g] [--lib [--export a,b] [--header f.h]] [--target <triple>]\n");
            return 0;
        } else in = argv[i];
    }
    if (!in || !ou) {
        fprintf(stderr, "usage: cyanaot <in.cyb> -o <out> [--emit-c] [--c-file <path>] [--c-only] [--keep-c] [-g] [--lib [--export a,b] [--header f.h]] [--target <triple>]\n");
        return 2;
    }
    CybProgram p;
    if (cyb_load(in, &p) < 0) return 1;

    char cpath[300];
    int emitted_c = 0;
    if (c_file && *c_file) { snprintf(cpath, sizeof(cpath), "%s", c_file); emitted_c = 1; }
    else if (c_only) { snprintf(cpath, sizeof(cpath), "%s", ou); emitted_c = 1; }
    else if (emit_c) { snprintf(cpath, sizeof(cpath), "%s.c", ou); emitted_c = 1; }
    else snprintf(cpath, sizeof(cpath), "/tmp/aot_%d.c", (int)getpid());
    FILE *o = fopen(cpath, "w");
    if (!o) { fprintf(stderr, "cyanaot: cannot write %s\n", cpath); return 1; }
    fprintf(o, "/* generated by cyanaot from %s */\n", in);
    fprintf(o, "typedef long i64; typedef unsigned long u64; typedef unsigned int u32;\n");
    fprintf(o, "static inline double cyan_d_from(i64 x) { union { i64 i; double d; } u; u.i = x; return u.d; }\n");
    fprintf(o, "static inline i64 cyan_d_to(double d) { union { i64 i; double d; } u; u.d = d; return u.i; }\n");
    fprintf(o, "extern void cyanrt_init(int argc, char **argv);\n");
    fprintf(o, "extern void cyanrt_gc_set_stack(void *anchor);\n");
    fprintf(o, "extern void cyanrt_gc_set_globals(void *p, unsigned long n);\n");
    fprintf(o, "extern void cyanrt_gc_add_root(const void *p, unsigned long n);\n");
    fprintf(o, "extern void cyanrt_gc_poll(void);\nextern int cyanrt_gc_pending_flag;\n");
    fprintf(o, "extern i64 cyanrt_native(int idx, const i64 *args, int argc);\n");
    fprintf(o, "extern void cyanrt_trap(const char *msg);\n");
    fprintf(o, "extern const char *cyanrt_trap_func; extern long cyanrt_trap_pc; extern long cyanrt_trap_line;\n");
    fprintf(o, "extern i64 rt_str_from_literal(const char *s);\n");
    /* recursion guard: 2000 frames max, or fewer when frames are very large so
     * that the C stack can never overflow (worst-case frame is accounted for) */
    {
        size_t maxframe = 0;
        for (uint32_t f = 0; f < p.nfunc; f++) {
            int sm = 0;
            if (aot_stack_max(&p, f, &sm) < 0) sm = 1200;
            int nl = p.funcs[f].nlocals > p.funcs[f].nparams ? p.funcs[f].nlocals : p.funcs[f].nparams;
            if (nl < 1) nl = 1;
            size_t fb = (size_t)nl * 8 + (size_t)(sm + 16) * 8 + 256;
            if (fb > maxframe) maxframe = fb;
        }
        if (maxframe < 512) maxframe = 512;
        long maxd = (long)(6 * 1024 * 1024 / maxframe);
        if (maxd > 2000) maxd = 2000;
        if (maxd < 16) maxd = 16;
        fprintf(o, "static int __cyan_depth;\n#define __CYAN_MAX_DEPTH %ld\n", maxd);
    }
    fprintf(o, "extern i64 *rt_newarr(i64 n); extern i64 rt_arr_get(const i64 *a, i64 i);\n");
    fprintf(o, "extern i64 *rt_newobj(i64 n); extern i64 rt_fget(i64 h, i64 i); extern void rt_fset(i64 h, i64 i, i64 v);\n");
    fprintf(o, "extern i64 rt_pload(i64 a); extern void rt_pstore(i64 a, i64 v);\n");
    fprintf(o, "extern void rt_arr_set(i64 *a, i64 i, i64 v); extern i64 rt_arr_len(const i64 *a);\n");
    fprintf(o, "static const char *K[%u] = {", p.nconst ? p.nconst : 1);
    for (uint32_t i = 0; i < p.nconst; i++) { if (i) fputc(',', o); emit_cstr(o, p.consts[i]); }
    if (!p.nconst) fputc('"', o), fputc('"', o);
    fprintf(o, "};\n");
    fprintf(o, "static i64 G[%u];\n", p.nglob ? p.nglob : 1);
    for (uint32_t f = 0; f < p.nfunc; f++) {
        fprintf(o, "static i64 fnbody_%u(", f);
        if (p.funcs[f].nparams == 0) fprintf(o, "void");
        for (int a = 0; a < p.funcs[f].nparams; a++) fprintf(o, "%si64 p%d", a ? ", " : "", a);
        fprintf(o, ");\n");
        fprintf(o, "static i64 fn_%u(const i64 *p);\n", f);
    }
    fprintf(o, "static i64 (*const cyan_fntab[%u])(const i64 *) = {", p.nfunc ? p.nfunc : 1);
    for (uint32_t f = 0; f < p.nfunc; f++) fprintf(o, "%sfn_%u", f ? ", " : "", f);
    if (!p.nfunc) fprintf(o, "0");
    fprintf(o, "};\nstatic const int cyan_fntab_argc[%u] = {", p.nfunc ? p.nfunc : 1);
    for (uint32_t f = 0; f < p.nfunc; f++) fprintf(o, "%s%u", f ? ", " : "", (unsigned)p.funcs[f].nparams);
    if (!p.nfunc) fprintf(o, "0");
    fprintf(o, "};\n");
    char srcname[300];
    snprintf(srcname, sizeof(srcname), "%s", in);
    { size_t L = strlen(srcname); if (L > 4 && strcmp(srcname + L - 4, ".cyb") == 0) memcpy(srcname + L - 4, ".cy\0", 4); }
    for (uint32_t f = 0; f < p.nfunc; f++) {
        if (gen_func(o, &p, f, srcname, dbg) < 0) { fclose(o); if (!emitted_c) unlink(cpath); return 1; }
    }
    for (uint32_t f = 0; f < p.nfunc; f++) {
        fprintf(o, "static i64 fn_%u(const i64 *p) {\n  return fnbody_%u(", f, f);
        for (int a = 0; a < p.funcs[f].nparams; a++) fprintf(o, "%sp[%d]", a ? ", " : "", a);
        fprintf(o, ");\n}\n");
    }
    if (lib_mode) {
        fprintf(o, "static int __cyan_lib_inited;\nstatic i64 __cyan_lib_anchor;\n"
                   "void cyan_lib_init(void) {\n  static i64 dummy[1];\n"
                   "  if (__cyan_lib_inited) return;\n  __cyan_lib_inited = 1;\n"
                   "  for (u32 i = 0; i < %u; i++) K[i] = (const char *)(long)rt_str_from_literal(K[i]);\n"
                   "  cyanrt_init(0, 0);\n  cyanrt_gc_set_stack(&__cyan_lib_anchor);\n"
                   "  cyanrt_gc_set_globals(G, %u);\n  cyanrt_gc_add_root(K, %u);\n"
                   "  (void)fn_%u(dummy);\n}\n",
                p.nconst, p.nglob, p.nconst, p.entry);
    } else {
        fprintf(o, "int main(int argc, char **argv) {\n  static i64 dummy[1];\n"
                   "  for (u32 i = 0; i < %u; i++) K[i] = (const char *)(long)rt_str_from_literal(K[i]);\n"
                   "  cyanrt_init(argc - 1, argv + 1);\n"
                   "  cyanrt_gc_set_stack(&argc);\n"
                   "  cyanrt_gc_set_globals(G, %u);\n"
                   "  cyanrt_gc_add_root(K, %u);\n"
                   "  i64 r = fn_%u(dummy);\n  (void)K; (void)G;\n  return (int)(r & 0xff);\n}\n",
                p.nconst, p.nglob, p.nconst, p.entry);
    }
    /* exported C ABI wrappers for --lib */
    char expnames[64][64];
    int nexp = 0;
    if (lib_mode) {
        if (export_list) {
            char buf[2048];
            snprintf(buf, sizeof(buf), "%s", export_list);
            char *save = NULL;
            for (char *tok = strtok_r(buf, ", ", &save); tok && nexp < 64; tok = strtok_r(NULL, ", ", &save))
                snprintf(expnames[nexp++], 64, "%s", tok);
        } else {
            for (uint32_t f = 0; f < p.nfunc && nexp < 64; f++) {
                const char *nm = p.funcs[f].name;
                if (strcmp(nm, "main") == 0 || strcmp(nm, "__init__") == 0) continue;
                snprintf(expnames[nexp++], 64, "%s", nm);
            }
        }
    }
    for (int e = 0; e < nexp; e++) {
        int f = -1;
        for (uint32_t k = 0; k < p.nfunc; k++) if (strcmp(p.funcs[k].name, expnames[e]) == 0) { f = (int)k; break; }
        if (f < 0) { fprintf(stderr, "cyanaot: exported function '%s' not found\n", expnames[e]); fclose(o); if (!emitted_c) unlink(cpath); return 1; }
        /* C identifier: non-alnum -> '_' */
        char cid[128]; int ci = 0;
        cid[ci++] = 'c'; cid[ci++] = 'y'; cid[ci++] = 'a'; cid[ci++] = 'n'; cid[ci++] = '_';
        for (const char *q = expnames[e]; *q && ci < 120; q++) cid[ci++] = ( (*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_' ) ? *q : '_';
        cid[ci] = 0;
        int np = p.funcs[f].nparams;
        fprintf(o, "i64 %s(", cid);
        if (np == 0) fprintf(o, "void");
        for (int a = 0; a < np && a < 16; a++) fprintf(o, "%si64 a%d", a ? ", " : "", a);
        fprintf(o, ") {\n  cyan_lib_init();\n  i64 args[%d];\n", np > 0 ? np : 1);
        for (int a = 0; a < np && a < 16; a++) fprintf(o, "  args[%d] = a%d;\n", a, a);
        fprintf(o, "  return fn_%d(args);\n}\n", f);
    }
    fclose(o);
    if (emitted_c) printf("cyanaot: emitted C to %s\n", cpath);
    if (c_only) return 0;
    if (lib_mode && hdr_path) {
        FILE *hf = fopen(hdr_path, "w");
        if (!hf) { fprintf(stderr, "cyanaot: cannot write header %s\n", hdr_path); if (!emitted_c) unlink(cpath); return 1; }
        fprintf(hf, "/* generated by cyanaot --lib from %s */\n#ifndef CYAN_LIB_H\n#define CYAN_LIB_H\n#include <stdint.h>\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n", in);
        fprintf(hf, "void cyan_lib_init(void);\n");
        for (int e = 0; e < nexp; e++) {
            int f = -1;
            for (uint32_t k = 0; k < p.nfunc; k++) if (strcmp(p.funcs[k].name, expnames[e]) == 0) { f = (int)k; break; }
            if (f < 0) continue;
            char cid[128]; int ci = 0;
            cid[ci++] = 'c'; cid[ci++] = 'y'; cid[ci++] = 'a'; cid[ci++] = 'n'; cid[ci++] = '_';
            for (const char *q = expnames[e]; *q && ci < 120; q++) cid[ci++] = ( (*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_' ) ? *q : '_';
            cid[ci] = 0;
            int np = p.funcs[f].nparams;
            fprintf(hf, "int64_t %s(", cid);
            if (np == 0) fprintf(hf, "void");
            for (int a = 0; a < np && a < 16; a++) fprintf(hf, "%sint64_t a%d", a ? ", " : "", a);
            fprintf(hf, "); /* %s */\n", expnames[e]);
        }
        fprintf(hf, "#ifdef __cplusplus\n}\n#endif\n#endif\n");
        fclose(hf);
    }

    /* Materialise the embedded runtime sources in a private temp directory. */
    char rtdir[128];
    snprintf(rtdir, sizeof(rtdir), "/tmp/cyanrt_%d", (int)getpid());
    if (mkdir(rtdir, 0700) != 0) {
        fprintf(stderr, "cyanaot: cannot create temp dir %s\n", rtdir);
        if (!keep_c && !emitted_c) unlink(cpath);
        return 1;
    }
    char rt_c[256], rt_h[256], rt_libc[256];
    snprintf(rt_c, sizeof(rt_c), "%s/cyanrt.c", rtdir);
    snprintf(rt_h, sizeof(rt_h), "%s/cyanrt.h", rtdir);
    snprintf(rt_libc, sizeof(rt_libc), "%s/cyan_libc.h", rtdir);
    if (write_rt_file(rt_h, EMBED_CYANRT_H) != 0 ||
        write_rt_file(rt_libc, EMBED_CYAN_LIBC_H) != 0 ||
        write_rt_file(rt_c, EMBED_CYANRT_C) != 0) {
        fprintf(stderr, "cyanaot: cannot write embedded runtime to %s\n", rtdir);
        unlink(cpath);
        return 1;
    }
    /* find a C compiler */
    char cc[512] = "";
    int is_tcc = 0;
    const char *envcc = getenv("AOT_CC");
    if (envcc && *envcc) {
        if (find_in_path(envcc, cc, sizeof(cc))) is_tcc = (strstr(cc, "tcc") != NULL);
    }
    if (!*cc) {
        if (find_in_path("tcc", cc, sizeof(cc))) is_tcc = 1;
    }
    if (!*cc) {
        if (find_in_path("gcc", cc, sizeof(cc))) is_tcc = 0;
        else if (find_in_path("cc", cc, sizeof(cc))) is_tcc = 0;
    }
    if (!*cc) {
        fprintf(stderr, "cyanaot: no C compiler found (looked for tcc/gcc/cc)\n");
        unlink(cpath);
        return 1;
    }
    /* --target: pick the cross compiler when the target differs from the host */
    if (target && *target) {
        char tc[128];
        snprintf(tc, sizeof(tc), "%s-gcc", target);
        if (find_in_path(tc, cc, sizeof(cc))) is_tcc = (strstr(cc, "tcc") != NULL);
        else {
            fprintf(stderr, "cyanaot: cross compiler '%s' not found for --target %s\n", tc, target);
            unlink(cpath);
            return 1;
        }
    }
    char *args[24];
    int ai = 0;
    args[ai++] = cc;
    if (lib_mode) { args[ai++] = "-shared"; args[ai++] = "-fPIC"; }
    if (dbg) args[ai++] = "-g";
    if (!is_tcc) {
        const char *opt = getenv("CYAN_AOT_OPT");
        if (opt && *opt) {
            /* Space-separated list of compiler flags, e.g. CYAN_AOT_OPT="-O3 -flto" */
            char *optcopy = (char *)malloc(strlen(opt) + 1);
            if (optcopy) {
                strcpy(optcopy, opt);
                for (char *tok = strtok(optcopy, " \t"); tok && ai < 12; tok = strtok(NULL, " \t"))
                    args[ai++] = tok;
            }
        } else {
            args[ai++] = "-O3";
        }
        args[ai++] = "-fwrapv";
        args[ai++] = "-w";
    }
    args[ai++] = "-o"; args[ai++] = (char *)ou;
    args[ai++] = "-I";
    args[ai++] = rtdir;
    args[ai++] = cpath;
    args[ai++] = rt_c;
    args[ai] = NULL;
    pid_t pid = fork();
    if (pid == 0) {
        execvp(cc, args);
        _exit(127);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (!keep_c && !emitted_c) unlink(cpath);
    unlink(rt_c); unlink(rt_h); unlink(rt_libc); rmdir(rtdir);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        fprintf(stderr, "cyanaot: compilation failed (compiler: %s)\n", cc);
        return 1;
    }
    chmod(ou, 0755);
    printf("cyanaot: %s -> %s (%s)\n", in, ou, cc);
    return 0;
}
