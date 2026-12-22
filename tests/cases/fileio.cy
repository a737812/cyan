int main() {
    string path = "/tmp/cyan_test_io.txt";
    print(file_exists(path + ".missing"));
    print(file_write(path, "hello file io"));
    print(file_exists(path));
    print(file_read(path));
    print(file_write(path, "second"));
    print(file_read(path));
    return 0;
}
