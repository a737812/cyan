int counter = 10;
int table[8];
string name = "cyan";
bool enabled = true;
int bump() { counter += 5; return counter; }
int main() {
    print(bump()); print(bump()); print(counter);
    table[3] = 42; print(table[3] + table[2]);
    print(name); print(enabled);
    return 0;
}
