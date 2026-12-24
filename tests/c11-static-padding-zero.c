#include <stdatomic.h>
#include <stddef.h>
#include <threads.h>

/* C11 6.7.9p10 requires padding in an implicitly initialized static or
   thread-storage aggregate to start with zero bits. The unsigned members also
   have an all-zero representation for zero on these supported targets. */
struct inner { unsigned char first; unsigned int value; unsigned char last; };
struct outer { unsigned char first; struct inner nested[2]; unsigned long long last; };

static struct outer global_objects[3];
static _Thread_local struct outer local_objects[3];
static struct outer global_partial = {.first = 7};
static _Thread_local struct outer local_partial = {.first = 9};
static atomic_int arrived, release_threads;

static int all_zero(const void *object, size_t size)
{
    const unsigned char *bytes = object;
    for (size_t i = 0; i < size; ++i)
        if (bytes[i]) return 0;
    return 1;
}

static int thread_main(void *argument)
{
    unsigned char value = *(const unsigned char *)argument;
    int failed = !all_zero(local_objects, sizeof local_objects) || local_partial.first != 9 ||
                 !all_zero(local_partial.nested, sizeof local_partial.nested) || local_partial.last;
    local_objects[0].first = value;
    local_partial.first = value;
    atomic_fetch_add(&arrived, 1);
    while (!atomic_load(&release_threads)) thrd_yield();
    return failed || local_objects[0].first != value || local_partial.first != value;
}

int main(void)
{
    if (offsetof(struct inner, value) <= 1 || sizeof(struct inner) <=
        offsetof(struct inner, last) + sizeof(unsigned char)) return 77;
    if (!all_zero(global_objects, sizeof global_objects) ||
        !all_zero(local_objects, sizeof local_objects) || global_partial.first != 7 ||
        !all_zero(global_partial.nested, sizeof global_partial.nested) || global_partial.last ||
        local_partial.first != 9 || !all_zero(local_partial.nested, sizeof local_partial.nested) ||
        local_partial.last) return 1;
    unsigned char values[] = {11, 23};
    thrd_t threads[2];
    int created = 0, failed = 0;
    for (; created < 2; ++created)
        if (thrd_create(&threads[created], thread_main, &values[created]) != thrd_success) break;
    if (created != 2) failed = 1;
    while (atomic_load(&arrived) < created) thrd_yield();
    atomic_store(&release_threads, 1);
    for (int i = 0; i < created; ++i) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result) failed = 1;
    }
    return failed || !all_zero(local_objects, sizeof local_objects) ||
           !all_zero(global_objects, sizeof global_objects) || local_partial.first != 9 ||
           !all_zero(local_partial.nested, sizeof local_partial.nested) || local_partial.last ||
           global_partial.first != 7 || !all_zero(global_partial.nested, sizeof global_partial.nested) ||
           global_partial.last;
}
