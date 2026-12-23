/* CYAN bytecode loader */
#include "cyan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *b) { return (uint16_t)(b[0] | (b[1] << 8)); }
static uint32_t rd32(const uint8_t *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

typedef struct { const uint8_t *p; size_t n, off; } Rd;
static int rd_bytes(Rd *r, void *out, size_t n) {
    if (r->off + n > r->n) return -1;
    memcpy(out, r->p + r->off, n);
    r->off += n;
    return 0;
}
static char *rd_str(Rd *r) {
    uint8_t lb[4];
    if (rd_bytes(r, lb, 4) < 0) return NULL;
    uint32_t len = rd32(lb);
    if (len > 1024 * 1024 || r->off + len > r->n) return NULL;
    char *s = (char *)malloc(len + 1);
    if (!s) return NULL;
    memcpy(s, r->p + r->off, len);
    s[len] = 0;
    r->off += len;
    return s;
}

int cyb_load(const char *path, CybProgram *p) {
    memset(p, 0, sizeof(*p));
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "abc: cannot open %s\n", path); return -1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 24) { fprintf(stderr, "abc: file too small\n"); fclose(f); return -1; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "abc: read error\n");
        free(buf); fclose(f); return -1;
    }
    fclose(f);
    Rd r = { buf, (size_t)sz, 0 };
    uint8_t hdr[24];
    if (rd_bytes(&r, hdr, 24) < 0) { free(buf); return -1; }
    if (memcmp(hdr, CYB_MAGIC, 4) != 0) { fprintf(stderr, "abc: bad magic\n"); free(buf); return -1; }
    uint16_t ver = rd16(hdr + 4);
    if (ver != CYB_VERSION) { fprintf(stderr, "abc: unsupported version %u\n", ver); free(buf); return -1; }
    p->nconst = rd32(hdr + 8);
    p->nfunc = rd32(hdr + 12);
    p->nglob = rd32(hdr + 16);
    p->entry = rd32(hdr + 20);
    if (p->nconst > 100000 || p->nfunc > 100000 || p->nglob > 1000000) {
        fprintf(stderr, "abc: header counts out of range\n");
        free(buf); return -1;
    }
    p->consts = (char **)calloc(p->nconst ? p->nconst : 1, sizeof(char *));
    for (uint32_t i = 0; i < p->nconst; i++) {
        p->consts[i] = rd_str(&r);
        if (!p->consts[i]) { fprintf(stderr, "abc: bad const pool at %u\n", i); free(buf); return -1; }
    }
    p->funcs = (CybFunc *)calloc(p->nfunc ? p->nfunc : 1, sizeof(CybFunc));
    for (uint32_t i = 0; i < p->nfunc; i++) {
        CybFunc *fn = &p->funcs[i];
        fn->name = rd_str(&r);
        if (!fn->name) { fprintf(stderr, "abc: bad function %u\n", i); free(buf); return -1; }
        uint8_t fh[8];
        if (rd_bytes(&r, fh, 8) < 0) { fprintf(stderr, "abc: truncated function header\n"); free(buf); return -1; }
        fn->nlocals = rd16(fh);
        fn->nparams = rd16(fh + 2);
        fn->code_len = rd32(fh + 4);
        if (fn->code_len > 16 * 1024 * 1024 || r.off + fn->code_len > r.n) {
            fprintf(stderr, "abc: bad code length in %s\n", fn->name);
            free(buf); return -1;
        }
        fn->code = (uint8_t *)malloc(fn->code_len ? fn->code_len : 1);
        memcpy(fn->code, r.p + r.off, fn->code_len);
        r.off += fn->code_len;
        uint8_t lb[4];
        if (rd_bytes(&r, lb, 4) < 0) { fprintf(stderr, "abc: truncated line table in %s\n", fn->name); free(buf); return -1; }
        fn->nlines = rd32(lb);
        if (fn->nlines > fn->code_len + 1) { fprintf(stderr, "abc: bad line table in %s\n", fn->name); free(buf); return -1; }
        if (fn->nlines) {
            fn->line_pc = (uint32_t *)malloc((size_t)fn->nlines * 4);
            fn->line_ln = (uint32_t *)malloc((size_t)fn->nlines * 4);
            if (!fn->line_pc || !fn->line_ln) { fprintf(stderr, "abc: out of memory\n"); free(buf); return -1; }
            for (uint32_t k = 0; k < fn->nlines; k++) {
                uint8_t e[8];
                if (rd_bytes(&r, e, 8) < 0) { fprintf(stderr, "abc: truncated line table in %s\n", fn->name); free(buf); return -1; }
                fn->line_pc[k] = rd32(e); fn->line_ln[k] = rd32(e + 4);
            }
        }
    }
    free(buf);
    if (p->entry >= p->nfunc) {
        fprintf(stderr, "abc: entry %u out of range (nfunc=%u)\n", p->entry, p->nfunc);
        return -1;
    }
    return 0;
}

void cyb_free(CybProgram *p) {
    for (uint32_t i = 0; i < p->nconst; i++) free(p->consts[i]);
    free(p->consts);
    for (uint32_t i = 0; i < p->nfunc; i++) { free(p->funcs[i].name); free(p->funcs[i].code); free(p->funcs[i].line_pc); free(p->funcs[i].line_ln); }
    free(p->funcs);
    memset(p, 0, sizeof(*p));
}
