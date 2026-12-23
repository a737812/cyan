#!/usr/bin/env bash
# Build the benchmarks and time them on all three Cyan backends.
# Usage: bash benchmarks/run.sh [build-dir]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$ROOT/build}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
python3 - "$ROOT" "$BIN" "$TMP" <<'PY'
import os, subprocess, sys, time
root, binp, tmp = sys.argv[1:4]
benches = sorted(f[:-3] for f in os.listdir(os.path.join(root, "benchmarks")) if f.endswith(".cy"))
def best(cmd, env=None, n=3):
    t = 1e9
    for _ in range(n):
        t0 = time.perf_counter()
        subprocess.run(cmd, env=env, stdout=subprocess.DEVNULL, check=True)
        t = min(t, time.perf_counter() - t0)
    return t
for b in benches:
    src = os.path.join(root, "benchmarks", b + ".cy")
    cyb = os.path.join(tmp, b + ".cyb")
    exe = os.path.join(tmp, b + ".bin")
    subprocess.run([os.path.join(binp, "cyanc"), src, "-o", cyb], check=True)
    subprocess.run([os.path.join(binp, "cyanaot"), cyb, "-o", exe], check=True, stdout=subprocess.DEVNULL)
    e_interp = dict(os.environ, CYAN_JIT="0")
    print("%-6s interp=%.4fs jit=%.4fs aot=%.4fs" % (
        b,
        best([os.path.join(binp, "cyanvm"), cyb], e_interp),
        best([os.path.join(binp, "cyanvm"), cyb]),
        best([exe]),
    ))
PY
