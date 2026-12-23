# Cyan benchmarks (x86_64, sandbox container)

Best of 3 runs, seconds. Source programs in this directory; run `bash benchmarks/run.sh`.

| benchmark | interpreter (`CYAN_JIT=0`) | JIT (`cyanvm`) | AOT (`cyanaot`, `-O3`) |
|---|---:|---:|---:|
| `fib(32)` (recursive)   | 0.158 s | 0.024 s | 0.010 s |
| `loop` (20M × `i % 7`)  | 0.548 s | 0.095 s | 0.015 s |
| `array` (10M loads)     | 0.290 s | 0.045 s | 0.015 s |
| `str` (200k `+= "ab"`)  | 0.007 s | 0.003 s | 0.002 s |

Notes (v1.2.0):

- Conservative mark/sweep GC now reclaims strings and arrays on all three backends
  (explicit `gc()` builtin also available); memory stays bounded on allocation-heavy loops.
- The x86_64 and AArch64 JITs allocate locals and the value stack directly on the native
  stack, so JIT-to-JIT calls are plain native `call`/`blr` through `ctx->cache[fi]` with an
  inline depth guard in the prologue — no C helper or heap frame allocation per call.
  `fib(32)` JIT dropped from 0.153 s to 0.024 s (interpreter 0.158 s, AOT 0.010 s).
- AOT remains the fastest on call-heavy code (plain native calls + `-O3`); JIT is now
  several times faster than the interpreter on recursion and calls.
- AArch64 (QEMU) 10M simple calls: interpreter ~7.7 s, JIT ~0.45 s.
