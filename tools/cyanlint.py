#!/usr/bin/env python3
"""cyanlint — static checker for Cyan source files.

Runs `cyanc --check` for compiler diagnostics (syntax, type errors, unused
variables) and adds a few lightweight style checks.

Usage: cyanlint [--strict] [--json] file.cy [...]
Exit status: 0 clean, 1 diagnostics found (warnings only count with --strict).
"""
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CYANC = os.environ.get("CYANC") or os.path.join(ROOT, "build", "cyanc")
DIAG_RE = re.compile(r"^(?:cyanc:\s*)?(.+?):(\d+):\s*(warning|error):\s*(.*)$")


def find_cyanc():
    if os.path.exists(CYANC):
        return CYANC
    for p in ("/usr/local/bin/cyanc", "/usr/bin/cyanc"):
        if os.path.exists(p):
            return p
    return CYANC


def lint_file(path, strict, use_json):
    diags = []
    cmd = [find_cyanc(), "--check", "-I", os.path.join(ROOT, "lib", "std"), path]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True)
    except OSError as e:
        diags.append({"file": path, "line": 0, "severity": "error", "message": "cannot run cyanc: %s" % e})
        return diags
    for line in (r.stderr or "").splitlines():
        m = DIAG_RE.match(line.strip())
        if m:
            diags.append({"file": m.group(1), "line": int(m.group(2)),
                          "severity": m.group(3), "message": m.group(4)})
        elif line.strip():
            diags.append({"file": path, "line": 0, "severity": "error", "message": line.strip()})
    try:
        src = open(path, "r", encoding="utf-8", errors="replace").read().splitlines()
    except OSError:
        src = []
    for i, ln in enumerate(src, 1):
        if "\t" in ln:
            diags.append({"file": path, "line": i, "severity": "warning", "message": "tab character in source"})
        if ln.rstrip() != ln:
            diags.append({"file": path, "line": i, "severity": "warning", "message": "trailing whitespace"})
        if len(ln) > 160:
            diags.append({"file": path, "line": i, "severity": "warning", "message": "line longer than 160 characters"})
    return diags


def main(argv):
    strict = False
    use_json = False
    files = []
    for a in argv[1:]:
        if a == "--strict":
            strict = True
        elif a == "--json":
            use_json = True
        elif a in ("-h", "--help"):
            print(__doc__.strip())
            return 0
        else:
            files.append(a)
    if not files:
        sys.stderr.write("cyanlint: no input files\n")
        return 2
    rc = 0
    all_diags = []
    for f in files:
        ds = lint_file(f, strict, use_json)
        all_diags.extend(ds)
        for d in ds:
            if not use_json:
                sys.stderr.write("%s:%d: %s: %s\n" % (d["file"], d["line"], d["severity"], d["message"]))
        if any(d["severity"] == "error" for d in ds):
            rc = 1
        elif strict and ds:
            rc = 1
    if use_json:
        print(json.dumps(all_diags, ensure_ascii=False))
    elif not all_diags:
        sys.stderr.write("cyanlint: %d file(s) clean\n" % len(files))
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
