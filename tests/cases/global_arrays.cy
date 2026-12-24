double gd[3] = {1.5, 2.0, -0.5};
struct P { int x; int y; };
P ga[3];
int main() {
    print(gd[0] + gd[1] + gd[2]);
    ga[1].x = 7;
    ga[2].y = 9;
    print(ga[1].x + ga[2].y);
    P la[2] = {ga[1], ga[2]};
    ga[1].x = 100;
    print(la[0].x);
    la[0].x = 5;
    print(la[0].x + la[1].y);
    return 0;
}
