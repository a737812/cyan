int main() {
    double xs[3] = {1.5, 2.5, 3.0};
    print(xs[0] + xs[1]);
    xs[2] += 0.5;
    xs[2] = xs[2] * 2.0;
    print(xs[2]);
    print(arr_len(xs));
    string s = "abc";
    s[0] = 88;
    print(s);
    string lit = "hello";
    lit[1] = 65;
    print(lit);
    string keep = "hello";
    print(lit + " / " + keep);
    s[1] += 1;
    print(s);
    return 0;
}
