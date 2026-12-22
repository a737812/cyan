int noisy(int v) { print("call"); return v; }
int main() {
    if (noisy(0) && noisy(1)) print("no");
    if (noisy(1) || noisy(0)) print("yes");
    print(noisy(1) && noisy(2));
    print(noisy(0) || noisy(0));
    return 0;
}
