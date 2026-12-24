#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

/* These targets use gradual underflow and IEC 60559 exception flags. */
#define CHECK(type, epsilon, minimum, true_minimum, maximum) do { \
    volatile type one = 1, half = (epsilon) / 2, zero = 0, two = 2; \
    volatile type tiny = (minimum), subnormal = (true_minimum), large = (maximum); \
    volatile type result; \
    int flags; \
    for (int i = 0; i < 4; ++i) { \
        if (fesetround(modes[i]) || feclearexcept(FE_ALL_EXCEPT)) return 1; \
        result = one + half; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (i == 1 ? one + (epsilon) : one) || !(flags & FE_INEXACT)) return 2; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
        result = -one - half; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (i == 2 ? -one - (epsilon) : -one) || !(flags & FE_INEXACT)) return 4; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
        result = tiny / two; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result * two != tiny || (flags & (FE_UNDERFLOW | FE_INEXACT))) return 6; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 7; \
        result = -subnormal / two; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (i == 2 ? -subnormal : -zero) || !signbit(result) || \
            (flags & (FE_UNDERFLOW | FE_INEXACT)) != (FE_UNDERFLOW | FE_INEXACT)) return 8; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 9; \
        result = -large * two; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if ((i == 0 || i == 2 ? !isinf(result) : result != -large) || !signbit(result) || \
            (flags & (FE_OVERFLOW | FE_INEXACT)) != (FE_OVERFLOW | FE_INEXACT)) return 10; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 11; \
        result = one / zero; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (!isinf(result) || !(flags & FE_DIVBYZERO)) return 12; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 13; \
        result = zero / zero; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (!isnan(result) || !(flags & FE_INVALID)) return 14; \
    } \
} while (0)

int main(void)
{
    int original = fegetround();
    if (original < 0) return 15;
    int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    CHECK(float, FLT_EPSILON, FLT_MIN, FLT_TRUE_MIN, FLT_MAX);
    CHECK(double, DBL_EPSILON, DBL_MIN, DBL_TRUE_MIN, DBL_MAX);
    CHECK(long double, LDBL_EPSILON, LDBL_MIN, LDBL_TRUE_MIN, LDBL_MAX);
    return fesetround(original) != 0;
}
