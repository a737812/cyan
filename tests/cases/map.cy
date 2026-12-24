map g;
int main() {
    map m = map_new();
    for (int i = 0; i < 5; i++) map_set(m, format("k%d", i), i * 10);
    print(map_len(m));
    print(map_get(m, "k3"));
    print(map_has(m, "k9"));
    map_set(m, "k3", 99);
    print(map_get(m, "k3"));
    print(map_del(m, "k3"));
    print(map_del(m, "k3"));
    print(map_has(m, "k3"));
    print(map_len(m));
    for (int i = 0; i < 200; i++) map_set(m, format("x%d", i), i);
    print(map_len(m));
    print(map_get(m, "x123"));
    list ks = map_keys(m);
    print(arr_len(ks));
    map_set(g, "g", 7);
    print(map_get(g, "g"));
    map_clear(m);
    print(map_len(m));
    return 0;
}
