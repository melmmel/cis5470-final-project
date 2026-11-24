// EXPECT: BUG   (bug happens when c != 0; main calls f(1))
// Tests: join of a path where the object is freed and a path where it is not.
// Expected analysis result: possible double free at the free after the if.
#include <stdlib.h>

void f(int c) {
    char *p = malloc(8);
    if (c)
        free(p);
    free(p);
}

int main(void) {
    f(1);
    return 0;
}
