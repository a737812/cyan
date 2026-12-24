/* cyanas — Cyan bytecode assembler: .cya -> .cyb
 *
 * Syntax:
 *   .globals <n>
 *   .func <name> <nlocals> <nparams>
 *     push 42
 *     pushs "hello"
 *   loop:
 *     load 0
 *     calln 1
 *     jnz loop
 *     ret
 *   .end
 */
#include "cyan.h"
#include "cyanrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef struct {
    int opcode;      /* -1 = label */
    int optype;      /* 0 none, 1 i32, 2 u16, 3 u32, 4 label32, 5 str32 */
    int32_t ival;
    uint16_t u16;
    uint32_t u32;
    char label[64];
    int line;
    int off;         /* byte offset in function code */
} Ins;

typedef struct {
    char name[64];
    int nlocals, nparams;
    Ins *ins; int nins, cap;
    unsigned char *code; int len;
} AFunc;

static AFunc funcs[256]; static int nfunc;
static char *consts[2048]; static int nconst;
static int nglobals = 0;

static const struct { const char *name; int op; int type; } ops[] = {
    {"nop", OP_NOP, 0}, {"push", OP_PUSH, 1}, {"pushs", OP_PUSHS, 5}, {"load", OP_LOAD, 2},
    {"store", OP_STORE, 2}, {"gload", OP_GLOAD, 3}, {"gstore", OP_GSTORE, 3}, {"pop", OP_POP, 0},
    {"dup", OP_DUP, 0}, {"add", OP_ADD, 0}, {"sub", OP_SUB, 0}, {"mul", OP_MUL, 0},
    {"div", OP_DIV, 0}, {"mod", OP_MOD, 0}, {"neg", OP_NEG, 0}, {"band", OP_BAND, 0},
    {"bor", OP_BOR, 0}, {"bnot", OP_BNOT, 0}, {"bxor", OP_BXOR, 0}, {"shl", OP_SHL, 0}, {"shr", OP_SHR, 0}, {"eq", OP_EQ, 0}, {"ne", OP_NE, 0},
    {"lt", OP_LT, 0}, {"le", OP_LE, 0}, {"gt", OP_GT, 0}, {"ge", OP_GE, 0},
    {"lnot", OP_LNOT, 0}, {"jmp", OP_JMP, 4}, {"jz", OP_JZ, 4}, {"jnz", OP_JNZ, 4},
    {"call", OP_CALL, 3}, {"calln", OP_CALLN, 3}, {"calli", OP_CALLI, 3}, {"ret", OP_RET, 0}, {"newarr", OP_NEWARR, 0},
    {"aload", OP_ALOAD, 0}, {"astore", OP_ASTORE, 0}, {"alen", OP_ALEN, 0}, {"halt", OP_HALT, 0},
    {NULL, 0, 0}
};

static int const_idx(const char *s) {
    for (int i = 0; i < nconst; i++) if (strcmp(consts[i], s) == 0) return i;
    if (nconst >= 2048) { fprintf(stderr, "cyanas: too many constants\n"); exit(1); }
    consts[nconst] = strdup(s);
    return nconst++;
}
static void serr(int line, const char *msg) { fprintf(stderr, "cyanas: line %d: %s\n", line, msg); exit(1); }

static unsigned char *W; static int wp;
static void wb(int b) { W[wp++] = (unsigned char)b; }
static void w32(uint32_t v) { wb(v & 0xff); wb((v >> 8) & 0xff); wb((v >> 16) & 0xff); wb((v >> 24) & 0xff); }
static void w16(uint16_t v) { wb(v & 0xff); wb((v >> 8) & 0xff); }
static int insize(const Ins *in) {
    if (in->opcode < 0) return 0;
    if (in->optype == 1 || in->optype == 3 || in->optype == 4 || in->optype == 5) return 5;
    if (in->optype == 2) return 3;
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: cyanas <in.cya> -o <out.cyb>\n"); return 2; }
    const char *in = argv[1], *ou = NULL;
    for (int i = 2; i < argc; i++) if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) ou = argv[++i];
    if (!ou) { fprintf(stderr, "usage: cyanas <in.cya> -o <out.cyb>\n"); return 2; }
    FILE *f = fopen(in, "r");
    if (!f) { fprintf(stderr, "cyanas: cannot open %s\n", in); return 1; }

    char line[1024];
    int ln = 0, cur = -1;
    while (fgets(line, sizeof(line), f)) {
        ln++;
        char *semi = strchr(line, ';');
        if (semi) *semi = 0;
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) continue;
        char *e = p + strlen(p);
        while (e > p && isspace((unsigned char)e[-1])) *--e = 0;
        if (strncmp(p, ".globals", 8) == 0) { nglobals = atoi(p + 8); continue; }
        if (strncmp(p, ".func", 5) == 0) {
            char nm[64]; int nl = 0, np = 0;
            if (cur >= 0) serr(ln, "nested .func");
            if (nfunc >= 256) serr(ln, "too many functions");
            if (sscanf(p + 5, "%63s %d %d", nm, &nl, &np) < 1) serr(ln, "bad .func");
            cur = nfunc++;
            memset(&funcs[cur], 0, sizeof(AFunc));
            snprintf(funcs[cur].name, sizeof(funcs[cur].name), "%.63s", nm);
            funcs[cur].nlocals = nl; funcs[cur].nparams = np;
            continue;
        }
        if (strcmp(p, ".end") == 0) {
            if (cur < 0) serr(ln, "'.end' without .func");
            cur = -1;
            continue;
        }
        if (cur < 0) serr(ln, "instruction outside .func");
        Ins in2; memset(&in2, 0, sizeof(in2)); in2.line = ln;
        char *colon = strchr(p, ':');
        if (colon && colon == p + strlen(p) - 1) {
            in2.opcode = -1;
            *colon = 0;
            snprintf(in2.label, sizeof(in2.label), "%.63s", p);
        } else {
            char mn[32], arg[256]; arg[0] = 0;
            if (sscanf(p, "%31s %255[^\n]", mn, arg) < 1) serr(ln, "empty instruction");
            int found = -1;
            for (int i = 0; ops[i].name; i++) if (strcmp(ops[i].name, mn) == 0) { found = i; break; }
            if (found < 0) serr(ln, "unknown instruction");
            in2.opcode = ops[found].op; in2.optype = ops[found].type;
            char *a = arg;
            while (*a && isspace((unsigned char)*a)) a++;
            if (in2.optype == 1 || in2.optype == 3 || in2.optype == 2) {
                if (!*a) serr(ln, "missing operand");
                long v = strtol(a, NULL, 0);
                if (in2.optype == 1) in2.ival = (int32_t)v;
                else if (in2.optype == 2) in2.u16 = (uint16_t)v;
                else in2.u32 = (uint32_t)v;
            } else if (in2.optype == 4) {
                if (!*a) serr(ln, "missing label");
                if (*a == '-' || isdigit((unsigned char)*a)) { in2.optype = 1; in2.ival = (int32_t)strtol(a, NULL, 0); }
                else snprintf(in2.label, sizeof(in2.label), "%.63s", a);
            } else if (in2.optype == 5) {
                if (*a == '"') {
                    char str[256]; int sl = 0;
                    a++;
                    while (*a && *a != '"' && sl < 255) {
                        if (*a == '\\' && a[1]) {
                            a++;
                            if (*a == 'n') str[sl++] = '\n';
                            else if (*a == 't') str[sl++] = '\t';
                            else str[sl++] = *a;
                        } else str[sl++] = *a;
                        a++;
                    }
                    str[sl] = 0;
                    in2.u32 = (uint32_t)const_idx(str);
                } else {
                    in2.u32 = (uint32_t)strtoul(a, NULL, 0);
                }
            }
        }
        AFunc *fn = &funcs[cur];
        if (fn->nins >= fn->cap) { fn->cap = fn->cap ? fn->cap * 2 : 128; fn->ins = (Ins *)realloc(fn->ins, sizeof(Ins) * (size_t)fn->cap); }
        fn->ins[fn->nins++] = in2;
    }
    fclose(f);
    if (cur >= 0) serr(ln, "missing .end");
    if (nfunc == 0) { fprintf(stderr, "cyanas: no functions\n"); return 1; }

    for (int fi = 0; fi < nfunc; fi++) {
        AFunc *fn = &funcs[fi];
        int off = 0;
        for (int i = 0; i < fn->nins; i++) { fn->ins[i].off = off; off += insize(&fn->ins[i]); }
        fn->len = off;
        fn->code = (unsigned char *)malloc((size_t)(off ? off : 1));
        W = fn->code; wp = 0;
        for (int i = 0; i < fn->nins; i++) {
            Ins *q = &fn->ins[i];
            if (q->opcode < 0) continue;
            wb(q->opcode);
            if (q->optype == 1) w32((uint32_t)q->ival);
            else if (q->optype == 2) w16(q->u16);
            else if (q->optype == 3 || q->optype == 5) w32(q->u32);
            else if (q->optype == 4) {
                int target = -1;
                for (int k = 0; k < fn->nins; k++)
                    if (fn->ins[k].opcode < 0 && strcmp(fn->ins[k].label, q->label) == 0) { target = fn->ins[k].off; break; }
                if (target < 0) serr(q->line, "undefined label");
                w32((uint32_t)(target - (wp + 4)));
            }
        }
    }
    int entry = 0;
    for (int i = 0; i < nfunc; i++) if (strcmp(funcs[i].name, "main") == 0) entry = i;

    FILE *o = fopen(ou, "wb");
    if (!o) { fprintf(stderr, "cyanas: cannot write %s\n", ou); return 1; }
    fwrite("CYAN", 1, 4, o);
    unsigned char h[20];
    h[0] = CYB_VERSION & 0xff; h[1] = 0; h[2] = 0; h[3] = 0;
    uint32_t v;
    v = (uint32_t)nconst; memcpy(h + 4, &v, 4);
    v = (uint32_t)nfunc; memcpy(h + 8, &v, 4);
    v = (uint32_t)nglobals; memcpy(h + 12, &v, 4);
    v = (uint32_t)entry; memcpy(h + 16, &v, 4);
    fwrite(h, 1, 20, o);
    for (int i = 0; i < nconst; i++) {
        uint32_t n = (uint32_t)strlen(consts[i]);
        fwrite(&n, 4, 1, o);
        fwrite(consts[i], 1, n, o);
    }
    for (int i = 0; i < nfunc; i++) {
        uint32_t n = (uint32_t)strlen(funcs[i].name);
        uint16_t nl = (uint16_t)funcs[i].nlocals, np = (uint16_t)funcs[i].nparams;
        uint32_t cl = (uint32_t)funcs[i].len;
        fwrite(&n, 4, 1, o);
        fwrite(funcs[i].name, 1, n, o);
        fwrite(&nl, 2, 1, o);
        fwrite(&np, 2, 1, o);
        fwrite(&cl, 4, 1, o);
        fwrite(funcs[i].code, 1, cl, o);
        uint32_t nln = 0;                       /* no source line table from the assembler */
        fwrite(&nln, 4, 1, o);
    }
    fclose(o);
    return 0;
}
