/* Cyan runtime library — shared by the interpreter (cyanvm), the JIT
 * backends and AOT-compiled programs. */
#ifndef CYANRT_H
#define CYANRT_H

#include "cyan_libc.h"

/* Native function indices (see docs/bytecode.md §4). The arity of every
 * native is listed in cyanrt_argc[] (src/cyanrt.c) and is part of the ABI. */
enum {
    NAT_PRINT = 0,        /* internal, not callable directly */
    NAT_PRINT_INT = 1,    /* print_int(i)             -> 0 */
    NAT_PRINT_STR = 2,    /* print_str(s)             -> 0 */
    NAT_PUTS = 3,         /* puts(s)                  -> 0   (no trailing newline) */
    NAT_READ_LINE = 4,    /* read_line()              -> str */
    NAT_STR_LEN = 5,      /* str_len(s)               -> int */
    NAT_STR_CONCAT = 6,   /* str_concat(a, b)         -> str (new string) */
    NAT_STR_EQ = 7,       /* str_eq(a, b)             -> int */
    NAT_STR_CMP = 8,      /* str_cmp(a, b)            -> -1/0/1 */
    NAT_STR_SUB = 9,      /* str_sub(s, pos, len)     -> str */
    NAT_STR_FIND = 10,    /* str_find(s, needle)      -> int (index or -1) */
    NAT_STR_UPPER = 11,   /* str_upper(s)             -> str */
    NAT_STR_LOWER = 12,   /* str_lower(s)             -> str */
    NAT_STR_REPLACE = 13, /* str_replace(s, from, to) -> str */
    NAT_STR_TRIM = 14,    /* str_trim(s)              -> str */
    NAT_STR_SPLIT = 15,   /* str_split(s, sep)        -> strings */
    NAT_CHAR_AT = 16,     /* char_at(s, i)            -> int (-1 if out of range) */
    NAT_CHR = 17,         /* chr(code)                -> str (1 byte) */
    NAT_TO_INT = 18,      /* to_int(s)                -> int */
    NAT_TO_STR = 19,      /* to_str(i)                -> str */
    NAT_ABS = 20,         /* abs(i)                   -> int */
    NAT_MIN = 21,         /* min(a, b)                -> int */
    NAT_MAX = 22,         /* max(a, b)                -> int */
    NAT_POW_I = 23,       /* pow_i(base, exp)         -> int (integer power, exp >= 0) */
    NAT_ISQRT = 24,       /* isqrt(n)                 -> int (floor(sqrt(n))) */
    NAT_GCD = 25,         /* gcd(a, b)                -> int */
    NAT_TIME_MS = 26,     /* time_ms()                -> int (monotonic ms) */
    NAT_RAND = 27,        /* rand()                   -> int (0..32767) */
    NAT_SLEEP_MS = 28,    /* sleep_ms(ms)             -> 0 */
    NAT_EXIT = 29,        /* exit(code)               -> noreturn */
    NAT_FILE_READ = 30,   /* file_read(path)          -> str ("" on error) */
    NAT_FILE_WRITE = 31,  /* file_write(path, data)   -> int (1 ok / 0 fail) */
    NAT_GETENV = 32,      /* getenv(name)             -> str ("" if unset) */
    NAT_ARG_COUNT = 33,   /* arg_count()              -> int */
    NAT_ARG_GET = 34,     /* arg_get(i)               -> str */
    NAT_STR_APPEND = 35,  /* str_append(a, b)         -> a, appended IN PLACE */
    NAT_STR_COPY = 36,    /* str_copy(s)              -> str (independent copy) */
    NAT_EOF = 37,         /* eof()                    -> int (last read_line hit EOF) */
    NAT_FILE_EXISTS = 38, /* file_exists(path)        -> int */
    NAT_GC = 39,          /* gc()                     -> int (freed object count) */
    NAT_SRAND = 40,       /* srand(seed)              -> 0 (seed rand()) */
    NAT_TIME = 41,        /* time()                   -> int (unix epoch seconds) */
    NAT_ARR_SORT = 42,    /* arr_sort(a)              -> int (sort int array in place) */
    NAT_STR_SORT = 43,    /* str_sort(a)              -> int (sort strings array in place) */
    NAT_DIR_LIST = 44,    /* list_dir(path)           -> strings (entry names, no . / ..) */
    NAT_MAKE_DIR = 45,    /* make_dir(path)           -> int (1 ok / 0 fail) */
    NAT_REMOVE_FILE = 46, /* remove_file(path)        -> int (1 ok / 0 fail) */
    NAT_CWD = 47,         /* cwd()                    -> string */
    NAT_REMOVE_DIR = 48,  /* remove_dir(path)         -> int (1 ok / 0 fail) */
    NAT_FILE_APPEND = 49, /* file_append(path, data)  -> int (1 ok / 0 fail) */
    NAT_FADD = 50,        /* double add (bit patterns)   -> double bits */
    NAT_FSUB = 51,
    NAT_FMUL = 52,
    NAT_FDIV = 53,
    NAT_FNEG = 54,
    NAT_FLT = 55,         /* double <  -> int 0/1 */
    NAT_FLE = 56,
    NAT_FGT = 57,
    NAT_FGE = 58,
    NAT_FEQ = 59,
    NAT_FNE = 60,
    NAT_PRINT_DOUBLE = 61,/* print_double(d) -> int 0 */
    NAT_TO_DOUBLE = 62,   /* to_double(int) -> double bits */
    NAT_DOUBLE_TO_INT = 63,/* double_to_int(d) -> int (trunc) */
    NAT_LIST_NEW = 64,    /* list_new()               -> list */
    NAT_LIST_PUSH = 65,   /* list_push(xs, v)         -> int (new length) */
    NAT_LIST_POP = 66,    /* list_pop(xs)             -> v */
    NAT_LIST_GET = 67,    /* list_get(xs, i)          -> int slot */
    NAT_LIST_SET = 68,    /* list_set(xs, i, v)       -> 0 */
    NAT_LIST_LEN = 69,    /* list_len(xs)             -> int */
    NAT_LIST_INSERT = 70, /* list_insert(xs, i, v)    -> int (new length) */
    NAT_LIST_REMOVE = 71, /* list_remove(xs, i)       -> v (removed element) */
    NAT_LIST_CLEAR = 72,  /* list_clear(xs)           -> 0 */
    NAT_LIST_REVERSE = 73,/* list_reverse(xs)         -> 0 */
    NAT_LIST_SORT = 74,   /* list_sort(xs)            -> 0 */
    NAT_LIST_CONTAINS = 75,/* list_contains(xs, v)    -> int 0/1 */
    NAT_LIST_GET_STR = 76,/* list_get_str(xs, i)      -> string */
    NAT_LIST_JOIN = 77,   /* list_join(xs, sep)       -> string */
    NAT_LIST_CLONE = 78,  /* list_clone(xs)           -> list */
    NAT_ERR_GET = 79,     /* err_get()                -> int (0/1, a recoverable error is pending) */
    NAT_ERR_MSG = 80,     /* err_msg()                -> string (message of pending error) */
    NAT_ERR_CLEAR = 81,   /* err_clear()              -> 0 */
    NAT_THROW = 82,       /* throw(msg)               -> 0 (sets error state; caught by try/catch) */
    NAT_OBJ_COPY = 83,    /* struct copy: called by compiler on struct assignment / init */
    NAT_FFI_OPEN = 84,    /* ffi_open(path)           -> handle (0 on failure, err set) */
    NAT_FFI_SYM = 85,     /* ffi_sym(handle, name)    -> fn ptr (0 on failure, err set) */
    NAT_FFI_CALL = 86,    /* ffi_call(fn, a0..a5)     -> int (6 int/pointer args, int/pointer result) */
    NAT_FFI_TO_CSTR = 87, /* ffi_to_cstr(s)           -> char* (malloc copy; free with ffi_free) */
    NAT_FFI_FROM_CSTR = 88,/* ffi_from_cstr(p)        -> string (copies strlen bytes; NULL -> "") */
    NAT_FFI_FREE = 89,    /* ffi_free(p)              -> 0 */
    NAT_FFI_CALL_I32 = 90,/* ffi_call_i32(fn,a0..a5)  -> int (C fn returning 32-bit int, sign-extended) */
    NAT_GUI_OPEN = 91,    /* gui_open(title, w, h)    -> int (1 ok / 0 no display or unsupported) */
    NAT_GUI_CLOSE = 92,   /* gui_close()              -> 0 */
    NAT_GUI_POLL = 93,    /* gui_poll()               -> int (1 if window was closed) */
    NAT_GUI_CLEAR = 94,   /* gui_clear(color)         -> 0 */
    NAT_GUI_RECT = 95,    /* gui_rect(x, y, w, h, color) -> 0 */
    NAT_GUI_TEXT = 96,    /* gui_text(x, y, str, color)  -> 0 */
    NAT_GUI_FLUSH = 97,   /* gui_flush()              -> 0 */
    NAT_GUI_ALERT = 98,   /* gui_alert(title, msg)    -> int (1 ok / 0 unsupported) */
    NAT_ERR_DIE = 99,     /* err_die(): if a pending error remains at exit, print it and exit(1) */
    NAT_FORMAT = 100,     /* format(fmt, tag/value list) -> string (%d %s %f %g %x %c %%) */
    NAT_STR_SET = 101,    /* s[i] = c: returns (possibly copied) string handle */
    NAT_FFI_INVOKE = 102, /* ffi_invoke(fn, args_list, want_double) -> int/double bits (mixed ints+doubles, variadic) */
    NAT_MAP_NEW = 103,    /* map_new() -> map handle */
    NAT_MAP_SET = 104,    /* map_set(m, key, val) -> 1 (previous value in *? just 1) */
    NAT_MAP_GET = 105,    /* map_get(m, key) -> value or 0 */
    NAT_MAP_HAS = 106,    /* map_has(m, key) -> 1/0 */
    NAT_MAP_DEL = 107,    /* map_del(m, key) -> 1 if removed, 0 otherwise */
    NAT_MAP_LEN = 108,    /* map_len(m) -> size */
    NAT_MAP_KEYS = 109,   /* map_keys(m) -> list of string handles */
    NAT_MAP_CLEAR = 110,  /* map_clear(m) -> 0 */
    /* v2.11.0: full immediate-mode GUI surface (drawing primitives, input
     * events, window control, clipboard and basic widgets). */
    NAT_GUI_PIXEL = 111,          /* gui_pixel(x, y, color) -> 0 */
    NAT_GUI_RECT_LINE = 112,      /* gui_rect_line(x, y, w, h, color) -> 0 */
    NAT_GUI_LINE = 113,           /* gui_line(x1, y1, x2, y2, color) -> 0 */
    NAT_GUI_CIRCLE = 114,         /* gui_circle(cx, cy, r, color) -> 0 (filled) */
    NAT_GUI_CIRCLE_LINE = 115,    /* gui_circle_line(cx, cy, r, color) -> 0 */
    NAT_GUI_TRIANGLE = 116,       /* gui_triangle(x1,y1,x2,y2,x3,y3,color) -> 0 */
    NAT_GUI_TEXT_EX = 117,        /* gui_text_ex(x, y, str, color, size) -> 0 */
    NAT_GUI_TEXT_WIDTH = 118,     /* gui_text_width(str, size) -> int */
    NAT_GUI_WIDTH = 119,          /* gui_width() -> int */
    NAT_GUI_HEIGHT = 120,         /* gui_height() -> int */
    NAT_GUI_SET_TITLE = 121,      /* gui_set_title(str) -> 0 */
    NAT_GUI_SET_SIZE = 122,       /* gui_set_size(w, h) -> 0 */
    NAT_GUI_MOUSE_X = 123,        /* gui_mouse_x() -> int */
    NAT_GUI_MOUSE_Y = 124,        /* gui_mouse_y() -> int */
    NAT_GUI_MOUSE_DOWN = 125,     /* gui_mouse_down(button) -> 1/0 */
    NAT_GUI_MOUSE_PRESSED = 126,  /* gui_mouse_pressed(button) -> 1/0 */
    NAT_GUI_MOUSE_RELEASED = 127, /* gui_mouse_released(button) -> 1/0 */
    NAT_GUI_MOUSE_WHEEL = 128,    /* gui_mouse_wheel() -> int (this frame) */
    NAT_GUI_KEY = 129,            /* gui_key() -> int (last char typed this frame) */
    NAT_GUI_KEY_PRESSED = 130,    /* gui_key_pressed(code) -> 1/0 */
    NAT_GUI_KEY_DOWN = 131,       /* gui_key_down(code) -> 1/0 */
    NAT_GUI_CLIPBOARD_SET = 132,  /* gui_clipboard_set(str) -> 1/0 */
    NAT_GUI_CLIPBOARD_GET = 133,  /* gui_clipboard_get() -> string */
    NAT_GUI_BUTTON = 134,         /* gui_button(x, y, w, h, label) -> 1/0 */
    NAT_GUI_CHECKBOX = 135,       /* gui_checkbox(x, y, label, checked) -> int */
    NAT_GUI_SLIDER = 136,         /* gui_slider(x, y, w, value, maxval) -> int */
    NAT_GUI_INPUT = 137,          /* gui_input(x, y, w, h, text) -> string */
    NAT_GUI_FULLSCREEN = 138,     /* gui_fullscreen(on) -> 0 */
    NAT_GUI_ELLIPSE = 139,        /* gui_ellipse(cx, cy, rx, ry, color) -> 0 (filled) */
    NAT_GUI_ELLIPSE_LINE = 140,   /* gui_ellipse_line(cx, cy, rx, ry, color) -> 0 */
    NAT_GUI_TEXT_HEIGHT = 141,    /* gui_text_height(size) -> int */
    NAT_GC_STATS = 142,           /* gc_stats() -> string ("objects=... bytes=... limit=... pending=... collected=...") */
    NAT_GC_TRIM = 143,            /* gc_trim() -> int (return heap pages to the OS, 1 if trimmed) */
    NAT_GUI_RESIZED = 144,        /* gui_resized() -> 1 if the window was resized this frame */
    NAT_GUI_FOCUSED = 145,        /* gui_focused() -> 1 while the window has keyboard focus */
    NAT_GUI_FOCUS_GAINED = 146,   /* gui_focus_gained() -> 1 if focus was gained this frame */
    NAT_GUI_FOCUS_LOST = 147,     /* gui_focus_lost() -> 1 if focus was lost this frame */
    NAT_COUNT = 148
};

/* Arity of each native, indexed by NAT_*. */
extern const unsigned char cyanrt_argc[NAT_COUNT];
extern int cyanrt_gc_pending_flag; /* nonzero when a GC is pending (cheap poll guard) */

/* Struct objects (flat: nfields 64-bit slots, length stored at [-1]) and raw pointers. */
int64_t *rt_newobj(int64_t nfields);
int64_t rt_obj_copy(int64_t h);
int64_t rt_fget(int64_t h, int64_t idx);
void rt_fset(int64_t h, int64_t idx, int64_t v);
int64_t rt_pload(int64_t addr);
void rt_pstore(int64_t addr, int64_t v);
/* Heap helpers used by AOT-generated C code and the VM/JIT. */
int64_t *rt_newarr(int64_t n);
int64_t rt_arr_get(const int64_t *a, int64_t i);
void rt_arr_set(int64_t *a, int64_t i, int64_t v);
int64_t rt_arr_len(const int64_t *a);
/* Dynamic lists (list / list_*).  A list handle is a GC object holding three
 * slots: [0]=length [1]=capacity [2]=data array (an rt_newarr block), so the
 * collector traces elements through the data array. */
int64_t rt_list_new(void);
int64_t rt_list_push(int64_t h, int64_t v);
int64_t rt_list_pop(int64_t h);
int64_t rt_list_get(int64_t h, int64_t i);
int64_t rt_list_set(int64_t h, int64_t i, int64_t v);
int64_t rt_list_len(int64_t h);
int64_t rt_list_insert(int64_t h, int64_t i, int64_t v);
int64_t rt_list_remove(int64_t h, int64_t i);
int64_t rt_list_clear(int64_t h);
int64_t rt_list_reverse(int64_t h);
int64_t rt_list_sort(int64_t h);
int64_t rt_list_contains(int64_t h, int64_t v);
int64_t rt_list_join(int64_t h, int64_t sep);
int64_t rt_list_clone(int64_t h);

/* String helpers.  A string value is a 64-bit handle to a shared, mutable
 * byte buffer (mutable strings: `+=` / str_append modify the buffer in place,
 * which is amortised O(1) and visible through every alias; use str_copy for
 * an independent copy). */
int64_t rt_str_from_literal(const char *cstr);
int64_t rt_str_concat(int64_t a, int64_t b);
int64_t rt_str_eq(int64_t a, int64_t b);

/* Fatal runtime error: prints "cyan: runtime error: <msg>" to stderr and
 * exits with status 70.  Used for division/modulo by zero, out-of-range
 * array access and recursion overflow — identically on all backends. */
void cyanrt_trap(const char *msg);
/* Optional trap location (function name / bytecode pc), set by the VM, JIT
 * and AOT backends; included in the runtime error message when non-NULL. */
extern const char *cyanrt_trap_func;
extern long cyanrt_trap_pc;
extern long cyanrt_trap_line;     /* direct source line (>=0 when known) */
/* Optional source line table of the current function (CYB v2): pc -> line. */
extern const uint32_t *cyanrt_trap_lpcs;
extern const uint32_t *cyanrt_trap_llns;
extern uint32_t cyanrt_trap_nlines;

/* Unified native dispatcher (argv[0] = "cyan") */
int64_t cyanrt_native(int idx, const int64_t *args, int argc);

/* Must be called once at program start with the program argv. */
void cyanrt_init(int argc, char **argv);

/* Garbage collector interface (conservative mark/sweep over string handles and
 * arrays).  The VM/JIT register their heap frames; AOT relies on the C stack.
 * cyanrt_gc_poll() is cheap and only collects when the allocation threshold
 * has been crossed; gc() calls cyanrt_gc_collect() directly. */
#define CYAN_GC_MAX_REGIONS 16384
extern const int64_t *cyanrt_gc_regions[CYAN_GC_MAX_REGIONS];
extern unsigned long cyanrt_gc_region_n[CYAN_GC_MAX_REGIONS];
extern int cyanrt_gc_nregions;
void cyanrt_gc_set_stack(void *anchor);
void cyanrt_gc_set_globals(void *p, unsigned long nwords);
void cyanrt_gc_add_root(const void *p, unsigned long nwords);
void cyanrt_gc_push_frame(const void *p, unsigned long nwords);
void cyanrt_gc_pop_frame(void);
void cyanrt_gc_update_top(const void *p, unsigned long nwords);
void cyanrt_gc_poll(void);
int64_t cyanrt_gc_collect(void);

#endif
