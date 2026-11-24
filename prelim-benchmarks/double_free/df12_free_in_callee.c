// EXPECT: BUG
// Tests: first free happens inside another function.
// Expected analysis result: MISSED (false negative). The analysis runs one
//   function at a time, so main does not see the free inside release().
#include <stdlib.h>

void release(char *q) {
    free(q);
}

int main(void) {
    char *p = malloc(8);
    release(p);
    free(p);
    return 0;
}
