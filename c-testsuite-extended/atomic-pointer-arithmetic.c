#include <stdatomic.h>
#include <stddef.h>

struct record { char text[13]; long value; };
typedef int row[5];

/* Every pointer remains inside its array or one past the end. */
#define CHECK_POINTER(type) do { \
    type array[11]; \
    volatile _Atomic(type *) object; \
    for (unsigned i = 0; i < sizeof orders / sizeof *orders; ++i) { \
        atomic_init(&object, array + 4); \
        if (atomic_fetch_add_explicit(&object, 3, orders[i]) != array + 4 || \
            atomic_load(&object) != array + 7) return 1; \
        if (atomic_fetch_sub_explicit(&object, 5, orders[i]) != array + 7 || \
            atomic_load(&object) != array + 2) return 2; \
        if (atomic_fetch_add_explicit(&object, -2, orders[i]) != array + 2 || \
            atomic_load(&object) != array) return 3; \
        if (atomic_fetch_sub_explicit(&object, -11, orders[i]) != array || \
            atomic_load(&object) != array + 11) return 4; \
        if (atomic_fetch_add_explicit(&object, -11, orders[i]) != array + 11 || \
            atomic_load(&object) != array) return 5; \
    } \
} while (0)

static const memory_order orders[] = {
    memory_order_relaxed, memory_order_consume, memory_order_acquire,
    memory_order_release, memory_order_acq_rel, memory_order_seq_cst
};
static int object_calls, amount_calls, order_calls;
static struct record records[8];
static _Atomic(struct record *) pointer = records + 2;
static _Atomic(struct record *) *object_arg(void) { ++object_calls; return &pointer; }
static ptrdiff_t amount_arg(void) { ++amount_calls; return 3; }
static memory_order order_arg(void) { ++order_calls; return memory_order_acq_rel; }

int main(void)
{
    CHECK_POINTER(char);
    CHECK_POINTER(short);
    CHECK_POINTER(long double);
    CHECK_POINTER(struct record);
    CHECK_POINTER(row);
    if (atomic_fetch_add_explicit(object_arg(), amount_arg(), order_arg()) != records + 2 ||
        atomic_load(&pointer) != records + 5 ||
        object_calls != 1 || amount_calls != 1 || order_calls != 1) return 6;
    return 0;
}
