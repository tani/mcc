#include <complex.h>
#include <stdatomic.h>
#include <threads.h>

enum { workers = 4, iterations = 1000 };
static volatile _Atomic(float) single;
static volatile _Atomic(double) standard;
static volatile _Atomic(long double) extended;
static volatile _Atomic(double complex) complex_value;
static _Thread_local int target_calls, operand_calls;

static volatile _Atomic(double complex) *target(void)
{
    ++target_calls;
    return &complex_value;
}

static double complex increment(void)
{
    ++operand_calls;
    return CMPLX(1, -1);
}

static int work(void *unused)
{
    (void)unused;
    for (int i = 0; i < iterations; ++i) {
        single += 1.0f;
        standard -= 1.0;
        extended += 1.0L;
        *target() += increment();
    }
    return target_calls != iterations || operand_calls != iterations;
}

int main(void)
{
    thrd_t threads[workers];
    for (int i = 0; i < workers; ++i)
        if (thrd_create(&threads[i], work, 0) != thrd_success) return 1;
    for (int i = 0; i < workers; ++i) {
        int result;
        if (thrd_join(threads[i], &result) != thrd_success || result) return 2;
    }
    double complex result = atomic_load(&complex_value);
    return creal(result) != workers * iterations || cimag(result) != -workers * iterations ||
           atomic_load(&single) != workers * iterations ||
           atomic_load(&standard) != -workers * iterations ||
           atomic_load(&extended) != workers * iterations;
}
