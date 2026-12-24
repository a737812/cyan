// Cyan standard library — string helpers (namespace std_str)
// Usage: #include <std.cy>   (compile with -I lib/std, or let cypm add it)

namespace std_str {

int starts_with(string s, string pre) {
    int lp = str_len(pre);
    if (lp > str_len(s)) return 0;
    return str_sub(s, 0, lp) == pre;
}

int ends_with(string s, string suf) {
    int ls = str_len(s);
    int lf = str_len(suf);
    if (lf > ls) return 0;
    return str_sub(s, ls - lf, lf) == suf;
}

int contains(string s, string sub) {
    return str_find(s, sub) >= 0;
}

string repeat(string s, int n) {
    string r = "";
    for (int i = 0; i < n; i++) r += s;
    return r;
}

string reverse(string s) {
    string r = "";
    for (int i = str_len(s) - 1; i >= 0; i--) r = r + chr(char_at(s, i));
    return r;
}

string pad_left(string s, int w, string pad) {
    string r = s;
    while (str_len(r) < w) r = pad + r;
    return r;
}

string pad_right(string s, int w, string pad) {
    string r = s;
    while (str_len(r) < w) r += pad;
    return r;
}

int is_space(int c) {
    return c == 32 || c == 9 || c == 10 || c == 13;
}

// Split on runs of whitespace, dropping empty pieces.
strings words(string s) {
    string joined = "";
    int inw = 0;
    for (int i = 0; i < str_len(s); i++) {
        int c = char_at(s, i);
        if (is_space(c)) {
            if (inw) { joined += "\x01"; inw = 0; }
        } else {
            joined += chr(c);
            inw = 1;
        }
    }
    if (inw) joined += "\x01";
    if (str_len(joined) == 0) return str_split("", ",");
    return str_split(str_sub(joined, 0, str_len(joined) - 1), "\x01");
}

string join(strings parts, string sep) {
    string r = "";
    int n = arr_len(parts);
    for (int i = 0; i < n; i++) {
        if (i > 0) r += sep;
        r += parts[i];
    }
    return r;
}

strings split_lines(string s) {
    return str_split(s, "\n");
}

string strip_prefix(string s, string pre) {
    if (starts_with(s, pre)) return str_sub(s, str_len(pre), str_len(s) - str_len(pre));
    return s;
}

string strip_suffix(string s, string suf) {
    if (ends_with(s, suf)) return str_sub(s, 0, str_len(s) - str_len(suf));
    return s;
}

}
