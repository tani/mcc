#include <stdatomic.h>
#include <threads.h>

enum { ROUNDS = 2000 };
struct packet { unsigned char bytes[3]; };
_Static_assert(sizeof(struct packet) == 3, "no padding");

static atomic_int gate, acknowledged, scalar;
static _Atomic(struct packet) aggregate;
static int payload, inverse;
struct scenario { int aggregate, weak; };

static int writer(void *argument)
{
    struct scenario *scenario = argument;
    int state;
    while (!(state = atomic_load_explicit(&gate, memory_order_acquire))) thrd_yield();
    if (state < 0) return 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        while (atomic_load_explicit(&acknowledged, memory_order_acquire) != i - 1)
            thrd_yield();
        payload = i;
        inverse = ~i;
        if (scenario->aggregate) {
            struct packet value = {{1, 2, 3}};
            atomic_store_explicit(&aggregate, value, memory_order_release);
        } else {
            atomic_store_explicit(&scalar, 1, memory_order_release);
        }
    }
    return 0;
}

/* Return 1 after an acquire failure observes the release, 0 while waiting. */
static int observe(struct scenario *scenario)
{
    if (scenario->aggregate) {
        struct packet expected = {{0}}, desired = {{0}};
        int exchanged = scenario->weak ?
            atomic_compare_exchange_weak_explicit(&aggregate, &expected, desired,
                                                  memory_order_acq_rel, memory_order_acquire) :
            atomic_compare_exchange_strong_explicit(&aggregate, &expected, desired,
                                                    memory_order_acq_rel, memory_order_acquire);
        if (exchanged || (!expected.bytes[0] && !expected.bytes[1] && !expected.bytes[2])) return 0;
        return expected.bytes[0] == 1 && expected.bytes[1] == 2 && expected.bytes[2] == 3 ? 1 : -1;
    }
    int expected = 0;
    int exchanged = scenario->weak ?
        atomic_compare_exchange_weak_explicit(&scalar, &expected, 0,
                                              memory_order_acq_rel, memory_order_acquire) :
        atomic_compare_exchange_strong_explicit(&scalar, &expected, 0,
                                                memory_order_acq_rel, memory_order_acquire);
    return exchanged || !expected ? 0 : expected == 1 ? 1 : -1;
}

static int reader(void *argument)
{
    struct scenario *scenario = argument;
    int state, failed = 0;
    while (!(state = atomic_load_explicit(&gate, memory_order_acquire))) thrd_yield();
    if (state < 0) return 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        int observed;
        while (!(observed = observe(scenario))) thrd_yield();
        if (observed < 0 || payload != i || inverse != ~i) failed = 1;
        if (scenario->aggregate) {
            struct packet zero = {{0}};
            atomic_store_explicit(&aggregate, zero, memory_order_relaxed);
        } else {
            atomic_store_explicit(&scalar, 0, memory_order_relaxed);
        }
        atomic_store_explicit(&acknowledged, i, memory_order_release);
    }
    return failed;
}

static int run(int use_aggregate, int weak)
{
    struct scenario scenario = {use_aggregate, weak};
    struct packet zero = {{0}};
    atomic_store(&gate, 0);
    atomic_store(&acknowledged, 0);
    atomic_store(&scalar, 0);
    atomic_store(&aggregate, zero);
    thrd_t a, b;
    if (thrd_create(&a, writer, &scenario) != thrd_success) return 1;
    if (thrd_create(&b, reader, &scenario) != thrd_success) {
        atomic_store_explicit(&gate, -1, memory_order_release);
        thrd_join(a, 0);
        return 2;
    }
    atomic_store_explicit(&gate, 1, memory_order_release);
    int first, second;
    if (thrd_join(a, &first) != thrd_success || thrd_join(b, &second) != thrd_success) return 3;
    return first || second;
}

int main(void)
{
    return run(0, 0) || run(0, 1) || run(1, 0) || run(1, 1);
}
