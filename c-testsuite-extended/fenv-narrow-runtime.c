#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

/* The supported targets have enough long-double precision for these midpoints. */
#define CHECK(type, midpoint, delta, epsilon, half_min, true_min) do { \
    volatile long double middle = (midpoint), offset = (delta), tiny = (half_min); \
    volatile type result; \
    if (fesetround(FE_TONEAREST)) return 1; \
    volatile long double source[] = {middle - offset, middle, middle + offset}; \
    for (int i = 0; i < 4; ++i) { \
        if (fesetround(modes[i])) return 2; \
        for (int j = 0; j < 3; ++j) { \
            if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
            result = source[j]; \
            int flags = fetestexcept(FE_ALL_EXCEPT); \
            int upper = i == 1 || (i == 0 && j == 2); \
            if (result != (upper ? (type)1 + (epsilon) : (type)1) || !(flags & FE_INEXACT)) return 4; \
            if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
            result = -source[j]; \
            flags = fetestexcept(FE_ALL_EXCEPT); \
            upper = i == 2 || (i == 0 && j == 2); \
            if (result != (upper ? -(type)1 - (epsilon) : -(type)1) || !(flags & FE_INEXACT)) return 6; \
        } \
        if (feclearexcept(FE_ALL_EXCEPT)) return 7; \
        result = tiny; \
        int flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (i == 1 ? (true_min) : (type)0) || signbit(result) || \
            (flags & (FE_UNDERFLOW | FE_INEXACT)) != (FE_UNDERFLOW | FE_INEXACT)) return 8; \
        if (feclearexcept(FE_ALL_EXCEPT)) return 9; \
        result = -tiny; \
        flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (i == 2 ? -(true_min) : -(type)0) || !signbit(result) || \
            (flags & (FE_UNDERFLOW | FE_INEXACT)) != (FE_UNDERFLOW | FE_INEXACT)) return 10; \
    } \
} while (0)

int main(void)
{
    int original = fegetround();
    if (original < 0) return 11;
    int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    CHECK(float, 0x1.000001p0L, 0x1p-34L, FLT_EPSILON, 0x1p-150L, FLT_TRUE_MIN);
    CHECK(double, 0x1.00000000000008p0L, 0x1p-63L, DBL_EPSILON, 0x1p-1075L, DBL_TRUE_MIN);
    return fesetround(original) != 0;
}
