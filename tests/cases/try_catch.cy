int fail(int n) {
    if (n > 2) { throw("too big"); }
    return n * 2;
}

int main() {
    try {
        print(fail(1));
        print(fail(5));
        print(999);
    } catch (e) {
        print("caught: " + e);
    }
    print(err_get());
    try {
        throw("second");
        print("not reached");
    } catch (e) {
        print(e);
    }
    int r = 0;
    try {
        r = to_int("abc") + fail(7);
    } catch (e) {
        print(e);
        r = -1;
    }
    print(r);
    string s = "x";
    try {
        s = file_read("/nonexistent/file/abc");
        print("no error?");
    } catch (e) {
        print("io: " + e);
    }
    print(s);
    print(err_get());
    throw("tail");
    print(err_get());
    print(err_msg());
    err_clear();
    print(err_get());
    int i = 0;
    try {
        for (i = 0; i < 5; i++) {
            if (i == 3) throw("loop stop");
        }
    } catch (e) {
        print(e);
    }
    print(i);
    return 0;
}
