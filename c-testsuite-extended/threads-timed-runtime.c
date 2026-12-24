#include <threads.h>
#include <time.h>

static mtx_t mutex;
static cnd_t condition;
static int ready;

static int deadline(struct timespec *time, int seconds)
{
    if (timespec_get(time, TIME_UTC) != TIME_UTC) return 0;
    time->tv_sec += seconds;
    return 1;
}

static int check_locked_mutex(void *unused)
{
    (void)unused;
    struct timespec past;
    if (!deadline(&past, -1)) return 1;
    if (mtx_trylock(&mutex) != thrd_busy) return 2;
    if (mtx_timedlock(&mutex, &past) != thrd_timedout) return 3;
    return 0;
}

static int signal_ready(void *unused)
{
    (void)unused;
    if (mtx_lock(&mutex) != thrd_success) return 1;
    ready = 1;
    if (cnd_signal(&condition) != thrd_success) return 2;
    return mtx_unlock(&mutex) != thrd_success;
}

int main(void)
{
    struct timespec future, past;
    thrd_t thread;
    int result;
    if (mtx_init(&mutex, mtx_timed) != thrd_success ||
        cnd_init(&condition) != thrd_success) return 1;
    if (!deadline(&future, 10) || mtx_timedlock(&mutex, &future) != thrd_success) return 2;
    if (thrd_create(&thread, check_locked_mutex, 0) != thrd_success ||
        thrd_join(thread, &result) != thrd_success || result) return 3;

    if (!deadline(&past, -1)) return 4;
    /* A condition wait may wake spuriously, so retry until the deadline wins. */
    int status = thrd_success;
    for (int i = 0; i < 1000 && status == thrd_success; i++)
        status = cnd_timedwait(&condition, &mutex, &past);
    if (status != thrd_timedout) return 5;
    if (!deadline(&future, 10) || thrd_create(&thread, signal_ready, 0) != thrd_success) return 6;
    while (!ready) {
        if (cnd_timedwait(&condition, &mutex, &future) != thrd_success) return 7;
    }
    if (mtx_unlock(&mutex) != thrd_success ||
        thrd_join(thread, &result) != thrd_success || result) return 8;
    cnd_destroy(&condition);
    mtx_destroy(&mutex);

    struct timespec duration = {0, 1000000};
    if (thrd_sleep(&duration, 0) != 0) return 9;
    return 0;
}
