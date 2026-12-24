#!/usr/bin/env python3
"""cyanfmt — source formatter for the Cyan language.

Usage: cyanfmt [--check] [-i] [file ...]
  default : print formatted source to stdout
  -i      : format files in place
  --check : exit 1 if any file is not formatted (prints file names)
"""
import sys

KEYWORDS = {
    "if", "else", "while", "for", "return", "break", "continue", "switch", "case",
    "default", "struct", "enum", "const", "static", "namespace", "try", "catch",
    "throw", "true", "false", "int", "double", "string", "strings", "list", "map",
    "bool", "void", "char",
}


def split_line(line):
    """Split a source line into (code, comment) keeping strings intact."""
    out = []
    i = 0
    in_str = False
    esc = False
    n = len(line)
    while i < n:
        c = line[i]
        if in_str:
            out.append(c)
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
            i += 1
            continue
        if c == '"':
            in_str = True
            out.append(c)
            i += 1
            continue
        if c == "/" and i + 1 < n and line[i + 1] == "/":
            break
        if c == "/" and i + 1 < n and line[i + 1] == "*":
            break
        out.append(c)
        i += 1
    code = "".join(out)
    comment = line[len(code):].rstrip()
    return code, comment


def normalize_code(code):
    """Collapse runs of whitespace outside strings and tidy punctuation."""
    res = []
    i = 0
    n = len(code)
    in_str = False
    esc = False
    while i < n:
        c = code[i]
        if in_str:
            res.append(c)
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
            i += 1
            continue
        if c == '"':
            in_str = True
            res.append(c)
            i += 1
            continue
        if c == " " or c == "\t":
            if res and res[-1] != " ":
                res.append(" ")
            i += 1
            continue
        res.append(c)
        i += 1
    s = "".join(res).strip()
    # punctuation spacing (outside strings) -- do it token-wise
    out = []
    i = 0
    n = len(s)
    in_str = False
    esc = False
    while i < n:
        c = s[i]
        if in_str:
            out.append(c)
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
            i += 1
            continue
        if c == '"':
            in_str = True
            out.append(c)
            i += 1
            continue
        if c == ",":
            while out and out[-1] == " ":
                out.pop()
            out.append(",")
            out.append(" ")
            i += 1
            while i < n and s[i] == " ":
                i += 1
            continue
        if c == " ":
            if out and out[-1] == " ":
                i += 1
                continue
        out.append(c)
        i += 1
    s = "".join(out).strip()
    s = s.replace("( ", "(").replace(" )", ")").replace("[ ", "[").replace(" ]", "]")
    return s


def brace_delta(code):
    """Net brace delta ignoring braces inside string literals."""
    d = 0
    in_str = False
    esc = False
    for c in code:
        if in_str:
            if esc:
                esc = False
            elif c == "\\":
                esc = True
            elif c == '"':
                in_str = False
            continue
        if c == '"':
            in_str = True
        elif c == "{":
            d += 1
        elif c == "}":
            d -= 1
    return d


def format_source(src):
    lines = src.splitlines()
    out = []
    depth = 0
    pending_blank = False
    for raw in lines:
        raw = raw.rstrip()
        stripped = raw.strip()
        if not stripped:
            if out and out[-1] != "":
                pending_blank = True
            continue
        code, comment = split_line(stripped)
        if pending_blank:
            out.append("")
            pending_blank = False
        if stripped.startswith("#"):
            out.append(stripped)
            continue
        code = normalize_code(code).strip()
        delta = brace_delta(code)
        starts_close = code.startswith("}")
        line_depth = depth - (1 if starts_close else 0)
        if line_depth < 0:
            line_depth = 0
        # `case`/`default` labels inside switch are indented one level less
        text = code + ((" " + comment) if comment else "")
        if code:
            out.append("    " * line_depth + text)
        elif comment:
            out.append("    " * line_depth + comment)
        depth += delta
        if depth < 0:
            depth = 0
    result = "\n".join(out)
    if result and not result.endswith("\n"):
        result += "\n"
    if src == "":
        return ""
    return result


def main(argv):
    check = False
    inplace = False
    files = []
    for a in argv[1:]:
        if a == "--check":
            check = True
        elif a == "-i" or a == "--in-place":
            inplace = True
        elif a in ("-h", "--help"):
            print(__doc__.strip())
            return 0
        else:
            files.append(a)
    if not files:
        src = sys.stdin.read()
        sys.stdout.write(format_source(src))
        return 0
    rc = 0
    for f in files:
        try:
            src = open(f, "r", encoding="utf-8", errors="surrogateescape").read()
        except OSError as e:
            sys.stderr.write("cyanfmt: %s: %s\n" % (f, e))
            rc = 2
            continue
        new = format_source(src)
        if check:
            if new != src:
                sys.stderr.write("cyanfmt: %s: needs formatting\n" % f)
                rc = 1
        elif inplace:
            if new != src:
                open(f, "w", encoding="utf-8", errors="surrogateescape").write(new)
        else:
            sys.stdout.write(new)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
