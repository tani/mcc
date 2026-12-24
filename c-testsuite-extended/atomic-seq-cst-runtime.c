#include <stdatomic.h>
#include <threads.h>

enum { ROUNDS = 3000 };
struct wide { long a, b, c; };
static atomic_int epoch, done, scalar;
static _Atomic(struct wide) aggregate;
static int seen_scalar, seen_aggregate;

static int first(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; i++) {
        while (atomic_load(&epoch) != i) thrd_yield();
        atomic_store(&scalar, 1);
        struct wide value = atomic_load(&aggregate);
        seen_aggregate = value.a;
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

static int second(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; i++) {
        while (atomic_load(&epoch) != i) thrd_yield();
        atomic_store(&aggregate, ((struct wide){1, 1, 1}));
        seen_scalar = atomic_load(&scalar);
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

int main(void)
{
    thrd_t a, b;
    if (thrd_create(&a, first, 0) != thrd_success ||
        thrd_create(&b, second, 0) != thrd_success) return 1;
    int failed = 0;
    for (int i = 1; i <= ROUNDS; i++) {
        atomic_store(&scalar, 0);
        atomic_store(&aggregate, ((struct wide){0, 0, 0}));
        atomic_store(&done, 0);
        atomic_store(&epoch, i);
        while (atomic_load(&done) != 2) thrd_yield();
        if (!seen_scalar && !seen_aggregate) failed = 1;
    }
    int ar, br;
    if (thrd_join(a, &ar) != thrd_success || thrd_join(b, &br) != thrd_success)
        return 2;
    return failed || ar || br;
}
