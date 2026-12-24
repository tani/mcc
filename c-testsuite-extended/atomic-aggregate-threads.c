#include <stdatomic.h>
#include <threads.h>

enum { WORKERS = 4, ITERATIONS = 1000 };
struct state { long count, doubled, complement; };
static _Atomic(struct state) shared = {0, 0, ~0L};

static int valid(struct state x)
{
    return x.doubled == 2 * x.count && x.complement == ~x.count;
}

static int worker(void *unused)
{
    (void)unused;
    for (int i = 0; i < ITERATIONS; i++) {
        struct state expected = atomic_load_explicit(&shared, memory_order_relaxed);
        struct state desired;
        do {
            if (!valid(expected)) return 1;
            desired.count = expected.count + 1;
            desired.doubled = 2 * desired.count;
            desired.complement = ~desired.count;
        } while (!atomic_compare_exchange_weak_explicit(&shared, &expected, desired,
                                                         memory_order_relaxed,
                                                         memory_order_relaxed));
    }
    return 0;
}

int main(void)
{
    thrd_t threads[WORKERS];
    for (int i = 0; i < WORKERS; i++)
        if (thrd_create(&threads[i], worker, 0) != thrd_success) return 1;
    for (int i = 0; i < WORKERS; i++) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result) return 2;
    }
    struct state final = atomic_load(&shared);
    return !valid(final) || final.count != WORKERS * ITERATIONS;
}
