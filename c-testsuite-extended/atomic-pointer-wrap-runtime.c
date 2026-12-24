#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

struct record { long values[3]; };
typedef int row[5];

static const memory_order orders[] = {
    memory_order_relaxed, memory_order_consume, memory_order_acquire,
    memory_order_release, memory_order_acq_rel, memory_order_seq_cst
};

/* The intermediate address is never dereferenced. These targets use a
   modulo-2^64 pointer representation, so opposite offsets restore it. */
#define CHECK(type) do { \
    type objects[2]; \
    volatile _Atomic(type *) pointer; \
    volatile ptrdiff_t offsets[] = {PTRDIFF_MAX, PTRDIFF_MIN, PTRDIFF_MAX / 2, -1, 0}; \
    for (unsigned i = 0; i < sizeof orders / sizeof *orders; ++i) { \
        for (unsigned j = 0; j < sizeof offsets / sizeof *offsets; ++j) { \
            ptrdiff_t amount = offsets[j]; \
            atomic_init(&pointer, objects); \
            if (atomic_fetch_add_explicit(&pointer, amount, orders[i]) != objects) return 1; \
            (void)atomic_fetch_sub_explicit(&pointer, amount, orders[i]); \
            if (atomic_load(&pointer) != objects) return 2; \
            if (atomic_fetch_sub_explicit(&pointer, amount, orders[i]) != objects) return 3; \
            (void)atomic_fetch_add_explicit(&pointer, amount, orders[i]); \
            if (atomic_load(&pointer) != objects) return 4; \
        } \
    } \
    atomic_init(&pointer, objects); \
    if (atomic_fetch_add(&pointer, PTRDIFF_MAX) != objects) return 5; \
    (void)atomic_fetch_sub(&pointer, PTRDIFF_MAX); \
    if (atomic_load(&pointer) != objects) return 6; \
} while (0)

int main(void)
{
    CHECK(char);
    CHECK(int);
    CHECK(long double);
    CHECK(struct record);
    CHECK(row);
    return 0;
}
