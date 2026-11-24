// EXPECT: BUG
// Tests: alias created by copying a pointer; needs points-to information.
// Expected analysis result: definite double free at free(q).
#include <stdlib.h>

int main(void) {
    char *p = malloc(8);
    char *q = p;
    free(p);
    free(q);
    return 0;
}
