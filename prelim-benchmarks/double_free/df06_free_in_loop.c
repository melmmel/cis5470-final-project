// EXPECT: BUG   (bug happens when n >= 2; main calls f(2))
// Tests: back edge of a loop carries the Freed state into the next iteration.
// Expected analysis result: possible double free at the free inside the loop.
#include <stdlib.h>

void f(int n) {
    char *p = malloc(8);
    for (int i = 0; i < n; i++) {
        free(p);
    }
}

int main(void) {
    f(2);
    return 0;
}
