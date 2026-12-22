int main() {
    string text = "the quick brown fox jumps over the lazy dog the fox";
    strings words = str_split(text, " ");
    int the = 0, fox = 0;
    for (int i = 0; i < arr_len(words); i++) {
        if (words[i] == "the") the++;
        if (words[i] == "fox") fox++;
    }
    print("words: " + to_str(arr_len(words)));
    print("the: " + to_str(the) + ", fox: " + to_str(fox));
    return 0;
}
