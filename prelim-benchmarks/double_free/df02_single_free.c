// EXPECT: NO_BUG
// Tests: baseline; one allocation, one free.
// Expected analysis result: nothing reported.
#include <stdlib.h>

int main(void) {
    char *p = malloc(8);
    free(p);
    return 0;
}
