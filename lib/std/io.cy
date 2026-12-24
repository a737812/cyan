// Cyan standard library — file/line I/O helpers (namespace std_io)
#include "str.cy"

namespace std_io {

// Read a file and split it into lines (a trailing newline does not add an
// empty last line).  A failed read sets the pending error (see err_get()).
strings read_lines(string path) {
    string s = file_read(path);
    if (err_get()) return str_split("", "\n");
    while (str_len(s) > 0 && char_at(s, str_len(s) - 1) == 10) s = str_sub(s, 0, str_len(s) - 1);
    if (str_len(s) == 0) return str_split("", "\n");
    return str_split(s, "\n");
}

int write_lines(string path, strings lines) {
    string body = "";
    int n = arr_len(lines);
    for (int i = 0; i < n; i++) {
        body += lines[i];
        body += "\n";
    }
    return file_write(path, body);
}

// One integer per line; blank lines are skipped.
list read_ints(string path) {
    strings ls = read_lines(path);
    list r;
    if (err_get()) return r;
    for (int i = 0; i < arr_len(ls); i++) {
        string t = str_trim(ls[i]);
        if (str_len(t) > 0) list_push(r, to_int(t));
    }
    return r;
}

}
