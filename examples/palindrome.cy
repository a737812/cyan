bool is_pal(int n) {
    string s = to_str(n);
    int i = 0;
    int j = str_len(s) - 1;
    while (i < j) {
        if (char_at(s, i) != char_at(s, j)) return false;
        i++; j--;
    }
    return true;
}

int main() {
    int best = 0;
    for (int a = 100; a < 1000; a++)
        for (int b = a; b < 1000; b++) {
            int p = a * b;
            if (p > best && is_pal(p)) best = p;
        }
    print("largest palindrome from two 3-digit numbers: " + to_str(best));
    return 0;
}
