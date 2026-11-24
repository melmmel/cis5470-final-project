// EXPECT: NO_BUG
// Tests: two allocation sites are tracked separately.
// Expected analysis result: nothing reported.
#include <stdlib.h>

int main(void) {
    char *a = malloc(8);
    char *b = malloc(8);
    free(a);
    free(b);
    return 0;
}
