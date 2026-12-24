struct S { list items; };
struct P { int x; int y; };
int main() {
    S s;
    list_push(s.items, 10);
    list_push(s.items, 20);
    list_push(s.items, 30);
    print(s.items[1]);
    s.items[0] = 7;
    print(s.items[0]);
    print(list_len(s.items));
    P a;
    a.x = 1; a.y = 2;
    P b = a;
    b.x = 9;
    print(a.x);
    print(b.x);
    P c;
    c = a;
    c.y = 8;
    print(a.y);
    print(c.y);
    return 0;
}
