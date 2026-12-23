int main() {
    int v[6];
    v[0] = 5; v[1] = -3; v[2] = 9; v[3] = 0; v[4] = 9; v[5] = 2;
    arr_sort(v);
    for (int i = 0; i < 6; i++) print_int(v[i]);

    strings parts = str_split("pear,apple,fig,banana", ",");
    str_sort(parts);
    for (int i = 0; i < 4; i++) print_str(parts[i]);

    string d = "/tmp/cyan_v14_test_dir";
    remove_file("/tmp/cyan_v14_test_dir/x.txt");
    remove_dir(d);
    print_int(make_dir(d));
    print_int(file_write("/tmp/cyan_v14_test_dir/x.txt", "hi"));
    strings names = list_dir(d);
    print_int(arr_len(names));
    print_str(names[0]);
    print_int(remove_file("/tmp/cyan_v14_test_dir/x.txt"));
    print_int(remove_dir(d));
    print_int(str_len(cwd()) > 0);
    return 0;
}
