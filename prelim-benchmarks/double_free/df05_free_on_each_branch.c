// EXPECT: NO_BUG
// Tests: each path frees exactly once.
// Expected analysis result: nothing reported.
#include <stdlib.h>

void f(int c) {
    char *p = malloc(8);
    if (c)
        free(p);
    else
        free(p);
}

int main(void) {
    f(1);
    f(0);
    return 0;
}
