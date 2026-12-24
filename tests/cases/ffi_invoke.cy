int main() {
    int h = ffi_open("");
    int lb = ffi_open("libm.so.6");
    int printfp = ffi_sym(h, "printf");
    ffi_invoke(printfp, "[printf] %d %s %.2f\n", 7, "str", 3.14159);
    int snp = ffi_sym(h, "snprintf");
    int buf = ffi_to_cstr("");
    ffi_invoke(snp, buf, 64, "%d-%s-%.1f", 5, "x", 2.5);
    print(ffi_from_cstr(buf));
    int powp = ffi_sym(lb, "pow");
    print(ffi_invoke_d(powp, 2.0, 10.0));
    int hypotp = ffi_sym(lb, "hypot");
    print(ffi_invoke_d(hypotp, 3.0, 4.0));
    int absi = ffi_sym(h, "abs");
    print(ffi_invoke(absi, -9));
    return 0;
}
