#include "preproc_inc.cy"
#define LIMIT 4
int main() {
    int s = 0;
    for (int i = 0; i < LIMIT; i++) s += square(i);
    print(s);
    print(TAG);
    return 0;
}
