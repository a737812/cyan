/* Cyan JIT backend interface */
#ifndef CYANJIT_H
#define CYANJIT_H
#include "cyan.h"
#include <stdint.h>

typedef int64_t (*JitInterpFn)(uint32_t fidx, const int64_t *args);

/* Interpreter fallback callback (set by cyanvm.c). */
void jit_set_interp(JitInterpFn fn);
/* Non-zero when this build has a native machine-code backend for the host arch. */
int jit_available(void);
/* Execute program entry through the JIT. Returns 1 if the JIT took over (result in *out),
 * 0 if unavailable (caller should call the interpreter). */
int jit_run(CybProgram *p, int64_t *globals, uint32_t entry, int64_t *out);

#endif
