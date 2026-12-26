/* cyanc — the Cyan compiler: .cy source -> .cyb bytecode
 * See docs/language.md for the language reference. */
#include "cyan.h"
#include "cyanrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>

/* ---------------- tokens ---------------- */
enum { TK_EOF, TK_IDENT, TK_NUM, TK_STR, TK_PUNCT, TK_KW };
typedef struct { int kind; char text[256]; long long val; int line; int is_float; } Tok;
static Tok *toks; static int ntok, tpos;

static const char *keywords[] = { "int", "string", "void", "if", "else", "while", "for",
    "return", "break", "continue", "goto", "do", "switch", "case", "default", "tuple",
    "typedef", "inline", "char", "long", "short", "unsigned", "signed", "union",
    "bool", "const", "strings", "true", "false", "struct", "double", "list", "map", "try", "catch", "namespace", "enum", "static", NULL };

static const char *g_srcname = "<input>";
typedef struct { const char *file; int lineno; } LineMap;
static LineMap *g_map = NULL;
static int g_nlines = 0, g_mapcap = 0;

static void die(int line, const char *fmt, ...) {
    const char *fn = g_srcname;
    int ln = line;
    if (line >= 1 && line <= g_nlines && g_map[line].file) {
        fn = g_map[line].file;
        ln = g_map[line].lineno;
    }
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "cyanc: %s:%d: error: ", fn, ln);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static void add_tok(int kind, const char *s, int len, long long val, int line) {
    if (ntok % 1024 == 0) toks = (Tok *)realloc(toks, sizeof(Tok) * (size_t)(ntok + 1024));
    Tok *t = &toks[ntok++];
    t->kind = kind;
    if (len > 255) len = 255;
    memcpy(t->text, s, (size_t)len); t->text[len] = 0;
    t->val = val; t->line = line; t->is_float = 0;
}

/* ---------------- preprocessor ---------------- */
typedef struct { char *s; size_t len, cap; } StrBuf;
static void sb_add(StrBuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 1024;
        while (nc < b->len + n + 1) nc *= 2;
        b->s = (char *)realloc(b->s, nc);
        b->cap = nc;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}
static void sb_adds(StrBuf *b, const char *s) { sb_add(b, s, strlen(s)); }

typedef struct { char name[64]; char val[512]; } Macro;
static Macro g_macros[256];
static int g_nmacros = 0;

static const char *g_filepool[128];
static int g_nfilepool = 0;
static const char *intern_file(const char *path) {
    for (int i = 0; i < g_nfilepool; i++) if (strcmp(g_filepool[i], path) == 0) return g_filepool[i];
    if (g_nfilepool >= 128) return "<file>";
    g_filepool[g_nfilepool] = strdup(path);
    return g_filepool[g_nfilepool++];
}
static void map_line(const char *file, int lineno) {
    int idx = g_nlines + 1;
    if (idx >= g_mapcap) {
        g_mapcap = g_mapcap ? g_mapcap * 2 : 1024;
        g_map = (LineMap *)realloc(g_map, sizeof(LineMap) * (size_t)g_mapcap);
    }
    g_map[idx].file = intern_file(file);
    g_map[idx].lineno = lineno;
    g_nlines = idx;
}
static void emit_pp_line(StrBuf *b, const char *file, int lineno, const char *text) {
    sb_adds(b, text);
    sb_add(b, "\n", 1);
    map_line(file, lineno);
}

static int macro_find(const char *name) {
    for (int i = 0; i < g_nmacros; i++) if (strcmp(g_macros[i].name, name) == 0) return i;
    return -1;
}
static void macro_set(const char *name, const char *val) {
    int i = macro_find(name);
    if (i < 0) {
        if (g_nmacros >= 256) { fprintf(stderr, "cyanc: error: too many macros (max 256)\n"); exit(1); }
        i = g_nmacros++;
    }
    snprintf(g_macros[i].name, sizeof(g_macros[i].name), "%s", name);
    snprintf(g_macros[i].val, sizeof(g_macros[i].val), "%s", val);
}
static void macro_del(const char *name) {
    int i = macro_find(name);
    if (i < 0) return;
    g_macros[i] = g_macros[--g_nmacros];
}

static char *expand_macros_once(const char *line, int *changed) {
    StrBuf o = {0};
    const char *p = line;
    while (*p) {
        if (*p == '"' || *p == '\'') {
            char q = *p;
            sb_add(&o, p, 1); p++;
            while (*p && *p != q) {
                if (*p == '\\' && p[1]) { sb_add(&o, p, 2); p += 2; continue; }
                sb_add(&o, p, 1); p++;
            }
            if (*p == q) { sb_add(&o, p, 1); p++; }
            continue;
        }
        if (p[0] == '/' && p[1] == '/') { sb_adds(&o, p); break; }
        if (p[0] == '/' && p[1] == '*') {
            const char *e = strstr(p + 2, "*/");
            size_t n = e ? (size_t)(e - p) + 2 : strlen(p);
            sb_add(&o, p, n); p += n; continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char *s = p;
            while (isalnum((unsigned char)*p) || *p == '_') p++;
            char w[64];
            size_t n = (size_t)(p - s);
            if (n >= sizeof(w)) n = sizeof(w) - 1;
            memcpy(w, s, n); w[n] = 0;
            int mi = macro_find(w);
            if (mi >= 0) { sb_adds(&o, g_macros[mi].val); *changed = 1; }
            else sb_add(&o, s, (size_t)(p - s));
            continue;
        }
        sb_add(&o, p, 1); p++;
    }
    if (!o.s) o.s = strdup("");
    return o.s;
}
static char *expand_line(const char *line) {
    char *cur = strdup(line);
    for (int pass = 0; pass < 8; pass++) {
        int changed = 0;
        char *nx = expand_macros_once(cur, &changed);
        free(cur);
        cur = nx;
        if (!changed) break;
    }
    return cur;
}

static char *read_whole_file(const char *path, long *sz) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) n = 0;
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)n, f);
    buf[rd] = 0;
    fclose(f);
    if (sz) *sz = (long)rd;
    return buf;
}

static const char *g_incdirs[16];
static int g_nincdirs = 0;
static char *g_incseen[256];
static int g_nincseen = 0;
static int pp_readable(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}
static int pp_seen(const char *p) {
    for (int i = 0; i < g_nincseen; i++) if (strcmp(g_incseen[i], p) == 0) return 1;
    return 0;
}

static char *preprocess_file(const char *path, int depth) {
    if (depth > 16) {
        fprintf(stderr, "cyanc: error: #include nested too deeply (max 16) while opening '%s'\n", path);
        exit(1);
    }
    long sz = 0;
    char *src = read_whole_file(path, &sz);
    if (!src) {
        fprintf(stderr, "cyanc: error: cannot open '%s'\n", path);
        exit(1);
    }
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", path);
    char *sl = strrchr(dir, '/');
    if (sl) { if (sl == dir) sl[1] = 0; else *sl = 0; }
    else dir[0] = 0;
    StrBuf b = {0};
    int lineno = 0;
    int cond[32], ncond = 0;      /* #ifdef/#ifndef stack: 0 active, 1 try-else, 2 done */
    char *p = src;
    while (*p) {
        char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        if (ll > 8191) {
            fprintf(stderr, "cyanc: %s:%d: error: source line too long (max 8191 bytes)\n", path, lineno + 1);
            exit(1);
        }
        char line[8192];
        memcpy(line, p, ll); line[ll] = 0;
        if (nl) p = nl + 1; else p += ll;
        lineno++;
        char *q = line;
        while (*q == ' ' || *q == '\t' || *q == '\r') q++;
        int skipping = (ncond > 0 && cond[ncond - 1] != 0);
        if (*q != '#') {
            if (skipping) { emit_pp_line(&b, path, lineno, ""); continue; }
            char *ex = expand_line(line);
            emit_pp_line(&b, path, lineno, ex);
            free(ex);
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t') q++;
        if ((strncmp(q, "ifdef", 5) == 0 || strncmp(q, "ifndef", 6) == 0) &&
            (q[strncmp(q, "ifdef", 5) == 0 ? 5 : 6] == ' ' || q[strncmp(q, "ifdef", 5) == 0 ? 5 : 6] == '\t')) {
            int isndef = q[2] == 'n';
            q += isndef ? 6 : 5;
            while (*q == ' ' || *q == '\t') q++;
            char nm[64];
            size_t n = strcspn(q, " \t\r");
            if (n >= sizeof(nm)) n = sizeof(nm) - 1;
            memcpy(nm, q, n); nm[n] = 0;
            if (!nm[0]) { fprintf(stderr, "cyanc: %s:%d: error: #ifdef needs a macro name\n", path, lineno); exit(1); }
            if (ncond >= 32) { fprintf(stderr, "cyanc: %s:%d: error: #ifdef nested too deeply\n", path, lineno); exit(1); }
            int parent_active = (ncond == 0 || cond[ncond - 1] == 0);
            int isdef = macro_find(nm) >= 0;
            int act = parent_active && (isndef ? !isdef : isdef);
            cond[ncond++] = act ? 0 : (parent_active ? 1 : 2);
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (strncmp(q, "else", 4) == 0 && (q[4] == 0 || q[4] == ' ' || q[4] == '\t' || q[4] == '\r')) {
            if (ncond == 0) { fprintf(stderr, "cyanc: %s:%d: error: #else without #ifdef\n", path, lineno); exit(1); }
            if (cond[ncond - 1] == 1) cond[ncond - 1] = 0;
            else if (cond[ncond - 1] == 0) cond[ncond - 1] = 2;
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (strncmp(q, "endif", 5) == 0 && (q[5] == 0 || q[5] == ' ' || q[5] == '\t' || q[5] == '\r')) {
            if (ncond == 0) { fprintf(stderr, "cyanc: %s:%d: error: #endif without #ifdef\n", path, lineno); exit(1); }
            ncond--;
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (skipping) { emit_pp_line(&b, path, lineno, ""); continue; }
        if (strncmp(q, "include", 7) == 0 && (q[7] == ' ' || q[7] == '\t' || q[7] == '"' || q[7] == '<')) {
            q += 7;
            while (*q == ' ' || *q == '\t') q++;
            char close = 0;
            if (*q == '"') close = '"';
            else if (*q == '<') close = '>';
            if (!close) { fprintf(stderr, "cyanc: %s:%d: error: expected \"file\" after #include\n", path, lineno); exit(1); }
            q++;
            char *e = strchr(q, close);
            if (!e) { fprintf(stderr, "cyanc: %s:%d: error: unterminated #include\n", path, lineno); exit(1); }
            *e = 0;
            char full[1024];
            full[0] = 0;
            if (q[0] == '/') snprintf(full, sizeof(full), "%s", q);
            else {
                if (dir[0]) snprintf(full, sizeof(full), "%s/%s", dir, q);
                else snprintf(full, sizeof(full), "%s", q);
                if (!pp_readable(full)) {
                    for (int id_i = 0; id_i < g_nincdirs; id_i++) {
                        char cand[1024];
                        snprintf(cand, sizeof(cand), "%s/%s", g_incdirs[id_i], q);
                        if (pp_readable(cand)) { snprintf(full, sizeof(full), "%s", cand); break; }
                    }
                }
            }
            emit_pp_line(&b, path, lineno, "");
            /* include-once: the same resolved file is expanded only the first time */
            if (pp_seen(full)) continue;
            if (g_nincseen < 256) g_incseen[g_nincseen++] = strdup(full);
            char *sub = preprocess_file(full, depth + 1);
            sb_adds(&b, sub);
            free(sub);
            continue;
        }
        if (strncmp(q, "define", 6) == 0 && (q[6] == ' ' || q[6] == '\t')) {
            q += 6;
            while (*q == ' ' || *q == '\t') q++;
            char *name = q;
            while (*q && *q != ' ' && *q != '\t' && *q != '\r') q++;
            char saved = *q;
            *q = 0;
            if (!*name) { fprintf(stderr, "cyanc: %s:%d: error: #define needs a name\n", path, lineno); exit(1); }
            char nm[64];
            snprintf(nm, sizeof(nm), "%.63s", name);
            *q = saved;
            while (*q == ' ' || *q == '\t') q++;
            char *val = q;
            char *end = val + strlen(val);
            while (end > val && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) *--end = 0;
            macro_set(nm, val);
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (strncmp(q, "undef", 5) == 0 && (q[5] == ' ' || q[5] == '\t')) {
            q += 5;
            while (*q == ' ' || *q == '\t') q++;
            char *e = q;
            while (*e && *e != ' ' && *e != '\t' && *e != '\r') e++;
            *e = 0;
            macro_del(q);
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (strncmp(q, "pragma", 6) == 0 && (q[6] == ' ' || q[6] == '\t' || q[6] == 0)) {
            emit_pp_line(&b, path, lineno, "");
            continue;
        }
        if (strncmp(q, "error", 5) == 0) {
            q += 5;
            while (*q == ' ' || *q == '\t') q++;
            fprintf(stderr, "cyanc: %s:%d: error: #error %s\n", path, lineno, q);
            exit(1);
        }
        {
            char dw[32];
            size_t n = strcspn(q, " \t\r");
            if (n >= sizeof(dw)) n = sizeof(dw) - 1;
            memcpy(dw, q, n); dw[n] = 0;
            fprintf(stderr, "cyanc: %s:%d: error: unknown preprocessor directive '#%s'\n", path, lineno, dw);
            exit(1);
        }
    }
    if (ncond != 0) { fprintf(stderr, "cyanc: %s: error: unterminated #ifdef/#ifndef\n", path); exit(1); }
    free(src);
    if (!b.s) b.s = strdup("");
    return b.s;
}

static void tokenize(const char *src) {
    int i = 0, line = 1;
    while (src[i]) {
        char c = src[i];
        if (c == '\n') { line++; i++; continue; }
        if (isspace((unsigned char)c)) { i++; continue; }
        if (c == '/' && src[i + 1] == '/') { while (src[i] && src[i] != '\n') i++; continue; }
        if (c == '/' && src[i + 1] == '*') {
            i += 2;
            while (src[i] && !(src[i] == '*' && src[i + 1] == '/')) { if (src[i] == '\n') line++; i++; }
            if (src[i]) i += 2;
            continue;
        }
        if (isalpha((unsigned char)c) || c == '_') {
            int s = i, len, kw = 0;
            while (isalnum((unsigned char)src[i]) || src[i] == '_') i++;
            len = i - s;
            for (int k = 0; keywords[k]; k++)
                if ((int)strlen(keywords[k]) == len && strncmp(src + s, keywords[k], (size_t)len) == 0) kw = 1;
            add_tok(kw ? TK_KW : TK_IDENT, src + s, len, 0, line);
            continue;
        }
        if (isdigit((unsigned char)c)) {
            int s = i; unsigned long long v = 0;
            if (c == '0' && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                int nd = 0;
                while (isxdigit((unsigned char)src[i])) {
                    if (nd >= 16) die(line, "hex literal too large (max 64 bits)");
                    char h = src[i];
                    int d = (h >= '0' && h <= '9') ? h - '0' : ((h | 32) - 'a' + 10);
                    v = v * 16 + (unsigned long long)d; i++; nd++;
                }
                if (nd == 0) die(line, "empty hex literal");
            } else {
                while (isdigit((unsigned char)src[i])) {
                    unsigned d = (unsigned)(src[i] - '0');
                    if (v > (9223372036854775807ULL - d) / 10ULL)
                        die(line, "integer literal out of range (max 9223372036854775807)");
                    v = v * 10 + d; i++;
                }
                int isfl = 0;
                if (src[i] == '.' && isdigit((unsigned char)src[i + 1])) {
                    isfl = 1; i++;
                    while (isdigit((unsigned char)src[i])) i++;
                }
                if (src[i] == 'e' || src[i] == 'E') {
                    int j = i + 1;
                    if (src[j] == '+' || src[j] == '-') j++;
                    if (isdigit((unsigned char)src[j])) {
                        isfl = 1; i = j;
                        while (isdigit((unsigned char)src[i])) i++;
                    } else if (isfl) {
                        die(line, "malformed floating-point exponent");
                    }
                }
                if (isfl) {
                    char fb[128];
                    int fl = i - s;
                    if (fl >= (int)sizeof(fb)) die(line, "floating-point literal too long");
                    memcpy(fb, src + s, (size_t)fl); fb[fl] = 0;
                    double dv = strtod(fb, NULL);
                    int64_t bits;
                    memcpy(&bits, &dv, 8);
                    add_tok(TK_NUM, src + s, fl, (long long)bits, line);
                    toks[ntok - 1].is_float = 1;
                    continue;
                }
            }
            add_tok(TK_NUM, src + s, i - s, (long long)v, line);
            continue;
        }
        if (c == '\'') {
            int ln = line; long long v = 0; i++;
            if (src[i] == '\0') die(ln, "unterminated character literal");
            if (src[i] == '\\' && src[i + 1]) {
                char e = src[i + 1]; i += 2;
                if (e == 'n') v = '\n';
                else if (e == 't') v = '\t';
                else if (e == 'r') v = '\r';
                else if (e == '0') v = 0;
                else if (e == '\\') v = '\\';
                else if (e == '\'') v = '\'';
                else if (e == '"') v = '"';
                else if (e == 'x' && isxdigit((unsigned char)src[i]) && isxdigit((unsigned char)src[i + 1])) {
                    int hv = 0;
                    for (int hk = 0; hk < 2; hk++) {
                        char h = src[i++];
                        hv = hv * 16 + ((h >= '0' && h <= '9') ? h - '0' : ((h | 32) - 'a' + 10));
                    }
                    v = hv;
                } else v = (unsigned char)e;
            } else { v = (unsigned char)src[i]; i++; }
            if (src[i] != '\'') die(ln, "unterminated character literal");
            i++;
            add_tok(TK_NUM, "", 0, v, ln);
            continue;
        }
        if (c == '"') {
            char buf[256]; int n = 0, ln = line;
            i++;
            while (src[i] && src[i] != '"') {
                char ch = src[i++];
                if (ch == '\\' && src[i]) {
                    char e = src[i++];
                    if (e == 'n') ch = '\n';
                    else if (e == 't') ch = '\t';
                    else if (e == 'r') ch = '\r';
                    else if (e == '\\') ch = '\\';
                    else if (e == '"') ch = '"';
                    else if (e == '\'') ch = '\'';
                    else if (e == 'x') {
                        if (!isxdigit((unsigned char)src[i]) || !isxdigit((unsigned char)src[i + 1]))
                            die(ln, "invalid \\x escape in string literal (expected two hex digits)");
                        int hv = 0;
                        for (int hk = 0; hk < 2; hk++) {
                            char h = src[i++];
                            hv = hv * 16 + ((h >= '0' && h <= '9') ? h - '0' : ((h | 32) - 'a' + 10));
                        }
                        ch = (char)hv;
                    }
                    else if (e == '0') die(ln, "NUL byte in string literal is not supported (use chr(0))");
                    else die(ln, "unknown escape sequence '\\%c' in string literal", e);
                }
                if (ch == 0) die(ln, "NUL byte in string literal is not supported (use chr(0))");
                if (n >= 255) die(ln, "string literal too long (max 255 bytes)");
                buf[n++] = ch;
            }
            if (src[i] != '"') die(ln, "unterminated string");
            i++;
            add_tok(TK_STR, buf, n, 0, ln);
            continue;
        }
        if (c == '.' && src[i + 1] == '.' && src[i + 2] == '.') {
            add_tok(TK_PUNCT, "...", 3, 0, line);
            i += 3; continue;
        }
        if ((c == '<' && src[i + 1] == '<' && src[i + 2] == '=') ||
            (c == '>' && src[i + 1] == '>' && src[i + 2] == '=')) {
            char three[4] = { c, c, '=', 0 };
            add_tok(TK_PUNCT, three, 3, 0, line);
            i += 3; continue;
        }
        if (i + 1 < (int)strlen(src) &&
            ((c == '=' && src[i + 1] == '=') || (c == '!' && src[i + 1] == '=') ||
             (c == '<' && src[i + 1] == '=') || (c == '>' && src[i + 1] == '=') ||
             (c == '<' && src[i + 1] == '<') || (c == '>' && src[i + 1] == '>') ||
             (c == '&' && src[i + 1] == '&') || (c == '|' && src[i + 1] == '|') || (c == '-' && src[i + 1] == '>') ||
             (c == '+' && src[i + 1] == '+') || (c == '-' && src[i + 1] == '-') ||
             (c == '+' && src[i + 1] == '=') || (c == '-' && src[i + 1] == '=') ||
             (c == '*' && src[i + 1] == '=') || (c == '/' && src[i + 1] == '=') ||
             (c == '%' && src[i + 1] == '=') || (c == '&' && src[i + 1] == '=') ||
             (c == '|' && src[i + 1] == '=') || (c == '^' && src[i + 1] == '=') ||
             (c == ':' && src[i + 1] == ':'))) {
            char two[3] = { c, src[i + 1], 0 };
            add_tok(TK_PUNCT, two, 2, 0, line);
            i += 2; continue;
        }
        if(c&&strchr("+-*/%(){}[];,.<>=!&|^~?:",c)){
            char one[2] = { c, 0 };
            add_tok(TK_PUNCT, one, 1, 0, line);
            i++; continue;
        }
        die(line, "unexpected character '%c'", c);
    }
    add_tok(TK_EOF, "", 0, 0, line);
}

static Tok *cur(void) { return &toks[tpos]; }
static Tok *peek(int k) { return &toks[tpos + k < ntok ? tpos + k : ntok - 1]; }
static int is_p(const char *s) { return cur()->kind == TK_PUNCT && strcmp(cur()->text, s) == 0; }
static int is_kw(const char *s) { return cur()->kind == TK_KW && strcmp(cur()->text, s) == 0; }
static void next(void) { if (tpos < ntok - 1) tpos++; }
static void expect(const char *s) {
    if (strcmp(cur()->text, s) != 0) die(cur()->line, "expected '%s' but got '%s'", s, cur()->text);
    next();
}

/* ---------------- types & symbols ---------------- */
enum { TY_INT = 1, TY_STR = 2, TY_VOID = 3, TY_SARR = 4, TY_FLOAT = 5, TY_LIST = 6, TY_FARR = 7, TY_FNPTR = 8, TY_MAP = 9, TY_TUPLE = 10 }; /* TY_SARR = strings, TY_FARR = doubles */
#define TY_STRUCT_BASE 100    /* struct types: TY_STRUCT_BASE + struct index */
#define TY_PTR_BASE 1000      /* pointer types: TY_PTR_BASE + pointee type */
#define TY_STRUCTARR_BASE 20000 /* arrays of struct handles: TY_STRUCTARR_BASE + struct index */
#define MAX_STRUCTS 32
#define MAX_FIELDS 32
static int is_struct_ty(int t) { return t >= TY_STRUCT_BASE && t < TY_PTR_BASE; }
static int is_ptr_ty(int t) { return t >= TY_PTR_BASE && t < TY_STRUCTARR_BASE; }
static int is_structarr_ty(int t) { return t >= TY_STRUCTARR_BASE; }
static int structarr_of(int t) { return t - TY_STRUCTARR_BASE; }
static int structarr_ty(int si) { return TY_STRUCTARR_BASE + si; }
static int ptr_base(int t) { return t - TY_PTR_BASE; }
static int ptr_to(int t) { return t + TY_PTR_BASE; }
static int struct_of(int t) { return t - TY_STRUCT_BASE; }
typedef struct {
    char name[64];
    int nfields;
    int defined;
    int is_union;
    char fname[MAX_FIELDS][32];
    int ftype[MAX_FIELDS];
    int foff[MAX_FIELDS];
} StructDef;
static StructDef g_structs[MAX_STRUCTS];
static int g_nstructs = 0;
static int g_ns_active = 0;
static char g_ns_name[64];
static void ns_prefix_def(char *name, int sz, int line) {
    if (!g_ns_active) return;
    if (strlen(name) + strlen(g_ns_name) + 2 >= (size_t)sz)
        die(line, "qualified name '%s::%s' is too long", g_ns_name, name);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%.63s::%.63s", g_ns_name, name);
    snprintf(name, (size_t)sz, "%.*s", sz - 1, tmp);
}
/* typedef aliases: name -> type id (resolved at typedef time) */
typedef struct { char name[64]; int ty; } TypeAlias;
static TypeAlias g_taliases[256];
static int g_ntaliases = 0;
static int find_type_alias(const char *nm) {
    int i;
    if (g_ns_active && !strstr(nm, "::")) {
        char q[140];
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, nm);
        for (i = 0; i < g_ntaliases; i++) if (strcmp(g_taliases[i].name, q) == 0) return g_taliases[i].ty;
    }
    for (i = 0; i < g_ntaliases; i++) if (strcmp(g_taliases[i].name, nm) == 0) return g_taliases[i].ty;
    return -1;
}
static void add_type_alias(const char *nm, int ty, int line) {
    char q[64];
    snprintf(q, sizeof(q), "%.63s", nm);
    ns_prefix_def(q, sizeof(q), line);
    if (find_type_alias(q) >= 0 && !g_ns_active) {
        for (int i = 0; i < g_ntaliases; i++) if (strcmp(g_taliases[i].name, q) == 0) { g_taliases[i].ty = ty; return; }
    }
    if (g_ntaliases >= 256) die(line, "too many typedefs");
    snprintf(g_taliases[g_ntaliases].name, 64, "%s", q);
    g_taliases[g_ntaliases].ty = ty;
    g_ntaliases++;
}
static int g_allow_incomplete = 0;
/* Prefix a top-level definition name with the current namespace. */
/* Compile-time integer constants: `const int N = 3;` and `enum` values.
 * Used for array sizes, enum values and constant global initializers. */
typedef struct { char name[64]; int64_t val; } ConstDef;
static ConstDef g_consts[512];
static int g_nconsts = 0;
static int find_const(const char *nm) {
    int i;
    if (g_ns_active && !strstr(nm, "::")) {
        char q[140];
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, nm);
        for (i = g_nconsts - 1; i >= 0; i--) if (strcmp(g_consts[i].name, q) == 0) return i;
    }
    for (i = g_nconsts - 1; i >= 0; i--) if (strcmp(g_consts[i].name, nm) == 0) return i;
    return -1;
}
static void add_const(const char *nm, int64_t v) {
    char q[64];
    snprintf(q, sizeof(q), "%.63s", nm);
    ns_prefix_def(q, sizeof(q), cur()->line);
    int i = find_const(q);
    if (i < 0) {
        if (g_nconsts >= 512) die(cur()->line, "too many constants (max 512)");
        i = g_nconsts++;
        snprintf(g_consts[i].name, sizeof(g_consts[i].name), "%s", q);
    }
    g_consts[i].val = v;
}

/* Token-level constant expression evaluator: numbers, const/enum names,
 * unary - + ~, binary * / % + - with parentheses. */
static int g_epos, g_eok;
static int64_t e_add(void);
static int64_t e_primary(void) {
    if (!g_eok) return 0;
    if (g_epos >= ntok) { g_eok = 0; return 0; }
    Tok *t = &toks[g_epos];
    if (t->kind == TK_NUM && !t->is_float) { g_epos++; return t->val; }
    if (t->kind == TK_KW && (strcmp(t->text, "true") == 0 || strcmp(t->text, "false") == 0)) {
        int v = t->text[0] == 't'; g_epos++; return v;
    }
    if (t->kind == TK_IDENT) {
        int ci = find_const(t->text);
        if (ci < 0) { g_eok = 0; return 0; }
        g_epos++; return g_consts[ci].val;
    }
    if (t->kind == TK_PUNCT && strcmp(t->text, "(") == 0) {
        g_epos++;
        int64_t v = e_add();
        if (!g_eok) return 0;
        if (toks[g_epos].kind != TK_PUNCT || strcmp(toks[g_epos].text, ")") != 0) { g_eok = 0; return 0; }
        g_epos++;
        return v;
    }
    if (t->kind == TK_PUNCT && (strcmp(t->text, "-") == 0 || strcmp(t->text, "+") == 0 || strcmp(t->text, "~") == 0)) {
        char op = t->text[0];
        g_epos++;
        int64_t v = e_primary();
        if (op == '-') return -v;
        if (op == '~') return ~v;
        return v;
    }
    g_eok = 0;
    return 0;
}
static int64_t e_mul(void) {
    int64_t v = e_primary();
    while (g_eok && toks[g_epos].kind == TK_PUNCT &&
           (strcmp(toks[g_epos].text, "*") == 0 || strcmp(toks[g_epos].text, "/") == 0 || strcmp(toks[g_epos].text, "%") == 0)) {
        char op = toks[g_epos].text[0];
        g_epos++;
        int64_t r = e_primary();
        if (!g_eok) return 0;
        if (op == '*') v = (int64_t)((uint64_t)v * (uint64_t)r);
        else if (op == '/') { if (r == 0) { g_eok = 0; return 0; } v = v / r; }
        else { if (r == 0) { g_eok = 0; return 0; } v = v % r; }
    }
    return v;
}
static int64_t e_add(void) {
    int64_t v = e_mul();
    while (g_eok && toks[g_epos].kind == TK_PUNCT &&
           (strcmp(toks[g_epos].text, "+") == 0 || strcmp(toks[g_epos].text, "-") == 0)) {
        char op = toks[g_epos].text[0];
        g_epos++;
        int64_t r = e_mul();
        if (!g_eok) return 0;
        if (op == '+') v = (int64_t)((uint64_t)v + (uint64_t)r);
        else v = (int64_t)((uint64_t)v - (uint64_t)r);
    }
    return v;
}
static int const_eval_from(int start, int64_t *out, int *end) {
    g_epos = start;
    g_eok = 1;
    int64_t v = e_add();
    if (!g_eok) return 0;
    if (out) *out = v;
    if (end) *end = g_epos;
    return 1;
}

static int find_struct(const char *nm) {
    int i;
    if (g_ns_active && !strstr(nm, "::")) {
        char q[140];
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, nm);
        for (i = 0; i < g_nstructs; i++) if (strcmp(g_structs[i].name, q) == 0) return i;
    }
    for (i = 0; i < g_nstructs; i++) if (strcmp(g_structs[i].name, nm) == 0) return i;
    return -1;
}
static int find_field(const StructDef *sd, const char *nm) {
    for (int i = 0; i < sd->nfields; i++) if (strcmp(sd->fname[i], nm) == 0) return i;
    return -1;
}
static int stmt_starts_struct_decl(void) {
    if (cur()->kind != TK_IDENT) return 0;
    if (find_type_alias(cur()->text) >= 0) {
        Tok *p1 = peek(1);
        if (p1->kind == TK_IDENT) return 1;
        if (p1->kind == TK_PUNCT && (strcmp(p1->text, "*") == 0)) return 1;
        if (p1->kind == TK_PUNCT && strcmp(p1->text, "(") == 0 && peek(2)->kind == TK_PUNCT && strcmp(peek(2)->text, "*") == 0) return 1;
        return 0;
    }
    int k = 1;
    if (peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "::") == 0 && peek(2)->kind == TK_IDENT) {
        char qn[140];
        snprintf(qn, sizeof(qn), "%.63s::%.63s", cur()->text, peek(2)->text);
        if (find_struct(qn) < 0) return 0;
        k = 3;
    } else if (find_struct(cur()->text) < 0) return 0;
    Tok *p1 = peek(k);
    if (p1->kind == TK_IDENT) return 1;
    if (p1->kind == TK_PUNCT && strcmp(p1->text, "*") == 0) return 1;
    return 0;
}

typedef struct { char name[64]; int type; int slot; int is_const; int used; int line; int alias_gidx; int sig; } Local;
typedef struct { char name[64]; int type; int idx; int is_const; int sig; } Global;
typedef struct {
    Local loc[256];
    int n;
    int cap_gidx[256];
    int cap_slot[256];
    int cap_src_alias[256];
    int cap_init[256];
    int outer_fi;
} OuterSnap;
static OuterSnap *g_outer_snap = NULL;
typedef struct {
    char name[64]; int nparams; int nlocals; int defined; int rettype;
    uint8_t *code; uint32_t len, cap;
    uint32_t *line_pc, *line_ln; int nlines, caplines;   /* CYB v2 source line table */
    int ptypes[16];                                     /* declared parameter types */
    int variadic;                                       /* last hidden param is the varargs list */
} Func;

static Func *funcs; static int nfunc;
static Func *g_out = NULL;              /* where emit goes */
static Global *globals; static int nglob;
static Local locals[256]; static int nlocals;
static int saw_main = -1;
#define TRY_MAX_JUMPS 512
static int g_try_cur = 0;
static uint32_t g_try_jmps[16][TRY_MAX_JUMPS];
static int g_try_nj[16];

static int g_cur_ret = TY_INT;   /* return type of the function being parsed */

static Func *out(void) { return g_out; }
static void emit1(int b) {
    Func *f = out();
    if (f->len + 1 > f->cap) { f->cap = f->cap ? f->cap * 2 : 256; f->code = (uint8_t *)realloc(f->code, f->cap); }
    f->code[f->len++] = (uint8_t)b;
}
static void emit32(uint32_t v) {
    emit1((int)(v & 0xff)); emit1((int)((v >> 8) & 0xff));
    emit1((int)((v >> 16) & 0xff)); emit1((int)((v >> 24) & 0xff));
}
static void emit16(uint16_t v) { emit1(v & 0xff); emit1((v >> 8) & 0xff); }
/* Push an arbitrary 64-bit integer constant using only CYB v1 opcodes: small
 * values fit the i32 immediate of push directly; larger ones are assembled as
 * (hi_part << 32) + lo_signed (with a carry when the low word is negative). */
static void emit_push_i64(int64_t v) {
    if (v >= -2147483647LL - 1 && v <= 2147483647LL) {
        emit1(OP_PUSH); emit32((uint32_t)(int32_t)v);
        return;
    }
    uint64_t u = (uint64_t)v;
    int64_t hi = (int64_t)(int32_t)(uint32_t)(u >> 32);
    int64_t lo = (int64_t)(int32_t)(uint32_t)u;
    if (lo < 0) hi++;
    emit_push_i64(hi);
    emit1(OP_PUSH); emit32(32); emit1(OP_SHL);
    if (lo != 0) { emit_push_i64(lo); emit1(OP_ADD); }
}
static void patch32(uint32_t at, int32_t v) {
    Func *f = out();
    f->code[at] = (uint8_t)(v & 0xff); f->code[at + 1] = (uint8_t)((v >> 8) & 0xff);
    f->code[at + 2] = (uint8_t)((v >> 16) & 0xff); f->code[at + 3] = (uint8_t)((v >> 24) & 0xff);
}
static uint32_t emit_jmp(uint8_t op) { emit1(op); uint32_t at = out()->len; emit32(0); return at; }
static uint32_t here(void) { return out()->len; }
static void patch_to(uint32_t at, uint32_t target) { patch32(at, (int32_t)((int64_t)target - (int64_t)(at + 4))); }
static void patch_here(uint32_t at) { patch_to(at, here()); }

/* const pool */
static char *consts[4096]; static int nconst;
static uint32_t const_idx(const char *s) {
    for (int i = 0; i < nconst; i++) if (strcmp(consts[i], s) == 0) return (uint32_t)i;
    if (nconst >= 4096) die(cur()->line, "too many string constants");
    consts[nconst] = strdup(s);
    return (uint32_t)nconst++;
}

typedef struct { char name[64]; int fi; } NestedAlias;
static NestedAlias g_nalias[32];
static int g_nnalias = 0;
static int g_nested_depth = 0;
static int alias_lookup(const char *name) {
    for (int i = g_nnalias - 1; i >= 0; i--)
        if (strcmp(g_nalias[i].name, name) == 0) return g_nalias[i].fi;
    return -1;
}
static int func_idx(const char *name) {
    int i;
    int al = alias_lookup(name);
    if (al >= 0) return al;
    char q[140];
    int qualify = (g_ns_active && !strstr(name, "::"));
    if (qualify) {
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, name);
        for (i = 0; i < nfunc; i++) if (strcmp(funcs[i].name, q) == 0) return i;
    }
    for (i = 0; i < nfunc; i++) if (strcmp(funcs[i].name, name) == 0) return i;
    if (nfunc >= 4096) die(cur()->line, "too many functions");
    funcs = (Func *)realloc(funcs, sizeof(Func) * (size_t)(nfunc + 1));
    memset(&funcs[nfunc], 0, sizeof(Func));
    snprintf(funcs[nfunc].name, sizeof(funcs[nfunc].name), "%.63s", qualify ? q : name);
    funcs[nfunc].nparams = 0;
    return nfunc++;
}

typedef struct { int brk[64]; int nbrk; int cont[64]; int ncont; int is_switch; } Loop;
typedef struct { char name[64]; uint32_t pc; } LabelDef;
typedef struct { char name[64]; uint32_t patch; int line; } GotoFix;
static LabelDef g_labels[128]; static int g_nlabels;
static GotoFix g_gotos[256]; static int g_ngotos;
static Loop loops[32]; static int nloop;

typedef struct { int gidx; int type; int64_t ival; int alen; int isobj; char sval[256]; int nvals; int64_t *vals; } GInit;
static GInit ginits[512]; static int nginits;

/* ---------------- builtins ---------------- */
typedef struct { const char *name; int native; int nargs; int ret; int at[8]; } Builtin;
static const Builtin builtins[] = {
    { "print_int",  NAT_PRINT_INT,  1, TY_INT,  {TY_INT} },
    { "print_str",  NAT_PRINT_STR,  1, TY_INT,  {TY_STR} },
    { "puts",       NAT_PUTS,       1, TY_INT,  {TY_STR} },
    { "read_line",  NAT_READ_LINE,  0, TY_STR,  {0} },
    { "str_len",    NAT_STR_LEN,    1, TY_INT,  {TY_STR} },
    { "str_concat", NAT_STR_CONCAT, 2, TY_STR,  {TY_STR, TY_STR} },
    { "str_eq",     NAT_STR_EQ,     2, TY_INT,  {TY_STR, TY_STR} },
    { "str_cmp",    NAT_STR_CMP,    2, TY_INT,  {TY_STR, TY_STR} },
    { "str_sub",    NAT_STR_SUB,    3, TY_STR,  {TY_STR, TY_INT, TY_INT} },
    { "str_find",   NAT_STR_FIND,   2, TY_INT,  {TY_STR, TY_STR} },
    { "str_upper",  NAT_STR_UPPER,  1, TY_STR,  {TY_STR} },
    { "str_lower",  NAT_STR_LOWER,  1, TY_STR,  {TY_STR} },
    { "str_replace",NAT_STR_REPLACE,3, TY_STR,  {TY_STR, TY_STR, TY_STR} },
    { "str_trim",   NAT_STR_TRIM,   1, TY_STR,  {TY_STR} },
    { "str_split",  NAT_STR_SPLIT,  2, TY_SARR, {TY_STR, TY_STR} },
    { "char_at",    NAT_CHAR_AT,    2, TY_INT,  {TY_STR, TY_INT} },
    { "chr",        NAT_CHR,        1, TY_STR,  {TY_INT} },
    { "to_int",     NAT_TO_INT,     1, TY_INT,  {TY_STR} },
    { "to_str",     NAT_TO_STR,     1, TY_STR,  {TY_INT} },
    { "abs",        NAT_ABS,        1, TY_INT,  {TY_INT} },
    { "min",        NAT_MIN,        2, TY_INT,  {TY_INT, TY_INT} },
    { "max",        NAT_MAX,        2, TY_INT,  {TY_INT, TY_INT} },
    { "pow_i",      NAT_POW_I,      2, TY_INT,  {TY_INT, TY_INT} },
    { "isqrt",      NAT_ISQRT,      1, TY_INT,  {TY_INT} },
    { "gcd",        NAT_GCD,        2, TY_INT,  {TY_INT, TY_INT} },
    { "time_ms",    NAT_TIME_MS,    0, TY_INT,  {0} },
    { "rand",       NAT_RAND,       0, TY_INT,  {0} },
    { "srand",      NAT_SRAND,      1, TY_INT,  {TY_INT} },
    { "time",       NAT_TIME,       0, TY_INT,  {0} },
    { "sleep_ms",   NAT_SLEEP_MS,   1, TY_INT,  {TY_INT} },
    { "exit",       NAT_EXIT,       1, TY_INT,  {TY_INT} },
    { "file_read",  NAT_FILE_READ,  1, TY_STR,  {TY_STR} },
    { "file_write", NAT_FILE_WRITE, 2, TY_INT,  {TY_STR, TY_STR} },
    { "getenv",     NAT_GETENV,     1, TY_STR,  {TY_STR} },
    { "arg_count",  NAT_ARG_COUNT,  0, TY_INT,  {0} },
    { "arg_get",    NAT_ARG_GET,    1, TY_STR,  {TY_INT} },
    { "str_append", NAT_STR_APPEND, 2, TY_STR,  {TY_STR, TY_STR} },
    { "str_copy",   NAT_STR_COPY,   1, TY_STR,  {TY_STR} },
    { "eof",        NAT_EOF,        0, TY_INT,  {0} },
    { "file_exists",NAT_FILE_EXISTS,1, TY_INT,  {TY_STR} },
    { "gc",         NAT_GC,         0, TY_INT,  {0} },
    { "arr_sort",   NAT_ARR_SORT,   1, TY_INT,  {TY_INT} },
    { "str_sort",   NAT_STR_SORT,   1, TY_INT,  {TY_SARR} },
    { "list_dir",   NAT_DIR_LIST,   1, TY_SARR, {TY_STR} },
    { "make_dir",   NAT_MAKE_DIR,   1, TY_INT,  {TY_STR} },
    { "remove_file",NAT_REMOVE_FILE,1, TY_INT,  {TY_STR} },
    { "remove_dir", NAT_REMOVE_DIR, 1, TY_INT,  {TY_STR} },
    { "file_append",NAT_FILE_APPEND,2, TY_INT,  {TY_STR, TY_STR} },
    { "print_double",NAT_PRINT_DOUBLE,1,TY_INT,{TY_FLOAT} },
    { "to_double",  NAT_TO_DOUBLE,  1, TY_FLOAT,{TY_INT} },
    { "double_to_int",NAT_DOUBLE_TO_INT,1,TY_INT,{TY_FLOAT} },
    { "cwd",        NAT_CWD,        0, TY_STR,  {0} },
    { "list_new",   NAT_LIST_NEW,   0, TY_LIST, {0} },
    { "list_push",  NAT_LIST_PUSH,  2, TY_INT,  {TY_LIST, 0} },
    { "list_pop",   NAT_LIST_POP,   1, TY_INT,  {TY_LIST} },
    { "list_get",   NAT_LIST_GET,   2, TY_INT,  {TY_LIST, TY_INT} },
    { "list_get_str",NAT_LIST_GET_STR,2,TY_STR, {TY_LIST, TY_INT} },
    { "list_set",   NAT_LIST_SET,   3, TY_INT,  {TY_LIST, TY_INT, 0} },
    { "list_len",   NAT_LIST_LEN,   1, TY_INT,  {TY_LIST} },
    { "list_insert",NAT_LIST_INSERT,3, TY_INT,  {TY_LIST, TY_INT, 0} },
    { "list_remove",NAT_LIST_REMOVE,2, TY_INT,  {TY_LIST, TY_INT} },
    { "list_clear", NAT_LIST_CLEAR, 1, TY_INT,  {TY_LIST} },
    { "list_reverse",NAT_LIST_REVERSE,1,TY_INT, {TY_LIST} },
    { "list_sort",  NAT_LIST_SORT,  1, TY_INT,  {TY_LIST} },
    { "map_new",    NAT_MAP_NEW,    0, TY_MAP,  {0} },
    { "map_set",    NAT_MAP_SET,    3, TY_INT,  {TY_MAP, TY_STR, 0} },
    { "map_get",    NAT_MAP_GET,    2, TY_INT,  {TY_MAP, TY_STR} },
    { "map_has",    NAT_MAP_HAS,    2, TY_INT,  {TY_MAP, TY_STR} },
    { "map_del",    NAT_MAP_DEL,    2, TY_INT,  {TY_MAP, TY_STR} },
    { "map_len",    NAT_MAP_LEN,    1, TY_INT,  {TY_MAP} },
    { "map_keys",   NAT_MAP_KEYS,   1, TY_LIST, {TY_MAP} },
    { "map_clear",  NAT_MAP_CLEAR,  1, TY_INT,  {TY_MAP} },
    { "list_contains",NAT_LIST_CONTAINS,2,TY_INT,{TY_LIST, 0} },
    { "list_join",  NAT_LIST_JOIN,  2, TY_STR,  {TY_LIST, TY_STR} },
    { "list_clone", NAT_LIST_CLONE, 1, TY_LIST, {TY_LIST} },
    { "throw",      NAT_THROW,      1, TY_INT,  {TY_STR} },
    { "err_get",    NAT_ERR_GET,    0, TY_INT,  {0} },
    { "err_msg",    NAT_ERR_MSG,    0, TY_STR,  {0} },
    { "err_clear",  NAT_ERR_CLEAR,  0, TY_INT,  {0} },
    { "ffi_open",   NAT_FFI_OPEN,   1, TY_INT,  {TY_STR} },
    { "ffi_sym",    NAT_FFI_SYM,    2, TY_INT,  {TY_INT, TY_STR} },
    { "ffi_to_cstr",NAT_FFI_TO_CSTR,1, TY_INT,  {TY_STR} },
    { "ffi_from_cstr",NAT_FFI_FROM_CSTR,1,TY_STR,{TY_INT} },
    { "ffi_free",   NAT_FFI_FREE,   1, TY_INT,  {TY_INT} },
    { "ffi_err",    NAT_ERR_MSG,    0, TY_STR,  {0} },
    { "gui_open",   NAT_GUI_OPEN,   3, TY_INT,  {TY_STR, TY_INT, TY_INT} },
    { "gui_close",  NAT_GUI_CLOSE,  0, TY_INT,  {0} },
    { "gui_poll",   NAT_GUI_POLL,   0, TY_INT,  {0} },
    { "gui_clear",  NAT_GUI_CLEAR,  1, TY_INT,  {TY_INT} },
    { "gui_rect",   NAT_GUI_RECT,   5, TY_INT,  {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_text",   NAT_GUI_TEXT,   4, TY_INT,  {TY_INT, TY_INT, TY_STR, TY_INT} },
    { "gui_flush",  NAT_GUI_FLUSH,  0, TY_INT,  {0} },
    { "gui_alert",  NAT_GUI_ALERT,  2, TY_INT,  {TY_STR, TY_STR} },
    { "gui_pixel",  NAT_GUI_PIXEL,  3, TY_INT,  {TY_INT, TY_INT, TY_INT} },
    { "gui_rect_line", NAT_GUI_RECT_LINE, 5, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_line",   NAT_GUI_LINE,   5, TY_INT,  {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_circle", NAT_GUI_CIRCLE, 4, TY_INT,  {TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_circle_line", NAT_GUI_CIRCLE_LINE, 4, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_triangle", NAT_GUI_TRIANGLE, 7, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_text_ex", NAT_GUI_TEXT_EX, 5, TY_INT, {TY_INT, TY_INT, TY_STR, TY_INT, TY_INT} },
    { "gui_text_width", NAT_GUI_TEXT_WIDTH, 2, TY_INT, {TY_STR, TY_INT} },
    { "gui_width",  NAT_GUI_WIDTH,  0, TY_INT,  {0} },
    { "gui_height", NAT_GUI_HEIGHT, 0, TY_INT,  {0} },
    { "gui_set_title", NAT_GUI_SET_TITLE, 1, TY_INT, {TY_STR} },
    { "gui_set_size", NAT_GUI_SET_SIZE, 2, TY_INT, {TY_INT, TY_INT} },
    { "gui_mouse_x", NAT_GUI_MOUSE_X, 0, TY_INT, {0} },
    { "gui_mouse_y", NAT_GUI_MOUSE_Y, 0, TY_INT, {0} },
    { "gui_mouse_down", NAT_GUI_MOUSE_DOWN, 1, TY_INT, {TY_INT} },
    { "gui_mouse_pressed", NAT_GUI_MOUSE_PRESSED, 1, TY_INT, {TY_INT} },
    { "gui_mouse_released", NAT_GUI_MOUSE_RELEASED, 1, TY_INT, {TY_INT} },
    { "gui_mouse_wheel", NAT_GUI_MOUSE_WHEEL, 0, TY_INT, {0} },
    { "gui_key",    NAT_GUI_KEY,    0, TY_INT,  {0} },
    { "gui_key_pressed", NAT_GUI_KEY_PRESSED, 1, TY_INT, {TY_INT} },
    { "gui_key_down", NAT_GUI_KEY_DOWN, 1, TY_INT, {TY_INT} },
    { "gui_clipboard_set", NAT_GUI_CLIPBOARD_SET, 1, TY_INT, {TY_STR} },
    { "gui_clipboard_get", NAT_GUI_CLIPBOARD_GET, 0, TY_STR, {0} },
    { "gui_button", NAT_GUI_BUTTON, 5, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_STR} },
    { "gui_checkbox", NAT_GUI_CHECKBOX, 4, TY_INT, {TY_INT, TY_INT, TY_STR, TY_INT} },
    { "gui_slider", NAT_GUI_SLIDER, 5, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_input",  NAT_GUI_INPUT,  5, TY_STR, {TY_INT, TY_INT, TY_INT, TY_INT, TY_STR} },
    { "gui_fullscreen", NAT_GUI_FULLSCREEN, 1, TY_INT, {TY_INT} },
    { "gui_ellipse", NAT_GUI_ELLIPSE, 5, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_ellipse_line", NAT_GUI_ELLIPSE_LINE, 5, TY_INT, {TY_INT, TY_INT, TY_INT, TY_INT, TY_INT} },
    { "gui_text_height", NAT_GUI_TEXT_HEIGHT, 1, TY_INT, {TY_INT} },
    { "gc_stats",   NAT_GC_STATS,   0, TY_STR,  {0} },
    { "gc_trim",    NAT_GC_TRIM,    0, TY_INT,  {0} },
    { "gui_resized", NAT_GUI_RESIZED, 0, TY_INT, {0} },
    { "gui_focused", NAT_GUI_FOCUSED, 0, TY_INT, {0} },
    { "gui_focus_gained", NAT_GUI_FOCUS_GAINED, 0, TY_INT, {0} },
    { "gui_focus_lost", NAT_GUI_FOCUS_LOST, 0, TY_INT, {0} },
    { NULL, 0, 0, 0, {0} }
};

static int parse_expr(int *type_out);
static void parse_stmt(void);
static void parse_block(void);
static int parse_type(void);

static int g_scope[256];        /* lexical scope depth of each local slot */
static int g_scope_cur = 0;
static int g_max_locals = 0;    /* high-water mark of local slots (nlocals for the whole function) */
static int find_local(const char *name) {
    /* innermost visible declaration first (shadowing) */
    for (int i = nlocals - 1; i >= 0; i--)
        if (g_scope[i] <= g_scope_cur && strcmp(locals[i].name, name) == 0) { locals[i].used = 1; return i; }
    return -1;
}
static int find_global(const char *name) {
    int i;
    if (g_ns_active && !strstr(name, "::")) {
        char q[140];
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, name);
        for (i = 0; i < nglob; i++) if (strcmp(globals[i].name, q) == 0) return i;
    }
    for (i = 0; i < nglob; i++) if (strcmp(globals[i].name, name) == 0) return i;
    return -1;
}
static int add_local(const char *name, int ty, int line) {
    for (int i = 0; i < nlocals; i++)
        if (g_scope[i] == g_scope_cur && strcmp(locals[i].name, name) == 0)
            die(line, "redefinition of local variable '%s'", name);
    if (nlocals >= 250) die(line, "too many local variables");
    snprintf(locals[nlocals].name, sizeof(locals[nlocals].name), "%s", name);
    locals[nlocals].type = ty;
    locals[nlocals].slot = nlocals;
    locals[nlocals].used = 0;
    locals[nlocals].line = line;
    locals[nlocals].alias_gidx = -1;
    locals[nlocals].sig = -1;
    g_scope[nlocals] = g_scope_cur;
    nlocals++;
    if (nlocals > g_max_locals) g_max_locals = nlocals;
    return nlocals - 1;
}

static const char *tyname(int ty) {
    static char bufs[8][128];
    static int bi = 0;
    if (ty == TY_INT) return "int";
    if (ty == TY_FLOAT) return "double";
    if (ty == TY_STR) return "string";
    if (ty == TY_VOID) return "void";
    if (ty == TY_SARR) return "strings";
    if (ty == TY_LIST) return "list";
    if (ty == TY_FARR) return "double[]";
    if (ty == TY_FNPTR) return "fnptr";
    if (ty == TY_MAP) return "map";
    if (ty == TY_TUPLE) return "tuple";
    char *b = bufs[bi++ & 7];
    if (is_structarr_ty(ty) && structarr_of(ty) < g_nstructs) {
        snprintf(b, 128, "struct %s[]", g_structs[structarr_of(ty)].name);
        return b;
    }
    if (is_ptr_ty(ty)) {
        snprintf(b, 128, "%s*", tyname(ptr_base(ty)));
        return b;
    }
    if (is_struct_ty(ty) && struct_of(ty) < g_nstructs) {
        snprintf(b, 128, "struct %s", g_structs[struct_of(ty)].name);
        return b;
    }
    return "?";
}

/* ---- function pointer signatures (TY_FNPTR) ---- */
typedef struct { int ret; int n; int ptypes[16]; } FnSig;
static FnSig g_fnsigs[128];
static int g_nfnsigs = 0;
static int fnptr_sig_get(int ret, int n, const int *pt) {
    for (int i = 0; i < g_nfnsigs; i++) {
        if (g_fnsigs[i].ret != ret || g_fnsigs[i].n != n) continue;
        int ok = 1;
        for (int j = 0; j < n && j < 16; j++) if (g_fnsigs[i].ptypes[j] != pt[j]) { ok = 0; break; }
        if (ok) return i;
    }
    if (g_nfnsigs >= 128) die(0, "too many function pointer signatures");
    int id = g_nfnsigs++;
    g_fnsigs[id].ret = ret;
    g_fnsigs[id].n = n > 16 ? 16 : n;
    for (int j = 0; j < n && j < 16; j++) g_fnsigs[id].ptypes[j] = pt[j];
    return id;
}
/* Look up an existing function by name without creating a forward entry. */
static int func_find(const char *name) {
    int i;
    int al = alias_lookup(name);
    if (al >= 0) return al;
    char q[140];
    int qualify = (g_ns_active && !strstr(name, "::"));
    if (qualify) {
        snprintf(q, sizeof(q), "%s::%s", g_ns_name, name);
        for (i = 0; i < nfunc; i++) if (strcmp(funcs[i].name, q) == 0) return i;
    }
    for (i = 0; i < nfunc; i++) if (strcmp(funcs[i].name, name) == 0) return i;
    return -1;
}
static int var_fn_sig(const char *nm) {
    int li = find_local(nm);
    if (li >= 0) return locals[li].sig;
    int gi = find_global(nm);
    if (gi >= 0) return globals[gi].sig;
    return -1;
}
static int fnptr_sig_ptypes(int sig, int *ret) {
    *ret = sig >= 0 && sig < g_nfnsigs ? g_fnsigs[sig].ret : TY_INT;
    return sig >= 0 && sig < g_nfnsigs ? g_fnsigs[sig].n : -1;
}
/* Parse the parameter list of a function-pointer type: `(int, double)` */
static int parse_fnptr_params(int *pts) {
    int np = 0;
    expect("(");
    if (!is_p(")")) {
        if (is_kw("void") && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, ")") == 0) next();
        else {
            for (;;) {
                int pt = parse_type();
                while (is_p("*")) { next(); pt = ptr_to(pt); }
                if (cur()->kind == TK_IDENT) next(); /* optional parameter name */
                if (np < 16) pts[np] = pt;
                np++;
                if (is_p(",")) { next(); continue; }
                break;
            }
        }
    }
    expect(")");
    return np;
}

/* Resolve a name from an enclosing (outer) function: the variable is promoted
 * to a hidden global that is initialised at the nested-function definition
 * point, so the inner function can read/write it. */
static int capture_global(const char *nm, int line, int *type_out, int *gidx_out) {
    (void)line;
    if (!g_outer_snap) return 0;
    OuterSnap *sn = g_outer_snap;
    for (int i = sn->n - 1; i >= 0; i--) {
        if (sn->loc[i].name[0] == '\x01') continue;
        if (strcmp(sn->loc[i].name, nm) != 0) continue;
        if (sn->cap_gidx[i] < 0) {
            char gn[96];
            snprintf(gn, sizeof(gn), "__cap_%d_%.40s", sn->outer_fi, nm);
            int gi = find_global(gn);
            if (gi < 0) {
                globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
                snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%.63s", gn);
                globals[nglob].type = sn->loc[i].type;
                globals[nglob].sig = -1;
                globals[nglob].idx = nglob;
                globals[nglob].is_const = 0;
                gi = nglob++;
            }
            sn->cap_gidx[i] = globals[gi].idx;
            sn->cap_slot[i] = sn->loc[i].slot;
            sn->cap_src_alias[i] = sn->loc[i].alias_gidx;
            sn->cap_init[i] = 0;
        }
        if (type_out) *type_out = sn->loc[i].type;
        if (gidx_out) *gidx_out = sn->cap_gidx[i];
        return 1;
    }
    return 0;
}
/* Emit a load of a local or global variable; *type_out gets its declared type. */
static void var_load(const char *nm, int line, int *type_out) {
    int li = find_local(nm);
    if (li >= 0) {
        if (locals[li].alias_gidx >= 0) { emit1(OP_GLOAD); emit32((uint32_t)locals[li].alias_gidx); *type_out = locals[li].type; return; }
        emit1(OP_LOAD); emit16((uint16_t)locals[li].slot); *type_out = locals[li].type; return;
    }
    int gi = find_global(nm);
    if (gi < 0) {
        int ct, cg;
        if (capture_global(nm, line, &ct, &cg)) { emit1(OP_GLOAD); emit32((uint32_t)cg); *type_out = ct; return; }
        die(line, "undefined variable '%s'", nm);
    }
    emit1(OP_GLOAD); emit32((uint32_t)globals[gi].idx); *type_out = globals[gi].type;
}
static int var_type_of(const char *nm) {
    int li = find_local(nm);
    if (li >= 0) return locals[li].type;
    int gi = find_global(nm);
    if (gi >= 0) return globals[gi].type;
    int ct, cg;
    if (capture_global(nm, 0, &ct, &cg)) return ct;
    return 0;
}
static int var_is_const(const char *nm) {
    int li = find_local(nm);
    if (li >= 0) return locals[li].is_const;
    int gi = find_global(nm);
    if (gi >= 0) return globals[gi].is_const;
    return 0;
}
static void var_store(const char *nm) {
    int li = find_local(nm);
    if (li >= 0) {
        if (locals[li].alias_gidx >= 0) { emit1(OP_GSTORE); emit32((uint32_t)locals[li].alias_gidx); return; }
        emit1(OP_STORE); emit16((uint16_t)locals[li].slot); return;
    }
    int gi = find_global(nm);
    if (gi < 0) {
        int ct, cg;
        if (capture_global(nm, 0, &ct, &cg)) { emit1(OP_GSTORE); emit32((uint32_t)cg); return; }
        die(0, "undefined variable '%s'", nm);
    }
    emit1(OP_GSTORE); emit32((uint32_t)globals[gi].idx);
}

/* Compiler-generated scratch slots. Names start with \x01 so they can never
 * collide with source identifiers; td is the nesting depth of the temporary. */
static int hidden_slot(const char *tag, int td) {
    char nm[64];
    snprintf(nm, sizeof(nm), "\x01%s#%d", tag, td);
    int li = find_local(nm);
    if (li >= 0) return locals[li].slot;
    if (nlocals >= 250) die(0, "too many temporaries in one function");
    snprintf(locals[nlocals].name, sizeof(locals[nlocals].name), "%s", nm);
    locals[nlocals].type = TY_INT;
    locals[nlocals].slot = nlocals;
    g_scope[nlocals] = g_scope_cur;
    nlocals++;
    if (nlocals > g_max_locals) g_max_locals = nlocals;
    return nlocals - 1;
}
static int g_tmpdepth = 0;

/* ---------------- expression codegen ---------------- */
/* Inside a try body: jump to the catch handler right after a call returns
 * with a pending error (so e.g. `print(fail(5))` does not print). */
static void emit_try_err_check(void) {
    if (g_try_cur <= 0) return;
    emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_GET);
    uint32_t j = emit_jmp(OP_JNZ);
    if (g_try_nj[g_try_cur - 1] < TRY_MAX_JUMPS) g_try_jmps[g_try_cur - 1][g_try_nj[g_try_cur - 1]++] = j;
}

/* Parses any trailing `.field` / `->field` accesses and `list` subscripts
 * starting from a value of type *t already on the stack. */
static int parse_postfix_fields(int *t, const char *name, int line) {
    int vty = *t;
    while (is_p(".") || is_p("->")) {
        int arrow = is_p("->");
        next();
        if (arrow) {
            if (!is_ptr_ty(vty) || !is_struct_ty(ptr_base(vty)))
                die(line, "'%s' is not a pointer to a struct (%s)", name, tyname(vty));
            emit1(OP_PLOAD);
            vty = ptr_base(vty);
        } else if (!is_struct_ty(vty)) {
            die(line, "'%s' is not a struct (%s)", name, tyname(vty));
        }
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected field name after '.'");
        StructDef *sd = &g_structs[struct_of(vty)];
        int fi = find_field(sd, cur()->text);
        if (fi < 0) die(cur()->line, "struct '%s' has no field '%s'", sd->name, cur()->text);
        next();
        emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        vty = sd->ftype[fi];
    }
    if (is_p("[") && vty == TY_LIST) {
        next();
        int it;
        if (parse_expr(&it) < 0) return -1;
        if (it != TY_INT) die(line, "list index must be int");
        expect("]");
        emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_GET);
        *t = TY_INT; return 0;
    }
    *t = vty; return 0;
}

static int has_top_comma(void) {
    int d = 0;
    for (int k = tpos; k < ntok; k++) {
        Tok *t = &toks[k];
        if (t->kind != TK_PUNCT) continue;
        if (strcmp(t->text, "(") == 0) d++;
        else if (strcmp(t->text, ")") == 0) { if (d == 0) return 0; d--; }
        else if (strcmp(t->text, ",") == 0 && d == 0) return 1;
    }
    return 0;
}
static int parse_primary(int *t) {
    Tok *tk = cur();
    if (tk->kind == TK_KW && strcmp(tk->text, "true") == 0) {
        emit1(OP_PUSH); emit32(1); next(); *t = TY_INT; return 0;
    }
    if (tk->kind == TK_KW && strcmp(tk->text, "false") == 0) {
        emit1(OP_PUSH); emit32(0); next(); *t = TY_INT; return 0;
    }
    if (tk->kind == TK_NUM) {
        emit_push_i64(tk->val);
        int isf = tk->is_float;
        next();
        *t = isf ? TY_FLOAT : TY_INT;
        return 0;
    }
    if (tk->kind == TK_STR) {
        uint32_t ci = const_idx(tk->text);
        emit1(OP_PUSHS); emit32(ci); next(); *t = TY_STR; return 0;
    }
    if (is_p("(")) {
        next();
        if (parse_expr(t) < 0) return -1;
        if (is_p(",")) {
            /* tuple literal: (e0, e1, ...) -> list handle, type tuple */
            static int tupcnt = 0;
            char tag1[24], tag2[24];
            snprintf(tag1, sizeof(tag1), "tupl%d", tupcnt++);
            snprintf(tag2, sizeof(tag2), "tupl%d", tupcnt++);
            int t1 = hidden_slot(tag1, 0), t2 = hidden_slot(tag2, 0);
            emit1(OP_STORE); emit16((uint16_t)t1);
            emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW);
            emit1(OP_STORE); emit16((uint16_t)t2);
            emit1(OP_LOAD); emit16((uint16_t)t2);
            emit1(OP_LOAD); emit16((uint16_t)t1);
            emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
            emit1(OP_POP);
            while (is_p(",")) {
                next();
                emit1(OP_LOAD); emit16((uint16_t)t2);
                int rt;
                if (parse_expr(&rt) < 0) return -1;
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                emit1(OP_POP);
            }
            expect(")");
            emit1(OP_LOAD); emit16((uint16_t)t2);
            *t = TY_TUPLE;
            return 0;
        }
        expect(")");
        return 0;
    }
    if (is_p("-")) {
        next();
        if (parse_primary(t) < 0) return -1;
        if (*t == TY_STR) die(tk->line, "cannot negate string");
        if (*t == TY_FLOAT) { emit1(OP_CALLN); emit32(NAT_FNEG); return 0; }
        emit1(OP_NEG); *t = TY_INT; return 0;
    }
    if (is_p("!")) {
        next();
        if (parse_expr(t) < 0) return -1;
        if (*t == TY_STR || *t == TY_FLOAT) die(tk->line, "cannot apply ! to %s", tyname(*t));
        emit1(OP_LNOT); *t = TY_INT; return 0;
    }
    if (is_p("&")) {
        next();
        if (cur()->kind != TK_IDENT) die(tk->line, "operator & requires a variable");
        char anm[64]; int aln = cur()->line;
        snprintf(anm, sizeof(anm), "%.63s", cur()->text);
        next();
        if (is_p(".")) {
            int vt = var_type_of(anm);
            if (!is_struct_ty(vt)) die(aln, "'%s' is not a struct (%s)", anm, tyname(vt));
            next();
            if (cur()->kind != TK_IDENT) die(cur()->line, "expected field name after '.'");
            StructDef *sd = &g_structs[struct_of(vt)];
            int fi = find_field(sd, cur()->text);
            if (fi < 0) die(cur()->line, "struct '%s' has no field '%s'", sd->name, cur()->text);
            next();
            int tmp;
            var_load(anm, aln, &tmp);
            emit_push_i64((int64_t)sd->foff[fi] * 8);
            emit1(OP_ADD);
            *t = ptr_to(sd->ftype[fi]);
            return 0;
        }
        int li = find_local(anm);
        if (li >= 0) {
            if (locals[li].alias_gidx >= 0) { emit1(OP_ADDR_GLOB); emit32((uint32_t)locals[li].alias_gidx); *t = ptr_to(locals[li].type); return 0; }
            if (locals[li].type == TY_SARR || is_structarr_ty(locals[li].type)) die(aln, "cannot take address of '%s'", anm);
            emit1(OP_ADDR_LOCAL); emit16((uint16_t)locals[li].slot);
            *t = ptr_to(locals[li].type); return 0;
        }
        int gi = find_global(anm);
        if (gi < 0) {
            int ct, cg;
            if (capture_global(anm, aln, &ct, &cg)) { emit1(OP_ADDR_GLOB); emit32((uint32_t)cg); *t = ptr_to(ct); return 0; }
            int ffi = func_find(anm);
            if (ffi >= 0) { emit_push_i64(ffi); *t = TY_FNPTR; return 0; }
            die(aln, "undefined variable '%s'", anm);
        }
        emit1(OP_ADDR_GLOB); emit32((uint32_t)globals[gi].idx);
        *t = ptr_to(globals[gi].type); return 0;
    }
    if (is_p("*")) {
        next();
        if (parse_primary(t) < 0) return -1;
        if (!is_ptr_ty(*t)) die(tk->line, "cannot dereference non-pointer (%s)", tyname(*t));
        emit1(OP_PLOAD);
        *t = ptr_base(*t);
        return 0;
    }
    if (is_p("~")) {
        next();
        if (parse_primary(t) < 0) return -1;
        if (*t == TY_STR) die(tk->line, "cannot apply ~ to string");
        emit1(OP_BNOT); *t = TY_INT; return 0;
    }
    if (tk->kind == TK_IDENT) {
        char name[64]; int line = tk->line;
        strncpy(name, tk->text, 63); name[63] = 0;
        next();
        while (is_p("::")) {
            next();
            if (cur()->kind != TK_IDENT) die(line, "expected identifier after '::'");
            size_t nl = strlen(name), tl = strlen(cur()->text);
            if (nl + tl + 2 >= 64) die(line, "qualified name too long");
            memcpy(name + nl, "::", 2);
            memcpy(name + nl + 2, cur()->text, tl + 1);
            next();
        }
        if (is_p("(")) { /* call */
            next();
            if (strcmp(name, "print") == 0) {
                int at;
                if (parse_expr(&at) < 0) return -1;
                expect(")");
                emit1(OP_CALLN); emit32(at == TY_STR ? NAT_PRINT_STR : at == TY_FLOAT ? NAT_PRINT_DOUBLE : NAT_PRINT_INT);
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "arr_len") == 0) {
                int at;
                if (parse_expr(&at) < 0) return -1;
                if (at == TY_LIST) { expect(")"); emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_LEN); *t = TY_INT; return 0; }
                if (at != TY_INT && at != TY_SARR && at != TY_FARR) die(line, "arr_len expects an array");
                expect(")");
                emit1(OP_ALEN); *t = TY_INT; return 0;
            }
            if (strcmp(name, "str_append") == 0) {
                /* str_append(v, x) must update v itself: the runtime may return a
                 * copy-on-write copy (when v still points at a string literal),
                 * so store the result back into the variable when the first
                 * argument is a mutable string variable. */
                char lv[64]; lv[0] = 0;
                if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, ",") == 0) {
                    int vt = var_type_of(cur()->text);
                    if (vt == TY_STR && !var_is_const(cur()->text)) snprintf(lv, sizeof(lv), "%.63s", cur()->text);
                }
                int at;
                if (parse_expr(&at) < 0) return -1;
                if (at != TY_STR) die(line, "arg 1 of str_append must be string (got %s)", tyname(at));
                expect(",");
                int bt;
                if (parse_expr(&bt) < 0) return -1;
                if (bt != TY_STR) die(line, "arg 2 of str_append must be string (got %s)", tyname(bt));
                expect(")");
                emit1(OP_CALLN); emit32(NAT_STR_APPEND);
                if (lv[0]) { emit1(OP_DUP); var_store(lv); }
                *t = TY_STR; return 0;
            }
            if (strcmp(name, "ffi_invoke") == 0 || strcmp(name, "ffi_invoke_d") == 0) {
                /* ffi_invoke(fn, args...): dynamic call with mixed int/pointer/string/double
                 * args (variadic-capable); ffi_invoke_d expects a double return. */
                int wantd = strcmp(name, "ffi_invoke_d") == 0;
                int ft;
                if (parse_expr(&ft) < 0) return -1;
                if (ft != TY_INT) die(line, "%s expects a function pointer (int), got %s", name, tyname(ft));
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW); /* [fn, buf] */
                int td = g_tmpdepth++;
                int ts = hidden_slot("fi", td);
                while (is_p(",")) {
                    next();
                    int at;
                    if (parse_expr(&at) < 0) { g_tmpdepth--; return -1; }
                    int tag;
                    if (at == TY_FLOAT) tag = 3;
                    else if (at == TY_STR) { tag = 2; emit1(OP_CALLN); emit32((uint32_t)NAT_FFI_TO_CSTR); }
                    else if (at == TY_INT) tag = 1;
                    else die(line, "%s: unsupported argument type %s", name, tyname(at));
                    emit1(OP_STORE); emit16((uint16_t)ts);
                    emit1(OP_DUP);
                    emit1(OP_PUSH); emit32((uint32_t)tag);
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                    emit1(OP_POP);
                    emit1(OP_DUP);
                    emit1(OP_LOAD); emit16((uint16_t)ts);
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                    emit1(OP_POP);
                }
                g_tmpdepth--;
                expect(")");
                emit1(OP_PUSH); emit32((uint32_t)(wantd ? 1 : 0));
                emit1(OP_CALLN); emit32((uint32_t)NAT_FFI_INVOKE);
                *t = wantd ? TY_FLOAT : TY_INT; return 0;
            }
            if (strcmp(name, "format") == 0) {
                /* format(fmt, args...): %d int, %s string, %f/%g double, %x hex, %c char */
                int ft;
                if (parse_expr(&ft) < 0) return -1;
                if (ft != TY_STR) die(line, "format expects a string as first argument (got %s)", tyname(ft));
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW); /* [fmt, buf] */
                int td = g_tmpdepth++;
                int ts = hidden_slot("fmt", td);
                while (is_p(",")) {
                    next();
                    int at;
                    if (parse_expr(&at) < 0) { g_tmpdepth--; return -1; }
                    int tag = at == TY_INT ? 1 : at == TY_STR ? 2 : at == TY_FLOAT ? 3 : 1;
                    emit1(OP_STORE); emit16((uint16_t)ts);
                    emit1(OP_DUP);
                    emit1(OP_PUSH); emit32((uint32_t)tag);
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                    emit1(OP_POP);
                    emit1(OP_DUP);
                    emit1(OP_LOAD); emit16((uint16_t)ts);
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                    emit1(OP_POP);
                }
                g_tmpdepth--;
                expect(")");
                emit1(OP_CALLN); emit32((uint32_t)NAT_FORMAT);
                *t = TY_STR; return 0;
            }
            if (strcmp(name, "throw") == 0) {
                /* throw(msg) sets the pending error and aborts the current
                 * function right away (jumps to the enclosing try's catch if
                 * there is one, otherwise returns early). */
                int at;
                if (parse_expr(&at) < 0) return -1;
                if (at != TY_STR) die(line, "throw expects a string message (got %s)", tyname(at));
                expect(")");
                emit1(OP_CALLN); emit32((uint32_t)NAT_THROW);
                emit1(OP_POP);
                emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_GET);
                if (g_try_cur > 0) {
                    uint32_t j = emit_jmp(OP_JNZ);
                    if (g_try_nj[g_try_cur - 1] < TRY_MAX_JUMPS) g_try_jmps[g_try_cur - 1][g_try_nj[g_try_cur - 1]++] = j;
                } else {
                    uint32_t jskip = emit_jmp(OP_JZ);
                    if (g_cur_ret == TY_STR || g_cur_ret == TY_SARR) {
                        emit1(OP_PUSHS); emit32((uint32_t)const_idx(""));
                    } else {
                        emit_push_i64(0);
                    }
                    emit1(OP_RET);
                    patch_here(jskip);
                }
                emit1(OP_PUSH); emit32(0);
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "ffi_call") == 0 || strcmp(name, "ffi_call_i32") == 0) {
                int is32 = strcmp(name, "ffi_call_i32") == 0;
                /* ffi_call(fn [, a1 ... a6]) -> int; missing args are 0 */
                int ft;
                if (parse_expr(&ft) < 0) return -1;
                if (ft != TY_INT) die(line, "ffi_call expects a function pointer (int), got %s", tyname(ft));
                int na = 0;
                while (is_p(",")) {
                    next();
                    int at;
                    if (parse_expr(&at) < 0) return -1;
                    if (at != TY_INT) die(line, "ffi_call arguments must be int/pointer (got %s)", tyname(at));
                    na++;
                }
                expect(")");
                if (na > 6) die(line, "ffi_call supports at most 6 arguments");
                for (int i = na; i < 6; i++) { emit1(OP_PUSH); emit32(0); }
                emit1(OP_CALLN); emit32((uint32_t)(is32 ? NAT_FFI_CALL_I32 : NAT_FFI_CALL));
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "_Generic") == 0) {
                Func *fo = out();
                uint32_t save_len = fo->len;
                int ct;
                if (parse_expr(&ct) < 0) return -1;
                fo->len = save_len; /* discard the control expression's code */
                expect(",");
                int chosen = 0, result = TY_INT;
                while (!is_p(")")) {
                    int isdef = 0, mt = -1;
                    if (is_kw("default")) { next(); isdef = 1; }
                    else mt = parse_type();
                    expect(":");
                    if (!chosen && (isdef || mt == ct)) {
                        if (parse_expr(&result) < 0) return -1;
                        chosen = 1;
                    } else {
                        int depth = 0;
                        while (cur()->kind != TK_EOF) {
                            if (is_p("(") || is_p("[") || is_p("{")) depth++;
                            else if (is_p(")") && depth == 0) break;
                            else if ((is_p(")") || is_p("]") || is_p("}")) && depth > 0) depth--;
                            else if (is_p(",") && depth == 0) break;
                            next();
                        }
                    }
                    if (is_p(",")) { next(); continue; }
                    break;
                }
                expect(")");
                if (!chosen) die(line, "_Generic: no matching association and no default");
                *t = result;
                return 0;
            }
            if (strcmp(name, "va_start") == 0) {
                if (cur()->kind != TK_IDENT) die(line, "va_start expects a va_list variable");
                char apn[64];
                snprintf(apn, sizeof(apn), "%.63s", cur()->text);
                next();
                if (is_p(",")) { next(); int lt; if (parse_expr(&lt) < 0) return -1; }
                expect(")");
                emit1(OP_PUSH); emit32(0);
                var_store(apn);
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "va_end") == 0) {
                int lt;
                if (parse_expr(&lt) < 0) return -1;
                expect(")");
                emit1(OP_POP);
                emit1(OP_PUSH); emit32(0);
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "va_count") == 0 || strcmp(name, "va_len") == 0) {
                int vh = find_local("\x01va");
                if (vh < 0) die(line, "%s can only be used inside a variadic function", name);
                expect(")");
                emit1(OP_LOAD); emit16((uint16_t)locals[vh].slot);
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_LEN);
                *t = TY_INT; return 0;
            }
            if (strcmp(name, "va_arg") == 0 || strcmp(name, "va_get") == 0) {
                int vh = find_local("\x01va");
                if (vh < 0) die(line, "%s can only be used inside a variadic function", name);
                if (has_top_comma()) {
                    if (cur()->kind != TK_IDENT) die(line, "%s expects a va_list variable", name);
                    char apn[64];
                    snprintf(apn, sizeof(apn), "%.63s", cur()->text);
                    next();
                    expect(",");
                    int rt;
                    if (is_kw("double")) { next(); rt = TY_FLOAT; }
                    else if (is_kw("string")) { next(); rt = TY_STR; }
                    else if (is_kw("int") || is_kw("char") || is_kw("long") || is_kw("short") || is_kw("unsigned") || is_kw("signed")) {
                        while (is_kw("int") || is_kw("char") || is_kw("long") || is_kw("short") || is_kw("unsigned") || is_kw("signed")) next();
                        rt = TY_INT;
                    } else die(line, "%s type must be int, double or string", name);
                    expect(")");
                    int tmp;
                    emit1(OP_LOAD); emit16((uint16_t)locals[vh].slot);
                    var_load(apn, line, &tmp);
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_GET);
                    var_load(apn, line, &tmp);
                    emit1(OP_PUSH); emit32(1);
                    emit1(OP_ADD);
                    var_store(apn);
                    *t = rt; return 0;
                }
                emit1(OP_LOAD); emit16((uint16_t)locals[vh].slot);
                int it;
                if (parse_expr(&it) < 0) return -1;
                expect(")");
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_GET);
                *t = TY_INT; return 0;
            }
            const Builtin *b = NULL;
            for (int i = 0; builtins[i].name; i++) if (strcmp(builtins[i].name, name) == 0) { b = &builtins[i]; break; }
            if (b) {
                for (int i = 0; i < b->nargs; i++) {
                    int at;
                    if (i > 0) expect(",");
                    if (parse_expr(&at) < 0) return -1;
                    if (b->at[i] == TY_SARR) {
                        if (at != TY_SARR && at != TY_INT) die(line, "arg %d of %s must be an array", i + 1, b->name);
                    } else if (b->at[i] == TY_STR && at != TY_STR) die(line, "arg %d of %s must be string (got %s)", i + 1, b->name, tyname(at));
                    else if (b->at[i] == TY_INT && at != TY_INT) die(line, "arg %d of %s must be int (got %s)", i + 1, b->name, tyname(at));
                    else if (b->at[i] == TY_FLOAT && at != TY_FLOAT) die(line, "arg %d of %s must be double (got %s)", i + 1, b->name, tyname(at));
                    else if (b->at[i] == TY_LIST && at != TY_LIST) die(line, "arg %d of %s must be list (got %s)", i + 1, b->name, tyname(at));
                    else if (b->at[i] == TY_MAP && at != TY_MAP) die(line, "arg %d of %s must be map (got %s)", i + 1, b->name, tyname(at));
                }
                expect(")");
                emit1(OP_CALLN); emit32((uint32_t)b->native);
                emit_try_err_check();
                *t = b->ret; return 0;
            }
            if (var_type_of(name) == TY_FNPTR) {
                /* indirect call through a function pointer variable */
                int vsig = var_fn_sig(name);
                int fret = TY_INT;
                int fsn = fnptr_sig_ptypes(vsig, &fret);
                int n = 0, aty[16];
                if (!is_p(")")) {
                    for (;;) {
                        int at;
                        if (parse_expr(&at) < 0) return -1;
                        if (n < 16) aty[n] = at;
                        n++;
                        if (is_p(",")) { next(); continue; }
                        break;
                    }
                }
                expect(")");
                if (fsn >= 0) {
                    if (n != fsn) die(line, "function pointer '%s' expects %d args, got %d", name, fsn, n);
                    for (int i = 0; i < n && i < 16; i++) {
                        int want = g_fnsigs[vsig].ptypes[i], got = aty[i];
                        int okc = (want == TY_INT) ? (got == TY_INT) :
                                  (want == TY_STR) ? (got == TY_STR) :
                                  (want == TY_SARR) ? (got == TY_SARR || got == TY_INT) :
                                  (want == TY_FNPTR) ? (got == TY_FNPTR) : (got == want);
                        if (!okc) die(line, "type mismatch in argument %d of function pointer '%s': expected %s, got %s", i + 1, name, tyname(want), tyname(got));
                    }
                }
                int li = find_local(name);
                if (li >= 0) {
                    if (locals[li].alias_gidx >= 0) { emit1(OP_GLOAD); emit32((uint32_t)locals[li].alias_gidx); }
                    else { emit1(OP_LOAD); emit16((uint16_t)locals[li].slot); }
                } else {
                    int gi = find_global(name);
                    emit1(OP_GLOAD); emit32((uint32_t)globals[gi].idx);
                }
                emit1(OP_CALLI); emit32((uint32_t)n);
                emit_try_err_check();
                *t = fret; return 0;
            }
            int fi = func_idx(name);
            if (funcs[fi].variadic) {
                int fixed = funcs[fi].nparams - 1;
                int aty[16];
                for (int i = 0; i < fixed; i++) {
                    if (i > 0) expect(",");
                    int at;
                    if (parse_expr(&at) < 0) return -1;
                    if (i < 16) aty[i] = at;
                }
                int vtmp = hidden_slot("va", 0);
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW);
                emit1(OP_STORE); emit16((uint16_t)vtmp);
                int first = 1;
                if (fixed == 0) {
                    if (!is_p(")")) {
                        first = 0;
                        emit1(OP_LOAD); emit16((uint16_t)vtmp);
                        int at;
                        if (parse_expr(&at) < 0) return -1;
                        emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                        emit1(OP_POP);
                    }
                }
                (void)first;
                while (is_p(",")) {
                    next();
                    emit1(OP_LOAD); emit16((uint16_t)vtmp);
                    int at;
                    if (parse_expr(&at) < 0) return -1;
                    emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_PUSH);
                    emit1(OP_POP);
                }
                expect(")");
                emit1(OP_LOAD); emit16((uint16_t)vtmp);
                for (int i = 0; i < fixed && i < 16; i++) {
                    int want = funcs[fi].ptypes[i], got = aty[i];
                    int okc = (want == TY_INT) ? (got == TY_INT) :
                              (want == TY_STR) ? (got == TY_STR) :
                              (want == TY_SARR) ? (got == TY_SARR || got == TY_INT) :
                              (got == want);
                    if (!okc)
                        die(line, "type mismatch in argument %d of '%s': expected %s, got %s", i + 1, name, tyname(want), tyname(got));
                }
                emit1(OP_CALL); emit32((uint32_t)fi);
                emit_try_err_check();
                *t = funcs[fi].rettype ? funcs[fi].rettype : TY_INT;
                return 0;
            }
            int n = 0, aty[16];
            if (!is_p(")")) {
                for (;;) {
                    int at;
                    if (parse_expr(&at) < 0) return -1;
                    if (n < 16) aty[n] = at;
                    n++;
                    if (is_p(",")) { next(); continue; }
                    break;
                }
            }
            expect(")");
            if (funcs[fi].defined) {
                if (n != funcs[fi].nparams)
                    die(line, "function '%s' expects %d args, got %d", name, funcs[fi].nparams, n);
                for (int i = 0; i < n && i < 16; i++) {
                    int want = funcs[fi].ptypes[i], got = aty[i];
                    int okc = (want == TY_INT) ? (got == TY_INT) :
                              (want == TY_STR) ? (got == TY_STR) :
                              (want == TY_SARR) ? (got == TY_SARR || got == TY_INT) :
                              (got == want);
                    if (!okc)
                        die(line, "type mismatch in argument %d of '%s': expected %s, got %s", i + 1, name, tyname(want), tyname(got));
                }
            }
            emit1(OP_CALL); emit32((uint32_t)fi);
            emit_try_err_check();
            *t = funcs[fi].rettype ? funcs[fi].rettype : TY_INT;
            return 0;
        }
        if (is_p("[")) {
            next();
            int elem = TY_INT;
            int is_str_idx = 0;
            int li = find_local(name);
            if (li >= 0) {
                if (locals[li].type == TY_STR) is_str_idx = 1;
                emit1(OP_LOAD); emit16((uint16_t)locals[li].slot);
                if (locals[li].type == TY_SARR) elem = TY_STR;
                if (locals[li].type == TY_FARR) elem = TY_FLOAT;
                if (is_structarr_ty(locals[li].type)) elem = TY_STRUCT_BASE + structarr_of(locals[li].type);
            }
            else {
                int gi = find_global(name);
                if (gi < 0) die(line, "undefined variable '%s'", name);
                if (globals[gi].type == TY_STR) is_str_idx = 1;
                emit1(OP_GLOAD); emit32((uint32_t)globals[gi].idx);
                if (globals[gi].type == TY_SARR) elem = TY_STR;
                if (globals[gi].type == TY_FARR) elem = TY_FLOAT;
                if (is_structarr_ty(globals[gi].type)) elem = TY_STRUCT_BASE + structarr_of(globals[gi].type);
            }
            int it;
            if (parse_expr(&it) < 0) return -1;
            if (is_str_idx) {
                if (it != TY_INT) die(line, "string index must be int");
                expect("]");
                emit1(OP_CALLN); emit32((uint32_t)NAT_CHAR_AT); *t = TY_INT; return 0;
            }
            if (var_type_of(name) == TY_LIST) {
                if (it != TY_INT) die(line, "list index must be int");
                expect("]");
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_GET); *t = TY_INT; return 0;
            }
            expect("]");
            emit1(OP_ALOAD);
            *t = elem;
            if (is_struct_ty(elem)) return parse_postfix_fields(t, name, line);
            return 0;
        }
        int vty;
        int li = find_local(name);
        if (li < 0 && find_global(name) < 0) {
            int ci = find_const(name);
            if (ci >= 0) { emit_push_i64(g_consts[ci].val); *t = TY_INT; return 0; }
        }
        if (li >= 0) {
            if (locals[li].alias_gidx >= 0) { emit1(OP_GLOAD); emit32((uint32_t)locals[li].alias_gidx); }
            else { emit1(OP_LOAD); emit16((uint16_t)locals[li].slot); }
            vty = locals[li].type;
        }
        else {
            int gi = find_global(name);
            if (gi < 0) {
                int ct, cg;
                if (capture_global(name, line, &ct, &cg)) {
                    emit1(OP_GLOAD); emit32((uint32_t)cg); vty = ct;
                    goto ident_done;
                }
                int ffi = func_find(name);
                if (ffi >= 0) { emit_push_i64(ffi); *t = TY_FNPTR; return 0; }
                die(line, "undefined identifier '%s'", name);
            }
            emit1(OP_GLOAD); emit32((uint32_t)globals[gi].idx); vty = globals[gi].type;
        }
ident_done:
        *t = vty;
        return parse_postfix_fields(t, name, line);
    }
    die(tk->line, "unexpected token '%s' in expression", tk->text);
    return -1;
}

static int parse_mul(int *t) {
    if (parse_primary(t) < 0) return -1;
    while (is_p("*") || is_p("/") || is_p("%")) {
        char op = cur()->text[0]; next();
        int rt;
        if (parse_primary(&rt) < 0) return -1;
        if (*t == TY_STR || rt == TY_STR) die(cur()->line, "arithmetic on string");
        if (*t == TY_FLOAT || rt == TY_FLOAT) {
            if (*t != TY_FLOAT || rt != TY_FLOAT) die(cur()->line, "cannot mix double and int in arithmetic");
            if (op == '%') die(cur()->line, "operator '%%' is not defined for double");
            emit1(OP_CALLN); emit32(op == '*' ? NAT_FMUL : op == '/' ? NAT_FDIV : 0); *t = TY_FLOAT;
            continue;
        }
        emit1(op == '*' ? OP_MUL : op == '/' ? OP_DIV : OP_MOD); *t = TY_INT;
    }
    return 0;
}
static int parse_add(int *t) {
    if (parse_mul(t) < 0) return -1;
    while (is_p("+") || is_p("-")) {
        char op = cur()->text[0]; next();
        int rt;
        if (parse_mul(&rt) < 0) return -1;
        if (*t == TY_FLOAT || rt == TY_FLOAT) {
            if (*t != TY_FLOAT || rt != TY_FLOAT) die(cur()->line, "cannot mix double with non-double in %c", op);
            emit1(OP_CALLN); emit32(op == '+' ? NAT_FADD : NAT_FSUB); *t = TY_FLOAT; continue;
        }
        if (op == '+') {
            if (*t == TY_STR || rt == TY_STR) {
                if (*t != TY_STR || rt != TY_STR) die(cur()->line, "cannot add int and string");
                emit1(OP_CALLN); emit32(NAT_STR_CONCAT); *t = TY_STR;
                continue;
            }
            emit1(OP_ADD);
        } else {
            if (*t == TY_STR || rt == TY_STR) die(cur()->line, "cannot subtract strings");
            emit1(OP_SUB);
        }
        *t = TY_INT;
    }
    return 0;
}
static int parse_shift(int *t) {
    if (parse_add(t) < 0) return -1;
    while (is_p("<<") || is_p(">>")) {
        int shl = cur()->text[0] == '<'; next();
        int rt;
        if (parse_add(&rt) < 0) return -1;
        if (*t == TY_STR || rt == TY_STR || *t == TY_FLOAT || rt == TY_FLOAT) die(cur()->line, "bitwise ops need int");
        emit1(shl ? OP_SHL : OP_SHR); *t = TY_INT;
    }
    return 0;
}
static int parse_rel(int *t) {
    if (parse_shift(t) < 0) return -1;
    while (is_p("<") || is_p("<=") || is_p(">") || is_p(">=")) {
        char op0 = cur()->text[0], op1 = cur()->text[1]; next();
        int rt;
        if (parse_shift(&rt) < 0) return -1;
        if (*t == TY_FLOAT || rt == TY_FLOAT) {
            if (*t != TY_FLOAT || rt != TY_FLOAT) die(cur()->line, "cannot compare double and int");
            int nid = op0 == '<' ? (op1 == '=' ? NAT_FLE : NAT_FLT) : (op1 == '=' ? NAT_FGE : NAT_FGT);
            emit1(OP_CALLN); emit32((uint32_t)nid);
            *t = TY_INT;
            continue;
        }
        if (*t == TY_STR || rt == TY_STR) {
            if (*t != TY_STR || rt != TY_STR) die(cur()->line, "cannot compare int and string");
            /* str_cmp(a,b) yields -1/0/1; compare with 0 */
            emit1(OP_CALLN); emit32(NAT_STR_CMP);
            emit1(OP_PUSH); emit32(0);
            emit1(op0 == '<' ? (op1 == '=' ? OP_LE : OP_LT) : (op1 == '=' ? OP_GE : OP_GT));
            *t = TY_INT;
            continue;
        }
        emit1(op0 == '<' ? (op1 == '=' ? OP_LE : OP_LT) : (op1 == '=' ? OP_GE : OP_GT));
        *t = TY_INT;
    }
    return 0;
}
static int parse_eq(int *t) {
    if (parse_rel(t) < 0) return -1;
    while (is_p("==") || is_p("!=")) {
        int ne = cur()->text[0] == '!'; next();
        int rt;
        if (parse_rel(&rt) < 0) return -1;
        if (*t == TY_FLOAT || rt == TY_FLOAT) {
            if (*t != TY_FLOAT || rt != TY_FLOAT) die(cur()->line, "cannot compare double and int");
            emit1(OP_CALLN); emit32(ne ? NAT_FNE : NAT_FEQ);
        } else if (*t == TY_STR || rt == TY_STR) {
            if (*t != TY_STR || rt != TY_STR) die(cur()->line, "cannot compare int and string");
            emit1(OP_CALLN); emit32(NAT_STR_EQ);
            if (ne) emit1(OP_LNOT);
        } else {
            emit1(ne ? OP_NE : OP_EQ);
        }
        *t = TY_INT;
    }
    return 0;
}
static int parse_band(int *t) {
    if (parse_eq(t) < 0) return -1;
    while (is_p("&")) {
        next();
        int rt;
        if (parse_eq(&rt) < 0) return -1;
        if (*t == TY_STR || rt == TY_STR || *t == TY_FLOAT || rt == TY_FLOAT) die(cur()->line, "bitwise ops need int");
        emit1(OP_BAND); *t = TY_INT;
    }
    return 0;
}
static int parse_bxor(int *t) {
    if (parse_band(t) < 0) return -1;
    while (is_p("^")) {
        next();
        int rt;
        if (parse_band(&rt) < 0) return -1;
        if (*t == TY_STR || rt == TY_STR || *t == TY_FLOAT || rt == TY_FLOAT) die(cur()->line, "bitwise ops need int");
        emit1(OP_BXOR); *t = TY_INT;
    }
    return 0;
}
static int parse_bor(int *t) {
    if (parse_bxor(t) < 0) return -1;
    while (is_p("|")) {
        next();
        int rt;
        if (parse_bxor(&rt) < 0) return -1;
        if (*t == TY_STR || rt == TY_STR || *t == TY_FLOAT || rt == TY_FLOAT) die(cur()->line, "bitwise ops need int");
        emit1(OP_BOR); *t = TY_INT;
    }
    return 0;
}
static int parse_and(int *t) {
    if (parse_bor(t) < 0) return -1;
    while (is_p("&&")) {
        next();
        if (*t == TY_STR || *t == TY_FLOAT) die(cur()->line, "&& needs int");
        uint32_t jfalse = emit_jmp(OP_JZ);
        int rt;
        if (parse_bor(&rt) < 0) return -1;
        if (rt == TY_STR || rt == TY_FLOAT) die(cur()->line, "&& needs int");
        uint32_t jfalse2 = emit_jmp(OP_JZ);
        emit1(OP_PUSH); emit32(1);
        uint32_t jend = emit_jmp(OP_JMP);
        patch_to(jfalse, here());
        patch_to(jfalse2, here());
        emit1(OP_PUSH); emit32(0);
        patch_to(jend, here());
        *t = TY_INT;
    }
    return 0;
}
static int parse_or(int *t) {
    if (parse_and(t) < 0) return -1;
    while (is_p("||")) {
        next();
        if (*t == TY_STR || *t == TY_FLOAT) die(cur()->line, "|| needs int");
        uint32_t jtrue = emit_jmp(OP_JNZ);
        int rt;
        if (parse_and(&rt) < 0) return -1;
        if (rt == TY_STR || rt == TY_FLOAT) die(cur()->line, "|| needs int");
        uint32_t jtrue2 = emit_jmp(OP_JNZ);
        emit1(OP_PUSH); emit32(0);
        uint32_t jend = emit_jmp(OP_JMP);
        patch_to(jtrue, here());
        patch_to(jtrue2, here());
        emit1(OP_PUSH); emit32(1);
        patch_to(jend, here());
        *t = TY_INT;
    }
    return 0;
}
static int parse_cond(int *t);
static int parse_cond_inner(int *t) {
    if (parse_or(t) < 0) return -1;
    while (is_p("?")) {
        int line = cur()->line;
        next();
        if (*t == TY_STR || *t == TY_SARR || *t == TY_FLOAT) die(line, "condition of '?:' must be int");
        uint32_t jf = emit_jmp(OP_JZ);
        int ta;
        if (parse_cond(&ta) < 0) return -1;
        expect(":");
        uint32_t je = emit_jmp(OP_JMP);
        patch_here(jf);
        int tb;
        if (parse_cond(&tb) < 0) return -1;
        patch_here(je);
        if (ta == tb) *t = ta;
        else if ((ta == TY_STR && tb == TY_SARR) || (ta == TY_SARR && tb == TY_STR)) *t = TY_STR;
        else die(line, "type mismatch in '?:' branches (%s vs %s)", tyname(ta), tyname(tb));
    }
    return 0;
}
/* Guard the recursive-descent chain against C stack exhaustion: each nesting
 * level of parentheses / ternary / unary goes through parse_cond again. */
static int g_expr_depth = 0;
static int parse_cond(int *t) {
    if (g_expr_depth >= CYAN_MAX_EXPR_DEPTH)
        die(cur()->line, "expression nesting too deep (max %d)", CYAN_MAX_EXPR_DEPTH);
    g_expr_depth++;
    int rc = parse_cond_inner(t);
    g_expr_depth--;
    return rc;
}
static int parse_expr(int *t) { return parse_cond(t); }

/* ---------------- statements ---------------- */
static int g_type_const = 0;
static int parse_type(void) {
    g_type_const = 0;
    if (is_kw("const")) { g_type_const = 1; next(); }
    int t = 0;
    if (is_kw("int") || is_kw("bool")) { next(); t = TY_INT; }
    else if (is_kw("double")) { next(); t = TY_FLOAT; }
    else if (is_kw("string")) { next(); t = TY_STR; }
    else if (is_kw("strings")) { next(); t = TY_SARR; }
    else if (is_kw("list")) { next(); t = TY_LIST; }
    else if (is_kw("map")) { next(); t = TY_MAP; }
    else if (is_kw("tuple")) { next(); t = TY_TUPLE; }
    else if (is_kw("char")) { next(); t = TY_INT; }
    else if (is_kw("short") || is_kw("long") || is_kw("unsigned") || is_kw("signed")) {
        while (is_kw("short") || is_kw("long") || is_kw("unsigned") || is_kw("signed") || is_kw("int") || is_kw("char")) next();
        t = TY_INT;
    }
    else if (is_kw("enum")) { next(); if (cur()->kind == TK_IDENT) next(); t = TY_INT; }
    else if (is_kw("struct") || is_kw("union")) {
        int isu = is_kw("union");
        next();
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected %s name", isu ? "union" : "struct");
        int si = find_struct(cur()->text);
        if (si < 0) die(cur()->line, "unknown %s '%s'", isu ? "union" : "struct", cur()->text);
        next();
        t = TY_STRUCT_BASE + si;
    }
    else if (is_kw("void")) { next(); t = TY_VOID; }
    else if (cur()->kind == TK_IDENT) {
        int k = 1, nsteps = 0;
        char qn[140];
        snprintf(qn, sizeof(qn), "%.63s", cur()->text);
        while (peek(k)->kind == TK_PUNCT && strcmp(peek(k)->text, "::") == 0 && peek(k + 1)->kind == TK_IDENT) {
            size_t nl = strlen(qn), tl = strlen(peek(k + 1)->text);
            if (nl + tl + 2 >= sizeof(qn)) die(cur()->line, "qualified name too long");
            memcpy(qn + nl, "::", 2);
            memcpy(qn + nl + 2, peek(k + 1)->text, tl + 1);
            k += 2; nsteps++;
        }
        int al = find_type_alias(qn);
        int si = al >= 0 ? -1 : find_struct(qn);
        if (al >= 0) { for (int j = 0; j <= nsteps * 2; j++) next(); t = al; }
        else if (si >= 0) { for (int j = 0; j <= nsteps * 2; j++) next(); t = TY_STRUCT_BASE + si; }
    }
    if (!t) die(cur()->line, "expected type but got '%s'", cur()->text);
    while (is_p("*")) { next(); t = ptr_to(t); }
    if (is_struct_ty(t) && !g_allow_incomplete && !g_structs[struct_of(t)].defined)
        die(cur()->line, "incomplete struct '%s' (define it first or use a pointer)", g_structs[struct_of(t)].name);
    return t;
}

/* typedef <type> <name>;  |  typedef struct [Tag] { ... } <name>; */
static void parse_struct_fields_into(int si, int is_union);
static void parse_typedef(void) {
    int line = cur()->line;
    next(); /* typedef */
    if (is_kw("struct") && (peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "{") == 0)) {
        next(); /* struct */
        if (g_nstructs >= MAX_STRUCTS) die(line, "too many structs (max %d)", MAX_STRUCTS);
        int si = g_nstructs++;
        StructDef *sd = &g_structs[si];
        memset(sd, 0, sizeof(*sd));
        snprintf(sd->name, sizeof(sd->name), "__anon_%d", si);
        parse_struct_fields_into(si, 0);
        g_structs[si].defined = 1;
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected typedef name");
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next(); expect(";");
        add_type_alias(nm, TY_STRUCT_BASE + si, line);
        return;
    }
    if (is_kw("struct") && peek(1)->kind == TK_IDENT && peek(2)->kind == TK_PUNCT && strcmp(peek(2)->text, "{") == 0) {
        next(); /* struct */
        char tag[64];
        snprintf(tag, sizeof(tag), "%.63s", cur()->text);
        next();
        ns_prefix_def(tag, sizeof(tag), line);
        if (find_struct(tag) >= 0) die(line, "duplicate struct '%s'", tag);
        if (g_nstructs >= MAX_STRUCTS) die(line, "too many structs (max %d)", MAX_STRUCTS);
        int si = g_nstructs++;
        StructDef *sd = &g_structs[si];
        memset(sd, 0, sizeof(*sd));
        snprintf(sd->name, sizeof(sd->name), "%s", tag);
        parse_struct_fields_into(si, 0);
        g_structs[si].defined = 1;
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected typedef name");
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next(); expect(";");
        add_type_alias(nm, TY_STRUCT_BASE + si, line);
        return;
    }
    g_allow_incomplete = 1;
    int ty = parse_type();
    g_allow_incomplete = 0;
    if (ty == TY_VOID) die(line, "typedef cannot alias void");
    if (cur()->kind != TK_IDENT) die(cur()->line, "expected typedef name");
    char nm[64];
    snprintf(nm, sizeof(nm), "%.63s", cur()->text);
    next(); expect(";");
    add_type_alias(nm, ty, line);
}

/* enum [Name] { A, B = 5, C };  — enumerators become compile-time int constants. */
static void parse_enum_def(void) {
    int line = cur()->line;
    next(); /* enum */
    if (cur()->kind == TK_IDENT) next(); /* optional tag: enums are plain ints */
    expect("{");
    int64_t nextval = 0;
    while (!is_p("}")) {
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected enumerator name");
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next();
        if (is_p("=")) {
            next();
            int64_t v;
            int e;
            if (!const_eval_from(tpos, &v, &e)) die(line, "enum value must be a constant expression");
            tpos = e;
            nextval = v;
        }
        add_const(nm, nextval);
        nextval++;
        if (is_p(",")) { next(); continue; }
        break;
    }
    expect("}");
    expect(";");
}

/* struct Name { type field; ... };  (structs; fields may be int, string, double, list, struct or pointers) */
static void parse_struct_fields_into(int si, int is_union) {
    StructDef *sd = &g_structs[si];
    sd->is_union = is_union;
    expect("{");
    while (!is_p("}")) {
        if (cur()->kind == TK_EOF) die(0, "unterminated struct '%s'", sd->name);
        int fty = parse_type();
        if (fty == TY_VOID) die(cur()->line, "struct field cannot be void");
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected field name");
        if (sd->nfields >= MAX_FIELDS) die(0, "too many fields in struct '%s' (max %d)", sd->name, MAX_FIELDS);
        snprintf(sd->fname[sd->nfields], sizeof(sd->fname[0]), "%.31s", cur()->text);
        if (find_field(sd, sd->fname[sd->nfields]) >= 0) die(cur()->line, "duplicate field '%s' in struct '%s'", cur()->text, sd->name);
        sd->ftype[sd->nfields] = fty;
        sd->foff[sd->nfields] = is_union ? 0 : sd->nfields;
        sd->nfields++;
        next();
        expect(";");
    }
    expect("}");
}

static void parse_struct_def_kw(int is_union) {
    int line = cur()->line;
    next(); /* struct / union */
    if (cur()->kind != TK_IDENT) die(line, "expected struct name");
    char name[64];
    snprintf(name, sizeof(name), "%.63s", cur()->text);
    next();
    ns_prefix_def(name, sizeof(name), line);
    int existing = -1;
    for (int i = 0; i < g_nstructs; i++) if (strcmp(g_structs[i].name, name) == 0) existing = i;
    if (is_p(";")) {
        /* forward declaration: struct Name; */
        next();
        if (existing >= 0) {
            if (g_structs[existing].defined) die(line, "duplicate struct '%s'", name);
            return;
        }
        if (g_nstructs >= MAX_STRUCTS) die(line, "too many structs (max %d)", MAX_STRUCTS);
        StructDef *sd = &g_structs[g_nstructs++];
        memset(sd, 0, sizeof(*sd));
        snprintf(sd->name, sizeof(sd->name), "%s", name);
        sd->defined = 0;
        return;
    }
    if (existing >= 0 && g_structs[existing].defined) die(line, "duplicate struct '%s'", name);
    int si;
    if (existing >= 0) si = existing;
    else {
        if (g_nstructs >= MAX_STRUCTS) die(line, "too many structs (max %d)", MAX_STRUCTS);
        si = g_nstructs++;
        memset(&g_structs[si], 0, sizeof(StructDef));
        snprintf(g_structs[si].name, sizeof(g_structs[si].name), "%s", name);
    }
    parse_struct_fields_into(si, is_union);
    g_structs[si].defined = 1;
    expect(";");
}
static void parse_struct_def(void) { parse_struct_def_kw(0); }

/* Index just past the '}' matching the '{' at open_pos. */
static int scan_brace(int open_pos) {
    int i = open_pos, depth = 0;
    while (i < ntok) {
        Tok *tk = &toks[i];
        if (tk->kind == TK_EOF) return i;
        if (tk->kind == TK_PUNCT && strcmp(tk->text, "{") == 0) depth++;
        else if (tk->kind == TK_PUNCT && strcmp(tk->text, "}") == 0) { depth--; if (depth == 0) return i + 1; }
        i++;
    }
    return i;
}
/* Number of comma-separated items between the braces at [open, close). */
static int count_brace_items(int open_pos, int close_pos) {
    if (close_pos <= open_pos + 2) return 0;
    int depth = 0, n = 1, last_comma = 0;
    for (int i = open_pos; i < close_pos; i++) {
        Tok *tk = &toks[i];
        if (tk->kind == TK_PUNCT && (strcmp(tk->text, "{") == 0 || strcmp(tk->text, "(") == 0 || strcmp(tk->text, "[") == 0)) depth++;
        else if (tk->kind == TK_PUNCT && (strcmp(tk->text, "}") == 0 || strcmp(tk->text, ")") == 0 || strcmp(tk->text, "]") == 0)) depth--;
        else if (depth == 1 && tk->kind == TK_PUNCT && strcmp(tk->text, ",") == 0) { n++; last_comma = (i == close_pos - 2); }
    }
    if (last_comma) n--;
    return n;
}

/* After OP_NEWOBJ leaves a fresh struct object on the stack, initialise every
 * `list` field with an empty list (fields start out zeroed, and a null list
 * handle would trap on first use).  One DUP per field keeps the object. */
static void emit_struct_list_inits(int ty) {
    if (!is_struct_ty(ty)) return;
    StructDef *sd = &g_structs[struct_of(ty)];
    for (int i = 0; i < sd->nfields; i++) {
        if (sd->ftype[i] == TY_LIST || sd->ftype[i] == TY_MAP) {
            emit1(OP_DUP);
            emit1(OP_CALLN); emit32((uint32_t)(sd->ftype[i] == TY_LIST ? NAT_LIST_NEW : NAT_MAP_NEW));
            emit1(OP_FSET); emit16((uint16_t)sd->foff[i]);
        } else if (is_struct_ty(sd->ftype[i])) {
            int sub = struct_of(sd->ftype[i]);
            emit1(OP_DUP);
            emit1(OP_PUSH); emit32((uint32_t)g_structs[sub].nfields);
            emit1(OP_NEWOBJ);
            emit_struct_list_inits(sd->ftype[i]);
            emit1(OP_FSET); emit16((uint16_t)sd->foff[i]);
        }
    }
}

static void parse_decl(void) {
    int line = cur()->line;
    int is_static = 0;
    if (is_kw("static")) { is_static = 1; next(); }
    int ty = parse_type();
    int decl_const = g_type_const;
    /* C-style function-pointer declarator: ret (*name)(params) */
    if (is_p("(") && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "*") == 0 &&
        peek(2)->kind == TK_IDENT && peek(3)->kind == TK_PUNCT && strcmp(peek(3)->text, ")") == 0) {
        next(); next();
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next(); expect(")");
        int pts[16];
        int np = parse_fnptr_params(pts);
        int sig = fnptr_sig_get(ty, np, pts);
        if (is_static) {
            char gtmp[160], gname[64];
            const char *fn = g_out ? g_out->name : "fn";
            snprintf(gtmp, sizeof(gtmp), "__static_%.40s_%.20s", fn, nm);
            snprintf(gname, sizeof(gname), "%.63s", gtmp);
            ns_prefix_def(gname, sizeof(gname), line);
            if (find_global(gname) >= 0) die(line, "redefinition of static variable '%s'", nm);
            globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
            snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", gname);
            globals[nglob].type = TY_FNPTR;
            globals[nglob].sig = sig;
            globals[nglob].idx = nglob;
            globals[nglob].is_const = 0;
            int gidx = nglob++;
            GInit gi; memset(&gi, 0, sizeof(gi));
            gi.gidx = gidx; gi.type = TY_FNPTR; gi.ival = 0;
            if (is_p("=")) {
                next();
                if (is_p("&")) next();
                if (cur()->kind != TK_IDENT) die(line, "static function pointer initializer must be a function name");
                int ffi = func_find(cur()->text);
                if (ffi < 0) die(line, "undefined function '%s'", cur()->text);
                next();
                gi.ival = ffi;
            }
            if (nginits < 512) ginits[nginits++] = gi;
            int slot = add_local(nm, TY_FNPTR, line);
            locals[slot].sig = sig; locals[slot].alias_gidx = gidx; locals[slot].used = 1;
            expect(";");
            return;
        }
        int slot = add_local(nm, TY_FNPTR, line);
        locals[slot].sig = sig;
        if (is_p("=")) {
            next();
            int et;
            if (parse_expr(&et) < 0) return;
            if (et != TY_FNPTR) die(line, "type mismatch in initializer of '%s': fnptr vs %s", nm, tyname(et));
        } else {
            emit_push_i64(0);
        }
        emit1(OP_STORE); emit16((uint16_t)slot);
        expect(";");
        return;
    }
    if (ty == TY_VOID) die(line, "variable cannot be void");
    for (;;) {
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected identifier in declaration");
        char name[64];
        strncpy(name, cur()->text, 63); name[63] = 0;
        next();
        if (is_static) {
            /* function-local static: a hidden global (__static_<func>_<name>) */
            char gname[64], gtmp[160];
            const char *fn = g_out ? g_out->name : "fn";
            snprintf(gtmp, sizeof(gtmp), "__static_%.40s_%.20s", fn, name);
            snprintf(gname, sizeof(gname), "%.63s", gtmp);
            ns_prefix_def(gname, sizeof(gname), line);
            if (find_global(gname) >= 0) die(line, "redefinition of static variable '%s'", name);
            globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
            snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", gname);
            globals[nglob].type = ty;
            globals[nglob].idx = nglob;
            globals[nglob].is_const = 0;
            globals[nglob].sig = -1;
            int gidx = nglob++;
            GInit gi; memset(&gi, 0, sizeof(gi));
            gi.gidx = gidx; gi.type = ty;
            if (is_p("[")) die(line, "static arrays are not supported");
            if (is_p("=")) {
                next();
                if (ty == TY_INT) {
                    int64_t v; int ke;
                    if (!const_eval_from(tpos, &v, &ke)) die(line, "static int initializer must be a constant expression");
                    tpos = ke; gi.ival = v;
                } else if (ty == TY_FLOAT) {
                    int neg = 0;
                    if (is_p("-")) { neg = 1; next(); }
                    if (cur()->kind != TK_NUM || !cur()->is_float) die(line, "static double initializer must be a float literal");
                    gi.ival = cur()->val;
                    if (neg) { double dv; memcpy(&dv, &gi.ival, 8); dv = -dv; memcpy(&gi.ival, &dv, 8); }
                    next();
                } else if (ty == TY_STR) {
                    if (cur()->kind != TK_STR) die(line, "static string initializer must be a literal");
                    memcpy(gi.sval, cur()->text, strlen(cur()->text) + 1);
                    next();
                } else if (ty == TY_LIST) {
                    gi.type = TY_LIST;
                } else {
                    die(line, "static variable of type %s cannot be initialized here", tyname(ty));
                }
            }
            if (nginits < 512) ginits[nginits++] = gi;
            int slot = add_local(name, ty, line);
            if (decl_const) locals[slot].is_const = 1;
            locals[slot].alias_gidx = gidx;
            locals[slot].used = 1;
            if (is_p(",")) { next(); continue; }
            break;
        }
        int slot = add_local(name, ty, line);
        if (decl_const) locals[slot].is_const = 1;
        if (is_struct_ty(ty)) {
            if (is_p("[")) {
                next();
                int64_t szv = -1;
                if (!is_p("]")) {
                    int se;
                    if (!const_eval_from(tpos, &szv, &se)) die(cur()->line, "array size must be a constant");
                    tpos = se;
                }
                expect("]");
                int has_init = 0;
                if (is_p("=")) {
                    next();
                    if (!is_p("{")) die(cur()->line, "expected '{' for struct array initializer");
                    int bpos = tpos;
                    int epos = scan_brace(bpos);
                    int nitems = count_brace_items(bpos, epos);
                    if (szv < 0) szv = nitems;
                    if (nitems > szv) die(line, "too many initializers for struct array '%s'", name);
                    has_init = 1;
                }
                if (szv < 0) die(line, "struct array '%s': size or initializer required", name);
                if (szv <= 0 || szv > 1024) die(line, "struct array size must be in 1..1024");
                uint32_t sz = (uint32_t)szv;
                int si = struct_of(ty);
                emit1(OP_PUSH); emit32(sz);
                emit1(OP_NEWARR);
                if (has_init) {
                    next(); /* { */
                    int idx = 0;
                    while (!is_p("}")) {
                        emit1(OP_DUP);
                        emit1(OP_PUSH); emit32((uint32_t)idx);
                        int at;
                        if (parse_expr(&at) < 0) return;
                        if (at != ty) die(line, "type mismatch in struct array initializer of '%s': expected %s, got %s", name, tyname(ty), tyname(at));
                        emit1(OP_CALLN); emit32((uint32_t)NAT_OBJ_COPY);
                        emit1(OP_ASTORE);
                        idx++;
                        if (is_p(",")) { next(); continue; }
                        break;
                    }
                    expect("}");
                } else {
                    for (uint32_t i = 0; i < sz; i++) {
                        emit1(OP_DUP);
                        emit1(OP_PUSH); emit32(i);
                        emit1(OP_PUSH); emit32((uint32_t)g_structs[si].nfields);
                        emit1(OP_NEWOBJ);
                        emit_struct_list_inits(ty);
                        emit1(OP_ASTORE);
                    }
                }
                emit1(OP_STORE); emit16((uint16_t)slot);
                locals[slot].type = structarr_ty(si);
                if (is_p(",")) { next(); continue; }
                break;
            }
            if (is_p("=")) {
                next();
                int et;
                if (parse_expr(&et) < 0) return;
                if (et != ty) die(line, "type mismatch in initializer of '%s': %s vs %s", name, tyname(ty), tyname(et));
                emit1(OP_CALLN); emit32((uint32_t)NAT_OBJ_COPY);
            } else {
                emit1(OP_PUSH); emit32((uint32_t)g_structs[struct_of(ty)].nfields);
                emit1(OP_NEWOBJ);
                emit_struct_list_inits(ty);
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
            if (is_p(",")) { next(); continue; }
            break;
        }
        if (ty == TY_MAP) {
            if (is_p("[")) die(line, "map variables cannot be sized with []");
            if (is_p("=")) {
                next();
                int et;
                if (parse_expr(&et) < 0) return;
                if (et != TY_MAP) die(line, "type mismatch in initializer of '%s': map vs %s", name, tyname(et));
            } else {
                emit1(OP_CALLN); emit32((uint32_t)NAT_MAP_NEW);
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
            if (is_p(",")) { next(); continue; }
            break;
        }
        if (ty == TY_TUPLE) {
            if (is_p("[")) die(line, "tuple variables cannot be sized with []");
            if (is_p("=")) {
                next();
                int et;
                if (parse_expr(&et) < 0) return;
                if (et != TY_TUPLE && et != TY_LIST) die(line, "type mismatch in initializer of '%s': tuple vs %s", name, tyname(et));
            } else {
                emit1(OP_PUSH); emit32(0);
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
            if (is_p(",")) { next(); continue; }
            break;
        }
        if (ty == TY_LIST) {
            if (is_p("[")) die(line, "list variables cannot be sized with []");
            if (is_p("=")) {
                next();
                int et;
                if (parse_expr(&et) < 0) return;
                if (et != TY_LIST) die(line, "type mismatch in initializer of '%s': list vs %s", name, tyname(et));
            } else {
                emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW);
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
            if (is_p(",")) { next(); continue; }
            break;
        }
        if (is_p("[")) {
            if (ty == TY_SARR) die(line, "strings variable '%s' cannot be sized with []", name);
            next();
            int64_t szv = -1;
            if (!is_p("]")) {
                int se;
                if (!const_eval_from(tpos, &szv, &se)) die(cur()->line, "array size must be a constant");
                tpos = se;
            }
            expect("]");
            int elem_ty = (ty == TY_STR) ? TY_STR : (ty == TY_FLOAT) ? TY_FLOAT : TY_INT;
            int has_init = 0;
            if (is_p("=")) {
                next();
                if (!is_p("{")) die(cur()->line, "expected '{' for array initializer");
                int bpos = tpos;
                int epos = scan_brace(bpos);
                int nitems = count_brace_items(bpos, epos);
                if (szv < 0) szv = nitems;
                if (nitems > szv) die(line, "too many initializers for array '%s' (%d > %d)", name, nitems, (int)szv);
                has_init = 1;
            }
            if (szv < 0) die(line, "array '%s': size or initializer required", name);
            if (szv > (1 << 24)) die(line, "array size too large");
            uint32_t sz = (uint32_t)szv;
            if (ty == TY_STR) locals[slot].type = TY_SARR; /* string name[N] = array of strings */
            if (ty == TY_FLOAT) locals[slot].type = TY_FARR; /* double name[N] */
            emit1(OP_PUSH); emit32(sz);
            emit1(OP_NEWARR);
            if (has_init) {
                next(); /* { */
                int idx = 0;
                while (!is_p("}")) {
                    emit1(OP_DUP);
                    emit1(OP_PUSH); emit32((uint32_t)idx);
                    int at;
                    if (parse_expr(&at) < 0) return;
                    if (at != elem_ty) die(line, "type mismatch in array initializer of '%s': expected %s, got %s", name, tyname(elem_ty), tyname(at));
                    emit1(OP_ASTORE);
                    idx++;
                    if (is_p(",")) { next(); continue; }
                    break;
                }
                expect("}");
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
        } else if (is_p("=")) {
            next();
            int cstart = tpos;
            int et;
            if (parse_expr(&et) < 0) return;
            int cend = tpos;
            if (et != ty) {
                if (ty == TY_STR && et == TY_SARR) locals[slot].type = TY_SARR; /* string s = str_split(...) */
                else if (ty == TY_SARR && et == TY_INT) { /* allow an int-handle array, stays SARR */ }
                else die(line, "type mismatch in initializer of '%s': %s vs %s", name, tyname(ty), tyname(et));
            }
            if (decl_const && ty == TY_INT) {
                int64_t cv;
                int ce;
                if (const_eval_from(cstart, &cv, &ce) && ce == cend) add_const(name, cv);
            }
            emit1(OP_STORE); emit16((uint16_t)slot);
        }
        if (is_p(",")) { next(); continue; }
        break;
    }
    expect(";");
}

static int is_compound_op(const char *s) {
    static const char *ops[] = { "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", NULL };
    for (int i = 0; ops[i]; i++) if (strcmp(s, ops[i]) == 0) return 1;
    return 0;
}
static void emit_compound(const char *op, int lt, int rt, int line) {
    if (strcmp(op, "+=") == 0 && lt == TY_STR && rt == TY_STR) {
        emit1(OP_CALLN); emit32((uint32_t)NAT_STR_APPEND); return;
    }
    if (lt == TY_FLOAT || rt == TY_FLOAT) {
        if (lt != TY_FLOAT || rt != TY_FLOAT) die(line, "operator '%s' cannot mix double and %s", op, tyname(rt));
        int nid = strcmp(op, "+=") == 0 ? NAT_FADD : strcmp(op, "-=") == 0 ? NAT_FSUB :
                  strcmp(op, "*=") == 0 ? NAT_FMUL : strcmp(op, "/=") == 0 ? NAT_FDIV : 0;
        if (!nid) die(line, "operator '%s' is not defined for double", op);
        emit1(OP_CALLN); emit32((uint32_t)nid); return;
    }
    if (!((lt == TY_INT && rt == TY_INT) || (lt == TY_STR && rt == TY_STR && strcmp(op, "+=") == 0)))
        die(line, "operator '%s' cannot be applied to %s and %s", op, tyname(lt), tyname(rt));
    if (strcmp(op, "+=") == 0) emit1(OP_ADD);
    else if (strcmp(op, "-=") == 0) emit1(OP_SUB);
    else if (strcmp(op, "*=") == 0) emit1(OP_MUL);
    else if (strcmp(op, "/=") == 0) emit1(OP_DIV);
    else if (strcmp(op, "%=") == 0) emit1(OP_MOD);
    else if (strcmp(op, "&=") == 0) emit1(OP_BAND);
    else if (strcmp(op, "|=") == 0) emit1(OP_BOR);
    else if (strcmp(op, "^=") == 0) emit1(OP_BXOR);
    else if (strcmp(op, "<<=") == 0) emit1(OP_SHL);
    else if (strcmp(op, ">>=") == 0) emit1(OP_SHR);
    else die(line, "unknown compound operator '%s'", op);
}

/* Parses `x.f = e`, `x.f += e`, `x.f++`, `p->f = e` ... ; returns 0 if the
 * tokens are not a field assignment (caller handles plain expressions). */
static int parse_field_assign(void) {
    int ln = cur()->line;
    char nm[64];
    snprintf(nm, sizeof(nm), "%.63s", cur()->text);
    int arrow = strcmp(peek(1)->text, "->") == 0;
    if (peek(2)->kind != TK_IDENT) return 0;
    int oi = tpos + 3;
    while (oi + 1 < ntok && toks[oi].kind == TK_PUNCT &&
           (strcmp(toks[oi].text, ".") == 0 || strcmp(toks[oi].text, "->") == 0) &&
           toks[oi + 1].kind == TK_IDENT) oi += 2;
    if (oi >= ntok) return 0;
    Tok *opk = &toks[oi];
    if (opk->kind != TK_PUNCT) return 0;
    const char *op = opk->text;
    int is_idx = strcmp(op, "[") == 0; /* s.items[i] = v */
    int is_simple = strcmp(op, "=") == 0;
    int is_incdec = strcmp(op, "++") == 0 || strcmp(op, "--") == 0;
    int is_comp = is_compound_op(op);
    if (!is_idx && !is_simple && !is_incdec && !is_comp) return 0;
    if (var_is_const(nm)) die(ln, "cannot modify const variable '%s'", nm);
    int vt = var_type_of(nm);
    if (!vt) die(ln, "undefined variable '%s'", nm);
    if (arrow) {
        if (!is_ptr_ty(vt) || !is_struct_ty(ptr_base(vt)))
            die(ln, "'%s' is not a pointer to a struct (%s)", nm, tyname(vt));
    } else if (!is_struct_ty(vt)) {
        die(ln, "'%s' is not a struct variable (%s)", nm, tyname(vt));
    }
    next(); /* ident */
    int tmp;
    var_load(nm, ln, &tmp);
    if (arrow) { emit1(OP_PLOAD); vt = ptr_base(vt); }
    next(); /* . or -> */
    StructDef *sd = &g_structs[struct_of(vt)];
    int fi = find_field(sd, cur()->text);
    if (fi < 0) die(cur()->line, "struct '%s' has no field '%s'", sd->name, cur()->text);
    next();
    /* nested field chains: a.b.c = e, p->b.c = e, a.b->c = e */
    while (is_p(".") || is_p("->")) {
        int arrow2 = is_p("->");
        int nf = sd->ftype[fi];
        if (arrow2) {
            if (!is_ptr_ty(nf) || !is_struct_ty(ptr_base(nf)))
                die(ln, "field '%s' is not a pointer to a struct (%s)", sd->fname[fi], tyname(nf));
        } else if (!is_struct_ty(nf)) {
            die(ln, "field '%s' is not a struct (%s)", sd->fname[fi], tyname(nf));
        }
        emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        if (arrow2) { emit1(OP_PLOAD); sd = &g_structs[struct_of(ptr_base(nf))]; }
        else sd = &g_structs[struct_of(nf)];
        next();
        if (cur()->kind != TK_IDENT) die(ln, "expected field name after '.'");
        fi = find_field(sd, cur()->text);
        if (fi < 0) die(ln, "struct '%s' has no field '%s'", sd->name, cur()->text);
        next();
    }
    int fty = sd->ftype[fi];
    if (fty == TY_LIST && is_p("[")) {
        emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        next(); /* [ */
        int it;
        if (parse_expr(&it) < 0) return 1;
        if (it != TY_INT) die(ln, "list index must be int");
        expect("]");
        if (strcmp(cur()->text, "=") != 0) die(ln, "list elements only support '=' assignment (use list_set(xs, i, v))");
        next();
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_SET);
        emit1(OP_POP);
        return 1;
    }
    if (is_idx) die(ln, "only list fields support subscript assignment (field '%s')", sd->fname[fi]);
    if (is_simple) {
        next();
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        if (rt != fty)
            if (!(is_ptr_ty(fty) && rt == TY_INT))
                die(ln, "type mismatch assigning to field '%s': expected %s, got %s", sd->fname[fi], tyname(fty), tyname(rt));
        if (is_struct_ty(fty)) { emit1(OP_CALLN); emit32((uint32_t)NAT_OBJ_COPY); }
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    } else if (is_comp) {
        next();
        emit1(OP_DUP); emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        emit_compound(op, fty, rt, ln);
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    } else {
        next();
        if (fty != TY_INT) die(ln, "field '%s' cannot be incremented/decremented (not int)", sd->fname[fi]);
        emit1(OP_DUP); emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        emit1(OP_PUSH); emit32(1);
        emit1(op[0] == '-' ? OP_SUB : OP_ADD);
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    }
    return 1;
}

/* Parses `*p = e` / `*p += e`; caller checked the token pattern. */
static int parse_ptr_store(void) {
    int ln = cur()->line;
    next(); /* * */
    char nm[64];
    snprintf(nm, sizeof(nm), "%.63s", cur()->text);
    next();
    int pty = var_type_of(nm);
    if (!is_ptr_ty(pty)) die(ln, "'%s' is not a pointer (%s)", nm, tyname(pty));
    if (var_is_const(nm)) die(ln, "cannot modify const variable '%s'", nm);
    const char *op = cur()->text;
    int simple = strcmp(op, "=") == 0;
    next();
    int base = ptr_base(pty);
    int tmp;
    if (simple) {
        var_load(nm, ln, &tmp);          /* [addr, value] */
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        if (rt != base)
            die(ln, "type mismatch assigning through pointer: expected %s, got %s", tyname(base), tyname(rt));
        emit1(OP_PSTORE);
        return 1;
    }
    var_load(nm, ln, &tmp);
    emit1(OP_DUP);
    emit1(OP_PLOAD);
    int rt;
    if (parse_expr(&rt) < 0) return 1;
    emit_compound(op, base, rt, ln);
    emit1(OP_PSTORE);
    return 1;
}

/* Given the token index of a '[', return the token index just after its ']'. */
static int scan_matching(int open_pos) {
    int i = open_pos, depth = 0;
    while (i < ntok) {
        Tok *tk = &toks[i];
        if (tk->kind == TK_EOF) return i;
        if (tk->kind == TK_PUNCT && tk->text[0] == '[' && tk->text[1] == 0) depth++;
        else if (tk->kind == TK_PUNCT && tk->text[0] == ']' && tk->text[1] == 0) {
            depth--;
            if (depth == 0) return i + 1;
        }
        i++;
    }
    return i;
}

/* Parses `arr[i].f = e`, `arr[i].f += e`, `arr[i].f++` for a struct array. */
static int parse_structarr_field_assign(void) {
    int ln = cur()->line;
    char nm[64];
    snprintf(nm, sizeof(nm), "%.63s", cur()->text);
    next(); /* ident */
    int vt = var_type_of(nm);
    if (!vt || !is_structarr_ty(vt)) die(ln, "'%s' is not a struct array", nm);
    if (var_is_const(nm)) die(ln, "cannot modify const variable '%s'", nm);
    int si = structarr_of(vt);
    next(); /* [ */
    int tmp;
    var_load(nm, ln, &tmp);      /* [arr] */
    int it;
    if (parse_expr(&it) < 0) return 1;
    if (it != TY_INT) die(ln, "struct array index must be int");
    expect("]");
    expect(".");
    if (cur()->kind != TK_IDENT) die(ln, "expected field name after '.'");
    StructDef *sd = &g_structs[si];
    int fi = find_field(sd, cur()->text);
    if (fi < 0) die(ln, "struct '%s' has no field '%s'", sd->name, cur()->text);
    next();
    emit1(OP_ALOAD);            /* [obj] */
    int fty = sd->ftype[fi];
    const char *op = cur()->text;
    int is_simple = strcmp(op, "=") == 0;
    int is_comp = is_compound_op(op);
    int is_incdec = strcmp(op, "++") == 0 || strcmp(op, "--") == 0;
    if (!is_simple && !is_comp && !is_incdec) die(ln, "expected assignment operator after field '%s'", sd->fname[fi]);
    if (is_simple) {
        next();
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        if (rt != fty && !(is_ptr_ty(fty) && rt == TY_INT)) die(ln, "type mismatch assigning to field '%s': expected %s, got %s", sd->fname[fi], tyname(fty), tyname(rt));
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    } else if (is_comp) {
        next();
        emit1(OP_DUP); emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        int rt;
        if (parse_expr(&rt) < 0) return 1;
        emit_compound(op, fty, rt, ln);
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    } else {
        next();
        if (fty != TY_INT) die(ln, "field '%s' cannot be incremented/decremented (not int)", sd->fname[fi]);
        emit1(OP_DUP); emit1(OP_FGET); emit16((uint16_t)sd->foff[fi]);
        emit1(OP_PUSH); emit32(1);
        emit1(op[0] == '-' ? OP_SUB : OP_ADD);
        emit1(OP_FSET); emit16((uint16_t)sd->foff[fi]);
    }
    return 1;
}

static void emit_incdec(const char *nm, int dec, int line, int consume_postfix) {
    if (var_is_const(nm)) die(line, "cannot modify const variable '%s'", nm);
    if (var_type_of(nm) == TY_LIST) die(line, "cannot use ++/-- on list elements (use list_set(xs, i, v))");
    if (is_p("[")) {
        if (var_type_of(nm) == TY_STR)
            die(line, "cannot index string variable '%s' with [] (use char_at(%s, i))", nm, nm);
        next();
        int it;
        if (parse_expr(&it) < 0) return;
        if (it != TY_INT) die(line, "array index must be int");
        expect("]");
        int td = g_tmpdepth++;
        int ta = hidden_slot("a", td), ti = hidden_slot("i", td), tv = hidden_slot("v", td);
        emit1(OP_STORE); emit16((uint16_t)ti);
        int vt;
        var_load(nm, line, &vt);
        emit1(OP_STORE); emit16((uint16_t)ta);
        if (vt == TY_SARR) die(line, "cannot increment string array element");
        emit1(OP_LOAD); emit16((uint16_t)ta);
        emit1(OP_LOAD); emit16((uint16_t)ti);
        emit1(OP_ALOAD);
        emit1(OP_PUSH); emit32(1);
        emit1(dec ? OP_SUB : OP_ADD);
        emit1(OP_STORE); emit16((uint16_t)tv);
        emit1(OP_LOAD); emit16((uint16_t)ta);
        emit1(OP_LOAD); emit16((uint16_t)ti);
        emit1(OP_LOAD); emit16((uint16_t)tv);
        emit1(OP_ASTORE);
        g_tmpdepth--;
        if (consume_postfix) next();
        return;
    }
    int vt;
    var_load(nm, line, &vt);
    if (vt != TY_INT) die(line, "'%s' cannot be %s (not an int)", nm, dec ? "decremented" : "incremented");
    emit1(OP_PUSH); emit32(1);
    emit1(dec ? OP_SUB : OP_ADD);
    var_store(nm);
}

static int try_parse_assign(void) {
    if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "::") == 0 &&
        peek(2)->kind == TK_IDENT) {
        int k = 3;
        Tok *opk = peek(k);
        while (opk->kind == TK_PUNCT && strcmp(opk->text, "::") == 0 && peek(k + 1)->kind == TK_IDENT) { k += 2; opk = peek(k); }
        const char *qop = opk->text;
        int qsimple = opk->kind == TK_PUNCT && strcmp(qop, "=") == 0;
        int qcomp = opk->kind == TK_PUNCT && is_compound_op(qop);
        int qinc = opk->kind == TK_PUNCT && (strcmp(qop, "++") == 0 || strcmp(qop, "--") == 0);
        if (qsimple || qcomp || qinc) {
            char nm[64];
            int ln = cur()->line;
            snprintf(nm, sizeof(nm), "%.63s", cur()->text);
            int steps = (k - 1) / 2;
            for (int j = 0; j < steps; j++) {
                size_t nl = strlen(nm), tl = strlen(peek(2 + j * 2)->text);
                if (nl + tl + 2 >= sizeof(nm)) die(ln, "qualified name too long");
                memcpy(nm + nl, "::", 2);
                memcpy(nm + nl + 2, peek(2 + j * 2)->text, tl + 1);
            }
            if (var_is_const(nm)) die(ln, "cannot assign to const variable '%s'", nm);
            for (int j = 0; j <= k; j++) next();
            if (qsimple) {
                int vt;
                if (parse_expr(&vt) < 0) return 1;
                int cur_ty = var_type_of(nm);
                if (!cur_ty) die(ln, "undefined variable '%s'", nm);
                if (vt != cur_ty) {
                    if (cur_ty == TY_STR && vt == TY_SARR) { /* handle assignment */ }
                    else if (!(is_ptr_ty(cur_ty) && vt == TY_INT)) die(ln, "type mismatch assigning to '%s': expected %s, got %s", nm, tyname(cur_ty), tyname(vt));
                }
                if (is_struct_ty(cur_ty)) { emit1(OP_CALLN); emit32((uint32_t)NAT_OBJ_COPY); }
                var_store(nm);
                return 1;
            }
            if (qinc) {
                int lt;
                var_load(nm, ln, &lt);
                emit1(OP_PUSH); emit32(1);
                emit1(qop[0] == '-' ? OP_SUB : OP_ADD);
                var_store(nm);
                return 1;
            }
            int td = g_tmpdepth++;
            int tr = hidden_slot("r", td);
            int rt;
            if (parse_expr(&rt) < 0) { g_tmpdepth--; return 1; }
            emit1(OP_STORE); emit16((uint16_t)tr);
            int lt;
            var_load(nm, ln, &lt);
            emit1(OP_LOAD); emit16((uint16_t)tr);
            emit_compound(qop, lt, rt, ln);
            var_store(nm);
            g_tmpdepth--;
            return 1;
        }
    }
    if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT &&
        (strcmp(peek(1)->text, ".") == 0 || strcmp(peek(1)->text, "->") == 0))
        return parse_field_assign();
    if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "[") == 0) {
        int svt = var_type_of(cur()->text);
        if (is_structarr_ty(svt)) {
            int after = scan_matching(tpos + 1);
            if (after < ntok && toks[after].kind == TK_PUNCT && strcmp(toks[after].text, ".") == 0)
                return parse_structarr_field_assign();
        }
    }
    if (is_p("*") && peek(1)->kind == TK_IDENT && peek(2)->kind == TK_PUNCT &&
        (strcmp(peek(2)->text, "=") == 0 || is_compound_op(peek(2)->text)))
        return parse_ptr_store();
    /* prefix ++/--: ++x; --a[i]; */
    if ((is_p("++") || is_p("--")) && peek(1)->kind == TK_IDENT) {
        int dec = cur()->text[0] == '-';
        int line = cur()->line;
        next();
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next();
        emit_incdec(nm, dec, line, 0);
        return 1;
    }
    /* postfix x++ / x-- */
    if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT &&
        (strcmp(peek(1)->text, "++") == 0 || strcmp(peek(1)->text, "--") == 0)) {
        int dec = peek(1)->text[0] == '-';
        int line = cur()->line;
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next(); next();
        emit_incdec(nm, dec, line, 0);
        return 1;
    }
    if (cur()->kind != TK_IDENT) return 0;
    Tok *p1 = peek(1);
    if (p1->kind == TK_PUNCT && (strcmp(p1->text, "=") == 0 || is_compound_op(p1->text))) {
        char nm[64];
        int ln = cur()->line;
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        const char *op = p1->text;
        if (var_is_const(nm)) die(ln, "cannot assign to const variable '%s'", nm);
        next(); next();
        if (strcmp(op, "=") == 0) {
            int vt;
            if (parse_expr(&vt) < 0) return 1;
            int cur_ty = var_type_of(nm);
            if (!cur_ty) die(ln, "undefined variable '%s'", nm);
            if (vt != cur_ty) {
                if (cur_ty == TY_STR && vt == TY_SARR) {
                    int li = find_local(nm);
                    if (li >= 0) locals[li].type = TY_SARR;
                } else if (cur_ty == TY_SARR && vt == TY_STR) {
                    /* assigning a string handle to a strings variable: keep type */
                } else {
                    if (!(is_ptr_ty(cur_ty) && vt == TY_INT)) die(ln, "type mismatch assigning to '%s': expected %s, got %s", nm, tyname(cur_ty), tyname(vt));
                }
            }
            if (is_struct_ty(cur_ty)) { emit1(OP_CALLN); emit32((uint32_t)NAT_OBJ_COPY); }
            var_store(nm);
            return 1;
        }
        int td = g_tmpdepth++;
        int tr = hidden_slot("r", td);
        int rt;
        if (parse_expr(&rt) < 0) { g_tmpdepth--; return 1; }
        emit1(OP_STORE); emit16((uint16_t)tr);
        int lt;
        var_load(nm, ln, &lt);
        emit1(OP_LOAD); emit16((uint16_t)tr);
        emit_compound(op, lt, rt, ln);
        var_store(nm);
        g_tmpdepth--;
        return 1;
    }
    if (p1->kind == TK_PUNCT && strcmp(p1->text, "[") == 0) {
        int after = scan_matching(tpos + 1);
        Tok *nx = &toks[after < ntok ? after : ntok - 1];
        int is_assign = nx->kind == TK_PUNCT && (strcmp(nx->text, "=") == 0 || is_compound_op(nx->text));
        int is_postfix = nx->kind == TK_PUNCT && (strcmp(nx->text, "++") == 0 || strcmp(nx->text, "--") == 0);
        if (!is_assign && !is_postfix) return 0;
        char nm[64];
        int ln = cur()->line;
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        if (var_is_const(nm)) die(ln, "cannot modify const variable '%s'", nm);
        if (var_type_of(nm) == TY_STR) {
            if (is_postfix) die(ln, "cannot use ++/-- on a string element");
            next(); next(); /* ident '[' */
            int td = g_tmpdepth++;
            int ti = hidden_slot("si", td), tv = hidden_slot("sv", td);
            int it;
            if (parse_expr(&it) < 0) { g_tmpdepth--; return 1; }
            if (it != TY_INT) die(ln, "string index must be int");
            expect("]");
            const char *sop = cur()->text;
            int ssimple = strcmp(sop, "=") == 0;
            int scomp = is_compound_op(sop);
            if (!ssimple && !scomp) die(ln, "expected '=' after string element");
            next();
            emit1(OP_STORE); emit16((uint16_t)ti);
            int rvt;
            if (parse_expr(&rvt) < 0) { g_tmpdepth--; return 1; }
            if (rvt != TY_INT) die(ln, "string element value must be int");
            emit1(OP_STORE); emit16((uint16_t)tv);
            if (scomp) {
                int tmp;
                var_load(nm, ln, &tmp);
                emit1(OP_LOAD); emit16((uint16_t)ti);
                emit1(OP_CALLN); emit32((uint32_t)NAT_CHAR_AT);
                emit1(OP_LOAD); emit16((uint16_t)tv);
                emit_compound(sop, TY_INT, rvt, ln);
                emit1(OP_STORE); emit16((uint16_t)tv);
            }
            int tmp2;
            var_load(nm, ln, &tmp2);
            emit1(OP_LOAD); emit16((uint16_t)ti);
            emit1(OP_LOAD); emit16((uint16_t)tv);
            emit1(OP_CALLN); emit32((uint32_t)NAT_STR_SET);
            var_store(nm);
            g_tmpdepth--;
            return 1;
        }
        if (var_type_of(nm) == TY_LIST) {
            if (is_postfix) die(ln, "cannot use ++/-- on a list element");
            next(); next(); /* ident '[' */
            int vt;
            var_load(nm, ln, &vt);
            int it;
            if (parse_expr(&it) < 0) return 1;
            if (it != TY_INT) die(ln, "list index must be int");
            expect("]");
            if (strcmp(cur()->text, "=") != 0) die(ln, "list elements only support '=' assignment (use list_set(%s, i, v))", nm);
            next();
            int rt;
            if (parse_expr(&rt) < 0) return 1;
            emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_SET);
            emit1(OP_POP);
            return 1;
        }
        if (is_postfix) {
            int dec = nx->text[0] == '-';
            next(); /* ident; cur is now '[' */
            emit_incdec(nm, dec, ln, 1);
            return 1;
        }
        next(); next();
        int it;
        if (parse_expr(&it) < 0) return 1;
        if (it != TY_INT) die(ln, "array index must be int");
        expect("]");
        const char *op = cur()->text;
        int simple = strcmp(op, "=") == 0;
        next();
        int td = g_tmpdepth++;
        int ta = hidden_slot("a", td), ti = hidden_slot("i", td), tv = hidden_slot("v", td);
        emit1(OP_STORE); emit16((uint16_t)ti);
        int vt;
        var_load(nm, ln, &vt);
        emit1(OP_STORE); emit16((uint16_t)ta);
        int et = (vt == TY_SARR) ? TY_STR : (vt == TY_FARR) ? TY_FLOAT : is_structarr_ty(vt) ? (TY_STRUCT_BASE + structarr_of(vt)) : TY_INT;
        int rt;
        if (parse_expr(&rt) < 0) { g_tmpdepth--; return 1; }
        emit1(OP_STORE); emit16((uint16_t)tv);
        if (simple) {
            if (rt != et)
                die(ln, "type mismatch assigning to %s element: expected %s, got %s", nm, tyname(et), tyname(rt));
            emit1(OP_LOAD); emit16((uint16_t)ta);
            emit1(OP_LOAD); emit16((uint16_t)ti);
            emit1(OP_LOAD); emit16((uint16_t)tv);
            emit1(OP_ASTORE);
        } else {
            emit1(OP_LOAD); emit16((uint16_t)ta);
            emit1(OP_LOAD); emit16((uint16_t)ti);
            emit1(OP_ALOAD);
            emit1(OP_LOAD); emit16((uint16_t)tv);
            emit_compound(op, et, rt, ln);
            emit1(OP_STORE); emit16((uint16_t)tv);
            emit1(OP_LOAD); emit16((uint16_t)ta);
            emit1(OP_LOAD); emit16((uint16_t)ti);
            emit1(OP_LOAD); emit16((uint16_t)tv);
            emit1(OP_ASTORE);
        }
        g_tmpdepth--;
        return 1;
    }
    return 0;
}

/* Record the source line of the instruction about to be emitted (only when it
 * differs from the previous entry) so runtime traps can report a line number. */
static void mark_line(int line) {
    Func *f = g_out;
    if (!f) return;
    if (f->nlines > 0 && f->line_ln[f->nlines - 1] == (uint32_t)line) return;
    if (f->nlines == f->caplines) {
        int nc = f->caplines ? f->caplines * 2 : 64;
        f->line_pc = (uint32_t *)realloc(f->line_pc, (size_t)nc * 4);
        f->line_ln = (uint32_t *)realloc(f->line_ln, (size_t)nc * 4);
        f->caplines = nc;
    }
    f->line_pc[f->nlines] = f->len;
    f->line_ln[f->nlines] = (uint32_t)line;
    f->nlines++;
}

/* try { ... } catch (e) { ... }
 * Recoverable errors (throw(msg) and failing I/O builtins) set a pending error
 * instead of aborting.  Every statement compiled inside a try body is followed
 * by an err_get() check that jumps to the catch handler; catch receives the
 * message in e (string) and clears the error. */
static void parse_try_stmt(void) {
    int line = cur()->line;
    next(); /* try */
    if (!is_p("{")) die(line, "expected '{' after 'try'");
    if (g_try_cur >= 16) die(line, "too many nested try blocks (max 16)");
    emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_CLEAR);
    g_try_cur++;
    g_try_nj[g_try_cur - 1] = 0;
    parse_block();
    g_try_cur--;
    uint32_t jok = emit_jmp(OP_JMP);
    for (int i = 0; i < g_try_nj[g_try_cur]; i++) patch_here(g_try_jmps[g_try_cur][i]);
    if (!is_kw("catch")) die(line, "expected 'catch' after try block");
    next();
    int hasvar = 0;
    char cv[64];
    cv[0] = 0;
    if (is_p("(")) {
        next();
        if (cur()->kind != TK_IDENT) die(cur()->line, "expected identifier in catch clause");
        snprintf(cv, sizeof(cv), "%.63s", cur()->text);
        next();
        expect(")");
        hasvar = 1;
    }
    int saved_n = nlocals;
    g_scope_cur++;
    if (hasvar) {
        int slot = add_local(cv, TY_STR, line);
        emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_MSG);
        emit1(OP_STORE); emit16((uint16_t)slot);
    }
    emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_CLEAR);
    parse_block();
    g_scope_cur--;
    nlocals = saved_n;
    patch_here(jok);
}

static void parse_stmt_inner(void);
static void parse_stmt(void) {
    parse_stmt_inner();
    if (g_try_cur > 0) {
        emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_GET);
        uint32_t j = emit_jmp(OP_JNZ);
        if (g_try_nj[g_try_cur - 1] < TRY_MAX_JUMPS) g_try_jmps[g_try_cur - 1][g_try_nj[g_try_cur - 1]++] = j;
    }
}
static int nested_func_start(void) {
    int k = tpos;
    Tok *t0 = &toks[k];
    if (t0->kind == TK_KW) {
        const char *kw = t0->text;
        int isty = (!strcmp(kw, "int") || !strcmp(kw, "void") || !strcmp(kw, "double") || !strcmp(kw, "string") ||
                    !strcmp(kw, "bool") || !strcmp(kw, "char") || !strcmp(kw, "long") || !strcmp(kw, "short") ||
                    !strcmp(kw, "unsigned") || !strcmp(kw, "signed") || !strcmp(kw, "list") || !strcmp(kw, "map") ||
                    !strcmp(kw, "const") || !strcmp(kw, "static") || !strcmp(kw, "inline"));
        if (strcmp(kw, "struct") == 0 || strcmp(kw, "union") == 0) {
            if (toks[k + 1].kind != TK_IDENT) return 0;
            k += 2;
        } else if (!isty) return 0;
        else {
            while (toks[k].kind == TK_KW && (!strcmp(toks[k].text, "int") || !strcmp(toks[k].text, "char") ||
                   !strcmp(toks[k].text, "long") || !strcmp(toks[k].text, "short") || !strcmp(toks[k].text, "unsigned") ||
                   !strcmp(toks[k].text, "signed") || !strcmp(toks[k].text, "const") || !strcmp(toks[k].text, "static") ||
                   !strcmp(toks[k].text, "inline"))) k++;
        }
    } else if (t0->kind == TK_IDENT && find_type_alias(t0->text) >= 0) {
        k++;
    } else return 0;
    while (toks[k].kind == TK_PUNCT && strcmp(toks[k].text, "*") == 0) k++;
    if (toks[k].kind != TK_IDENT) return 0;
    if (toks[k + 1].kind != TK_PUNCT || strcmp(toks[k + 1].text, "(") != 0) return 0;
    int depth = 0, j = k + 1;
    while (j < ntok && toks[j].kind != TK_EOF) {
        if (toks[j].kind == TK_PUNCT && strcmp(toks[j].text, "(") == 0) depth++;
        else if (toks[j].kind == TK_PUNCT && strcmp(toks[j].text, ")") == 0) { depth--; if (depth == 0) break; }
        j++;
    }
    if (j + 1 < ntok && toks[j + 1].kind == TK_PUNCT && toks[j + 1].text[0] == '{') return 1;
    return 0;
}

static void parse_function(int rettype);
static int g_nested_counter = 0;
static void parse_nested_func(void) {
    int line = cur()->line;
    while (is_kw("static") || is_kw("inline")) next();
    int retty = parse_type();
    if (cur()->kind != TK_IDENT) die(line, "expected nested function name");
    char plain[64];
    snprintf(plain, sizeof(plain), "%.63s", cur()->text);
    int ofi = g_out ? (int)(g_out - funcs) : -1;
    char mangled[160];
    snprintf(mangled, sizeof(mangled), "__nested_%d_%d_%s", ofi, g_nested_counter++, plain);
    int nfi = func_idx(mangled);
    if (g_nnalias >= 32) die(line, "too many nested functions");
    snprintf(g_nalias[g_nnalias].name, 64, "%s", plain);
    g_nalias[g_nnalias].fi = nfi;
    g_nnalias++;
    /* save outer parser state */
    Func saved = *g_out;
    static Local saved_locals[256];
    memcpy(saved_locals, locals, sizeof(locals));
    static int saved_scope[256];
    memcpy(saved_scope, g_scope, sizeof(g_scope));
    static Loop saved_loops[32];
    memcpy(saved_loops, loops, sizeof(loops));
    int saved_nlocals = nlocals, saved_max = g_max_locals, saved_scope_cur = g_scope_cur;
    int saved_try = g_try_cur, saved_nloop = nloop, saved_ret = g_cur_ret;
    int saved_nl = g_nlabels, saved_ng = g_ngotos;
    LabelDef *sl = (LabelDef *)malloc(sizeof(LabelDef) * (size_t)(saved_nl ? saved_nl : 1));
    GotoFix *sg = (GotoFix *)malloc(sizeof(GotoFix) * (size_t)(saved_ng ? saved_ng : 1));
    memcpy(sl, g_labels, sizeof(LabelDef) * (size_t)saved_nl);
    memcpy(sg, g_gotos, sizeof(GotoFix) * (size_t)saved_ng);
    OuterSnap snap;
    memset(&snap, 0, sizeof(snap));
    snap.n = nlocals;
    memcpy(snap.loc, locals, sizeof(Local) * 256);
    snap.outer_fi = ofi;
    for (int i = 0; i < 256; i++) snap.cap_gidx[i] = -1;
    OuterSnap *prev_snap = g_outer_snap;
    g_outer_snap = &snap;
    g_nested_depth++;
    parse_function(retty);
    g_nested_depth--;
    g_outer_snap = prev_snap;
    /* restore outer function & parser state */
    funcs[ofi] = saved;
    g_out = &funcs[ofi];
    memcpy(locals, saved_locals, sizeof(locals));
    memcpy(g_scope, saved_scope, sizeof(g_scope));
    memcpy(loops, saved_loops, sizeof(loops));
    nlocals = saved_nlocals; g_max_locals = saved_max; g_scope_cur = saved_scope_cur;
    g_try_cur = saved_try; nloop = saved_nloop; g_cur_ret = saved_ret;
    g_nlabels = saved_nl; g_ngotos = saved_ng;
    memcpy(g_labels, sl, sizeof(LabelDef) * (size_t)saved_nl);
    memcpy(g_gotos, sg, sizeof(GotoFix) * (size_t)saved_ng);
    free(sl); free(sg);
    /* emit capture initialisers into outer code and redirect outer locals */
    for (int i = 0; i < snap.n && i < 256; i++) {
        if (snap.cap_gidx[i] < 0) continue;
        if (snap.cap_src_alias[i] >= 0) { emit1(OP_GLOAD); emit32((uint32_t)snap.cap_src_alias[i]); }
        else { emit1(OP_LOAD); emit16((uint16_t)snap.cap_slot[i]); }
        emit1(OP_GSTORE); emit32((uint32_t)snap.cap_gidx[i]);
        locals[i].alias_gidx = snap.cap_gidx[i];
        locals[i].used = 1;
    }
}

static int is_tuple_assign_start(void) {
    int k = tpos, paren = 0;
    if (toks[k].kind == TK_PUNCT && strcmp(toks[k].text, "(") == 0) { paren = 1; k++; }
    if (toks[k].kind != TK_IDENT) return 0;
    k++;
    int cnt = 1;
    while (toks[k].kind == TK_PUNCT && strcmp(toks[k].text, ",") == 0) {
        k++;
        if (toks[k].kind != TK_IDENT) return 0;
        k++; cnt++;
    }
    if (cnt < 2) return 0;
    if (paren) {
        if (!(toks[k].kind == TK_PUNCT && strcmp(toks[k].text, ")") == 0)) return 0;
        k++;
    }
    return toks[k].kind == TK_PUNCT && strcmp(toks[k].text, "=") == 0;
}
static void parse_tuple_assign(void) {
    int line = cur()->line;
    int paren = 0;
    if (is_p("(")) { paren = 1; next(); }
    char names[16][64];
    int n = 0;
    for (;;) {
        if (cur()->kind != TK_IDENT) die(line, "expected variable name in multiple assignment");
        if (var_type_of(cur()->text) == 0) die(line, "undefined variable '%s' in multiple assignment", cur()->text);
        if (n < 16) snprintf(names[n], 64, "%.63s", cur()->text);
        n++;
        next();
        if (is_p(",")) { next(); continue; }
        break;
    }
    if (paren) expect(")");
    expect("=");
    int et;
    if (parse_expr(&et) < 0) return;
    expect(";");
    if (et != TY_TUPLE && et != TY_LIST) die(line, "multiple assignment requires a tuple return value (got %s)", tyname(et));
    static int tacnt = 0;
    char tag[24];
    snprintf(tag, sizeof(tag), "tass%d", tacnt++);
    int tmp = hidden_slot(tag, 0);
    emit1(OP_STORE); emit16((uint16_t)tmp);
    for (int i = 0; i < n && i < 16; i++) {
        emit1(OP_LOAD); emit16((uint16_t)tmp);
        emit1(OP_PUSH); emit32((uint32_t)i);
        emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_GET);
        var_store(names[i]);
    }
}

static void parse_stmt_inner(void) {
    int line = cur()->line;
    mark_line(line);
    if (cur()->kind == TK_IDENT && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, ":") == 0) {
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        for (int i = 0; i < g_nlabels; i++)
            if (strcmp(g_labels[i].name, nm) == 0) die(line, "duplicate label '%s'", nm);
        if (g_nlabels >= 128) die(line, "too many labels");
        next(); next();
        snprintf(g_labels[g_nlabels].name, 64, "%s", nm);
        g_labels[g_nlabels].pc = here();
        g_nlabels++;
        return;
    }
    if (is_kw("goto")) {
        next();
        if (cur()->kind != TK_IDENT) die(line, "expected label name after goto");
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next();
        expect(";");
        if (g_ngotos >= 256) die(line, "too many goto statements");
        emit1(OP_JMP);
        uint32_t at = here();
        emit32(0);
        snprintf(g_gotos[g_ngotos].name, 64, "%s", nm);
        g_gotos[g_ngotos].patch = at;
        g_gotos[g_ngotos].line = line;
        g_ngotos++;
        return;
    }
    if (is_kw("try")) { parse_try_stmt(); return; }
    if (is_p("{")) { parse_block(); return; }
    if (nested_func_start()) { parse_nested_func(); return; }
    if (is_tuple_assign_start()) { parse_tuple_assign(); return; }
    if (is_kw("int") || is_kw("string") || is_kw("bool") || is_kw("strings") || is_kw("const") || is_kw("double") || is_kw("list") || is_kw("map") || is_kw("void") || is_kw("tuple") || is_kw("char") || is_kw("long") || is_kw("short") || is_kw("unsigned") || is_kw("signed") || is_kw("struct") || is_kw("union") || is_kw("static") || stmt_starts_struct_decl()) { parse_decl(); return; }
    if (is_kw("if")) {
        next(); expect("(");
        int t;
        if (parse_expr(&t) < 0) return;
        if (t == TY_STR || t == TY_FLOAT) die(line, "if condition must be int");
        expect(")");
        uint32_t jelse = emit_jmp(OP_JZ);
        parse_stmt();
        if (is_kw("else")) {
            next();
            uint32_t jend = emit_jmp(OP_JMP);
            patch_here(jelse);
            parse_stmt();
            patch_here(jend);
        } else {
            patch_here(jelse);
        }
        return;
    }
    if (is_kw("while")) {
        next(); expect("(");
        uint32_t top = here();
        int t;
        if (parse_expr(&t) < 0) return;
        if (t == TY_STR || t == TY_FLOAT) die(line, "while condition must be int");
        expect(")");
        uint32_t jend = emit_jmp(OP_JZ);
        if (nloop >= 32) die(line, "nested loops too deep");
        int li = nloop++;
        memset(&loops[li], 0, sizeof(Loop));
        parse_stmt();
        nloop--;
        Loop *lp = &loops[li];
        emit1(OP_JMP); emit32((uint32_t)((int32_t)top - (int32_t)(here() + 4)));
        patch_here(jend);
        for (int i = 0; i < lp->nbrk; i++) patch_here((uint32_t)lp->brk[i]);
        for (int i = 0; i < lp->ncont; i++) patch_to((uint32_t)lp->cont[i], top);
        return;
    }
    if (is_kw("for")) {
        int saved_fn = nlocals;
        g_scope_cur++;
        next(); expect("(");
        if (is_kw("int") || is_kw("string") || is_kw("bool") || is_kw("strings") || is_kw("const") || is_kw("double") || is_kw("list") || is_kw("map") || is_kw("void") || is_kw("char") || is_kw("long") || is_kw("short") || is_kw("unsigned") || is_kw("signed") || is_kw("tuple") || is_kw("struct") || is_kw("union") || is_kw("static")) parse_decl();
        else if (!is_p(";")) { if (!try_parse_assign()) { int t; parse_expr(&t); emit1(OP_POP); } expect(";"); }
        else expect(";");
        uint32_t top = here();
        if (!is_p(";")) {
            int t;
            if (parse_expr(&t) < 0) return;
            if (t == TY_STR || t == TY_FLOAT) die(line, "for condition must be int");
        } else {
            emit1(OP_PUSH); emit32(1);
        }
        expect(";");
        /* compile step expression(s) into a per-loop scratch buffer
         * (a local buffer, so nested for loops do not clobber each other) */
        Func tmp;
        memset(&tmp, 0, sizeof(tmp));
        Func *saved = g_out;
        g_out = &tmp;
        if (!is_p(")")) {
            for (;;) {
                if (!try_parse_assign()) {
                    int t;
                    if (parse_expr(&t) < 0) break;
                    emit1(OP_POP);
                }
                if (is_p(",")) { next(); continue; }
                break;
            }
        }
        expect(")");
        g_out = saved;
        uint32_t jend = emit_jmp(OP_JZ);
        if (nloop >= 32) die(line, "nested loops too deep");
        int li2 = nloop++;
        memset(&loops[li2], 0, sizeof(Loop));
        parse_stmt();
        nloop--;
        Loop *lp = &loops[li2];
        uint32_t step_pos = here();
        for (uint32_t i = 0; i < tmp.len; i++) emit1(tmp.code[i]);
        emit1(OP_JMP); emit32((uint32_t)((int32_t)top - (int32_t)(here() + 4)));
        patch_here(jend);
        for (int i = 0; i < lp->nbrk; i++) patch_here((uint32_t)lp->brk[i]);
        for (int i = 0; i < lp->ncont; i++) patch_to((uint32_t)lp->cont[i], step_pos);
        free(tmp.code);
        g_scope_cur--;
        nlocals = saved_fn;
        return;
    }
    if (is_kw("do")) {
        next();
        uint32_t top = here();
        if (nloop >= 32) die(line, "nested loops too deep");
        int li = nloop++;
        memset(&loops[li], 0, sizeof(Loop));
        parse_stmt();
        nloop--;
        if (!is_kw("while")) die(line, "expected 'while' after do body");
        next(); expect("(");
        uint32_t cond_at = here();
        int t;
        if (parse_expr(&t) < 0) return;
        if (t != TY_INT) die(line, "do-while condition must be int");
        expect(")"); expect(";");
        emit1(OP_JNZ);
        emit32((uint32_t)((int32_t)top - (int32_t)(here() + 4)));
        Loop *lp = &loops[li];
        for (int i = 0; i < lp->nbrk; i++) patch_here((uint32_t)lp->brk[i]);
        for (int i = 0; i < lp->ncont; i++) patch_to((uint32_t)lp->cont[i], cond_at);
        return;
    }
    if (is_kw("switch")) {
        next(); expect("(");
        int t;
        if (parse_expr(&t) < 0) return;
        if (t != TY_INT) die(line, "switch expression must be int");
        expect(")");
        if (!is_p("{")) die(line, "expected '{' after switch (...)");
        next();
        enum { SW_MAX = 128 };
        int64_t vals[SW_MAX];
        int ncase = 0;
        {
            int i = tpos, depth = 0;
            while (i < ntok) {
                Tok *tk = &toks[i];
                if (tk->kind == TK_EOF) break;
                if (tk->kind == TK_PUNCT && strcmp(tk->text, "{") == 0) { depth++; i++; continue; }
                if (tk->kind == TK_PUNCT && strcmp(tk->text, "}") == 0) {
                    if (depth == 0) break;
                    depth--; i++; continue;
                }
                if (tk->kind == TK_KW && strcmp(tk->text, "case") == 0 && depth == 0) {
                    i++;
                    int neg = 0;
                    if (i < ntok && toks[i].kind == TK_PUNCT && strcmp(toks[i].text, "-") == 0) { neg = 1; i++; }
                    if (i >= ntok || toks[i].kind != TK_NUM) die(tk->line, "case label must be an integer constant");
                    if (ncase >= SW_MAX) die(tk->line, "too many case labels in one switch (max %d)", SW_MAX);
                    vals[ncase++] = neg ? (int64_t)(-(uint64_t)toks[i].val) : (int64_t)toks[i].val;
                    i++;
                    continue;
                }
                i++;
            }
        }
        int td = g_tmpdepth++;
        int tsw = hidden_slot("sw", td);
        emit1(OP_STORE); emit16((uint16_t)tsw);
        uint32_t jmp_at[SW_MAX];
        int seen[SW_MAX];
        for (int i = 0; i < ncase; i++) {
            for (int j = 0; j < i; j++)
                if (vals[j] == vals[i]) die(line, "duplicate case value %lld", (long long)vals[i]);
            emit1(OP_LOAD); emit16((uint16_t)tsw);
            emit_push_i64(vals[i]);
            emit1(OP_EQ);
            jmp_at[i] = emit_jmp(OP_JNZ);
            seen[i] = 0;
        }
        uint32_t jdef = emit_jmp(OP_JMP);
        int has_def = 0;
        if (nloop >= 32) die(line, "nested loops/switch too deep");
        int li = nloop++;
        memset(&loops[li], 0, sizeof(Loop));
        loops[li].is_switch = 1;
        while (!is_p("}") && cur()->kind != TK_EOF) {
            if (is_kw("case")) {
                int cln = cur()->line;
                next();
                int neg = 0;
                if (is_p("-")) { neg = 1; next(); }
                if (cur()->kind != TK_NUM) die(cln, "case label must be an integer constant");
                int64_t v = neg ? -cur()->val : cur()->val;
                next(); expect(":");
                int found = -1;
                for (int i = 0; i < ncase; i++) if (vals[i] == v) { found = i; break; }
                if (found < 0) die(cln, "internal error: case label %lld not found", (long long)v);
                patch_here(jmp_at[found]);
                seen[found] = 1;
                continue;
            }
            if (is_kw("default")) {
                next(); expect(":");
                if (has_def) die(line, "duplicate default label in switch");
                has_def = 1;
                patch_here(jdef);
                continue;
            }
            parse_stmt();
        }
        expect("}");
        nloop--;
        if (!has_def) patch_here(jdef);
        for (int i = 0; i < ncase; i++) if (!seen[i]) patch_here(jmp_at[i]);
        Loop *lp = &loops[li];
        for (int i = 0; i < lp->nbrk; i++) patch_here((uint32_t)lp->brk[i]);
        g_tmpdepth--;
        return;
    }
    if (is_kw("return")) {
        next();
        if (is_p(";")) {
            if (g_cur_ret == TY_STR || g_cur_ret == TY_SARR) die(line, "missing return value in function returning %s", tyname(g_cur_ret));
            emit1(OP_PUSH); emit32(0);
        } else {
            int t;
            if (parse_expr(&t) < 0) return;
            if (g_cur_ret != TY_VOID) {
                int okc = (g_cur_ret == TY_INT) ? (t == TY_INT) :
                          (g_cur_ret == TY_STR) ? (t == TY_STR) :
                          (g_cur_ret == TY_SARR) ? (t == TY_SARR || t == TY_INT) :
                          (g_cur_ret == TY_TUPLE) ? (t == TY_TUPLE || t == TY_LIST) :
                          (t == g_cur_ret);
                if (!okc) die(line, "type mismatch in return: expected %s, got %s", tyname(g_cur_ret), tyname(t));
            }
        }
        expect(";");
        emit1(OP_RET);
        return;
    }
    if (is_kw("break")) {
        next(); expect(";");
        if (nloop == 0) die(line, "break outside loop");
        Loop *lp = &loops[nloop - 1];
        emit1(OP_JMP);
        if (lp->nbrk < 64) lp->brk[lp->nbrk++] = (int)here();
        emit32(0);
        return;
    }
    if (is_kw("continue")) {
        next(); expect(";");
        int k = nloop - 1;
        while (k >= 0 && loops[k].is_switch) k--;
        if (k < 0) die(line, "continue outside loop");
        Loop *lp = &loops[k];
        emit1(OP_JMP);
        if (lp->ncont < 64) lp->cont[lp->ncont++] = (int)here();
        emit32(0);
        return;
    }
    if (try_parse_assign()) { expect(";"); return; }
    {
        int t;
        if (parse_expr(&t) < 0) return;
        emit1(OP_POP);
        expect(";");
    }
}

/* Parse { ... } without creating a new scope (function body: shares the scope
 * with its parameters). */
static void parse_block_body(void) {
    expect("{");
    while (!is_p("}") && cur()->kind != TK_EOF) parse_stmt();
    expect("}");
}
/* A nested block introduces a lexical scope: declarations inside are not
 * visible outside and may shadow outer names. */
static void parse_block(void) {
    int saved_n = nlocals;
    g_scope_cur++;
    parse_block_body();
    g_scope_cur--;
    nlocals = saved_n;
}

/* ---------------- top level ---------------- */
/* Multiple-return function header: `(int, int) f(...)` or `int, int f(...)`.
 * The function returns a tuple (a list handle allocated at each return). */
static void finish_multiret_header(void) {
    /* current token is the function name (after the return-type list) */
    parse_function(TY_TUPLE);
}

static void parse_function(int rettype) {
    int line = cur()->line;
    int top_level = (g_nested_depth == 0);
    if (top_level) g_nnalias = 0;
    if (cur()->kind != TK_IDENT) die(cur()->line, "expected function name");
    char name[64];
    strncpy(name, cur()->text, 63); name[63] = 0;
    next();
    ns_prefix_def(name, sizeof(name), line);
    int fi = func_idx(name);
    if (funcs[fi].defined) die(line, "duplicate function '%s'", name);
    expect("(");
    nlocals = 0;
    g_scope_cur = 0;
    g_try_cur = 0;
    g_max_locals = 0;
    g_nlabels = 0;
    g_ngotos = 0;
    int nparams = 0;
    int variadic = 0;
    if (!is_p(")")) {
        if (is_kw("void") && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, ")") == 0) {
            next(); /* `f(void)` = no parameters */
        } else {
            for (;;) {
                if (is_p("...")) { next(); variadic = 1; break; }
                int ty = parse_type();
                int psig = -1;
                if (is_p("(") && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "*") == 0 &&
                    peek(2)->kind == TK_IDENT && peek(3)->kind == TK_PUNCT && strcmp(peek(3)->text, ")") == 0) {
                    next(); next();
                    char pn2[64];
                    snprintf(pn2, sizeof(pn2), "%.63s", cur()->text);
                    next(); expect(")");
                    int pts[16];
                    int np = parse_fnptr_params(pts);
                    psig = fnptr_sig_get(ty, np, pts);
                    ty = TY_FNPTR;
                    int slot = add_local(pn2, ty, line);
                    locals[slot].sig = psig;
                    locals[slot].used = 1;
                    if (slot != nparams) die(line, "internal param slot mismatch");
                    if (nparams < 16) funcs[fi].ptypes[nparams] = ty;
                    nparams++;
                    if (is_p(",")) { next(); continue; }
                    break;
                }
                if (cur()->kind != TK_IDENT) die(cur()->line, "expected parameter name");
                char pn[64];
                snprintf(pn, sizeof(pn), "%.63s", cur()->text);
                next();
                /* C-style array parameter: `int a[]` or `int a[N]` passes the
                 * array handle; a `string a[]` parameter is a strings array. */
                if (is_p("[")) {
                    next();
                    if (!is_p("]")) {
                        if (cur()->kind != TK_NUM) die(line, "expected ']' or array size in parameter '%s'", pn);
                        next();
                    }
                    expect("]");
                    if (ty == TY_STR) ty = TY_SARR;
                    else if (is_struct_ty(ty)) ty = structarr_ty(struct_of(ty));
                }
                int slot = add_local(pn, ty, line);
                locals[slot].used = 1;
                if (slot != nparams) die(line, "internal param slot mismatch");
                if (nparams < 16) funcs[fi].ptypes[nparams] = ty;
                nparams++;
                if (is_p(",")) { next(); continue; }
                break;
            }
        }
    }
    expect(")");
    if (variadic) {
        funcs[fi].variadic = 1;
        if (nparams >= 16) die(line, "too many parameters for variadic function");
        int slot = add_local("\x01va", TY_LIST, line);
        locals[slot].used = 1;
        if (slot != nparams) die(line, "internal param slot mismatch");
        if (nparams < 16) funcs[fi].ptypes[nparams] = TY_LIST;
        nparams++;
    }
    if (strcmp(name, "main") == 0 && nparams > 0)
        die(line, "main must not take parameters (use arg_count()/arg_get(i))");
    g_cur_ret = rettype;
    funcs[fi].defined = 1;
    funcs[fi].nparams = nparams;
    funcs[fi].rettype = rettype;
    g_out = &funcs[fi];
    funcs[fi].len = 0;
    funcs[fi].nlines = 0;
    if (!is_p("{")) die(cur()->line, "expected '{' for function body");
    parse_block_body();
    for (int gi = 0; gi < g_ngotos; gi++) {
        int found = -1;
        for (int li = 0; li < g_nlabels; li++)
            if (strcmp(g_labels[li].name, g_gotos[gi].name) == 0) { found = (int)g_labels[li].pc; break; }
        if (found < 0) die(g_gotos[gi].line, "undefined label '%s'", g_gotos[gi].name);
        int32_t rel = (int32_t)found - (int32_t)(g_gotos[gi].patch + 4);
        char *code = (char *)funcs[fi].code;
        if (g_gotos[gi].patch + 4 > funcs[fi].len) die(g_gotos[gi].line, "internal goto patch error");
        code[g_gotos[gi].patch] = (char)(rel & 0xff);
        code[g_gotos[gi].patch + 1] = (char)((rel >> 8) & 0xff);
        code[g_gotos[gi].patch + 2] = (char)((rel >> 16) & 0xff);
        code[g_gotos[gi].patch + 3] = (char)((rel >> 24) & 0xff);
    }
    /* implicit return 0 */
    emit1(OP_PUSH); emit32(0);
    emit1(OP_RET);
    funcs[fi].nlocals = g_max_locals;   /* include slots used inside nested blocks */
    for (int wi = 0; wi < g_max_locals && wi < 256; wi++) {
        if (locals[wi].name[0] == '\x01') continue;
        if (!locals[wi].used)
            fprintf(stderr, "cyanc: %s: warning: unused variable '%s'\n", g_srcname, locals[wi].name);
    }
    if (strcmp(name, "main") == 0) saw_main = fi;
    g_out = NULL;
    g_cur_ret = TY_INT;
    if (top_level) g_nnalias = 0;
}

static void parse_global(int ty) {
    int line = cur()->line;
    if (is_p("(") && peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "*") == 0 &&
        peek(2)->kind == TK_IDENT && peek(3)->kind == TK_PUNCT && strcmp(peek(3)->text, ")") == 0) {
        /* global function pointer: int (*fp)(int, int) [= func]; */
        next(); next();
        char nm[64];
        snprintf(nm, sizeof(nm), "%.63s", cur()->text);
        next(); expect(")");
        int pts[16];
        int np = parse_fnptr_params(pts);
        int sig = fnptr_sig_get(ty, np, pts);
        ns_prefix_def(nm, sizeof(nm), line);
        if (find_global(nm) >= 0) die(line, "redefinition of global variable '%s'", nm);
        globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
        snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", nm);
        globals[nglob].type = TY_FNPTR;
        globals[nglob].sig = sig;
        globals[nglob].idx = nglob;
        globals[nglob].is_const = g_type_const;
        int gidx = nglob++;
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx; gi.type = TY_FNPTR; gi.ival = 0;
        if (is_p("=")) {
            next();
            if (is_p("&")) next();
            if (cur()->kind != TK_IDENT) die(line, "global function pointer initializer must be a function name");
            int ffi = func_find(cur()->text);
            if (ffi < 0) die(line, "undefined function '%s'", cur()->text);
            next();
            gi.ival = ffi;
        }
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
    if (cur()->kind != TK_IDENT) die(cur()->line, "expected name");
    char name[64];
    strncpy(name, cur()->text, 63); name[63] = 0;
    next();
    if (is_p("(")) die(line, "global variable cannot be a function");
    ns_prefix_def(name, sizeof(name), line);
    if (find_global(name) >= 0) die(line, "redefinition of global variable '%s'", name);
    if (is_p("[")) {
        /* global array: int wmem[4096]; string names[8]; double xs[4]; P objs[3]; */
        int si = is_struct_ty(ty) ? struct_of(ty) : -1;
        next();
        int64_t alenv = -1;
        if (!is_p("]")) {
            int se;
            if (!const_eval_from(tpos, &alenv, &se)) die(cur()->line, "array size must be a constant");
            tpos = se;
        }
        expect("]");
        int gty = (ty == TY_STR || ty == TY_SARR) ? TY_SARR : (ty == TY_FLOAT) ? TY_FARR : TY_INT;
        int64_t gvals[256];
        int ngv = 0;
        if (is_p("=")) {
            next();
            if (!is_p("{")) die(cur()->line, "expected '{' for global array initializer");
            int bpos = tpos;
            int epos = scan_brace(bpos);
            int nitems = count_brace_items(bpos, epos);
            if (si >= 0) die(line, "global struct array initializer is not supported");
            if (alenv < 0) alenv = nitems;
            if (nitems > alenv) die(line, "too many initializers for global array '%s'", name);
            next(); /* { */
            while (!is_p("}")) {
                int64_t v;
                int e;
                if (gty == TY_FARR) {
                    int neg = 0;
                    if (is_p("-")) { neg = 1; next(); }
                    if (cur()->kind != TK_NUM) die(cur()->line, "global double array initializer must be numeric");
                    double dv = cur()->is_float ? 0.0 : (double)cur()->val;
                    if (cur()->is_float) { int64_t bb = cur()->val; memcpy(&dv, &bb, 8); }
                    if (neg) dv = -dv;
                    int64_t bb2; memcpy(&bb2, &dv, 8);
                    v = bb2;
                    next();
                } else if (!const_eval_from(tpos, &v, &e)) {
                    die(cur()->line, "global array initializer must be constant");
                } else {
                    tpos = e;
                }
                if (ngv < 256) gvals[ngv++] = v;
                if (is_p(",")) { next(); continue; }
                break;
            }
            expect("}");
        }
        if (alenv < 0) die(line, "global array '%s': size or initializer required", name);
        int alen = (int)alenv;
        globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
        snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", name);
        globals[nglob].type = si >= 0 ? structarr_ty(si) : gty;
        globals[nglob].sig = -1;
        globals[nglob].idx = nglob;
        globals[nglob].is_const = g_type_const;
        int gidx = nglob++;
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx;
        if (si >= 0) {
            if (alen <= 0 || alen > 1024) die(line, "struct array size must be in 1..1024");
            gi.type = ty; gi.alen = alen; gi.isobj = 2;
        } else {
            gi.type = gty; gi.alen = alen;
        }
        if (ngv > 0) {
            gi.nvals = ngv;
            gi.vals = (int64_t *)malloc(sizeof(int64_t) * (size_t)ngv);
            for (int i = 0; i < ngv; i++) gi.vals[i] = gvals[i];
        }
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
    if (ty == TY_LIST) {
        if (is_p("[")) die(line, "list variables cannot be sized with []");
        if (is_p("=")) die(line, "global list initializer is not supported");
        globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
        snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", name);
        globals[nglob].type = TY_LIST;
        globals[nglob].sig = -1;
        globals[nglob].idx = nglob;
        globals[nglob].is_const = g_type_const;
        int gidx = nglob++;
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx; gi.type = TY_LIST;
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
        if (ty == TY_MAP) {
        if (is_p("[")) die(line, "map variables cannot be sized with []");
        if (is_p("=")) die(line, "global map initializer is not supported");
        globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
        snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", name);
        globals[nglob].type = TY_MAP;
        globals[nglob].sig = -1;
        globals[nglob].idx = nglob;
        globals[nglob].is_const = g_type_const;
        int gidx = nglob++;
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx; gi.type = TY_MAP;
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
    globals = (Global *)realloc(globals, sizeof(Global) * (size_t)(nglob + 1));
    snprintf(globals[nglob].name, sizeof(globals[nglob].name), "%s", name);
    globals[nglob].type = ty;
    globals[nglob].sig = -1;
    globals[nglob].idx = nglob;
    globals[nglob].is_const = g_type_const;
    int gidx = nglob++;
    if (is_struct_ty(ty)) {
        if (is_p("=")) die(line, "global struct initializer is not supported (assign fields in main)");
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx; gi.type = ty; gi.isobj = 1; gi.alen = g_structs[struct_of(ty)].nfields;
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
    if (is_ptr_ty(ty)) {
        if (is_p("=")) die(line, "global pointer initializer is not supported (assign in main)");
        GInit gi; memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx; gi.type = ty; gi.ival = 0;
        if (nginits < 512) ginits[nginits++] = gi;
        expect(";");
        return;
    }
    if (is_p("=")) {
        next();
        GInit gi;
        memset(&gi, 0, sizeof(gi));
        gi.gidx = gidx;
        gi.type = ty;
        if (ty == TY_FLOAT) {
            int neg = 0;
            if (is_p("-")) { neg = 1; next(); }
            if (cur()->kind != TK_NUM || !cur()->is_float)
                die(line, "global double initializer must be a floating-point literal");
            gi.ival = cur()->val;
            if (neg) { double dv; memcpy(&dv, &gi.ival, 8); dv = -dv; memcpy(&gi.ival, &dv, 8); }
            next();
        } else if (ty == TY_INT) {
            int64_t v;
            int ke;
            if (!const_eval_from(tpos, &v, &ke)) die(line, "global initializer must be a constant expression");
            tpos = ke;
            gi.ival = v;
            if (g_type_const) add_const(name, v);
        } else {
            if (cur()->kind != TK_STR) die(line, "global string initializer must be a literal");
            if (strlen(cur()->text) > 255) die(line, "global string initializer too long (max 255 bytes)");
            memcpy(gi.sval, cur()->text, strlen(cur()->text) + 1);
            next();
        }
        if (nginits < 512) ginits[nginits++] = gi;
    }
    expect(";");
}

/* namespace Name { ... }: top-level declarations inside get the "Name::" prefix.
 * References inside the block resolve unqualified names against the namespace
 * first (struct/function/global lookups fall back to the current namespace). */
static void parse_namespace(void) {
    int line = cur()->line;
    next(); /* namespace */
    if (cur()->kind != TK_IDENT) die(line, "expected namespace name");
    char nm[64];
    snprintf(nm, sizeof(nm), "%.63s", cur()->text);
    next();
    expect("{");
    int was_active = g_ns_active;
    char saved[64];
    snprintf(saved, sizeof(saved), "%s", g_ns_name);
    if (g_ns_active) {
        if (strlen(g_ns_name) + strlen(nm) + 2 >= 64) die(line, "namespace name too long");
        strcat(g_ns_name, "::");
        strcat(g_ns_name, nm);
    } else {
        snprintf(g_ns_name, sizeof(g_ns_name), "%s", nm);
        g_ns_active = 1;
    }
    while (!is_p("}")) {
        if (cur()->kind == TK_EOF) die(line, "unterminated namespace '%s'", nm);
        if (is_kw("struct")) { parse_struct_def(); continue; }
        if (is_kw("union")) { parse_struct_def_kw(1); continue; }
        if (is_kw("enum")) { parse_enum_def(); continue; }
        if (is_kw("namespace")) { parse_namespace(); continue; }
        if (is_kw("typedef")) { parse_typedef(); continue; }
        if (is_kw("inline")) { next(); continue; }
        if (is_p("(")) {
            /* (T1, T2) name(...) { ... } */
            next();
            int cnt = 0;
            for (;;) { parse_type(); cnt++; if (is_p(",")) { next(); continue; } break; }
            expect(")");
            if (cnt < 2) die(cur()->line, "multiple return type list needs at least two types");
            finish_multiret_header();
            continue;
        }
        int ty = parse_type();
        if (is_p(",")) {
            int cnt = 1;
            while (is_p(",")) { next(); parse_type(); cnt++; }
            if (cnt < 2) die(cur()->line, "multiple return type list needs at least two types");
            finish_multiret_header();
            continue;
        }
        if (peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "(") == 0) {
            parse_function(ty);
        } else {
            if (ty == TY_VOID) die(cur()->line, "global variable cannot be void");
            parse_global(ty);
        }
    }
    expect("}");
    snprintf(g_ns_name, sizeof(g_ns_name), "%s", saved);
    g_ns_active = was_active;
}

static void build_init_function(void) {
    /* append __init__: run global initializers then call main */
    int fi = nfunc;
    funcs = (Func *)realloc(funcs, sizeof(Func) * (size_t)(nfunc + 1));
    memset(&funcs[fi], 0, sizeof(Func));
    snprintf(funcs[fi].name, sizeof(funcs[fi].name), "%s", "__init__");
    funcs[fi].defined = 1;
    nfunc++;
    g_out = &funcs[fi];
    for (int i = 0; i < nginits; i++) {
        GInit *g = &ginits[i];
        if (g->isobj == 2) {
            /* global struct array: NEWARR + construct each element */
            emit1(OP_PUSH); emit32((uint32_t)g->alen);
            emit1(OP_NEWARR);
            for (int k = 0; k < g->alen; k++) {
                emit1(OP_DUP);
                emit1(OP_PUSH); emit32((uint32_t)k);
                emit1(OP_PUSH); emit32((uint32_t)g_structs[struct_of(g->type)].nfields);
                emit1(OP_NEWOBJ);
                emit_struct_list_inits(g->type);
                emit1(OP_ASTORE);
            }
        } else if (g->isobj) {
            emit1(OP_PUSH); emit32((uint32_t)g->alen);
            emit1(OP_NEWOBJ);
            emit_struct_list_inits(g->type);
        } else if (g->alen > 0) {
            emit1(OP_PUSH); emit32((uint32_t)g->alen);
            emit1(OP_NEWARR);
            for (int k = 0; k < g->nvals; k++) {
                emit1(OP_DUP);
                emit1(OP_PUSH); emit32((uint32_t)k);
                emit_push_i64(g->vals[k]);
                emit1(OP_ASTORE);
            }
        } else if (g->type == TY_LIST) {
            emit1(OP_CALLN); emit32((uint32_t)NAT_LIST_NEW);
        } else if (g->type == TY_MAP) {
            emit1(OP_CALLN); emit32((uint32_t)NAT_MAP_NEW);
        } else if (g->type == TY_INT || g->type == TY_FLOAT || g->type == TY_FNPTR || is_ptr_ty(g->type)) {
            emit_push_i64(g->ival);
        } else {
            emit1(OP_PUSHS); emit32(const_idx(g->sval));
        }
        emit1(OP_GSTORE); emit32((uint32_t)g->gidx);
    }
    if (saw_main >= 0) {
        emit1(OP_CALL); emit32((uint32_t)saw_main);
        emit1(OP_CALLN); emit32((uint32_t)NAT_ERR_DIE); /* uncaught pending error -> exit 1 */
        emit1(OP_POP); /* drop err_die()'s 0 result, keep main()'s return value */
    }
    emit1(OP_RET);
    g_out = NULL;
    funcs[fi].nlocals = 0;
}

static void write_u16(FILE *f, uint16_t v) { fputc(v & 0xff, f); fputc((v >> 8) & 0xff, f); }
static void write_u32(FILE *f, uint32_t v) {
    fputc((int)(v & 0xff), f); fputc((int)((v >> 8) & 0xff), f);
    fputc((int)((v >> 16) & 0xff), f); fputc((int)((v >> 24) & 0xff), f);
}
static void write_str(FILE *f, const char *s) {
    uint32_t n = (uint32_t)strlen(s);
    write_u32(f, n);
    fwrite(s, 1, n, f);
}

int main(int argc, char **argv) {
    const char *in = NULL, *ou = NULL;
    int emit_pp = 0, allow_lib = 0, check_only = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) ou = argv[++i];
        else if (strcmp(argv[i], "-E") == 0) emit_pp = 1;
        else if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) { if (g_nincdirs < 16) g_incdirs[g_nincdirs++] = argv[++i]; }
        else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2]) { if (g_nincdirs < 16) g_incdirs[g_nincdirs++] = argv[i] + 2; }
        else if (strcmp(argv[i], "--lib") == 0) allow_lib = 1;
        else if (strcmp(argv[i], "--check") == 0) check_only = 1;
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("usage: cyanc <source.cy> [-o <out.cyb>] [-E] [-I <dir>] [--lib] [--check]\n"
                   "  -o <file>   write bytecode to <file> (default: source name with .cyb)\n"
                   "  -E          preprocess only, write expanded source to stdout\n"
                   "  -I <dir>    add a directory to the #include search path (repeatable)\n"
                   "  --lib       allow compiling a library unit with no main()\n"
                   "  --check     parse and type-check only; do not write output\n"
                   "  --version   print version\n");
            return 0;
        }
        else if (strcmp(argv[i], "--version") == 0) { printf("cyanc %s\n", CYAN_VERSION); return 0; }
        else if (!in) in = argv[i];
        else { fprintf(stderr, "cyanc: unexpected argument '%s'\n", argv[i]); return 2; }
    }
    if (!in) {
        fprintf(stderr, "usage: cyanc <source.cy> [-o <out.cyb>] [-E]\n");
        return 2;
    }
    g_srcname = in;
    char *src = preprocess_file(in, 0);
    if (emit_pp) { fputs(src, stdout); return 0; }
    char outbuf[512];
    if (!ou) {
        snprintf(outbuf, sizeof(outbuf), "%s", in);
        char *dot = strrchr(outbuf, '.');
        char *slash = strrchr(outbuf, '/');
        if (dot && (!slash || dot > slash)) strcpy(dot, ".cyb");
        else strncat(outbuf, ".cyb", sizeof(outbuf) - strlen(outbuf) - 1);
        ou = outbuf;
    }
    tokenize(src);
    free(src);
    add_type_alias("va_list", TY_INT, 0);
    add_type_alias("size_t", TY_INT, 0);
    add_type_alias("int64_t", TY_INT, 0);
    add_type_alias("uint64_t", TY_INT, 0);
    add_type_alias("ssize_t", TY_INT, 0);

    while (cur()->kind != TK_EOF) {
        if (is_kw("struct")) { parse_struct_def(); continue; }
        if (is_kw("union")) { parse_struct_def_kw(1); continue; }
        if (is_kw("enum")) { parse_enum_def(); continue; }
        if (is_kw("namespace")) { parse_namespace(); continue; }
        if (is_kw("typedef")) { parse_typedef(); continue; }
        if (is_kw("inline")) { next(); continue; }
        if (is_p("(")) {
            /* (T1, T2) name(...) { ... } */
            next();
            int cnt = 0;
            for (;;) { parse_type(); cnt++; if (is_p(",")) { next(); continue; } break; }
            expect(")");
            if (cnt < 2) die(cur()->line, "multiple return type list needs at least two types");
            finish_multiret_header();
            continue;
        }
        int ty = parse_type();
        if (is_p(",")) {
            int cnt = 1;
            while (is_p(",")) { next(); parse_type(); cnt++; }
            if (cnt < 2) die(cur()->line, "multiple return type list needs at least two types");
            finish_multiret_header();
            continue;
        }
        if (peek(1)->kind == TK_PUNCT && strcmp(peek(1)->text, "(") == 0) {
            parse_function(ty);
        } else {
            if (ty == TY_VOID) die(cur()->line, "global variable cannot be void");
            parse_global(ty);
        }
    }
    for (int i = 0; i < nfunc; i++)
        if (!funcs[i].defined) {
            fprintf(stderr, "cyanc: %s: error: undefined function '%s'\n", in, funcs[i].name);
            return 1;
        }
    if (saw_main < 0 && !allow_lib) { fprintf(stderr, "cyanc: %s: error: no main function (use --lib for a library unit)\n", in); return 1; }
    build_init_function();
    int entry = nfunc - 1;
    if (check_only) return 0;

    FILE *o = fopen(ou, "wb");
    if (!o) { fprintf(stderr, "cyanc: cannot write %s\n", ou); return 1; }
    fwrite(CYB_MAGIC, 1, 4, o);
    write_u16(o, CYB_VERSION);
    write_u16(o, 0);
    write_u32(o, (uint32_t)nconst);
    write_u32(o, (uint32_t)nfunc);
    write_u32(o, (uint32_t)nglob);
    write_u32(o, (uint32_t)entry);
    for (int i = 0; i < nconst; i++) write_str(o, consts[i]);
    for (int i = 0; i < nfunc; i++) {
        write_str(o, funcs[i].name);
        write_u16(o, (uint16_t)funcs[i].nlocals);
        write_u16(o, (uint16_t)funcs[i].nparams);
        write_u32(o, funcs[i].len);
        fwrite(funcs[i].code, 1, funcs[i].len, o);
        write_u32(o, (uint32_t)funcs[i].nlines);
        for (int k = 0; k < funcs[i].nlines; k++) {
            write_u32(o, funcs[i].line_pc[k]);
            write_u32(o, funcs[i].line_ln[k]);
        }
    }
    fclose(o);
    return 0;
}
