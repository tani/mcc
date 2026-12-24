#include <fenv.h>
#include <float.h>

#pragma STDC FENV_ACCESS ON

#if defined(__aarch64__)
#define BOUNDARY_FLAGS (FE_INEXACT | FE_UNDERFLOW)
#else
#define BOUNDARY_FLAGS FE_INEXACT
#endif

/* Test values immediately around the midpoint between the largest subnormal
   and the smallest normal value. All inputs are exact in long double. */
#define CHECK(type, midpoint, delta, minimum, largest) do { \
    if (fesetround(FE_TONEAREST)) return 1; \
    volatile long double middle = (midpoint), offset = (delta); \
    volatile long double samples[] = {middle - offset, middle, middle + offset}; \
    for (int i = 0; i < 4; ++i) { \
        if (fesetround(modes[i])) return 2; \
        for (int j = 0; j < 3; ++j) { \
            if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
            volatile type result = samples[j]; \
            int flags = fetestexcept(FE_INEXACT | FE_UNDERFLOW); \
            int upper = i == 1 || (i == 0 && j != 0); \
            if (result != (upper ? (minimum) : (largest)) || \
                (flags & BOUNDARY_FLAGS) != BOUNDARY_FLAGS) return 4; \
            if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
            result = -samples[j]; \
            flags = fetestexcept(FE_INEXACT | FE_UNDERFLOW); \
            upper = i == 2 || (i == 0 && j != 0); \
            if (result != (upper ? -(minimum) : -(largest)) || \
                (flags & BOUNDARY_FLAGS) != BOUNDARY_FLAGS) return 6; \
        } \
    } \
} while (0)

int main(void)
{
    int original = fegetround();
    if (original < 0) return 7;
    int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    CHECK(float, (long double)FLT_MIN - 0x1p-150L, 0x1p-160L,
          FLT_MIN, 0x1.fffffcp-127F);
    CHECK(double, (long double)DBL_MIN - 0x1p-1075L, 0x1p-1085L,
          DBL_MIN, 0x1.ffffffffffffep-1023);
    return fesetround(original) != 0;
}
