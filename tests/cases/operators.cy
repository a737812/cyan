int noisy(int v) { print("touch"); return v; }
int main() {
    print(2 + 3 * 4);
    print((2 + 3) * 4);
    print(17 / 5); print(17 % 5); print(-17 / 5); print(-17 % 5);
    print(7 - 10);
    print(1 << 5); print(100 >> 2); print(-8 >> 1);
    print(0x1f & 0x0f); print(0x10 | 0x03); print(0x0f ^ 0x05); print(~0);
    print(3 < 4); print(4 <= 4); print(5 > 6); print(6 >= 6); print(1 == 1); print(1 != 2);
    print(1 && 0); print(1 || 0); print(!0); print(!5);
    print(1 ? 2 : 3 ? 4 : 5);
    print(0 ? 2 : 0 ? 4 : 5);
    print('a' + 1);
    print(chr('a' + 1));
    int a = 5; a += 3; a -= 1; a *= 2; a /= 7; print(a);
    int b = 1; b++; print(b); ++b; print(b); b--; --b; print(b);
    int arr[2]; arr[0] = 10; arr[0] *= 3; arr[0] -= 5; print(arr[0]);
    if (0 && noisy(1)) print("no");
    if (1 || noisy(2)) print("short");
    return 0;
}
