#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

/* The two Linux targets provide gradual underflow and report these exceptions. */
#define CHECK_RANGE(type, minimum, maximum) do { \
    volatile type tiny = (minimum), large = (maximum), two = 2; \
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT)) return 1; \
    volatile type small_up = tiny / two; \
    if (small_up != tiny || !fetestexcept(FE_UNDERFLOW) || !fetestexcept(FE_INEXACT)) return 2; \
    if (fesetround(FE_DOWNWARD) || feclearexcept(FE_ALL_EXCEPT)) return 3; \
    volatile type small_down = tiny / two; \
    if (small_down != 0 || signbit(small_down) || \
        !fetestexcept(FE_UNDERFLOW) || !fetestexcept(FE_INEXACT)) return 4; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
    volatile type large_down = large * two; \
    if (large_down != large || !fetestexcept(FE_OVERFLOW) || !fetestexcept(FE_INEXACT)) return 6; \
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT)) return 7; \
    volatile type large_up = large * two; \
    if (!isinf(large_up) || signbit(large_up) || \
        !fetestexcept(FE_OVERFLOW) || !fetestexcept(FE_INEXACT)) return 8; \
} while (0)

int main(void)
{
    int original = fegetround();
    if (original < 0) return 10;
    CHECK_RANGE(float, FLT_TRUE_MIN, FLT_MAX);
    CHECK_RANGE(double, DBL_TRUE_MIN, DBL_MAX);
    CHECK_RANGE(long double, LDBL_TRUE_MIN, LDBL_MAX);
    return fesetround(original) != 0;
}
