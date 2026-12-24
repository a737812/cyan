int main() {
    string p = "/tmp/cyan_v16_io.txt";
    remove_file(p);
    print_int(file_write(p, "A"));
    print_int(file_append(p, "B"));
    print_int(file_append(p, "C"));
    print_str(file_read(p));
    print_int(remove_file(p));
    return 0;
}
