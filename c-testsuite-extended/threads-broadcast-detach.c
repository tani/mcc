#include <stdatomic.h>
#include <threads.h>

enum { WORKERS = 4, ROUNDS = 40 };
static mtx_t mutex;
static cnd_t ready_condition, broadcast_condition;
static int started, generation, completed;
static int totals[WORKERS];

static int worker(void *argument)
{
    int id = *(int *)argument;
    if (mtx_lock(&mutex) != thrd_success) return 1;
    ++started;
    if (cnd_signal(&ready_condition) != thrd_success) return 2;
    for (int round = 1; round <= ROUNDS; ++round) {
        while (generation < round)
            if (cnd_wait(&broadcast_condition, &mutex) != thrd_success) return 3;
        totals[id] += generation;
        ++completed;
        if (cnd_signal(&ready_condition) != thrd_success) return 4;
    }
    return mtx_unlock(&mutex) != thrd_success;
}

static atomic_int detached_gate, detached_done;

static int detached_worker(void *unused)
{
    (void)unused;
    while (!atomic_load_explicit(&detached_gate, memory_order_acquire)) thrd_yield();
    atomic_store_explicit(&detached_done, 1, memory_order_release);
    return 37;
}

int main(void)
{
    if (mtx_init(&mutex, mtx_plain) != thrd_success ||
        cnd_init(&ready_condition) != thrd_success ||
        cnd_init(&broadcast_condition) != thrd_success) return 1;
    thrd_t threads[WORKERS];
    int ids[WORKERS];
    for (int i = 0; i < WORKERS; ++i) {
        ids[i] = i;
        if (thrd_create(&threads[i], worker, &ids[i]) != thrd_success) return 2;
    }
    if (mtx_lock(&mutex) != thrd_success) return 3;
    while (started != WORKERS)
        if (cnd_wait(&ready_condition, &mutex) != thrd_success) return 4;
    for (int round = 1; round <= ROUNDS; ++round) {
        generation = round;
        if (cnd_broadcast(&broadcast_condition) != thrd_success) return 5;
        while (completed != round * WORKERS)
            if (cnd_wait(&ready_condition, &mutex) != thrd_success) return 6;
    }
    if (mtx_unlock(&mutex) != thrd_success) return 7;
    for (int i = 0; i < WORKERS; ++i) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result ||
            totals[i] != ROUNDS * (ROUNDS + 1) / 2) return 8;
    }
    cnd_destroy(&broadcast_condition);
    cnd_destroy(&ready_condition);
    mtx_destroy(&mutex);

    thrd_t detached;
    if (thrd_create(&detached, detached_worker, 0) != thrd_success ||
        thrd_detach(detached) != thrd_success) return 9;
    atomic_store_explicit(&detached_gate, 1, memory_order_release);
    while (!atomic_load_explicit(&detached_done, memory_order_acquire)) thrd_yield();
    return 0;
}
