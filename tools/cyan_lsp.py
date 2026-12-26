#!/usr/bin/env python3
"""cyan_lsp — minimal Language Server Protocol (stdio) for Cyan.

Capabilities: textDocumentSync (full), completionItemProvider, hoverProvider.
Diagnostics are produced by running `cyanc --check` on the document text.
"""
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CYANC = os.environ.get("CYANC") or os.path.join(ROOT, "build", "cyanc")

KEYWORDS = ["if", "else", "while", "for", "return", "break", "continue", "switch",
            "case", "default", "struct", "enum", "const", "static", "namespace",
            "try", "catch", "throw", "true", "false", "int", "double", "string",
            "strings", "list", "map", "bool", "void", "fnptr", "format", "print",
            "puts", "str_len", "str_concat", "str_sub", "str_find", "str_split",
            "str_append", "str_trim", "to_int", "to_double", "double_to_int",
            "to_str", "arr_len", "list_new", "list_push", "list_pop", "list_get",
            "list_set", "list_len", "map_new", "map_set", "map_get", "map_has",
            "map_del", "map_len", "map_keys", "ffi_open", "ffi_sym", "ffi_call",
            "ffi_invoke", "ffi_free", "gui_open", "gui_close", "gui_rect",
            "gui_text", "gui_flush", "gui_alert", "gc", "time_ms", "arg_count",
            "arg_get", "read_line", "file_read", "file_write"]
KEYWORD_DOC = {k: "Cyan keyword/builtin `%s`" % k for k in KEYWORDS}

DIAG_RE = re.compile(r"^(?:cyanc:\s*)?(.+?):(\d+):\s*(warning|error):\s*(.*)$")


def send(msg):
    data = json.dumps(msg).encode("utf-8")
    sys.stdout.buffer.write(b"Content-Length: %d\r\n\r\n" % len(data))
    sys.stdout.buffer.write(data)
    sys.stdout.buffer.flush()


def read_msg():
    headers = {}
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None
        line = line.strip()
        if not line:
            break
        if b":" in line:
            k, v = line.split(b":", 1)
            headers[k.strip().lower()] = v.strip()
    n = int(headers.get(b"content-length", b"0"))
    if n <= 0:
        return None
    body = sys.stdin.buffer.read(n)
    try:
        return json.loads(body.decode("utf-8"))
    except Exception:
        return None


def diagnose(text):
    tmp = tempfile.NamedTemporaryFile(suffix=".cy", delete=False, mode="w")
    try:
        tmp.write(text)
        tmp.close()
        r = subprocess.run([CYANC, "--check", "-I", os.path.join(ROOT, "lib", "std"), tmp.name],
                           capture_output=True, text=True)
        out = []
        for ln in (r.stderr or "").splitlines():
            m = DIAG_RE.match(ln.strip())
            if not m:
                continue
            line = max(0, int(m.group(2)) - 1)
            out.append({
                "range": {"start": {"line": line, "character": 0}, "end": {"line": line, "character": 1000}},
                "severity": 1 if m.group(3) == "error" else 2,
                "source": "cyan",
                "message": m.group(4),
            })
        return out
    finally:
        try:
            os.unlink(tmp.name)
        except OSError:
            pass


def main():
    docs = {}
    while True:
        msg = read_msg()
        if msg is None:
            break
        method = msg.get("method")
        mid = msg.get("id")
        params = msg.get("params") or {}
        if method == "initialize":
            send({"jsonrpc": "2.0", "id": mid, "result": {
                "capabilities": {
                    "textDocumentSync": 1,
                    "completionProvider": {"triggerCharacters": [".", ":"]},
                    "hoverProvider": True,
                },
                "serverInfo": {"name": "cyan-lsp", "version": "2.12.0"},
            }})
        elif method == "initialized":
            pass
        elif method == "shutdown":
            send({"jsonrpc": "2.0", "id": mid, "result": None})
        elif method == "exit":
            break
        elif method == "textDocument/didOpen":
            td = params.get("textDocument", {})
            uri = td.get("uri")
            docs[uri] = td.get("text", "")
            send({"jsonrpc": "2.0", "method": "textDocument/publishDiagnostics",
                  "params": {"uri": uri, "diagnostics": diagnose(docs[uri])}})
        elif method == "textDocument/didChange":
            uri = params.get("textDocument", {}).get("uri")
            changes = params.get("contentChanges") or []
            if changes:
                docs[uri] = changes[-1].get("text", "")
            if uri in docs:
                send({"jsonrpc": "2.0", "method": "textDocument/publishDiagnostics",
                      "params": {"uri": uri, "diagnostics": diagnose(docs[uri])}})
        elif method == "textDocument/didClose":
            uri = params.get("textDocument", {}).get("uri")
            docs.pop(uri, None)
            send({"jsonrpc": "2.0", "method": "textDocument/publishDiagnostics",
                  "params": {"uri": uri, "diagnostics": []}})
        elif method == "textDocument/completion":
            items = [{"label": k, "kind": 14, "detail": "keyword"} for k in KEYWORDS]
            send({"jsonrpc": "2.0", "id": mid, "result": {"isIncomplete": False, "items": items}})
        elif method == "textDocument/hover":
            line = params.get("position", {}).get("line", 0)
            uri = params.get("textDocument", {}).get("uri")
            word = ""
            lines = docs.get(uri, "").splitlines()
            if 0 <= line < len(lines):
                import re as _re
                m = None
                col = params.get("position", {}).get("character", 0)
                for mm in _re.finditer(r"[A-Za-z_][A-Za-z0-9_]*", lines[line]):
                    if mm.start() <= col <= mm.end():
                        m = mm
                        break
                if m:
                    word = m.group(0)
            if word in KEYWORD_DOC:
                send({"jsonrpc": "2.0", "id": mid, "result": {"contents": {"kind": "markdown", "value": KEYWORD_DOC[word]}}})
            else:
                send({"jsonrpc": "2.0", "id": mid, "result": None})
        elif mid is not None:
            send({"jsonrpc": "2.0", "id": mid, "result": None})
    return 0


if __name__ == "__main__":
    sys.exit(main())
