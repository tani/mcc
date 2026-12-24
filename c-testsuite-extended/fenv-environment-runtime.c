#include <fenv.h>
#include <float.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC FP_CONTRACT OFF

/* The callee inherits the caller's rounding mode and exception state. */
#define DEFINE_CALLEE(name, type) \
static type name(volatile type *one, volatile type *half) \
{ \
    return *one + *half; \
}

DEFINE_CALLEE(add_float, float)
DEFINE_CALLEE(add_double, double)
DEFINE_CALLEE(add_long_double, long double)

#define CHECK_CALLEE(type, suffix, epsilon, expected) do { \
    volatile type one = 1, half = (epsilon) / 2; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    if (add_##suffix(&one, &half) != (expected)) return 2; \
    if (!(fetestexcept(FE_INEXACT) & FE_INEXACT)) return 3; \
} while (0)

static int check_mode(int mode)
{
    if (fesetround(mode)) return 10;
    CHECK_CALLEE(float, float, FLT_EPSILON, mode == FE_UPWARD ? 1.0f + FLT_EPSILON : 1.0f);
    CHECK_CALLEE(double, double, DBL_EPSILON, mode == FE_UPWARD ? 1.0 + DBL_EPSILON : 1.0);
    CHECK_CALLEE(long double, long_double, LDBL_EPSILON,
                 mode == FE_UPWARD ? 1.0L + LDBL_EPSILON : 1.0L);
    return 0;
}

int main(void)
{
    fenv_t original, held;
    if (fegetenv(&original)) return 20;
    if (check_mode(FE_UPWARD)) return 21;
    if (check_mode(FE_DOWNWARD)) return 22;
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INVALID)) return 23;
    if (feholdexcept(&held)) return 24;
    if (fetestexcept(FE_ALL_EXCEPT)) return 25;
    if (fegetround() != FE_DOWNWARD) return 26;
    {
        #pragma STDC FENV_ACCESS ON
        if (check_mode(FE_UPWARD)) return 27;
    }
    /* Restoring the saved environment also raises exceptions accrued while held. */
    if (feupdateenv(&held)) return 28;
    if (fegetround() != FE_DOWNWARD) return 29;
    if ((fetestexcept(FE_INVALID | FE_INEXACT) & (FE_INVALID | FE_INEXACT)) !=
        (FE_INVALID | FE_INEXACT)) return 30;
    return fesetenv(&original) != 0;
}
