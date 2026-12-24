struct Point { int x; int y; string name; };
struct Box { int *slot; };

Point mk(int a, int b, string nm) {
    Point p;
    p.x = a;
    p.y = b;
    p.name = nm;
    return p;
}

Point gpt;
int gint = 5;

int main() {
    Point p;
    p.x = 3;
    p.y = 4;
    p.name = "origin";
    p.x += 10;
    p.x++;
    print_int(p.x);
    print_int(p.y);
    print_str(p.name);

    Point q = mk(7, 8, "mk");
    print_int(q.x + q.y);
    print_str(q.name);

    int v = 42;
    int *pv = &v;
    print_int(*pv);
    *pv = 99;
    print_int(v);
    *pv += 1;
    print_int(v);

    Point *pp = &p;
    print_int(pp->x);
    pp->y = 55;
    print_int(p.y);
    pp->name = "renamed";
    print_str(p.name);

    Box h;
    h.slot = &v;
    int *tmp = h.slot;
    *tmp = 123;
    print_int(v);

    gpt.x = 70;
    gpt.name = "global";
    print_int(gpt.x);
    print_str(gpt.name);
    int *gp = &gint;
    *gp = 11;
    print_int(gint);

    Point keep;
    keep.name = "payload-" + to_str(p.x + q.y);
    for (int i = 0; i < 5000; i++) { string junk = to_str(i) + "x"; }
    gc();
    print_str(keep.name);
    return 0;
}
