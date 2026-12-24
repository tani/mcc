#include <stdatomic.h>
#include <threads.h>

struct exchange {
    atomic_int phase;
    int *owner_values;
    int *worker_values;
    int size;
};

static int worker(void *argument)
{
    struct exchange *exchange = argument;
    int size = exchange->size;
    int values[size];
    for (int i = 0; i < size; ++i) values[i] = 10 + i;
    exchange->worker_values = values;
    atomic_store_explicit(&exchange->phase, 1, memory_order_release);
    while (atomic_load_explicit(&exchange->phase, memory_order_acquire) != 2)
        thrd_yield();
    int incorrect = values[0] != 31 || values[size - 1] != 37 ||
                    exchange->owner_values[0] != 1 || exchange->owner_values[size - 1] != size;
    exchange->owner_values[0] = 41;
    exchange->owner_values[size - 1] = 43;
    atomic_store_explicit(&exchange->phase, 3, memory_order_release);
    while (atomic_load_explicit(&exchange->phase, memory_order_acquire) != 4)
        thrd_yield();
    return incorrect;
}

static int run(int size)
{
    int values[size];
    for (int i = 0; i < size; ++i) values[i] = i + 1;
    struct exchange exchange = {ATOMIC_VAR_INIT(0), values, 0, size};
    thrd_t thread;
    if (thrd_create(&thread, worker, &exchange) != thrd_success) return 1;
    while (atomic_load_explicit(&exchange.phase, memory_order_acquire) != 1)
        thrd_yield();
    int *other = exchange.worker_values;
    int incorrect = other[0] != 10 || other[size - 1] != 10 + size - 1;
    other[0] = 31;
    other[size - 1] = 37;
    atomic_store_explicit(&exchange.phase, 2, memory_order_release);
    while (atomic_load_explicit(&exchange.phase, memory_order_acquire) != 3)
        thrd_yield();
    incorrect |= values[0] != 41 || values[size - 1] != 43;
    atomic_store_explicit(&exchange.phase, 4, memory_order_release);
    int result;
    return thrd_join(thread, &result) != thrd_success || result || incorrect;
}

int main(void)
{
    for (int size = 2; size <= 12; ++size)
        if (run(size)) return 1;
    return 0;
}
