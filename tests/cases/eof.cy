int main() {
    int n = 0;
    for (;;) {
        string line = read_line();
        if (eof()) break;
        print(to_str(n) + ":" + line);
        n++;
    }
    print(n);
    return 0;
}
