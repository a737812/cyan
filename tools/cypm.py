#!/usr/bin/env python3
"""cypm — the Cyan package manager.

Project manifest: cyan.json  {"name": ..., "version": ..., "dependencies": {...}}
  dependencies maps a package name to a version constraint ("^1.2.0", ">=1.0.0 <2.0.0",
  "1.0.0", "*") or a local source ("file:../pkg.cypkg" or "file:../pkg-dir").

Registry: an HTTP(S) JSON index (default: the community index; override with the
CYPM_REGISTRY env var or "registry" in cyan.json):
  {"packages": {"name": {"versions": {"1.0.0": {"url": "...cypkg", "deps": {"other": "^1.0.0"}}}}}}
Installed packages are unpacked into ./vendor/<name>/ and the resolution result is
recorded in ./vendor/lock.json. `cypm build` compiles src/main.cy with
-I vendor/<name>/src and -I <cyan repo>/lib/std, emitting build/<name>.cyb.

Commands:
  cypm init [name]             create cyan.json and src/main.cy in the current dir
  cypm pack                    build dist/<name>-<version>.cypkg from the current dir
  cypm add <name[@constraint] | file.cypkg | dir>   add a dependency (resolves+installs)
  cypm remove <name>           drop a dependency and its vendor directory
  cypm install                 resolve & install everything in cyan.json (transitive)
  cypm list                    list direct + transitive dependencies and versions
  cypm search <term>           search the registry index
  cypm build [--out FILE]      compile src/main.cy (cyanc -I ... -> build/<name>.cyb)
  cypm run [args...]           build, then run the bytecode with cyanvm
  cypm index <dir>             build a registry index.json from *.cypkg files in <dir>
Environment: CYAN_BIN, CYAN_STD, CYAN_RUNNER, CYPM_REGISTRY.
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

MANIFEST = "cyan.json"
VENDOR = "vendor"
LOCK = "lock.json"
DEFAULT_REGISTRY = "https://api.github.com/repos/a737812/cyan-packages/contents/index.json"

TEMPLATE_MAIN = """int main() {
    print("hello from Cyan");
    return 0;
}
"""


def die(msg):
    sys.stderr.write("cypm: error: %s\n" % msg)
    sys.exit(1)


def load_manifest(d="."):
    p = os.path.join(d, MANIFEST)
    if not os.path.exists(p):
        die("no %s found (run `cypm init` first)" % MANIFEST)
    try:
        with open(p, encoding="utf-8") as f:
            m = json.load(f)
    except Exception as e:
        die("cannot parse %s: %s" % (p, e))
    m.setdefault("name", os.path.basename(os.path.abspath(d)))
    m.setdefault("version", "0.1.0")
    m.setdefault("dependencies", {})
    return m


def save_manifest(m, d="."):
    with open(os.path.join(d, MANIFEST), "w", encoding="utf-8") as f:
        json.dump(m, f, indent=2, ensure_ascii=False)
        f.write("\n")


def find_bin(name):
    env = os.environ.get("CYAN_BIN")
    cands = []
    if env:
        cands.append(os.path.join(env, name))
    here = os.path.dirname(os.path.abspath(__file__))
    cands += [os.path.join(here, name), os.path.join(here, "..", "build", name),
              os.path.join("build", name)]
    for c in cands:
        if os.path.exists(c):
            return os.path.abspath(c)
    w = shutil.which(name)
    if w:
        return w
    die("cannot find '%s' (set CYAN_BIN to the directory holding cyanc/cyanvm)" % name)


def std_dir():
    env = os.environ.get("CYAN_STD")
    if env:
        return env
    here = os.path.dirname(os.path.abspath(__file__))
    for c in (os.path.join(here, "..", "lib", "std"),
              os.path.join(os.path.dirname(find_bin("cyanc")), "..", "lib", "std")):
        if os.path.isdir(c):
            return os.path.abspath(c)
    return None


def runner_prefix():
    return shlex.split(os.environ.get("CYAN_RUNNER", ""))


def run(cmd, **kw):
    return subprocess.run(runner_prefix() + cmd, **kw)


# ---------------- semver ----------------

_VER_RE = re.compile(r"^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.]+))?$")


def parse_ver(s):
    m = _VER_RE.match(s.strip())
    if not m:
        raise ValueError("invalid version '%s'" % s)
    pre = m.group(4)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3)), 0 if pre else 1, pre or "")


def _cmp_ver(a, b):
    pa, pb = parse_ver(a), parse_ver(b)
    # pre-release sorts before release
    ka = (pa[0], pa[1], pa[2], pa[3], "")
    kb = (pb[0], pb[1], pb[2], pb[3], "")
    if ka != kb:
        return -1 if ka < kb else 1
    if pa[4] == pb[4]:
        return 0
    return -1 if pa[4] < pb[4] else 1


def ver_satisfies(ver, constraint):
    """Check a version string against a constraint like '^1.2.0', '>=1.0.0 <2.0.0', '*', '1.2.3'."""
    c = constraint.strip()
    if c in ("", "*", "latest", "any"):
        return True
    parts = [p for p in re.split(r"[,\s]+", c) if p]
    for part in parts:
        if part in ("*", "latest", "any"):
            continue
        m = re.match(r"^(\^|~|>=|<=|>|<|=)?\s*v?(\d+)(?:\.(\d+))?(?:\.(\d+))?$", part)
        if not m:
            die("invalid version constraint '%s'" % constraint)
        op = m.group(1) or "="
        maj = int(m.group(2))
        minor = int(m.group(3)) if m.group(3) is not None else None
        patch = int(m.group(4)) if m.group(4) is not None else None
        v = parse_ver(ver)
        if op == "^":
            lo = (maj, minor or 0, patch or 0, 0, "")
            if maj > 0:
                hi = (maj + 1, 0, 0, 0, "")
            elif minor is not None and minor > 0:
                hi = (0, minor + 1, 0, 0, "")
            else:
                hi = (0, 0, (patch or 0) + 1, 0, "")
            if not (lo <= (v[0], v[1], v[2], 0, "") < hi):
                return False
        elif op == "~":
            lo = (maj, minor or 0, patch or 0, 0, "")
            hi = (maj, (minor or 0) + 1, 0, 0, "")
            if not (lo <= (v[0], v[1], v[2], 0, "") < hi):
                return False
        else:
            if patch is None:
                # '1' or '1.2' -> prefix match
                if maj != v[0]:
                    return False
                if minor is not None and minor != v[1]:
                    return False
                continue
            base = (maj, minor, patch, 0, "")
            cur = (v[0], v[1], v[2], 0, "")
            if op == "=" and cur != base:
                return False
            if op == ">=" and cur < base:
                return False
            if op == "<=" and cur > base:
                return False
            if op == ">" and cur <= base:
                return False
            if op == "<" and cur >= base:
                return False
    return True


# ---------------- registry & resolution ----------------

def registry_url(manifest=None):
    env = os.environ.get("CYPM_REGISTRY")
    if env:
        return env
    if manifest and manifest.get("registry"):
        return manifest["registry"]
    return DEFAULT_REGISTRY


def fetch_registry(url):
    if url.startswith("file://") or os.path.exists(url):
        path = url[7:] if url.startswith("file://") else url
        try:
            with open(path, encoding="utf-8") as f:
                return json.load(f)
        except Exception as e:
            die("cannot read registry %s: %s" % (url, e))
    try:
        hdrs = {"User-Agent": "cypm/0.2"}
        if "api.github.com" in url:
            hdrs["Accept"] = "application/vnd.github.raw"
        req = urllib.request.Request(url, headers=hdrs)
        with urllib.request.urlopen(req, timeout=30) as r:
            return json.loads(r.read().decode("utf-8"))
    except Exception as e:
        die("cannot fetch registry %s: %s" % (url, e))


def pick_versions(registry, name, constraints):
    entry = registry.get("packages", {}).get(name)
    if not entry:
        die("package '%s' not found in the registry" % name)
    vers = list(entry.get("versions", {}).keys())
    ok = []
    for v in vers:
        try:
            if all(ver_satisfies(v, c) for c in constraints):
                ok.append(v)
        except ValueError:
            continue
    ok.sort(key=lambda s: (parse_ver(s)[0], parse_ver(s)[1], parse_ver(s)[2], parse_ver(s)[3], parse_ver(s)[4]), reverse=True)
    return ok


def resolve(registry, root_deps):
    """Backtracking resolver: root_deps is {name: constraint}.  Returns {name: {version, url, deps}}."""
    chosen = {}

    def constraints_ok(cons):
        for n, cs in cons.items():
            if n in chosen and not all(ver_satisfies(chosen[n], c) for c in cs):
                return False
        return True

    def rec(cons):
        if not constraints_ok(cons):
            return False
        pending = [n for n in cons if n not in chosen]
        if not pending:
            return True
        name = pending[0]
        for v in pick_versions(registry, name, cons[name]):
            entry = registry["packages"][name]["versions"][v]
            chosen[name] = v
            ncons = {k: list(val) for k, val in cons.items()}
            for dn, dc in (entry.get("deps") or {}).items():
                ncons.setdefault(dn, [])
                if dc not in ncons[dn]:
                    ncons[dn].append(dc)
            if rec(ncons):
                return True
            del chosen[name]
        return False

    cons = {}
    for n, c in root_deps.items():
        cons[n] = [c or "*"]
    if not rec(cons):
        die("cannot resolve dependencies: %s" % ", ".join("%s %s" % (n, c) for n, cs in cons.items() for c in cs))
    out = {}
    for n, v in chosen.items():
        entry = registry["packages"][n]["versions"][v]
        out[n] = {"version": v, "url": entry.get("url", ""), "deps": entry.get("deps") or {}}
    return out


def download(url, dest):
    if url.startswith("file://") or os.path.exists(url):
        path = url[7:] if url.startswith("file://") else url
        shutil.copyfile(path, dest)
        return
    try:
        hdrs = {"User-Agent": "cypm/0.2"}
        if "api.github.com" in url:
            hdrs["Accept"] = "application/vnd.github.raw"
        req = urllib.request.Request(url, headers=hdrs)
        with urllib.request.urlopen(req, timeout=60) as r, open(dest, "wb") as f:
            shutil.copyfileobj(r, f)
    except Exception as e:
        die("cannot download %s: %s" % (url, e))


def read_pkg_manifest(path):
    if os.path.isdir(path):
        p = os.path.join(path, MANIFEST)
        if not os.path.exists(p):
            die("%s has no %s" % (path, MANIFEST))
        with open(p, encoding="utf-8") as f:
            return json.load(f)
    if not os.path.exists(path):
        die("package not found: %s" % path)
    with tarfile.open(path, "r:gz") as tf:
        for member in tf.getmembers():
            if member.name == MANIFEST:
                return json.loads(tf.extractfile(member).read().decode("utf-8"))
    die("%s does not contain %s" % (path, MANIFEST))


def extract_pkg(path, dest):
    if os.path.exists(dest):
        shutil.rmtree(dest)
    os.makedirs(dest, exist_ok=True)
    if os.path.isdir(path):
        shutil.copytree(path, dest, dirs_exist_ok=True)
        return
    with tarfile.open(path, "r:gz") as tf:
        for member in tf.getmembers():
            if member.name.startswith("/") or ".." in member.name.split("/"):
                die("unsafe path in package: %s" % member.name)
        try:
            tf.extractall(dest, filter="data")
        except TypeError:
            tf.extractall(dest)


def save_lock(lock):
    os.makedirs(VENDOR, exist_ok=True)
    with open(os.path.join(VENDOR, LOCK), "w", encoding="utf-8") as f:
        json.dump(lock, f, indent=2, sort_keys=True)
        f.write("\n")


def load_lock():
    p = os.path.join(VENDOR, LOCK)
    if os.path.exists(p):
        try:
            with open(p, encoding="utf-8") as f:
                return json.load(f)
        except Exception:
            return {}
    return {}


def install_all(m, quiet=False):
    """Resolve and install all manifest dependencies (transitive, version-solved)."""
    deps = m.get("dependencies", {})
    if not deps:
        save_lock({})
        return {}
    reg_deps = {}
    lock = {}
    for name, spec in deps.items():
        if isinstance(spec, str) and spec.startswith("file:"):
            src = os.path.abspath(spec[5:])
            if not os.path.exists(src):
                die("dependency '%s': source not found: %s" % (name, src))
            meta = read_pkg_manifest(src)
            extract_pkg(src, os.path.join(VENDOR, name))
            lock[name] = {"version": meta.get("version", "0.0.0"), "source": spec,
                          "deps": meta.get("dependencies", {})}
            if not quiet:
                print("installed %s %s (local)" % (name, meta.get("version", "?")))
        else:
            reg_deps[name] = spec or "*"
    if reg_deps:
        registry = fetch_registry(registry_url(m))
        solved = resolve(registry, reg_deps)
        tmpdir = tempfile.mkdtemp(prefix="cypm-")
        try:
            for name, info in solved.items():
                pkg = os.path.join(tmpdir, "%s-%s.cypkg" % (name, info["version"]))
                download(info["url"], pkg)
                extract_pkg(pkg, os.path.join(VENDOR, name))
                lock[name] = {"version": info["version"], "url": info["url"], "deps": info["deps"]}
                if not quiet:
                    print("installed %s %s" % (name, info["version"]))
        finally:
            shutil.rmtree(tmpdir, ignore_errors=True)
    save_lock(lock)
    return lock


# ---------------- commands ----------------

def cmd_init(args):
    name = args[0] if args else os.path.basename(os.path.abspath("."))
    if os.path.exists(MANIFEST):
        die("%s already exists" % MANIFEST)
    m = {"name": name, "version": "0.1.0", "dependencies": {}}
    save_manifest(m)
    os.makedirs("src", exist_ok=True)
    main = os.path.join("src", "main.cy")
    if not os.path.exists(main):
        with open(main, "w", encoding="utf-8") as f:
            f.write(TEMPLATE_MAIN)
    print("initialised Cyan package '%s'" % name)


def cmd_pack(args):
    m = load_manifest(".")
    if not os.path.isdir("src"):
        die("no src/ directory to pack")
    os.makedirs("dist", exist_ok=True)
    out = os.path.join("dist", "%s-%s.cypkg" % (m["name"], m["version"]))
    with tarfile.open(out, "w:gz") as tf:
        tf.add(MANIFEST, arcname=MANIFEST)
        tf.add("src", arcname="src")
        for extra in ("README.md", "LICENSE"):
            if os.path.exists(extra):
                tf.add(extra, arcname=extra)
    print(out)


def cmd_add(args):
    if not args:
        die("usage: cypm add <name[@constraint] | file.cypkg | package-dir>")
    arg = args[0]
    m = load_manifest(".")
    if arg.startswith("file:") or os.path.exists(arg):
        src = os.path.abspath(arg[5:] if arg.startswith("file:") else arg)
        if not os.path.exists(src):
            die("not found: %s" % arg)
        meta = read_pkg_manifest(src)
        name = meta.get("name")
        if not name:
            die("package has no name in its %s" % MANIFEST)
        if name == m.get("name"):
            die("cannot add the package to itself")
        extract_pkg(src, os.path.join(VENDOR, name))
        m["dependencies"][name] = "file:" + os.path.relpath(src, os.getcwd())
        save_manifest(m)
        print("added %s %s -> %s" % (name, meta.get("version", "?"), os.path.join(VENDOR, name)))
        return
    name, _, cons = arg.partition("@")
    cons = cons or "*"
    m["dependencies"][name] = cons
    save_manifest(m)
    install_all(m)


def cmd_remove(args):
    if not args:
        die("usage: cypm remove <name>")
    name = args[0]
    m = load_manifest(".")
    if name not in m["dependencies"]:
        die("'%s' is not a dependency" % name)
    del m["dependencies"][name]
    save_manifest(m)
    a = m.get("dependencies", {})
    if a:
        install_all(m, quiet=True)
    else:
        save_lock({})
    dest = os.path.join(VENDOR, name)
    if os.path.isdir(dest):
        shutil.rmtree(dest)
    # drop transitive packages no longer needed
    for d in os.listdir(VENDOR) if os.path.isdir(VENDOR) else []:
        if d == LOCK or d in a:
            continue
        p = os.path.join(VENDOR, d)
        if os.path.isdir(p):
            shutil.rmtree(p)
    print("removed %s" % name)


def cmd_install(args):
    m = load_manifest(".")
    lock = install_all(m)
    if not lock:
        print("no dependencies")


def cmd_list(args):
    m = load_manifest(".")
    deps = m.get("dependencies", {})
    if not deps:
        print("no dependencies")
        return
    lock = load_lock()
    for name, spec in deps.items():
        info = lock.get(name, {})
        ver = info.get("version", "?")
        ok = "installed" if os.path.isdir(os.path.join(VENDOR, name)) else "missing"
        print("%-20s %-10s %-9s %s" % (name, ver, ok, spec))
        for dn, dc in (info.get("deps") or {}).items():
            di = lock.get(dn, {})
            print("  - %-16s %-10s %s" % (dn, di.get("version", "?"), dc))


def cmd_search(args):
    term = args[0].lower() if args else ""
    reg = fetch_registry(registry_url(load_manifest(".") if os.path.exists(MANIFEST) else None))
    for name, entry in sorted(reg.get("packages", {}).items()):
        if term and term not in name.lower():
            continue
        vers = sorted(entry.get("versions", {}).keys())
        if vers:
            print("%-20s %s" % (name, ", ".join(vers)))


def include_flags():
    flags = []
    sd = std_dir()
    if sd:
        flags += ["-I", sd]
    m = load_manifest(".")
    lock = load_lock()
    names = list(m.get("dependencies", {}).keys())
    for n in lock:
        if n not in names:
            names.append(n)
    for name in names:
        d = os.path.join(VENDOR, name, "src")
        if not os.path.isdir(d):
            die("dependency '%s' is not installed (run `cypm install`)" % name)
        flags += ["-I", d]
    return flags


def do_build(out=None, quiet=False):
    m = load_manifest(".")
    entry = os.path.join("src", "main.cy")
    if not os.path.exists(entry):
        die("no src/main.cy to build")
    os.makedirs("build", exist_ok=True)
    if out is None:
        out = os.path.join("build", "%s.cyb" % m["name"])
    cmd = [find_bin("cyanc"), entry] + include_flags() + ["-o", out]
    r = run(cmd)
    if r.returncode != 0:
        die("compilation failed")
    if not quiet:
        print(out)
    return out


def cmd_build(args):
    out = None
    if "--out" in args:
        i = args.index("--out")
        if i + 1 >= len(args):
            die("--out needs a file name")
        out = args[i + 1]
    do_build(out)


def cmd_run(args):
    out = do_build(quiet=True)
    r = run([find_bin("cyanvm"), out] + list(args))
    sys.exit(r.returncode)


def cmd_index(args):
    """Build a registry index.json from .cypkg files in a directory (or its dist/ subdir)."""
    d = args[0] if args else "."
    pkgs = {}
    for root, _, files in os.walk(d):
        for fn in sorted(files):
            if not fn.endswith(".cypkg"):
                continue
            p = os.path.join(root, fn)
            meta = read_pkg_manifest(p)
            name = meta.get("name")
            ver = meta.get("version")
            if not name or not ver:
                die("%s: package manifest needs name and version" % p)
            rel = os.path.relpath(p, d).replace(os.sep, "/")
            pkgs.setdefault(name, {"versions": {}})["versions"][ver] = {
                "url": rel, "deps": meta.get("dependencies", {})}
    idx = {"packages": pkgs}
    out = os.path.join(d, "index.json")
    with open(out, "w", encoding="utf-8") as f:
        json.dump(idx, f, indent=2, sort_keys=True)
        f.write("\n")
    print(out)


COMMANDS = {
    "init": cmd_init, "pack": cmd_pack, "add": cmd_add, "remove": cmd_remove,
    "install": cmd_install, "list": cmd_list, "search": cmd_search,
    "build": cmd_build, "run": cmd_run, "index": cmd_index,
}


def main(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__.strip())
        return 0
    cmd = argv[1]
    if cmd in ("--version", "version"):
        print("cypm 0.2.0")
        return 0
    if cmd not in COMMANDS:
        die("unknown command '%s' (try `cypm help`)" % cmd)
    COMMANDS[cmd](argv[2:])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
