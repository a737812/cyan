// Cyan standard library — OS / path helpers (namespace std_os)

namespace std_os {

string env(string name) {
    return getenv(name);
}

int last_index(string s, string sub) {
    int pos = -1;
    int from = 0;
    int n = str_len(s);
    while (from <= n) {
        int k = str_find(str_sub(s, from, n - from), sub);
        if (k < 0) break;
        pos = from + k;
        from = pos + 1;
    }
    return pos;
}

string basename(string path) {
    int n = str_len(path);
    while (n > 1 && char_at(path, n - 1) == 47) n--;
    string p = str_sub(path, 0, n);
    int k = last_index(p, "/");
    if (k < 0) return p;
    return str_sub(p, k + 1, n - k - 1);
}

string dirname(string path) {
    int n = str_len(path);
    while (n > 1 && char_at(path, n - 1) == 47) n--;
    string p = str_sub(path, 0, n);
    int k = last_index(p, "/");
    if (k < 0) return ".";
    if (k == 0) return "/";
    return str_sub(p, 0, k);
}

string ext(string path) {
    string b = basename(path);
    int k = last_index(b, ".");
    if (k <= 0) return "";
    return str_sub(b, k + 1, str_len(b) - k - 1);
}

string join_path(string a, string b) {
    if (str_len(a) == 0) return b;
    if (char_at(a, str_len(a) - 1) == 47) return a + b;
    return a + "/" + b;
}

}
