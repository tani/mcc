#include <stdatomic.h>
#include <threads.h>

static _Atomic(_Bool) shared = ATOMIC_VAR_INIT(0);

enum { iterations = 5001 };

static int toggle(void *unused)
{
    (void)unused;
    for (int i = 0; i < iterations; ++i)
        shared ^= 1;
    return 0;
}

#define CHECK(statement, expected) do { \
    int result = (statement); \
    if (result != (expected) || atomic_load(&value) != (expected)) return 1; \
} while (0)

int main(void)
{
    volatile _Atomic(_Bool) value = ATOMIC_VAR_INIT(1);
    CHECK(value += 1, 1);
    CHECK(value -= 1, 0);
    CHECK(value -= 2, 1);
    CHECK(value &= 0, 0);
    CHECK(value |= 1, 1);
    CHECK(value ^= 1, 0);
    CHECK(value |= 1, 1);
    CHECK(value <<= 1, 1);
    CHECK(value /= 2, 0);
    CHECK(value -= 1, 1);
    if (value++ != 1 || atomic_load(&value) != 1) return 2;
    if (value-- != 1 || atomic_load(&value) != 0) return 3;
    if (value-- != 0 || atomic_load(&value) != 1) return 4;
    if ((value += 0.5) != 1 || atomic_load(&value) != 1) return 5;
    thrd_t first, second, third;
    if (thrd_create(&first, toggle, 0) != thrd_success) return 6;
    if (thrd_create(&second, toggle, 0) != thrd_success) return 7;
    if (thrd_create(&third, toggle, 0) != thrd_success) return 8;
    int status;
    if (thrd_join(first, &status) != thrd_success || status ||
        thrd_join(second, &status) != thrd_success || status ||
        thrd_join(third, &status) != thrd_success || status) return 9;
    return atomic_load(&shared) != 1;
}
