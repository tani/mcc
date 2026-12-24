#include <fenv.h>
#include <stdalign.h>
#include <stdatomic.h>
#include <stdio.h>

/* These glibc functions configure an environment feature that C11 does not
   require every implementation to provide. */
int feenableexcept(int);
int fedisableexcept(int);
int fegetexcept(void);
void __mcc_fenv_hold(void *);
void __mcc_fenv_finish(void *, int);
#ifdef __x86_64__
unsigned long __mcc_get_fpcr(void);
#endif

static int matches_mask(int enabled, int held)
{
    if ((fegetexcept() & enabled) != (held ? 0 : enabled)) return 0;
#ifdef __x86_64__
    unsigned long mask = (unsigned long)enabled << 7;
    if ((__mcc_get_fpcr() & mask) != (held ? mask : 0)) return 0;
#endif
    return 1;
}

int main(void)
{
    fenv_t original;
    if (fegetenv(&original)) return 1;
    if (fedisableexcept(FE_ALL_EXCEPT) < 0 || feclearexcept(FE_ALL_EXCEPT)) return 2;
    const int enabled = FE_INVALID | FE_DIVBYZERO;
    if (feenableexcept(enabled) < 0 || (fegetexcept() & enabled) != enabled) {
        fesetenv(&original);
        puts("floating-point exception masks unavailable");
        return 77;
    }
    alignas(8) unsigned char saved[32];
    int failed = 0;
    __mcc_fenv_hold(saved);
    if (!matches_mask(enabled, 1)) failed = 3;
    if (feraiseexcept(FE_DIVBYZERO)) failed = 4;
    __mcc_fenv_finish(saved, 0);
    if (!matches_mask(enabled, 0) || fetestexcept(FE_DIVBYZERO)) failed = 5;
    __mcc_fenv_hold(saved);
    if (!matches_mask(enabled, 1)) failed = 6;
    if (feraiseexcept(FE_INEXACT)) failed = 7;
    __mcc_fenv_finish(saved, 1);
    if (!matches_mask(enabled, 0) || !(fetestexcept(FE_INEXACT) & FE_INEXACT))
        failed = 8;
    volatile _Atomic(double) value = ATOMIC_VAR_INIT(4.0);
    volatile double divisor = 2.0;
    if ((value /= divisor) != 2.0 || !matches_mask(enabled, 0)) failed = 9;
    if (fedisableexcept(FE_ALL_EXCEPT) < 0 || fesetenv(&original)) return 10;
    return failed;
}
