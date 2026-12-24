string gnames[3];
int main() {
    int x = 1;
    {
        int x = 2;
        print_int(x);
    }
    print_int(x);
    for (int i = 0; i < 3; i++) print_int(i);
    for (int i = 10; i < 12; i++) print_int(i);
    gnames[0] = "aa";
    gnames[1] = "bbb";
    print_str(gnames[0]);
    print_int(str_len(gnames[1]));
    int a = 4; int b = 5; int c = 6;
    {
        string payload = "payload-" + to_str(a + b + c);
        gc();
        print_str(payload);
        print_int(str_len(payload));
    }
    return 0;
}
