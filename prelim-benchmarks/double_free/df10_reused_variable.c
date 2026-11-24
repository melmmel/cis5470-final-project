// EXPECT: NO_BUG
// Tests: one C variable holds two different objects over time.
// Expected analysis result (plain -O0): FALSE POSITIVE at the second free.
//   Both loads of p get points-to set {site1, site2}, so the first free is a
//   weak update and the second free sees site1 as possibly Freed.
// Expected analysis result (with mem2reg): nothing reported.
#include <stdlib.h>

int main(void) {
    char *p = malloc(8);
    free(p);
    p = malloc(16);
    free(p);
    return 0;
}
