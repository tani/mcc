#include <stdatomic.h>
#include <threads.h>

struct state { int value; int elements[3]; };
static _Thread_local struct state local = {7, {1, 2, 3}};
static _Atomic(struct state *) published = ATOMIC_VAR_INIT(0);
static atomic_int resume = ATOMIC_VAR_INIT(0);

static int worker(void *unused)
{
    (void)unused;
    int initial = local.value == 7 && local.elements[0] == 1 &&
                  local.elements[1] == 2 && local.elements[2] == 3;
    local.value = 19;
    atomic_store_explicit(&published, &local, memory_order_release);
    while (!atomic_load_explicit(&resume, memory_order_acquire))
        thrd_yield();
    return !initial || local.value != 23 || local.elements[1] != 42;
}

int main(void)
{
    local.value = 31;
    thrd_t thread;
    if (thrd_create(&thread, worker, 0) != thrd_success) return 1;
    struct state *other;
    while (!(other = atomic_load_explicit(&published, memory_order_acquire)))
        thrd_yield();
    int invalid = other == &local || other->value != 19 || other->elements[1] != 2;
    other->value = 23;
    other->elements[1] = 42;
    atomic_store_explicit(&resume, 1, memory_order_release);
    int result;
    if (thrd_join(thread, &result) != thrd_success || result || invalid) return 2;
    return local.value != 31 || local.elements[1] != 2;
}
