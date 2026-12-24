#include <stdatomic.h>
#include <threads.h>

enum { WORKERS = 4, ITERATIONS = 4000, MESSAGES = 2000 };
static atomic_int counter = ATOMIC_VAR_INIT(0);
static atomic_int update_counter = ATOMIC_VAR_INIT(0);
static atomic_int state = ATOMIC_VAR_INIT(0);
static atomic_int destructors = ATOMIC_VAR_INIT(0);
static atomic_flag flag = ATOMIC_FLAG_INIT;
static once_flag once = ONCE_FLAG_INIT;
static mtx_t mutex;
static cnd_t condition;
static tss_t key;
static int ready;
static int protected_count;
static int initialized;
static int message;
static _Thread_local int local_count;

static void initialize(void)
{
    initialized = 31;
}

static void cleanup(void *value)
{
    if (value)
        atomic_fetch_add_explicit(&destructors, 1, memory_order_relaxed);
}

static int worker(void *arg)
{
    (void)arg;
    if (++local_count != 1) return 1;
    if (!thrd_equal(thrd_current(), thrd_current()) || tss_get(key) != 0 ||
        tss_set(key, &local_count) != thrd_success || tss_get(key) != &local_count) return 3;
    call_once(&once, initialize);
    if (initialized != 31) return 2;
    for (int i = 0; i < ITERATIONS; i++) {
        atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed);
        update_counter++;
        while (atomic_flag_test_and_set_explicit(&flag, memory_order_acquire))
            thrd_yield();
        protected_count++;
        atomic_flag_clear_explicit(&flag, memory_order_release);
    }
    return 0;
}

static int producer(void *arg)
{
    (void)arg;
    for (int i = 1; i <= MESSAGES; i++) {
        while (atomic_load_explicit(&state, memory_order_acquire) != 0)
            thrd_yield();
        message = i;
        atomic_store_explicit(&state, 1, memory_order_release);
    }
    return 0;
}

static int consumer(void *arg)
{
    (void)arg;
    for (int i = 1; i <= MESSAGES; i++) {
        while (atomic_load_explicit(&state, memory_order_acquire) != 1)
            thrd_yield();
        int observed = message;
        atomic_store_explicit(&state, 0, memory_order_release);
        if (observed != i) return 1;
    }
    return 0;
}

static int notify(void *arg)
{
    (void)arg;
    if (mtx_lock(&mutex) != thrd_success) return 1;
    ready = 1;
    if (cnd_signal(&condition) != thrd_success) return 2;
    return mtx_unlock(&mutex) != thrd_success;
}

static int explicit_exit(void *arg)
{
    thrd_t *parent = arg;
    if (thrd_equal(thrd_current(), *parent) || tss_set(key, &local_count) != thrd_success)
        return 1;
    thrd_exit(37);
}

int main(void)
{
    thrd_t workers[WORKERS], sender, receiver;
    if (mtx_init(&mutex, mtx_plain) != thrd_success ||
        tss_create(&key, cleanup) != thrd_success) return 1;
    for (int i = 0; i < WORKERS; i++)
        if (thrd_create(&workers[i], worker, 0) != thrd_success) return 2;
    if (thrd_create(&sender, producer, 0) != thrd_success ||
        thrd_create(&receiver, consumer, 0) != thrd_success) return 3;
    for (int i = 0; i < WORKERS; i++) {
        int result;
        if (thrd_join(workers[i], &result) != thrd_success || result) return 4;
    }
    int sent, received;
    if (thrd_join(sender, &sent) != thrd_success || sent ||
        thrd_join(receiver, &received) != thrd_success || received) return 5;
    if (atomic_load(&counter) != WORKERS * ITERATIONS ||
        atomic_load(&update_counter) != WORKERS * ITERATIONS ||
        protected_count != WORKERS * ITERATIONS || local_count != 0 ||
        tss_get(key) != 0 || atomic_load(&destructors) != WORKERS) return 6;
    thrd_t parent = thrd_current(), exiting;
    int exit_value;
    if (thrd_create(&exiting, explicit_exit, &parent) != thrd_success ||
        thrd_join(exiting, &exit_value) != thrd_success || exit_value != 37 ||
        atomic_load(&destructors) != WORKERS + 1) return 12;
    tss_delete(key);
    if (cnd_init(&condition) != thrd_success || mtx_lock(&mutex) != thrd_success) return 7;
    thrd_t notifier;
    if (thrd_create(&notifier, notify, 0) != thrd_success) return 8;
    while (!ready)
        if (cnd_wait(&condition, &mutex) != thrd_success) return 9;
    if (mtx_unlock(&mutex) != thrd_success) return 10;
    int notified;
    if (thrd_join(notifier, &notified) != thrd_success || notified) return 11;
    cnd_destroy(&condition);
    mtx_destroy(&mutex);
    mtx_t recursive;
    if (mtx_init(&recursive, mtx_recursive) != thrd_success ||
        mtx_lock(&recursive) != thrd_success || mtx_trylock(&recursive) != thrd_success ||
        mtx_unlock(&recursive) != thrd_success || mtx_unlock(&recursive) != thrd_success) return 13;
    mtx_destroy(&recursive);
    return 0;
}
