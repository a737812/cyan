namespace liba {
    int helper(int x) { return x + 1; }
    const int K = 10;
    struct Point { int x; int y; };
    int use_local() { Point p; p.x = 3; p.y = 4; return p.x + p.y + K + helper(1); }
    int g;
    int bump() { g++; return g; }
}
namespace libb {
    int helper(int x) { return x * 10; }
    int use_local(int n) { return helper(n) + 1; }
}
int helper(int x) { return x - 100; }

int main() {
    print(liba::helper(5));
    print(libb::helper(5));
    print(helper(5));
    print(liba::K);
    print(liba::use_local());
    print(libb::use_local(4));
    print(liba::bump());
    print(liba::bump());
    liba::Point p;
    p.x = 7; p.y = 8;
    print(p.x + p.y);
    return 0;
}
