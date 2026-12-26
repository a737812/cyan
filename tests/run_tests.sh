#!/usr/bin/env bash
# Cyan test runner: compiles every tests/cases/*.cy and runs it on the
# interpreter, the JIT and the AOT backend, comparing stdout byte-for-byte
# against the matching .out file. Also checks the diagnostics in tests/errors.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${CYAN_BIN:-$ROOT/build}"
RUN="${CYAN_RUNNER:-}"   # optional emulator prefix, e.g. "qemu-aarch64 -L /usr/aarch64-linux-gnu"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

pass=0
fail=0
skip=0
ok()   { pass=$((pass + 1)); }
bad()  { fail=$((fail + 1)); printf '  FAIL: %s\n' "$1"; }

run_backend() { # name prog outfile args... (stdin from $STDIN_FILE)
    local name="$1" prog="$2" out="$3"; shift 3
    if [ -n "${STDIN_FILE:-}" ]; then
        if [ "$name" = "interp" ]; then
            CYAN_JIT=0 $RUN "$BIN/cyanvm" "$prog" "$@" <"$STDIN_FILE" >"$out" 2>"$TMP/err"
        elif [ "$name" = "jit" ]; then
            $RUN "$BIN/cyanvm" "$prog" "$@" <"$STDIN_FILE" >"$out" 2>"$TMP/err"
        else
            $RUN "$prog" "$@" <"$STDIN_FILE" >"$out" 2>"$TMP/err"
        fi
    else
        if [ "$name" = "interp" ]; then
            CYAN_JIT=0 $RUN "$BIN/cyanvm" "$prog" "$@" </dev/null >"$out" 2>"$TMP/err"
        elif [ "$name" = "jit" ]; then
            $RUN "$BIN/cyanvm" "$prog" "$@" </dev/null >"$out" 2>"$TMP/err"
        else
            $RUN "$prog" "$@" </dev/null >"$out" 2>"$TMP/err"
        fi
    fi
}

HAVE_AOT=0
if [ -z "${CYAN_NO_AOT:-}" ] && { command -v gcc >/dev/null 2>&1 || command -v cc >/dev/null 2>&1 || command -v clang >/dev/null 2>&1; }; then
    HAVE_AOT=1
fi

echo "== language tests =="
for src in "$ROOT"/tests/cases/*.cy; do
    name="$(basename "$src" .cy)"
    [ "$name" = "preproc_inc" ] && continue
    exp="$ROOT/tests/cases/$name.out"
    cyb="$TMP/$name.cyb"
    args=()
    if [ -f "$ROOT/tests/cases/$name.args" ]; then
        # shellcheck disable=SC2207
        args=($(cat "$ROOT/tests/cases/$name.args"))
    fi
    STDIN_FILE=""
    [ -f "$ROOT/tests/cases/$name.in" ] && STDIN_FILE="$ROOT/tests/cases/$name.in"

    if ! $RUN "$BIN/cyanc" "$src" -I "$ROOT/lib/std" -o "$cyb" 2>"$TMP/cerr"; then
        bad "$name: compile failed: $(cat "$TMP/cerr")"
        continue
    fi
    case_fail=0

    run_backend interp "$cyb" "$TMP/$name.interp" "${args[@]}"
    if ! diff -u "$exp" "$TMP/$name.interp" >"$TMP/diff" 2>&1; then
        bad "$name [interp]"; head -20 "$TMP/diff" | sed 's/^/    /'; case_fail=1
    fi

    run_backend jit "$cyb" "$TMP/$name.jit" "${args[@]}"
    if ! diff -u "$exp" "$TMP/$name.jit" >"$TMP/diff" 2>&1; then
        bad "$name [jit]"; head -20 "$TMP/diff" | sed 's/^/    /'; case_fail=1
    fi

    if [ "$HAVE_AOT" = 1 ]; then
        if $RUN "$BIN/cyanaot" "$cyb" -o "$TMP/$name.bin" >/dev/null 2>"$TMP/aerr"; then
            run_backend aot "$TMP/$name.bin" "$TMP/$name.aot" "${args[@]}"
            if ! diff -u "$exp" "$TMP/$name.aot" >"$TMP/diff" 2>&1; then
                bad "$name [aot]"; head -20 "$TMP/diff" | sed 's/^/    /'; case_fail=1
            fi
        else
            bad "$name [aot compile]: $(cat "$TMP/aerr")"; case_fail=1
        fi
    else
        skip=$((skip + 1))
    fi
    if [ "$case_fail" = 0 ]; then
        ok
        echo "  ok   $name"
    fi
done

echo "== error diagnostics =="
for src in "$ROOT"/tests/errors/*.cy; do
    name="$(basename "$src" .cy)"
    pat="$(cat "$ROOT/tests/errors/$name.err")"
    if $RUN "$BIN/cyanc" "$src" -o "$TMP/$name.cyb" >/dev/null 2>"$TMP/errout"; then
        bad "errors/$name: compiled successfully but an error was expected"
    elif ! grep -qF -- "$pat" "$TMP/errout"; then
        bad "errors/$name: stderr did not contain '$pat': $(cat "$TMP/errout")"
    else
        ok
        echo "  ok   errors/$name"
    fi
done

echo "== runtime traps (must fail identically on every backend) =="
for src in "$ROOT"/tests/traps/*.cy; do
    [ -e "$src" ] || continue
    name="$(basename "$src" .cy)"
    pat="$(cat "$ROOT/tests/traps/$name.err")"
    cyb="$TMP/trap_$name.cyb"
    if ! $RUN "$BIN/cyanc" "$src" -I "$ROOT/lib/std" -o "$cyb" 2>"$TMP/cerr"; then
        bad "traps/$name: compile failed: $(cat "$TMP/cerr")"
        continue
    fi
    t_ok=1
    want_rc=70
    [ -f "$ROOT/tests/traps/$name.rc" ] && want_rc="$(cat "$ROOT/tests/traps/$name.rc")"
    check_trap() { # $1=label $2=stdout file $3=stderr file $4=rc
        if [ "$4" != "$want_rc" ]; then bad "traps/$name [$1]: exit code $4 (expected $want_rc)"; t_ok=0; return; fi
        if ! grep -qF -- "$pat" "$3"; then bad "traps/$name [$1]: stderr missing '$pat': $(cat "$3")"; t_ok=0; return; fi
        if [ -s "$2" ]; then bad "traps/$name [$1]: unexpected stdout: $(cat "$2")"; t_ok=0; fi
    }
    set +e
    CYAN_JIT=0 $RUN "$BIN/cyanvm" "$cyb" </dev/null >"$TMP/t1.out" 2>"$TMP/t1.err"; rc=$?
    check_trap interp "$TMP/t1.out" "$TMP/t1.err" "$rc"
    $RUN "$BIN/cyanvm" "$cyb" </dev/null >"$TMP/t2.out" 2>"$TMP/t2.err"; rc=$?
    check_trap jit "$TMP/t2.out" "$TMP/t2.err" "$rc"
    if [ "$HAVE_AOT" = 1 ]; then
        if $RUN "$BIN/cyanaot" "$cyb" -o "$TMP/trap_$name.bin" >/dev/null 2>"$TMP/aerr"; then
            $RUN "$TMP/trap_$name.bin" </dev/null >"$TMP/t3.out" 2>"$TMP/t3.err"; rc=$?
            check_trap aot "$TMP/t3.out" "$TMP/t3.err" "$rc"
        else
            bad "traps/$name [aot compile]: $(cat "$TMP/aerr")"; t_ok=0
        fi
    fi
    set -e
    if [ "$t_ok" = 1 ]; then ok; echo "  ok   traps/$name"; fi
done

echo "== bytecode assembler =="
for src in "$ROOT"/tests/asm/*.cya; do
    [ -e "$src" ] || continue
    name="$(basename "$src" .cya)"
    exp="$ROOT/tests/asm/$name.out"
    if ! $RUN "$BIN/cyanas" "$src" -o "$TMP/$name.cyb" 2>"$TMP/aerr"; then
        bad "asm/$name: assemble failed: $(cat "$TMP/aerr")"
        continue
    fi
    $RUN "$BIN/cyanvm" "$TMP/$name.cyb" >"$TMP/$name.out" 2>"$TMP/aerr"
    if diff -u "$exp" "$TMP/$name.out" >"$TMP/diff" 2>&1; then
        ok; echo "  ok   asm/$name"
    else
        bad "asm/$name"; head -10 "$TMP/diff" | sed 's/^/    /'
    fi
done

echo "== bytecode loader robustness =="
if [ -f "$TMP/hello.cyb" ]; then
    printf 'CYAN\001\000\000\000\377\377\377\377' >"$TMP/trunc.cyb"
    if $RUN "$BIN/cyanvm" "$TMP/trunc.cyb" >/dev/null 2>&1; then
        bad "truncated bytecode was accepted"
    else
        ok; echo "  ok   truncated header rejected"
    fi
    printf 'AEBC\001\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000' >"$TMP/oldmagic.cyb"
    if $RUN "$BIN/cyanvm" "$TMP/oldmagic.cyb" >/dev/null 2>&1; then
        bad "foreign bytecode magic was accepted"
    else
        ok; echo "  ok   foreign magic rejected"
    fi
fi

echo "== package manager (cypm) =="
if command -v python3 >/dev/null 2>&1 && [ -f "$ROOT/tools/cypm.py" ]; then
    P="$TMP/cypmtest"
    BINDIR="$(cd "$BIN" 2>/dev/null && pwd || echo "$BIN")"
    mkdir -p "$P/reg/packages" "$P/app"
    # strutil 1.0.0 (no deps) + mathx 1.0.0 + mathx 1.1.0 (depends on strutil ^1.0.0)
    mkdir -p "$P/s1/src" "$P/m0/src" "$P/m1/src"
    printf '{"name":"strutil","version":"1.0.0"}\n' > "$P/s1/cyan.json"
    printf 'namespace strutil {\n    string wrap(string s) { return "[" + s + "]"; }\n}\n' > "$P/s1/src/strutil.cy"
    printf '{"name":"mathx","version":"1.0.0"}\n' > "$P/m0/cyan.json"
    printf 'namespace mathx {\n    int triple(int x) { return x * 3; }\n}\n' > "$P/m0/src/mathx.cy"
    printf '{"name":"mathx","version":"1.1.0","dependencies":{"strutil":"^1.0.0"}}\n' > "$P/m1/cyan.json"
    printf '#include <strutil.cy>\nnamespace mathx {\n    int triple(int x) { return x * 3; }\n    string label(int x) { return strutil::wrap(to_str(triple(x))); }\n}\n' > "$P/m1/src/mathx.cy"
    cypm_ok=1
    (cd "$P/s1" && CYAN_BIN="$BINDIR" python3 "$ROOT/tools/cypm.py" pack >/dev/null 2>"$P/err") || cypm_ok=0
    (cd "$P/m0" && CYAN_BIN="$BINDIR" python3 "$ROOT/tools/cypm.py" pack >/dev/null 2>>"$P/err") || cypm_ok=0
    (cd "$P/m1" && CYAN_BIN="$BINDIR" python3 "$ROOT/tools/cypm.py" pack >/dev/null 2>>"$P/err") || cypm_ok=0
    cp "$P/s1/dist/strutil-1.0.0.cypkg" "$P/m0/dist/mathx-1.0.0.cypkg" "$P/m1/dist/mathx-1.1.0.cypkg" "$P/reg/packages/"
    # local HTTP registry server (tests the real network fetch + semver solver + transitive deps)
    PORT="$(python3 - <<'PY'
import socket
s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()
PY
)"
    cat > "$P/reg/index.json" <<IDX
{"packages": {
  "strutil": {"versions": {"1.0.0": {"url": "http://127.0.0.1:$PORT/packages/strutil-1.0.0.cypkg", "deps": {}}}},
  "mathx": {"versions": {
      "1.0.0": {"url": "http://127.0.0.1:$PORT/packages/mathx-1.0.0.cypkg", "deps": {}},
      "1.1.0": {"url": "http://127.0.0.1:$PORT/packages/mathx-1.1.0.cypkg", "deps": {"strutil": "^1.0.0"}}}}
}}
IDX
    (cd "$P/reg" && python3 -m http.server "$PORT" --bind 127.0.0.1 >/dev/null 2>&1) &
    SRV=$!
    sleep 1
    (cd "$P/app" && CYAN_BIN="$BINDIR" python3 "$ROOT/tools/cypm.py" init demo >/dev/null 2>>"$P/err") || cypm_ok=0
    printf '#include <mathx.cy>\nint main() {\n    print(mathx::triple(14));\n    print(mathx::label(5));\n    return 0;\n}\n' > "$P/app/src/main.cy"
    (cd "$P/app" && CYAN_BIN="$BINDIR" CYPM_REGISTRY="http://127.0.0.1:$PORT/index.json" python3 "$ROOT/tools/cypm.py" add "mathx@^1.0.0" >/dev/null 2>>"$P/err") || cypm_ok=0
    out="$(cd "$P/app" && CYAN_BIN="$BINDIR" CYAN_RUNNER="${CYAN_RUNNER:-}" python3 "$ROOT/tools/cypm.py" run 2>>"$P/err")" || cypm_ok=0
    lockok=0
    grep -q '"version": "1.1.0"' "$P/app/vendor/lock.json" 2>/dev/null && grep -q '"strutil"' "$P/app/vendor/lock.json" 2>/dev/null && lockok=1
    kill "$SRV" 2>/dev/null || true
    wait "$SRV" 2>/dev/null || true
    if [ "$cypm_ok" = 1 ] && [ "$lockok" = 1 ] && [ "$out" = "$(printf '42\n[15]')" ]; then
        ok; echo "  ok   cypm (registry add: semver resolve + transitive deps + build/run)"
    else
        bad "cypm: output '$out' lockok=$lockok err: $(cat "$P/err" 2>/dev/null)"
    fi
else
    echo "  skip cypm (python3 not found)"
fi

# ---- developer tools (formatter / lint / repl / LSP) and --lib shared library ----
if command -v python3 >/dev/null 2>&1 && [ -z "$RUN" ]; then
    T="$TMP/tools"; mkdir -p "$T"
    printf 'int main(){\nint x=1+2;\nif(x>0){print(x);}\nreturn 0;\n}\n' > "$T/u.cy"
    if python3 "$ROOT/tools/cyanfmt.py" "$T/u.cy" | grep -q '^    int x=1+2;$'; then ok; echo "  ok   cyanfmt (indentation)"; else bad "cyanfmt"; fi
    if python3 "$ROOT/tools/cyanfmt.py" "$T/u.cy" > "$T/f.cy" && python3 "$ROOT/tools/cyanfmt.py" --check "$T/f.cy"; then ok; echo "  ok   cyanfmt --check"; else bad "cyanfmt --check"; fi
    if python3 "$ROOT/tools/cyanlint.py" "$T/f.cy" 2>/dev/null; then ok; echo "  ok   cyanlint (clean file)"; else bad "cyanlint clean"; fi
    if printf 'int main() {\n  int x = ;\n  return 0;\n}\n' > "$T/bad.cy" && ! python3 "$ROOT/tools/cyanlint.py" "$T/bad.cy" >/dev/null 2>&1; then ok; echo "  ok   cyanlint (syntax error reported)"; else bad "cyanlint bad"; fi
    rout="$(printf 'int x = 5;\nx * 2\nx + 1\n:quit\n' | CYAN_BIN="$BIN" python3 "$ROOT/tools/cyanrepl.py" 2>&1 | tr '\n' ' ')"
    if [ "$rout" = "ok 10 6 " ]; then ok; echo "  ok   cyanrepl (state persists across inputs)"; else bad "cyanrepl: '$rout'"; fi
    printf 'int add(int a, int b) { return a + b; }\nint mul(int a, int b) { return a * b; }\n' > "$T/lib.cy"
    if "$BIN/cyanc" --lib "$T/lib.cy" -o "$T/lib.cyb" >/dev/null 2>&1 && "$BIN/cyanaot" "$T/lib.cyb" --lib -o "$T/libfoo.so" --header "$T/foo.h" >/dev/null 2>&1 && grep -q 'cyan_add' "$T/foo.h"; then
        ok; echo "  ok   cyanaot --lib (shared library + generated header)"
    else
        bad "cyanaot --lib"
    fi
    if "$BIN/cyanaot" "$T/lib.cyb" -o "$T/emitbin" --emit-c >/dev/null 2>&1 && [ -x "$T/emitbin" ] && grep -q 'fnbody_' "$T/emitbin.c"; then
        ok; echo "  ok   cyanaot --emit-c keeps binary and writes <out>.c"
    else
        bad "cyanaot --emit-c"
    fi
    if command -v cc >/dev/null 2>&1 && [ -f "$T/libfoo.so" ]; then
        printf '#include <stdio.h>\n#include "foo.h"\nint main(void){ cyan_lib_init(); printf("%%lld", (long long)cyan_add(2,3)); return 0; }\n' > "$T/host.c"
        if cc "$T/host.c" -L"$T" -l:libfoo.so -Wl,-rpath,"$T" -o "$T/host" 2>/dev/null && [ "$("$T/host")" = "5" ]; then
            ok; echo "  ok   shared library callable from C host"
        else
            bad "lib host call"
        fi
    fi
fi

# ---- process exit status follows main()'s low 8 bits on every backend ----
T="$TMP/exitcode"; mkdir -p "$T"
printf 'int main() { print("ok"); return 7; }\n' > "$T/m.cy"
if $RUN "$BIN/cyanc" "$T/m.cy" -I "$ROOT/lib/std" -o "$T/m.cyb" >/dev/null 2>&1; then
    if $RUN "$BIN/cyanvm" "$T/m.cyb" >/dev/null 2>&1; then rc_vm=0; else rc_vm=$?; fi
    rc_aot=7
    if [ "$HAVE_AOT" = 1 ]; then
        if $RUN "$BIN/cyanaot" "$T/m.cyb" -o "$T/m.bin" >/dev/null 2>&1; then
            if $RUN "$T/m.bin" >/dev/null 2>&1; then rc_aot=0; else rc_aot=$?; fi
        else
            rc_aot=99
        fi
    fi
    if [ "$rc_vm" = 7 ] && [ "$rc_aot" = 7 ]; then ok; echo "  ok   main() return value becomes exit status (vm + aot)"; else bad "exit status vm=$rc_vm aot=$rc_aot"; fi
else
    bad "exit status compile"
fi

echo
echo "passed: $pass   failed: $fail   (aot skipped for $skip cases)"
[ "$fail" = 0 ]
