#include <stddef.h>
#include <stdlib.h>

struct vector { size_t length; int values[]; };
union container { struct vector vector; long double alignment; };

static int check(size_t length)
{
    struct vector *a = malloc(sizeof *a + length * sizeof a->values[0]);
    struct vector *b = malloc(sizeof *b + length * sizeof b->values[0]);
    union container *u = malloc(sizeof *u + length * sizeof u->vector.values[0]);
    if (!a || !b || !u) { free(a); free(b); free(u); return 1; }
    a->length = length;
    b->length = 0;
    u->vector.length = length;
    for (size_t i = 0; i < length; ++i) {
        a->values[i] = (int)(i * 3 + 1);
        b->values[i] = (int)(i * 5 + 2);
        u->vector.values[i] = (int)(i * 7 + 3);
    }
    *b = *a;
    int failed = b->length != length || u->vector.length != length;
    for (size_t i = 0; i < length; ++i) {
        if (a->values[i] != (int)(i * 3 + 1) ||
            u->vector.values[i] != (int)(i * 7 + 3)) failed = 1;
        /* Assignment may overwrite padding that overlaps the flexible array. */
        if (offsetof(struct vector, values) + i * sizeof(int) >= sizeof *b &&
            b->values[i] != (int)(i * 5 + 2)) failed = 1;
    }
    free(a);
    free(b);
    free(u);
    return failed;
}

int main(void)
{
    for (size_t size = 0; size <= 64; ++size)
        if (check(size)) return 1;
    return 0;
}
