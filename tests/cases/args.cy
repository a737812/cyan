int main() {
    print(arg_count());
    for (int i = 0; i < arg_count(); i++) print(arg_get(i));
    return 0;
}
