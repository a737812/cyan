typedef int myint;
typedef struct Point { int x; int y; } Point;
typedef struct Point Pt2;
typedef struct { int a; int b; } Pair;
struct Node;
struct Node { int val; struct Node *next; };
typedef struct Node Node;
union U { int i; double d; };
union Value { int i; int j; };

inline int add(myint a, myint b) { return a + b; }

int main() {
    myint k = 4;
    Point p;
    p.x = 3; p.y = 5;
    Pt2 q = p;
    Pair pr;
    pr.a = 1; pr.b = 2;
    print(p.x + p.y + q.x + q.y + k + pr.a + pr.b);
    Node a; Node b; Node c;
    a.val = 1; b.val = 2; c.val = 3;
    a.next = &b; b.next = &c; c.next = 0;
    Node *cur = &a;
    int sum = 0;
    while (cur != 0) { sum += cur->val; cur = cur->next; }
    print(sum);
    char ch = 'A';
    unsigned long n = 10;
    print(ch + n);
    int i = 0;
loop:
    i++;
    if (i < 5) goto loop;
    print(i);
    int j = 0;
    while (1) { j++; if (j > 7) goto out; }
out:
    print(j);
    print(add(2, 3));
    union U u;
    u.i = 42;
    print(u.i);
    u.d = 1.5;
    print(u.d);
    union Value v;
    v.i = 9;
    v.j = 11;
    print(v.i);
    return 0;
}
