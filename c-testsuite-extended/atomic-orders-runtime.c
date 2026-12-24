#include <stdatomic.h>
#include <string.h>

static const memory_order success_orders[] = {
    memory_order_relaxed, memory_order_consume, memory_order_consume,
    memory_order_acquire, memory_order_acquire, memory_order_acquire,
    memory_order_release, memory_order_acq_rel, memory_order_acq_rel,
    memory_order_acq_rel, memory_order_seq_cst, memory_order_seq_cst,
    memory_order_seq_cst, memory_order_seq_cst
};
static const memory_order failure_orders[] = {
    memory_order_relaxed, memory_order_relaxed, memory_order_consume,
    memory_order_relaxed, memory_order_consume, memory_order_acquire,
    memory_order_relaxed, memory_order_relaxed, memory_order_consume,
    memory_order_acquire, memory_order_relaxed, memory_order_consume,
    memory_order_acquire, memory_order_seq_cst
};

#define CHECK_SCALAR(type, first, other, desired) do { \
    volatile _Atomic(type) object; \
    for (unsigned i = 0; i < sizeof success_orders / sizeof *success_orders; ++i) { \
        atomic_init(&object, (first)); \
        type expected = (other); \
        if (atomic_compare_exchange_strong_explicit(&object, &expected, (desired), \
                success_orders[i], failure_orders[i]) || expected != (first)) return 1; \
        if (atomic_load_explicit(&object, memory_order_relaxed) != (first)) return 2; \
        if (!atomic_compare_exchange_strong_explicit(&object, &expected, (desired), \
                success_orders[i], failure_orders[i]) || expected != (first)) return 3; \
        if (atomic_load_explicit(&object, memory_order_relaxed) != (desired)) return 4; \
        expected = (desired); \
        if (!atomic_compare_exchange_weak_explicit(&object, &expected, (first), \
                success_orders[i], failure_orders[i])) { \
            if (expected != (desired) || \
                !atomic_compare_exchange_strong_explicit(&object, &expected, (first), \
                    success_orders[i], failure_orders[i])) return 5; \
        } \
        if (atomic_load_explicit(&object, memory_order_relaxed) != (first)) return 6; \
    } \
} while (0)

/* Arrays of unsigned char have no padding to affect representation comparison. */
#define CHECK_ARRAY(n) do { \
    struct packet { unsigned char bytes[n]; }; \
    _Static_assert(sizeof(struct packet) == (n), "packet has no padding"); \
    struct packet first = {{0}}, other = {{0}}, desired = {{0}}; \
    for (unsigned j = 0; j < n; ++j) { \
        first.bytes[j] = (unsigned char)(j + 1); \
        other.bytes[j] = (unsigned char)(j + 11); \
        desired.bytes[j] = (unsigned char)(j + 21); \
    } \
    volatile _Atomic(struct packet) object; \
    for (unsigned i = 0; i < sizeof success_orders / sizeof *success_orders; ++i) { \
        atomic_init(&object, first); \
        struct packet expected = other; \
        if (atomic_compare_exchange_strong_explicit(&object, &expected, desired, \
                success_orders[i], failure_orders[i]) || memcmp(&expected, &first, sizeof first)) return 7; \
        if (!atomic_compare_exchange_strong_explicit(&object, &expected, desired, \
                success_orders[i], failure_orders[i])) return 8; \
        struct packet actual = atomic_load_explicit(&object, memory_order_relaxed); \
        if (memcmp(&actual, &desired, sizeof desired)) return 9; \
        expected = desired; \
        if (!atomic_compare_exchange_weak_explicit(&object, &expected, first, \
                success_orders[i], failure_orders[i])) { \
            if (memcmp(&expected, &desired, sizeof desired) || \
                !atomic_compare_exchange_strong_explicit(&object, &expected, first, \
                    success_orders[i], failure_orders[i])) return 10; \
        } \
        actual = atomic_load_explicit(&object, memory_order_relaxed); \
        if (memcmp(&actual, &first, sizeof first)) return 11; \
    } \
} while (0)

int main(void)
{
    int a, b, c;
    CHECK_SCALAR(_Bool, 0, 1, 1);
    CHECK_SCALAR(float, 1.5f, 2.5f, -3.5f);
    CHECK_SCALAR(double, 1.5, 2.5, -3.5);
    CHECK_SCALAR(int *, &a, &b, &c);
    CHECK_ARRAY(3); CHECK_ARRAY(8); CHECK_ARRAY(16); CHECK_ARRAY(19);
    return 0;
}
