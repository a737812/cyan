#!/usr/bin/env python3
"""cypm — the Cyan package manager.

Project manifest: cyan.json  {"name": ..., "version": ..., "dependencies": {...}}
Installed packages live in ./vendor/<name>/ (unpacked .cypkg archives with
cyan.json + src/).  `cypm build` compiles src/main.cy with -I vendor/<name>/src
and -I <cyan repo>/lib/std, emitting build/<name>.cyb.

Commands:
  cypm init [name]            create cyan.json and src/main.cy in the current dir
  cypm pack                   build dist/<name>-<version>.cypkg from the current dir
  cypm add <file.cypkg|dir>   add a dependency (unpacks to vendor/<name>/)
  cypm remove <name>          drop a dependency and its vendor directory
  cypm install                re-install all manifest dependencies
  cypm list                   list dependencies and whether they are installed
  cypm build [--out FILE]     compile src/main.cy (cyanc -I ... -> build/<name>.cyb)
  cypm run [args...]          build, then run the bytecode with cyanvm
Environment: CYAN_BIN (dir with cyanc/cyanvm), CYAN_RUNNER (e.g. "qemu-aarch64 -L /usr/aarch64-linux-gnu").
"""
import json
import os
import shlex
import shutil
import subprocess
import sys
import tarfile

MANIFEST = "cyan.json"
VENDOR = "vendor"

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
    """Directory of the bundled standard library (lib/std next to the repo)."""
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
    cmd = runner_prefix() + cmd
    return subprocess.run(cmd, **kw)


def read_pkg_manifest(path):
    """Read cyan.json from a .cypkg archive (or a package directory)."""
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
        die("usage: cypm add <file.cypkg | package-dir>")
    src = os.path.abspath(args[0])
    meta = read_pkg_manifest(src)
    name = meta.get("name")
    if not name:
        die("package has no name in its %s" % MANIFEST)
    m = load_manifest(".")
    if name == m.get("name"):
        die("cannot add the package to itself")
    dest = os.path.join(VENDOR, name)
    extract_pkg(src, dest)
    if os.path.isdir(src):
        rel = os.path.relpath(src, os.getcwd())
        source = "file:" + rel
    else:
        rel = os.path.relpath(src, os.getcwd())
        source = "file:" + rel
    m["dependencies"][name] = source
    save_manifest(m)
    print("added %s %s -> %s" % (name, meta.get("version", "?"), dest))


def cmd_remove(args):
    if not args:
        die("usage: cypm remove <name>")
    name = args[0]
    m = load_manifest(".")
    if name not in m["dependencies"]:
        die("'%s' is not a dependency" % name)
    del m["dependencies"][name]
    save_manifest(m)
    dest = os.path.join(VENDOR, name)
    if os.path.isdir(dest):
        shutil.rmtree(dest)
    print("removed %s" % name)


def cmd_install(args):
    m = load_manifest(".")
    deps = m.get("dependencies", {})
    if not deps:
        print("no dependencies")
        return
    for name, spec in deps.items():
        if isinstance(spec, str) and spec.startswith("file:"):
            src = os.path.abspath(spec[5:])
            if not os.path.exists(src):
                die("dependency '%s': source not found: %s" % (name, src))
            extract_pkg(src, os.path.join(VENDOR, name))
            print("installed %s" % name)
        else:
            dest = os.path.join(VENDOR, name)
            if os.path.isdir(dest):
                print("ok %s (%s)" % (name, spec))
            else:
                die("dependency '%s' (%s) has no local source (use `cypm add <file.cypkg>`)" % (name, spec))


def cmd_list(args):
    m = load_manifest(".")
    deps = m.get("dependencies", {})
    if not deps:
        print("no dependencies")
        return
    for name, spec in deps.items():
        ok = "installed" if os.path.isdir(os.path.join(VENDOR, name)) else "missing"
        ver = "?"
        mp = os.path.join(VENDOR, name, MANIFEST)
        if os.path.exists(mp):
            try:
                with open(mp, encoding="utf-8") as f:
                    ver = json.load(f).get("version", "?")
            except Exception:
                pass
        print("%-20s %-10s %-8s %s" % (name, ver, ok, spec))


def include_flags():
    flags = []
    sd = std_dir()
    if sd:
        flags += ["-I", sd]
    m = load_manifest(".")
    for name in m.get("dependencies", {}):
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
    cmd = [find_bin("cyanvm"), out] + list(args)
    r = run(cmd)
    sys.exit(r.returncode)


COMMANDS = {
    "init": cmd_init, "pack": cmd_pack, "add": cmd_add, "remove": cmd_remove,
    "install": cmd_install, "list": cmd_list, "build": cmd_build, "run": cmd_run,
}


def main(argv):
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__.strip())
        return 0
    cmd = argv[1]
    if cmd in ("--version", "version"):
        print("cypm 0.1.0")
        return 0
    if cmd not in COMMANDS:
        die("unknown command '%s' (try `cypm help`)" % cmd)
    COMMANDS[cmd](argv[2:])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
