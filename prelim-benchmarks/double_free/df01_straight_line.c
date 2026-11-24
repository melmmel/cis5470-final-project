// EXPECT: BUG
// Tests: basic double free in straight-line code.
// Expected analysis result: definite double free at the second free.
#include <stdlib.h>

int main(void) {
    char *p = malloc(8);
    free(p);
    free(p);
    return 0;
}
