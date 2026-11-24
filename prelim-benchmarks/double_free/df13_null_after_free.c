// EXPECT: NO_BUG   (free(NULL) does nothing)
// Tests: pointer set to NULL after free.
// Expected analysis result: FALSE POSITIVE at the second free. Points-to sets
//   never lose objects, so p still "may point to" the freed object.
#include <stdlib.h>

int main(void) {
    char *p = malloc(8);
    free(p);
    p = NULL;
    free(p);
    return 0;
}
