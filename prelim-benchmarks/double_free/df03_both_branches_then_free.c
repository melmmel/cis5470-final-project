// EXPECT: BUG
// Tests: join where every incoming path has already freed the object.
// Expected analysis result: definite double free at the free after the if/else.
#include <stdlib.h>

void f(int c) {
    char *p = malloc(8);
    if (c)
        free(p);
    else
        free(p);
    free(p);
}

int main(void) {
    f(1);
    return 0;
}
