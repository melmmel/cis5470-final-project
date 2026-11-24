// EXPECT: BUG
// Tests: pointer stored in a field of a heap object (load/store through memory).
// Expected analysis result: definite double free at the second free(s->buf).
#include <stdlib.h>

struct S {
    char *buf;
};

int main(void) {
    struct S *s = malloc(sizeof(struct S));
    s->buf = malloc(8);
    free(s->buf);
    free(s->buf);
    free(s);
    return 0;
}
