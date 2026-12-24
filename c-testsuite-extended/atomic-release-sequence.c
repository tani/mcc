#include <stdatomic.h>
#include <threads.h>

enum { ROUNDS = 2000 };
static atomic_int state, acknowledged;
static int payload, inverse;
struct stamp { unsigned char low, high, check; };
_Static_assert(sizeof(struct stamp) == 3, "stamp has no padding");
static _Atomic(struct stamp) aggregate_state;

static struct stamp stamp(int value)
{
    return (struct stamp){(unsigned char)value, (unsigned char)(value >> 8),
                          (unsigned char)(value ^ 0xa5)};
}

static int stamp_is(struct stamp value, int expected)
{
    struct stamp wanted = stamp(expected);
    return value.low == wanted.low && value.high == wanted.high && value.check == wanted.check;
}

static int producer(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (atomic_load_explicit(&acknowledged, memory_order_acquire) != i - 1)
            thrd_yield();
        payload = i;
        inverse = ~i;
        atomic_store_explicit(&state, 2 * i - 1, memory_order_release);
    }
    return 0;
}

static int relay(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        int expected = 2 * i - 1;
        while (atomic_load_explicit(&state, memory_order_relaxed) != expected)
            thrd_yield();
        if (i & 1) {
            while (!atomic_compare_exchange_weak_explicit(&state, &expected, 2 * i,
                                                          memory_order_relaxed,
                                                          memory_order_relaxed)) {
                if (expected != 2 * i - 1) return 1;
            }
        } else if (atomic_fetch_add_explicit(&state, 1, memory_order_relaxed) != 2 * i - 1) {
            return 2;
        }
    }
    return 0;
}

static int consumer(void *unused)
{
    (void)unused;
    int failed = 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (atomic_load_explicit(&state, memory_order_acquire) != 2 * i)
            thrd_yield();
        if (payload != i || inverse != ~i) failed = 1;
        atomic_store_explicit(&acknowledged, i, memory_order_release);
    }
    return failed;
}

static int aggregate_producer(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (atomic_load_explicit(&acknowledged, memory_order_acquire) != i - 1)
            thrd_yield();
        payload = i;
        inverse = ~i;
        atomic_store_explicit(&aggregate_state, stamp(2 * i - 1), memory_order_release);
    }
    return 0;
}

static int aggregate_relay(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (!stamp_is(atomic_load_explicit(&aggregate_state, memory_order_relaxed), 2 * i - 1))
            thrd_yield();
        struct stamp expected = stamp(2 * i - 1);
        while (!atomic_compare_exchange_weak_explicit(&aggregate_state, &expected, stamp(2 * i),
                                                       memory_order_relaxed, memory_order_relaxed)) {
            if (!stamp_is(expected, 2 * i - 1)) return 1;
        }
    }
    return 0;
}

static int aggregate_consumer(void *unused)
{
    (void)unused;
    int failed = 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (!stamp_is(atomic_load_explicit(&aggregate_state, memory_order_acquire), 2 * i))
            thrd_yield();
        if (payload != i || inverse != ~i) failed = 1;
        atomic_store_explicit(&acknowledged, i, memory_order_release);
    }
    return failed;
}

static int run(int (*source_function)(void *), int (*middle_function)(void *),
               int (*sink_function)(void *))
{
    thrd_t source, middle, sink;
    if (thrd_create(&source, source_function, 0) != thrd_success ||
        thrd_create(&middle, middle_function, 0) != thrd_success ||
        thrd_create(&sink, sink_function, 0) != thrd_success) return 1;
    int source_result, middle_result, sink_result;
    if (thrd_join(source, &source_result) != thrd_success ||
        thrd_join(middle, &middle_result) != thrd_success ||
        thrd_join(sink, &sink_result) != thrd_success) return 2;
    return source_result || middle_result || sink_result;
}

int main(void)
{
    if (run(producer, relay, consumer)) return 1;
    atomic_store(&acknowledged, 0);
    atomic_init(&aggregate_state, stamp(0));
    return run(aggregate_producer, aggregate_relay, aggregate_consumer);
}
