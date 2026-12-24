#include <execinfo.h>
#include <fenv.h>
#include <pthread.h>
#include <setjmp.h>
#include <string.h>
#include <unistd.h>

struct ForcedException {
    unsigned long long exception_class;
    void *cleanup;
    void *private_1;
    void *private_2;
};

typedef int (*ForcedStop)(int, int, unsigned long long, void *, void *, void *);
extern int _Unwind_ForcedUnwind(void *, ForcedStop, void *);

static int quad(void)
{
    volatile _Float128 one = 1.0F128, half_ulp = 0x1p-113F128, three = 3.0F128;
    const _Float128 next = 0x1.0000000000000000000000000001p0F128;
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT))
        return 1;
    _Float128 sum = one + half_ulp;
    if (memcmp(&sum, &next, sizeof sum) || !fetestexcept(FE_INEXACT))
        return 2;
    if (fesetround(FE_TONEAREST))
        return 3;
    _Float128 result = (three * three - one) / (one + one);
    const _Float128 four = 4.0F128;
    return memcmp(&result, &four, sizeof result) || result < three || result == three ? 4 : 0;
}

static int ready[2];
static int cleaned;
static int register_cleaned;
static jmp_buf forced_escape;
static int forced_cleaned;

static void record_forced_cleanup(int *value)
{
    forced_cleaned = *value;
}

static int forced_stop(int version, int actions, unsigned long long exception_class,
                       void *exception, void *context, void *argument)
{
    (void)version; (void)actions; (void)exception_class;
    (void)exception; (void)context; (void)argument;
    if (forced_cleaned)
        longjmp(forced_escape, 1);
    return 0;
}

static void forced_probe(int seed)
{
    int first = seed + 1;
    int second = seed + 2;
    __attribute__((cleanup(record_forced_cleanup))) int token = first + second;
    struct ForcedException exception = {0};
    _Unwind_ForcedUnwind(&exception, forced_stop, 0);
    if (token != first + second)
        forced_cleaned = -1;
}

static void cleanup(void *argument)
{
    ++*(int *)argument;
}

static void record_register_cleanup(int *value)
{
    register_cleaned += *value;
}

static void *exit_worker(void *argument)
{
    int seed = *(int *)argument;
    int first = seed + 1;
    int second = seed + 2;
    __attribute__((cleanup(record_register_cleanup))) int token = first + second;
    pthread_exit((void *)(long)(first + second + token));
    return (void *)(long)(first + second + token);
}

static void *worker(void *unused)
{
    (void)unused;
    pthread_cleanup_push(cleanup, &cleaned);
    if (write(ready[1], "1", 1) == 1)
        for (;;)
            pause();
    pthread_cleanup_pop(0);
    return NULL;
}

int main(int argc, char **argv)
{
    (void)argv;
    int status = quad();
    if (status)
        return status;
    void *frames[8];
    if (backtrace(frames, sizeof frames / sizeof frames[0]) < 2)
        return 5;
    pthread_t thread;
    void *result;
    char start;
    if (pipe(ready) || pthread_create(&thread, NULL, worker, NULL) || read(ready[0], &start, 1) != 1 ||
        pthread_cancel(thread) || pthread_join(thread, &result))
        return 6;
    if (result != PTHREAD_CANCELED || cleaned != 1)
        return 7;
    int seed = 3;
    if (pthread_create(&thread, NULL, exit_worker, &seed) || pthread_join(thread, &result))
        return 8;
    if (result != (void *)(long)18 || register_cleaned != 9)
        return 9;
    int forced_seed = argc + 3;
    if (setjmp(forced_escape) == 0)
        forced_probe(forced_seed);
    return forced_cleaned != 2 * forced_seed + 3 ? 10 : 0;
}
