# Cyan benchmarks (x86_64, sandbox container)

Best of 3 runs, seconds. Source programs in this directory; run `bash benchmarks/run.sh`.

| benchmark | interpreter (`CYAN_JIT=0`) | JIT (`cyanvm`) | AOT (`cyanaot`, `-O3`) |
|---|---:|---:|---:|
| `fib(32)` (recursive)   | 0.128 s | 0.153 s | 0.010 s |
| `loop` (20M × `i % 7`)  | 0.465 s | 0.096 s | 0.016 s |
| `array` (10M loads)     | 0.240 s | 0.045 s | 0.015 s |
| `str` (200k `+= "ab"`)  | 0.007 s | 0.003 s | 0.002 s |

Notes (v1.1.0):

- The interpreter's per-call frame only zeroes the function's declared local
  slots (not all 256), which roughly halved recursive call time.
- The x86_64 JIT inlines integer div/mod and array bounds checks on their fast
  paths instead of calling C helpers; the AOT backend defaults to `-O3`.
- AOT recursion is plain native calls, hence an order of magnitude faster on
  call-heavy code; JIT wins clearly on loops and arrays.
- Reproduce on any machine with: `make && bash benchmarks/run.sh`.
