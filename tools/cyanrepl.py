#!/usr/bin/env python3
"""cyanrepl — interactive read-eval-print loop for Cyan.

State persists across inputs: declarations (`int x = 1;`, functions, structs)
are kept as top-level items, statements are appended to main().  An input
without a trailing ';' is treated as an expression and printed.

Commands: :help  :reset  :vars  :quit
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("CYAN_BIN") or os.path.join(ROOT, "build")


def tool(name):
    p = os.path.join(BIN, name)
    if os.path.exists(p):
        return p
    return name


DECL_STARTS = ("int ", "double ", "string ", "strings ", "list ", "map ", "bool ",
               "void ", "struct ", "enum ", "const ", "static ", "namespace ")


class Repl:
    def __init__(self):
        self.top = []        # top-level declarations
        self.stmts = []      # statements inside main
        self.counter = 0
        self.tmpdir = tempfile.mkdtemp(prefix="cyanrepl_")

    def run_program(self, expr_print):
        src = ["int main() {"]
        src.extend("    " + s for s in self.stmts)
        if expr_print is not None:
            src.append("    print(%s);" % expr_print)
        src.append("    return 0;")
        src.append("}")
        text = "\n".join(self.top + src) + "\n"
        cy = os.path.join(self.tmpdir, "repl.cy")
        cyb = os.path.join(self.tmpdir, "repl.cyb")
        with open(cy, "w") as f:
            f.write(text)
        inc = os.path.join(ROOT, "lib", "std")
        c = subprocess.run([tool("cyanc"), cy, "-I", inc, "-o", cyb], capture_output=True, text=True)
        if c.returncode != 0:
            msg = (c.stderr or c.stdout).strip()
            msg = msg.replace(cy + ":", "")
            return False, msg
        r = subprocess.run([tool("cyanvm"), cyb], capture_output=True, text=True)
        if r.returncode != 0:
            return False, ((r.stderr or "") + (r.stdout or "")).strip()
        return True, (r.stdout or "").rstrip("\n")

    def feed(self, line):
        s = line.strip()
        if not s:
            return
        if s.startswith(":"):
            self.command(s)
            return
        # Function definition: has '(' before '=' and a '{'
        is_func = False
        if "{" in s and "(" in s:
            lt = s.split("(")[0]
            is_func = s.split("(")[0].strip().split(" ")[-1].isidentifier() and "=" not in lt
        if is_func or s.startswith(DECL_STARTS):
            # Try as a top-level declaration first; structs/functions must be at top level.
            if s.startswith(("struct ", "enum ", "namespace ")) or is_func:
                trial_top = self.top + [s]
                save_top = self.top
                self.top = trial_top
                ok, out = self.run_program(None)
                if ok:
                    print("ok")
                else:
                    self.top = save_top
                    print(out)
                return
            # Variable declaration: top-level global if it parses, else inside main.
            trial_top = self.top + [s]
            save_top = self.top
            self.top = trial_top
            ok, _ = self.run_program(None)
            if ok:
                print("ok")
                return
            self.top = save_top
            self.stmts.append(s)
            ok, out = self.run_program(None)
            if not ok:
                self.stmts.pop()
                print(out)
            else:
                print("ok")
            return
        # Expression or statement
        if s.endswith(";"):
            self.stmts.append(s)
            ok, out = self.run_program(None)
            if not ok:
                self.stmts.pop()
                print(out)
            else:
                if out:
                    print(out)
        else:
            ok, out = self.run_program(s)
            if ok:
                if out:
                    print(out)
            else:
                self.stmts.append(s + ";")
                ok2, out2 = self.run_program(None)
                if ok2:
                    print("ok")
                else:
                    self.stmts.pop()
                    print(out)

    def command(self, c):
        if c in (":quit", ":q", ":exit"):
            sys.exit(0)
        elif c == ":reset":
            self.top = []
            self.stmts = []
            print("reset")
        elif c == ":vars":
            for t in self.top:
                print(t)
            for st in self.stmts:
                print("  " + st)
        elif c == ":help":
            print("Enter Cyan statements or expressions (expressions are printed).")
            print("Commands: :help  :reset  :vars  :quit")
        else:
            print("unknown command", c)


def main():
    r = Repl()
    interactive = sys.stdin.isatty()
    if interactive:
        print("Cyan REPL (v2.12.0) — :help for commands, :quit to exit")
    while True:
        try:
            line = input("cyan> " if interactive else "")
        except EOFError:
            break
        except KeyboardInterrupt:
            print()
            continue
        if not line.strip():
            continue
        try:
            r.feed(line)
        except SystemExit:
            break
    return 0


if __name__ == "__main__":
    sys.exit(main())
