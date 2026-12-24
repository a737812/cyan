/* cyanvm — Cyan bytecode interpreter (+ x86_64/AArch64 JIT), also installed as "cvm"
 * usage: cyanvm run app.cyb [args...] | cyanvm app.cyb [args...] | cyanvm --dis app.cyb
 */
#include "cyan.h"
#include "cyanrt.h"
#include "cyanjit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>

static CybProgram g_prog;
static int64_t *g_globals = NULL;
static int g_depth = 0;

/* Inline GC root-frame stack updates (kept in cyanrt.c) to avoid two function
 * calls per interpreter/JIT call. */
#define VM_GC_PUSH(p, n) do { \
    if (cyanrt_gc_nregions < CYAN_GC_MAX_REGIONS) { \
        cyanrt_gc_regions[cyanrt_gc_nregions] = (const int64_t *)(p); \
        cyanrt_gc_region_n[cyanrt_gc_nregions] = (unsigned long)(n); \
        cyanrt_gc_nregions++; \
    } \
} while (0)
#define VM_GC_POP() do { if (cyanrt_gc_nregions > 0) cyanrt_gc_nregions--; } while (0)
/* Reset the length of the top region (this frame's value stack) to the number
 * of live slots, so dead slots left behind by earlier pushes are not scanned
 * as roots and do not keep otherwise-dead objects alive. */
#define VM_GC_SYNC(p, n) do { \
    if (cyanrt_gc_nregions > 0) { \
        cyanrt_gc_regions[cyanrt_gc_nregions - 1] = (const int64_t *)(p); \
        cyanrt_gc_region_n[cyanrt_gc_nregions - 1] = (unsigned long)(n); \
    } \
} while (0)


/* argument count per native index 0..31 */

static int32_t rd_i32(const uint8_t *c) {
    return (int32_t)((uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24));
}
static uint32_t rd_u32(const uint8_t *c) { return (uint32_t)rd_i32(c); }
static uint16_t rd_u16(const uint8_t *c) { return (uint16_t)(c[0] | (c[1] << 8)); }

#define VM_STACK_MAX CYAN_STACK_CAP
#define VM_LOCALS 256
#define VM_MAX_DEPTH 2000

/* Interpreter frames live on the heap (one per call depth) so that the depth
 * limit (VM_MAX_DEPTH) is actually reachable instead of overflowing the C
 * stack. The expression stack grows on demand up to VM_STACK_MAX so that any
 * expression the compiler accepts can run on the interpreter as well (it used
 * to be a fixed 1024 slots and rejected deep expressions as bad bytecode). */
typedef struct {
    int64_t *locals;
    int64_t *st;
    int cap;
} VmFrame;
static VmFrame *g_frames = NULL;

static VmFrame *vm_frame(void) {
    if (!g_frames) {
        g_frames = (VmFrame *)calloc(VM_MAX_DEPTH, sizeof(VmFrame));
        if (!g_frames) { fprintf(stderr, "cyanvm: out of memory\n"); _exit(127); }
    }
    VmFrame *fr = &g_frames[g_depth - 1];
    if (!fr->locals) {
        fr->locals = (int64_t *)calloc(VM_LOCALS, sizeof(int64_t));
        if (!fr->locals) { fprintf(stderr, "cyanvm: out of memory\n"); _exit(127); }
    }
    return fr;
}

/* Ensure the expression stack can hold `need` slots. Returns 0 on failure. */
static int vm_reserve(int64_t **stp, int *cap, int need) {
    if (need <= *cap) return 1;
    if (need > VM_STACK_MAX) return 0;
    int nc = *cap ? *cap : 64;
    while (nc < need) nc *= 2;
    if (nc > VM_STACK_MAX) nc = VM_STACK_MAX;
    int64_t *ns = (int64_t *)realloc(*stp, (size_t)nc * sizeof(int64_t));
    if (!ns) return 0;
    *stp = ns;
    *cap = nc;
    if (cyanrt_gc_nregions > 0) {
        /* keep the live-slot extent (set by VM_GC_SYNC); only repoint the base */
        cyanrt_gc_regions[cyanrt_gc_nregions - 1] = ns;
        if (cyanrt_gc_region_n[cyanrt_gc_nregions - 1] > (unsigned long)nc)
            cyanrt_gc_region_n[cyanrt_gc_nregions - 1] = (unsigned long)nc;
    }
    return 1;
}

static int64_t vm_call(uint32_t fidx, const int64_t *args) {
    if (fidx >= g_prog.nfunc) { fprintf(stderr, "cyanvm: bad function index %u\n", fidx); return 0; }
    if (g_depth >= VM_MAX_DEPTH) cyanrt_trap("stack overflow (recursion too deep)");
    g_depth++;
    CybFunc *fn = &g_prog.funcs[fidx];
    const char *sv_fn = cyanrt_trap_func; long sv_pc = cyanrt_trap_pc;
    const uint32_t *sv_lp = cyanrt_trap_lpcs, *sv_ln = cyanrt_trap_llns; uint32_t sv_nl = cyanrt_trap_nlines;
    cyanrt_trap_func = fn->name;
    cyanrt_trap_pc = -1;
    cyanrt_trap_line = -1;
    cyanrt_trap_lpcs = fn->line_pc; cyanrt_trap_llns = fn->line_ln; cyanrt_trap_nlines = fn->nlines;
    VmFrame *fr = vm_frame();
    int64_t *locals = fr->locals;
    int64_t *st = fr->st;
    int stcap = fr->cap;
    int sp = 0;
    uint32_t pc = 0, n = fn->code_len;
    const uint8_t *c = fn->code;
    int i, np = fn->nparams;
    int nl = fn->nlocals;
    if (np > VM_LOCALS) np = VM_LOCALS;
    if (nl > VM_LOCALS) nl = VM_LOCALS;
    if (nl < np) nl = np;
    for (i = 0; i < np; i++) locals[i] = args ? args[i] : 0;
    for (i = np; i < nl; i++) locals[i] = 0;
    /* GC roots: this frame's live locals and (initially empty) value stack.
     * Only the first nl locals and the first sp stack slots are scanned; the
     * extent is refreshed by VM_GC_SYNC() before any call / GC safepoint. */
    VM_GC_PUSH(locals, (unsigned long)nl);
    VM_GC_PUSH(st, 0);

    while (pc < n) {
        uint8_t op = c[pc++];
        switch (op) {
        case OP_NOP: break;
        case OP_PUSH: {
            if (pc + 4 > n) goto bad;
            int32_t v = rd_i32(c + pc); pc += 4;
            if (!vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = v;
            break;
        }
        case OP_PUSHS: {
            if (pc + 4 > n) goto bad;
            uint32_t idx = rd_u32(c + pc); pc += 4;
            if (idx >= g_prog.nconst) goto bad;
            if (!vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = (int64_t)(intptr_t)g_prog.consts[idx];
            break;
        }
        case OP_LOAD: {
            if (pc + 2 > n) goto bad;
            uint16_t slot = rd_u16(c + pc); pc += 2;
            if (slot >= VM_LOCALS || !vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = locals[slot];
            break;
        }
        case OP_STORE: {
            if (pc + 2 > n) goto bad;
            uint16_t slot = rd_u16(c + pc); pc += 2;
            if (slot >= VM_LOCALS || sp < 1) goto bad;
            locals[slot] = st[--sp];
            break;
        }
        case OP_GLOAD: {
            if (pc + 4 > n) goto bad;
            uint32_t idx = rd_u32(c + pc); pc += 4;
            if (idx >= g_prog.nglob || !vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = g_globals[idx];
            break;
        }
        case OP_GSTORE: {
            if (pc + 4 > n) goto bad;
            uint32_t idx = rd_u32(c + pc); pc += 4;
            if (idx >= g_prog.nglob || sp < 1) goto bad;
            g_globals[idx] = st[--sp];
            break;
        }
        case OP_POP: if (sp < 1) goto bad; sp--; break;
        case OP_DUP: if (sp < 1 || !vm_reserve(&st, &stcap, sp + 1)) goto bad; st[sp] = st[sp - 1]; sp++; break;
        case OP_ADD: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (int64_t)((uint64_t)st[sp - 1] + (uint64_t)b); } break;
        case OP_SUB: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (int64_t)((uint64_t)st[sp - 1] - (uint64_t)b); } break;
        case OP_MUL: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (int64_t)((uint64_t)st[sp - 1] * (uint64_t)b); } break;
        case OP_DIV: if (sp < 2) goto bad; {
            int64_t b = st[--sp];
            int64_t a = st[sp - 1];
            cyanrt_trap_pc = (long)pc - 1;
            if (b == 0) cyanrt_trap("division by zero");
            st[sp - 1] = (b == -1) ? (int64_t)(-(uint64_t)a) : a / b;
        } break;
        case OP_MOD: if (sp < 2) goto bad; {
            int64_t b = st[--sp];
            int64_t a = st[sp - 1];
            cyanrt_trap_pc = (long)pc - 1;
            if (b == 0) cyanrt_trap("modulo by zero");
            st[sp - 1] = (b == -1) ? 0 : a % b;
        } break;
        case OP_NEG: if (sp < 1) goto bad; st[sp - 1] = (int64_t)(-(uint64_t)st[sp - 1]); break;
        case OP_BAND: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] &= b; } break;
        case OP_BOR: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] |= b; } break;
        case OP_BNOT: if (sp < 1) goto bad; st[sp - 1] = ~st[sp - 1]; break;
        case OP_BXOR: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] ^= b; } break;
        case OP_SHL: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (int64_t)((uint64_t)st[sp - 1] << ((uint64_t)b & 63)); } break;
        case OP_SHR: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = st[sp - 1] >> ((uint64_t)b & 63); } break;
        case OP_EQ: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] == b); } break;
        case OP_NE: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] != b); } break;
        case OP_LT: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] < b); } break;
        case OP_LE: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] <= b); } break;
        case OP_GT: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] > b); } break;
        case OP_GE: if (sp < 2) goto bad; { int64_t b = st[--sp]; st[sp - 1] = (st[sp - 1] >= b); } break;
        case OP_LNOT: if (sp < 1) goto bad; st[sp - 1] = !st[sp - 1]; break;
        case OP_JMP: {
            if (pc + 4 > n) goto bad;
            int32_t rel = rd_i32(c + pc); pc += 4;
            int64_t tgt = (int64_t)pc + rel;
            if (tgt < 0 || tgt > (int64_t)n) goto bad;
            pc = (uint32_t)tgt;
            break;
        }
        case OP_JZ: {
            if (pc + 4 > n || sp < 1) goto bad;
            int32_t rel = rd_i32(c + pc); pc += 4;
            int64_t v = st[--sp];
            if (v == 0) {
                int64_t tgt = (int64_t)pc + rel;
                if (tgt < 0 || tgt > (int64_t)n) goto bad;
                pc = (uint32_t)tgt;
            }
            break;
        }
        case OP_JNZ: {
            if (pc + 4 > n || sp < 1) goto bad;
            int32_t rel = rd_i32(c + pc); pc += 4;
            int64_t v = st[--sp];
            if (v != 0) {
                int64_t tgt = (int64_t)pc + rel;
                if (tgt < 0 || tgt > (int64_t)n) goto bad;
                pc = (uint32_t)tgt;
            }
            break;
        }
        case OP_CALL: {
            if (pc + 4 > n) goto bad;
            uint32_t fi = rd_u32(c + pc); pc += 4;
            if (fi >= g_prog.nfunc) goto bad;
            int ac = g_prog.funcs[fi].nparams;
            if (sp < ac) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            VM_GC_SYNC(st, sp);
            int64_t r = vm_call(fi, &st[sp - ac]);
            sp -= ac;
            if (!vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = r;
            break;
        }
        case OP_CALLI: {
            if (pc + 4 > n) goto bad;
            uint32_t ac = rd_u32(c + pc); pc += 4;
            if (sp < (int64_t)ac + 1) goto bad;
            int64_t fidx = st[--sp];
            if (fidx < 0 || fidx >= (int64_t)g_prog.nfunc) {
                cyanrt_trap_pc = (long)pc - 5;
                cyanrt_trap("indirect call: bad function pointer");
            }
            if ((uint32_t)g_prog.funcs[fidx].nparams != ac) {
                cyanrt_trap_pc = (long)pc - 5;
                cyanrt_trap("indirect call: argument count mismatch");
            }
            cyanrt_trap_pc = (long)pc - 5;
            VM_GC_SYNC(st, sp);
            int64_t r = vm_call((uint32_t)fidx, &st[sp - ac]);
            sp -= ac;
            if (!vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = r;
            break;
        }
        case OP_CALLN: {
            if (pc + 4 > n) goto bad;
            uint32_t ni = rd_u32(c + pc); pc += 4;
            if (ni >= NAT_COUNT || sp < cyanrt_argc[ni]) goto bad;
            int ac = cyanrt_argc[ni];
            cyanrt_trap_pc = (long)pc - 1;
            VM_GC_SYNC(st, sp);
            int64_t r = cyanrt_native((int)ni, &st[sp - ac], ac);
            sp -= ac;
            if (!vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = r;
            VM_GC_SYNC(st, sp);
            if (cyanrt_gc_pending_flag) cyanrt_gc_poll();
            break;
        }
        case OP_RET: {
            int64_t rv = sp > 0 ? st[--sp] : 0;
            fr->st = st; fr->cap = stcap;
            VM_GC_POP(); VM_GC_POP();
            g_depth--;
            cyanrt_trap_func = sv_fn; cyanrt_trap_pc = sv_pc;
            cyanrt_trap_lpcs = sv_lp; cyanrt_trap_llns = sv_ln; cyanrt_trap_nlines = sv_nl;
            return rv;
        }
        case OP_NEWARR: {
            if (sp < 1) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            st[sp - 1] = (int64_t)(intptr_t)rt_newarr(st[sp - 1]);
            VM_GC_SYNC(st, sp);
            if (cyanrt_gc_pending_flag) cyanrt_gc_poll();
            break;
        }
        case OP_ALOAD: {
            if (sp < 2) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            int64_t idx = st[--sp];
            int64_t arr = st[--sp];
            st[sp++] = rt_arr_get((const int64_t *)(intptr_t)arr, idx);
            break;
        }
        case OP_ASTORE: {
            if (sp < 3) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            int64_t v = st[--sp];
            int64_t idx = st[--sp];
            int64_t arr = st[--sp];
            rt_arr_set((int64_t *)(intptr_t)arr, idx, v);
            break;
        }
        case OP_ALEN: {
            if (sp < 1) goto bad;
            int64_t arr = st[--sp];
            st[sp++] = rt_arr_len((const int64_t *)(intptr_t)arr);
            break;
        }
        case OP_NEWOBJ: {
            if (sp < 1) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            st[sp - 1] = (int64_t)(intptr_t)rt_newobj(st[sp - 1]);
            VM_GC_SYNC(st, sp);
            if (cyanrt_gc_pending_flag) cyanrt_gc_poll();
            break;
        }
        case OP_FGET: {
            if (pc + 2 > n || sp < 1) goto bad;
            uint16_t fi = rd_u16(c + pc); pc += 2;
            cyanrt_trap_pc = (long)pc - 3;
            st[sp - 1] = rt_fget(st[sp - 1], (int64_t)fi);
            break;
        }
        case OP_FSET: {
            if (pc + 2 > n || sp < 2) goto bad;
            uint16_t fi = rd_u16(c + pc); pc += 2;
            cyanrt_trap_pc = (long)pc - 3;
            rt_fset(st[sp - 2], (int64_t)fi, st[sp - 1]);
            sp -= 2;
            break;
        }
        case OP_ADDR_LOCAL: {
            if (pc + 2 > n) goto bad;
            uint16_t slot = rd_u16(c + pc); pc += 2;
            if (slot >= VM_LOCALS || !vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = (int64_t)(intptr_t)&locals[slot];
            break;
        }
        case OP_ADDR_GLOB: {
            if (pc + 4 > n) goto bad;
            uint32_t gi = rd_u32(c + pc); pc += 4;
            if (gi >= g_prog.nglob || !vm_reserve(&st, &stcap, sp + 1)) goto bad;
            st[sp++] = (int64_t)(intptr_t)&g_globals[gi];
            break;
        }
        case OP_PLOAD: {
            if (sp < 1) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            st[sp - 1] = rt_pload(st[sp - 1]);
            break;
        }
        case OP_PSTORE: {
            if (sp < 2) goto bad;
            cyanrt_trap_pc = (long)pc - 1;
            rt_pstore(st[sp - 2], st[sp - 1]);
            sp -= 2;
            break;
        }
        case OP_HALT:
            fr->st = st; fr->cap = stcap;
            VM_GC_POP(); VM_GC_POP();
            g_depth--;
            cyanrt_trap_func = sv_fn; cyanrt_trap_pc = sv_pc;
            cyanrt_trap_lpcs = sv_lp; cyanrt_trap_llns = sv_ln; cyanrt_trap_nlines = sv_nl;
            return 0;
        default:
            fprintf(stderr, "cyanvm: illegal opcode 0x%02x at pc=%u in %s\n", op, pc - 1, fn->name);
            goto bad;
        }
    }
    fr->st = st; fr->cap = stcap;
    VM_GC_POP(); VM_GC_POP();
    g_depth--;
    cyanrt_trap_func = sv_fn; cyanrt_trap_pc = sv_pc;
    cyanrt_trap_lpcs = sv_lp; cyanrt_trap_llns = sv_ln; cyanrt_trap_nlines = sv_nl;
    return 0;
bad:
    fprintf(stderr, "cyanvm: invalid bytecode in function %s (pc=%u)\n", fn->name, pc);
    _exit(70);
}

static const char *opnames[0x60] = {
    [OP_NOP]="nop", [OP_PUSH]="push", [OP_PUSHS]="pushs", [OP_LOAD]="load", [OP_STORE]="store",
    [OP_GLOAD]="gload", [OP_GSTORE]="gstore", [OP_POP]="pop", [OP_DUP]="dup",
    [OP_ADD]="add", [OP_SUB]="sub", [OP_MUL]="mul", [OP_DIV]="div", [OP_MOD]="mod", [OP_NEG]="neg",
    [OP_BAND]="band", [OP_BOR]="bor", [OP_BNOT]="bnot", [OP_BXOR]="bxor", [OP_SHL]="shl", [OP_SHR]="shr",
    [OP_EQ]="eq", [OP_NE]="ne", [OP_LT]="lt", [OP_LE]="le", [OP_GT]="gt", [OP_GE]="ge", [OP_LNOT]="lnot",
    [OP_JMP]="jmp", [OP_JZ]="jz", [OP_JNZ]="jnz", [OP_CALL]="call", [OP_CALLN]="calln", [OP_RET]="ret",
    [OP_NEWARR]="newarr", [OP_ALOAD]="aload", [OP_ASTORE]="astore", [OP_ALEN]="alen",
    [OP_NEWOBJ]="newobj", [OP_FGET]="fget", [OP_FSET]="fset", [OP_ADDR_LOCAL]="addr_local",
    [OP_ADDR_GLOB]="addr_glob", [OP_PLOAD]="pload", [OP_PSTORE]="pstore", [OP_HALT]="halt"
};

static void disasm(CybProgram *p) {
    printf("; CYAN bytecode: %u functions, %u consts, %u globals, entry=%u\n",
           p->nfunc, p->nconst, p->nglob, p->entry);
    printf("; CYAN v%d  consts=%u funcs=%u globals=%u entry=%u\n", CYB_VERSION, p->nconst, p->nfunc, p->nglob, p->entry);
    for (uint32_t i = 0; i < p->nconst; i++) printf("; const[%u] = \"%s\"\n", i, p->consts[i]);
    for (uint32_t f = 0; f < p->nfunc; f++) {
        CybFunc *fn = &p->funcs[f];
        printf("\n.func %s locals=%u params=%u\n", fn->name, fn->nlocals, fn->nparams);
        uint32_t pc = 0;
        while (pc < fn->code_len) {
            uint32_t at = pc;
            uint8_t op = fn->code[pc++];
            const char *nm = (op < 0x60 && opnames[op]) ? opnames[op] : "???";
            printf("  %4u: %-8s", at, nm);
            if (op == OP_PUSH || op == OP_JMP || op == OP_JZ || op == OP_JNZ) {
                if (pc + 4 <= fn->code_len) { printf(" %d", rd_i32(fn->code + pc)); pc += 4; }
            } else if (op == OP_PUSHS || op == OP_GLOAD || op == OP_GSTORE || op == OP_CALL || op == OP_CALLN) {
                if (pc + 4 <= fn->code_len) { printf(" %u", rd_u32(fn->code + pc)); pc += 4; }
            } else if (op == OP_LOAD || op == OP_STORE) {
                if (pc + 2 <= fn->code_len) { printf(" %u", rd_u16(fn->code + pc)); pc += 2; }
            }
            printf("\n");
        }
    }
}

/* Interpreter fallback used by the JIT for functions it cannot compile (and for
 * non-x86_64 builds). The old "fork /usr/bin/aot and exec the cached ELF" flow is
 * gone: x86_64 programs are translated to machine code in-process by jit_x64.c.
 * Disable the JIT with CYAN_JIT=0. */
static int64_t interp_call(uint32_t fidx, const int64_t *args) {
    return vm_call(fidx, args);
}

int main(int argc, char **argv) {
    int argi = 1;
    int dis = 0;
    if (argc >= 2 && strcmp(argv[1], "--dis") == 0) { dis = 1; argi = 2; }
    else if (argc >= 2 && strcmp(argv[1], "run") == 0) argi = 2;
    else if (argc >= 2 && (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0)) {
        printf("cyanvm %s\n", CYAN_VERSION);
        return 0;
    }
    else if (argc >= 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("usage: cyanvm [run] <program.cyb> [args...]\n"
               "       cyanvm --dis <program.cyb>\n"
               "       cyanvm --version\n"
               "env:   CYAN_JIT=0 to force the interpreter, CYAN_JIT_DUMP=1 to dump jit code\n");
        return 0;
    }
    if (argi >= argc) {
        fprintf(stderr, "usage: cyanvm [run] <program.cyb> [args...]\n");
        return 2;
    }
    if (cyb_load(argv[argi], &g_prog) < 0) return 1;
    if (dis) { disasm(&g_prog); return 0; }
    g_globals = (int64_t *)calloc(g_prog.nglob ? g_prog.nglob : 1, sizeof(int64_t));
    /* constant-pool strings become managed mutable string handles */
    for (uint32_t i = 0; i < g_prog.nconst; i++)
        g_prog.consts[i] = (char *)(intptr_t)rt_str_from_literal(g_prog.consts[i]);
    cyanrt_init(argc - argi - 1, argv + argi + 1);
    cyanrt_gc_set_stack(&argi);
    cyanrt_gc_set_globals(g_globals, g_prog.nglob);
    cyanrt_gc_add_root(g_prog.consts, g_prog.nconst);
    jit_set_interp(interp_call);
    int64_t r = 0;
    if (!jit_run(&g_prog, g_globals, g_prog.entry, &r)) r = vm_call(g_prog.entry, NULL);
    fflush(stdout);
    return (int)(r & 0xff);
}
