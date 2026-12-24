// Cyan standard library — list helpers (namespace std_list)

namespace std_list {

int sum(list xs) {
    int s = 0;
    for (int i = 0; i < list_len(xs); i++) s += xs[i];
    return s;
}

int product(list xs) {
    int p = 1;
    for (int i = 0; i < list_len(xs); i++) p *= xs[i];
    return p;
}

int max_val(list xs) {
    if (list_len(xs) == 0) return 0;
    int m = xs[0];
    for (int i = 1; i < list_len(xs); i++) if (xs[i] > m) m = xs[i];
    return m;
}

int min_val(list xs) {
    if (list_len(xs) == 0) return 0;
    int m = xs[0];
    for (int i = 1; i < list_len(xs); i++) if (xs[i] < m) m = xs[i];
    return m;
}

int index_of(list xs, int v) {
    for (int i = 0; i < list_len(xs); i++) if (xs[i] == v) return i;
    return -1;
}

list range(int start, int end, int step) {
    list r;
    if (step > 0) {
        for (int i = start; i < end; i += step) list_push(r, i);
    } else if (step < 0) {
        for (int i = start; i > end; i += step) list_push(r, i);
    }
    return r;
}

list filled(int n, int v) {
    list r;
    for (int i = 0; i < n; i++) list_push(r, v);
    return r;
}

list concat(list a, list b) {
    list r = list_clone(a);
    for (int i = 0; i < list_len(b); i++) list_push(r, b[i]);
    return r;
}

list slice(list xs, int from, int to) {
    list r;
    if (from < 0) from = 0;
    if (to > list_len(xs)) to = list_len(xs);
    for (int i = from; i < to; i++) list_push(r, xs[i]);
    return r;
}

string join_ints(list xs, string sep) {
    string r = "";
    for (int i = 0; i < list_len(xs); i++) {
        if (i > 0) r += sep;
        r += to_str(xs[i]);
    }
    return r;
}

}
