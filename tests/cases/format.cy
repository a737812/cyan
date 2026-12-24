int main() {
    string name = "cyan";
    print(format("hello %s #%d", name, 42));
    print(format("%d + %d = %d", 2, 3, 5));
    print(format("pi=%f g=%g x=%x c=%c %%", 3.1415926, 0.5, 255, 65));
    print(format("no args"));
    print(format("%s", "only"));
    return 0;
}
