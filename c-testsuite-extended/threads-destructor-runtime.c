#include <threads.h>

enum { WORKERS = 3, ROUNDS = TSS_DTOR_ITERATIONS < 3 ? TSS_DTOR_ITERATIONS : 3 };
_Static_assert(TSS_DTOR_ITERATIONS > 0, "destructor iteration limit");
struct record { int calls, failed, initialized; };
static tss_t key;
static struct record records[WORKERS];
static int main_value;

static void destroy(void *argument)
{
    struct record *record = argument;
    if (tss_get(key) != 0) record->failed = 1;
    ++record->calls;
    if (record->calls < ROUNDS && tss_set(key, record) != thrd_success)
        record->failed = 1;
}

static int worker(void *argument)
{
    struct record *record = argument;
    if (tss_get(key) != 0) return 1;
    record->initialized = 1;
    return tss_set(key, record) != thrd_success;
}

int main(void)
{
    if (tss_create(&key, destroy) != thrd_success) return 1;
    if (tss_set(key, &main_value) != thrd_success) return 2;
    thrd_t threads[WORKERS];
    for (int i = 0; i < WORKERS; ++i)
        if (thrd_create(&threads[i], worker, &records[i]) != thrd_success) return 3;
    for (int i = 0; i < WORKERS; ++i) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result ||
            records[i].failed || !records[i].initialized || records[i].calls != ROUNDS) return 4;
    }
    if (tss_get(key) != &main_value) return 5;
    tss_delete(key);
    return 0;
}
