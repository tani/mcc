#include <stdatomic.h>
#include <threads.h>
#include <fenv.h>
#include <math.h>
#pragma STDC FENV_ACCESS ON

/* A discarded compare-exchange attempt must not leave FE_INVALID or
   FE_DIVBYZERO set. The race is timing dependent, so a successful run alone
   does not establish that the implementation handles every retry. */
static _Atomic(double) shared;
static atomic_int stop;
static int writer(void *ignored) {
    (void)ignored;
    while (!atomic_load(&stop)) { atomic_store(&shared, 0.0); atomic_store(&shared, 1.0); }
    return 0;
}
int main(void) {
    thrd_t thread;
    if (thrd_create(&thread, writer, 0) != thrd_success) return 1;
    int error = 0;
    volatile double zero = 0;
    for (int i = 0; i < 200000; i++) {
        atomic_store(&shared, 1.0);
        feclearexcept(FE_ALL_EXCEPT);
        double result = (shared /= zero);
        int flags = fetestexcept(FE_INVALID | FE_DIVBYZERO);
        if (isinf(result) && (flags & FE_INVALID)) { error = 2; break; }
        if (isnan(result) && (flags & FE_DIVBYZERO)) { error = 3; break; }
    }
    atomic_store(&stop, 1);
    thrd_join(thread, 0);
    return error;
}
