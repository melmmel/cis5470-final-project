// EXPECT: NO_BUG
// Tests: strong update at malloc; each iteration allocates a new object.
// Expected analysis result: nothing reported.
#include <stdlib.h>

void f(int n) {
    for (int i = 0; i < n; i++) {
        char *p = malloc(8);
        free(p);
    }
}

int main(void) {
    f(3);
    return 0;
}
