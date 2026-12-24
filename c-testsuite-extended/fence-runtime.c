#include <stdatomic.h>
#include <threads.h>

enum { MESSAGES = 2000 };
static atomic_int ready = ATOMIC_VAR_INIT(0);
static int payload;

static int producer(void *unused)
{
    (void)unused;
    for (int i = 1; i <= MESSAGES; i++) {
        while (atomic_load_explicit(&ready, memory_order_relaxed) != 0)
            thrd_yield();
        atomic_thread_fence(memory_order_acquire);
        payload = i;
        if (i % 3 == 1) {
            atomic_store_explicit(&ready, 1, memory_order_release);
        } else {
            atomic_thread_fence(memory_order_release);
            atomic_store_explicit(&ready, 1, memory_order_relaxed);
        }
    }
    return 0;
}

static int consumer(void *unused)
{
    (void)unused;
    int failed = 0;
    for (int i = 1; i <= MESSAGES; i++) {
        memory_order order = i % 3 == 2 ? memory_order_acquire : memory_order_relaxed;
        while (atomic_load_explicit(&ready, order) != 1)
            thrd_yield();
        if (i % 3 != 2)
            atomic_thread_fence(memory_order_acquire);
        int observed = payload;
        atomic_thread_fence(memory_order_release);
        atomic_store_explicit(&ready, 0, memory_order_relaxed);
        if (observed != i) failed = 1;
    }
    return failed;
}

int main(void)
{
    thrd_t sender, receiver;
    if (thrd_create(&sender, producer, 0) != thrd_success ||
        thrd_create(&receiver, consumer, 0) != thrd_success) return 1;
    int sent, received;
    if (thrd_join(sender, &sent) != thrd_success ||
        thrd_join(receiver, &received) != thrd_success) return 2;
    return sent || received;
}
