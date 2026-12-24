struct P { int x; int y; };
struct S { list items; int n; };

int sumx(P arr[], int n) {
    int s = 0;
    for (int i = 0; i < n; i++) s = s + arr[i].x;
    return s;
}

int main() {
    P arr[4];
    for (int i = 0; i < 4; i++) {
        arr[i].x = i * 10;
        arr[i].y = i;
    }
    arr[2].x += 5;
    arr[3].y++;
    print(arr[2].x);
    print(arr[3].y);
    print(arr[0].x);
    print(sumx(arr, 4));
    S ss[2];
    list_push(ss[1].items, 99);
    print(ss[1].items[0]);
    print(ss[0].n);
    int i2 = 1;
    print(arr[i2].x);
    return 0;
}
