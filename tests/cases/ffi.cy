int main() {
    int h = ffi_open("");
    if (h == 0) { print("open failed: " + ffi_err()); return 1; }
    int p = ffi_sym(h, "strlen");
    int cs = ffi_to_cstr("hello ffi");
    print(ffi_call(p, cs));
    ffi_free(cs);
    int a = ffi_sym(h, "abs");
    print(ffi_call_i32(a, -42));
    int cmp = ffi_sym(h, "strcmp");
    int x = ffi_to_cstr("abc");
    int y = ffi_to_cstr("abd");
    print(ffi_call_i32(cmp, x, y) < 0);
    ffi_free(x); ffi_free(y);
    print(ffi_sym(h, "no_such_symbol_xyz") == 0);
    print(err_get());
    print(str_len(ffi_err()) > 0);
    err_clear();
    int gp = ffi_sym(h, "getenv");
    int pathp = ffi_call(gp, ffi_to_cstr("PATH"));
    string path = ffi_from_cstr(pathp);
    print(str_len(path) > 0);
    print(ffi_call(0) == 0);
    print(err_get());
    err_clear();
    return 0;
}
