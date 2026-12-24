#include <stdatomic.h>

/* The target ABI must not add structure padding to these byte arrays. */
#define CHECK_SIZE(n) do { \
    struct item { unsigned char bytes[n]; }; \
    _Static_assert(sizeof(struct item) == (n), "structure has no padding"); \
    _Static_assert(sizeof(_Atomic(struct item)) == sizeof(struct item), "atomic representation size"); \
    struct item first = {{0}}, second = {{0}}, third = {{0}}, expected; \
    for (int i = 0; i < (n); ++i) { \
        first.bytes[i] = (unsigned char)(i + 1); \
        second.bytes[i] = (unsigned char)(i + 41); \
        third.bytes[i] = (unsigned char)(i + 81); \
    } \
    volatile _Atomic(struct item) object; \
    atomic_init(&object, first); \
    struct item loaded = atomic_load_explicit(&object, memory_order_acquire); \
    for (int i = 0; i < (n); ++i) if (loaded.bytes[i] != first.bytes[i]) return 1; \
    expected = second; \
    if (atomic_compare_exchange_strong(&object, &expected, third)) return 2; \
    for (int i = 0; i < (n); ++i) if (expected.bytes[i] != first.bytes[i]) return 3; \
    if (!atomic_compare_exchange_strong(&object, &expected, second)) return 4; \
    loaded = atomic_exchange_explicit(&object, third, memory_order_acq_rel); \
    for (int i = 0; i < (n); ++i) if (loaded.bytes[i] != second.bytes[i]) return 5; \
    atomic_store_explicit(&object, first, memory_order_release); \
    loaded = atomic_load(&object); \
    for (int i = 0; i < (n); ++i) if (loaded.bytes[i] != first.bytes[i]) return 6; \
} while (0)

int main(void)
{
    CHECK_SIZE(1); CHECK_SIZE(2); CHECK_SIZE(3); CHECK_SIZE(4); CHECK_SIZE(5);
    CHECK_SIZE(7); CHECK_SIZE(8); CHECK_SIZE(9); CHECK_SIZE(15); CHECK_SIZE(16);
    CHECK_SIZE(17); CHECK_SIZE(31); CHECK_SIZE(32);
    return 0;
}
