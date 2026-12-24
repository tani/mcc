#include <fenv.h>
#include <float.h>

_Pragma("STDC FENV_ACCESS ON")
_Pragma("STDC FP_CONTRACT OFF")

#define CHECK_TYPE(type, epsilon, expected) do { \
    volatile type one = 1, half = (epsilon) / 2; \
    type value = one; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    value += half; \
    if (value != (expected) || !fetestexcept(FE_INEXACT)) return 2; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    value = (one + half, one + half); \
    if (value != (expected) || !fetestexcept(FE_INEXACT)) return 4; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
    value = one ? one + half : one - half; \
    if (value != (expected) || !fetestexcept(FE_INEXACT)) return 6; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 7; \
    (void)(0 && (one / (type)0)); \
    (void)(1 || (one / (type)0)); \
    if (fetestexcept(FE_ALL_EXCEPT)) return 8; \
} while (0)

static int check(int mode)
{
    if (fesetround(mode)) return 10;
    {
        _Pragma("STDC FENV_ACCESS ON")
        _Pragma("STDC FP_CONTRACT OFF")
        CHECK_TYPE(float, FLT_EPSILON, mode == FE_UPWARD ? 1.0f + FLT_EPSILON : 1.0f);
        CHECK_TYPE(double, DBL_EPSILON, mode == FE_UPWARD ? 1.0 + DBL_EPSILON : 1.0);
        CHECK_TYPE(long double, LDBL_EPSILON, mode == FE_UPWARD ? 1.0L + LDBL_EPSILON : 1.0L);
        if (fesetround(FE_TONEAREST)) return 12;
        {
            _Pragma("STDC FENV_ACCESS OFF")
            volatile double x = 2.0, y = 4.0;
            if (x * y != 8.0) return 11;
        }
        if (fesetround(mode)) return 13;
        {
            _Pragma("STDC FENV_ACCESS ON")
            CHECK_TYPE(double, DBL_EPSILON, mode == FE_UPWARD ? 1.0 + DBL_EPSILON : 1.0);
        }
    }
    return 0;
}

int main(void)
{
    int original = fegetround();
    if (original < 0) return 20;
    int up = check(FE_UPWARD);
    int down = check(FE_DOWNWARD);
    if (fesetround(original)) return 21;
    return up ? up : down;
}
