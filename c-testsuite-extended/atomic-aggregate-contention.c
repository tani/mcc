#include <stdatomic.h>
#include <threads.h>

enum { WORKERS = 4, ITERATIONS = 500 };

/* Every representation is padding-free. The repeated check bytes make a
   torn load or compare-exchange visible to a concurrent worker. */
#define DEFINE(n) \
struct item##n { unsigned char bytes[n]; }; \
_Static_assert(sizeof(struct item##n) == (n), "padding-free representation"); \
static _Atomic(struct item##n) object##n; \
static struct item##n make##n(unsigned value) { \
    struct item##n result; \
    result.bytes[0] = (unsigned char)value; \
    result.bytes[1] = (unsigned char)(value >> 8); \
    for (int i = 2; i < (n); ++i) \
        result.bytes[i] = (unsigned char)(result.bytes[0] ^ result.bytes[1] ^ i); \
    return result; \
} \
static int worker##n(void *unused) { \
    (void)unused; \
    for (int i = 0; i < ITERATIONS; ++i) { \
        struct item##n expected = atomic_load_explicit(&object##n, memory_order_relaxed); \
        for (;;) { \
            unsigned count = expected.bytes[0] | ((unsigned)expected.bytes[1] << 8); \
            struct item##n check = make##n(count); \
            for (int j = 2; j < (n); ++j) \
                if (expected.bytes[j] != check.bytes[j]) return 1; \
            struct item##n desired = make##n(count + 1); \
            if (atomic_compare_exchange_weak_explicit(&object##n, &expected, desired, \
                                                       memory_order_relaxed, memory_order_relaxed)) break; \
        } \
    } \
    return 0; \
} \
static int run##n(void) { \
    thrd_t threads[WORKERS]; \
    atomic_init(&object##n, make##n(0)); \
    int created = 0, failed = 0; \
    for (; created < WORKERS; ++created) \
        if (thrd_create(&threads[created], worker##n, 0) != thrd_success) break; \
    if (created != WORKERS) failed = 1; \
    for (int i = 0; i < created; ++i) { \
        int result; \
        if (thrd_join(threads[i], &result) != thrd_success || result) failed = 1; \
    } \
    struct item##n actual = atomic_load(&object##n); \
    struct item##n final = make##n(WORKERS * ITERATIONS); \
    for (int i = 0; i < (n); ++i) if (actual.bytes[i] != final.bytes[i]) failed = 1; \
    return failed; \
}

DEFINE(3) DEFINE(5) DEFINE(9) DEFINE(17) DEFINE(33)

int main(void)
{
    return run3() || run5() || run9() || run17() || run33();
}
