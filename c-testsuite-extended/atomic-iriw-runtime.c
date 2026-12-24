#include <stdatomic.h>
#include <threads.h>

enum { ROUNDS = 1200 };
struct stamp { unsigned char first, second, third; };
_Static_assert(sizeof(struct stamp) == 3, "stamp has no padding");

static atomic_int epoch, done, scalar;
static _Atomic(struct stamp) aggregate;
static int reader_one_scalar, reader_one_aggregate;
static int reader_two_scalar, reader_two_aggregate;
static int bad_stamp_one, bad_stamp_two;

static int stamp_value(struct stamp value)
{
    if (value.first != value.second || value.first != value.third || value.first > 1)
        return -1;
    return value.first;
}

static void wait_for_round(int round)
{
    while (atomic_load(&epoch) != round) thrd_yield();
}

static int write_scalar(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        wait_for_round(i);
        atomic_store(&scalar, 1);
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

static int write_aggregate(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        wait_for_round(i);
        atomic_store(&aggregate, ((struct stamp){1, 1, 1}));
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

static int read_scalar_first(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        wait_for_round(i);
        reader_one_scalar = atomic_load(&scalar);
        reader_one_aggregate = stamp_value(atomic_load(&aggregate));
        if (reader_one_aggregate < 0) bad_stamp_one = 1;
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

static int read_aggregate_first(void *unused)
{
    (void)unused;
    for (int i = 1; i <= ROUNDS; ++i) {
        wait_for_round(i);
        reader_two_aggregate = stamp_value(atomic_load(&aggregate));
        reader_two_scalar = atomic_load(&scalar);
        if (reader_two_aggregate < 0) bad_stamp_two = 1;
        atomic_fetch_add(&done, 1);
    }
    return 0;
}

int main(void)
{
    thrd_t threads[4];
    if (thrd_create(&threads[0], write_scalar, 0) != thrd_success ||
        thrd_create(&threads[1], write_aggregate, 0) != thrd_success ||
        thrd_create(&threads[2], read_scalar_first, 0) != thrd_success ||
        thrd_create(&threads[3], read_aggregate_first, 0) != thrd_success) return 2;
    int failed = 0;
    for (int i = 1; i <= ROUNDS; ++i) {
        atomic_store(&scalar, 0);
        atomic_store(&aggregate, ((struct stamp){0, 0, 0}));
        atomic_store(&done, 0);
        atomic_store(&epoch, i);
        while (atomic_load(&done) != 4) thrd_yield();
        if (reader_one_scalar == 1 && reader_one_aggregate == 0 &&
            reader_two_aggregate == 1 && reader_two_scalar == 0) failed = 1;
    }
    for (int i = 0; i < 4; ++i) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result) return 3;
    }
    return failed || bad_stamp_one || bad_stamp_two;
}
