/* Cyan bytecode (CYB v1) format definitions and loader.
 * See docs/bytecode.md for the full specification. */
#ifndef CYAN_H
#define CYAN_H

#include <stdint.h>

#define CYAN_VERSION "2.11.0"

/* Maximum nesting depth accepted by the compiler for a single expression
 * (parentheses, ternary branches, unary operators). Keeps cyanc's recursive
 * descent parser well inside the C stack while still far deeper than any
 * hand-written code. */
#define CYAN_MAX_EXPR_DEPTH 4096
/* Capacity (in 64-bit slots) of a function's expression evaluation stack in
 * the interpreter and JIT. Must be >= CYAN_MAX_EXPR_DEPTH + headroom for
 * call arguments and array temporaries; the JIT verifier rejects bytecode
 * that needs more and the VM grows its per-frame stack up to this cap. */
#define CYAN_STACK_CAP 65536

#define CYB_MAGIC "CYAN"
#define CYB_VERSION 13

enum {
    OP_NOP    = 0x00,
    OP_PUSH   = 0x01, /* i32 */
    OP_PUSHS  = 0x02, /* u32 const idx */
    OP_LOAD   = 0x03, /* u16 slot */
    OP_STORE  = 0x04, /* u16 slot */
    OP_GLOAD  = 0x05, /* u32 */
    OP_GSTORE = 0x06, /* u32 */
    OP_POP    = 0x07,
    OP_DUP    = 0x08,
    OP_ADD    = 0x10,
    OP_SUB    = 0x11,
    OP_MUL    = 0x12,
    OP_DIV    = 0x13,
    OP_MOD    = 0x14,
    OP_NEG    = 0x15,
    OP_BAND   = 0x16,
    OP_BOR    = 0x17,
    OP_BNOT   = 0x18,
    OP_BXOR   = 0x19,
    OP_SHL    = 0x1a, /* a << (b & 63) */
    OP_SHR    = 0x1b, /* a >> (b & 63), arithmetic */
    OP_EQ     = 0x20,
    OP_NE     = 0x21,
    OP_LT     = 0x22,
    OP_LE     = 0x23,
    OP_GT     = 0x24,
    OP_GE     = 0x25,
    OP_LNOT   = 0x26,
    OP_JMP    = 0x28, /* i32 rel */
    OP_JZ     = 0x29,
    OP_JNZ    = 0x2a,
    OP_CALL   = 0x30, /* u32 func idx */
    OP_CALLN  = 0x31, /* u32 native idx */
    OP_CALLI  = 0x33, /* u32 argc: indirect call; stack has args..., func id on top */
    OP_RET    = 0x32,
    OP_NEWARR = 0x40,
    OP_ALOAD  = 0x41,
    OP_ASTORE = 0x42,
    OP_ALEN   = 0x43,
    OP_NEWOBJ = 0x44, /* pop nfields -> push zeroed struct object handle */
    OP_FGET   = 0x45, /* u16 field idx: pop handle, push field value */
    OP_FSET   = 0x46, /* u16 field idx: pop value, pop handle */
    OP_ADDR_LOCAL = 0x47, /* u16 slot: push &locals[slot] */
    OP_ADDR_GLOB  = 0x48, /* u32 idx: push &globals[idx] */
    OP_PLOAD  = 0x49, /* pop address -> push *address */
    OP_PSTORE = 0x4A, /* pop value, pop address -> *address = value */
    OP_HALT   = 0x50
};

typedef struct {
    char *name;
    uint16_t nlocals;
    uint16_t nparams;
    uint32_t code_len;
    uint8_t *code;
    /* optional source line table (CYB v2): pc -> source line, pc ascending */
    uint32_t nlines;
    uint32_t *line_pc;
    uint32_t *line_ln;
} CybFunc;

typedef struct {
    uint32_t nconst;
    char **consts;
    uint32_t nfunc;
    CybFunc *funcs;
    uint32_t nglob;
    uint32_t entry;
} CybProgram;

/* Load a .cyb file. Returns 0 on success, -1 on error (prints reason to stderr). */
int cyb_load(const char *path, CybProgram *p);
void cyb_free(CybProgram *p);

#endif
