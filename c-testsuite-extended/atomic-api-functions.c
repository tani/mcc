#include <stdatomic.h>
#include <threads.h>

static volatile atomic_flag lock = ATOMIC_FLAG_INIT;
static int total;
static _Bool (*const set_explicit)(volatile atomic_flag *, memory_order) = &atomic_flag_test_and_set_explicit;
static void (*const clear_explicit)(volatile atomic_flag *, memory_order) = &atomic_flag_clear_explicit;
static void (*const thread_fence)(memory_order) = &atomic_thread_fence;
static void (*const signal_fence)(memory_order) = &atomic_signal_fence;
static atomic_int ready = ATOMIC_VAR_INIT(0), stop = ATOMIC_VAR_INIT(0);
static int payload;

static int worker(void *unused)
{
    (void)unused;
    for (int i = 0; i < 2000; i++) {
        while (set_explicit(&lock, memory_order_acquire)) thrd_yield();
        total++;
        clear_explicit(&lock, memory_order_release);
    }
    return 0;
}

static int macro_and_parenthesized(void)
{
    volatile atomic_flag flag = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&flag) || !(atomic_flag_test_and_set)(&flag)) return 1;
    (atomic_flag_clear)(&flag);
    if ((atomic_flag_test_and_set_explicit)(&flag, memory_order_relaxed)) return 2;
    atomic_flag_clear_explicit(&flag, memory_order_release);
    _Bool (*set)(volatile atomic_flag *) = &atomic_flag_test_and_set;
    void (*clear)(volatile atomic_flag *) = &atomic_flag_clear;
    if (set(&flag) || !set(&flag)) return 3;
    clear(&flag);
    for (int i = memory_order_relaxed; i <= memory_order_seq_cst; i++) {
        thread_fence((memory_order)i);
        signal_fence((memory_order)i);
    }
    return 0;
}

static int producer(void *unused)
{
    (void)unused;
    for (int i = 1; i <= 2000; i++) {
        while (atomic_load_explicit(&ready, memory_order_relaxed)) {
            if (atomic_load_explicit(&stop, memory_order_relaxed)) return 1;
            thrd_yield();
        }
        thread_fence(memory_order_acquire);
        payload = i;
        thread_fence(memory_order_release);
        atomic_store_explicit(&ready, 1, memory_order_relaxed);
    }
    return 0;
}

static int consumer(void *unused)
{
    (void)unused;
    int failed = 0;
    for (int i = 1; i <= 2000; i++) {
        while (!atomic_load_explicit(&ready, memory_order_relaxed)) {
            if (atomic_load_explicit(&stop, memory_order_relaxed)) return 1;
            thrd_yield();
        }
        thread_fence(memory_order_acquire);
        if (payload != i) failed = 1;
        thread_fence(memory_order_release);
        atomic_store_explicit(&ready, 0, memory_order_relaxed);
    }
    return failed;
}

#undef atomic_thread_fence
#undef atomic_signal_fence
#undef atomic_flag_test_and_set
#undef atomic_flag_test_and_set_explicit
#undef atomic_flag_clear
#undef atomic_flag_clear_explicit

int main(void)
{
    if (macro_and_parenthesized()) return 1;
    atomic_flag flag = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&flag) || !atomic_flag_test_and_set_explicit(&flag, memory_order_acquire)) return 2;
    atomic_flag_clear(&flag);
    atomic_flag_clear_explicit(&flag, memory_order_relaxed);
    atomic_thread_fence(memory_order_seq_cst);
    atomic_signal_fence(memory_order_acquire);
    thrd_t threads[4];
    int created = 0;
    for (; created < 4; created++)
        if (thrd_create(&threads[created], worker, NULL) != thrd_success) break;
    int failed = created != 4;
    for (int i = 0; i < created; i++) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result) failed = 1;
    }
    if (failed || total != 8000) return 3;
    thrd_t writer, reader;
    if (thrd_create(&writer, producer, NULL) != thrd_success) return 4;
    if (thrd_create(&reader, consumer, NULL) != thrd_success) {
        atomic_store_explicit(&stop, 1, memory_order_relaxed);
        thrd_join(writer, NULL);
        return 5;
    }
    int sent, received;
    int a = thrd_join(writer, &sent), b = thrd_join(reader, &received);
    return a != thrd_success || b != thrd_success || sent || received;
}
