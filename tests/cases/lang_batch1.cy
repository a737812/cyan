enum Color { RED, GREEN = 5, BLUE };
const int N = 3;
int g = 1 + 2 * 3;
int G[3] = {10, 20, 30};
struct Db { string host; int port; };
struct Conf { Db db; int workers; };
int main() {
    print(RED); print(GREEN); print(BLUE);
    int a[N];
    a[0] = 1; a[1] = 2; a[2] = 3;
    print(a[0] + a[1] + a[2]);
    int b[3] = {4, 5, 6};
    print(b[0] + b[1] + b[2]);
    int c[] = {7, 8};
    print(arr_len(c)); print(c[1]);
    string s[2] = {"hey", "you"};
    print(s[0] + "-" + s[1]);
    print(g); print(G[1]);
    Conf cf;
    cf.db.host = "localhost";
    cf.db.port = 5432;
    cf.workers = 4;
    print(cf.db.host);
    print(cf.db.port + cf.workers);
    return 0;
}
