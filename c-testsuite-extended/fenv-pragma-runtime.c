#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC FP_CONTRACT OFF

/* Fusing the multiplication and subtraction changes this result. */
static float separate(volatile float *a, volatile float *b)
{
    return *a * *b - 1.0f;
}

static double rounded(void)
{
    volatile double one = 1.0;
    volatile double half_ulp = DBL_EPSILON / 2.0;
    return one + half_ulp;
}

int main(void)
{
    int original = fegetround();
    if (original < 0 || fesetround(FE_TONEAREST)) return 1;
    volatile float a = 0x1.000002p0f, b = 0x1.fffffcp-1f;
    if (separate(&a, &b) != 0.0f) return 2;
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT)) return 3;
    if (rounded() != 1.0 + DBL_EPSILON || !fetestexcept(FE_INEXACT)) return 4;
    {
        #pragma STDC FENV_ACCESS ON
        #pragma STDC FP_CONTRACT OFF
        volatile double one = 1.0, zero = 0.0;
        if (feclearexcept(FE_ALL_EXCEPT)) return 5;
        volatile double result = one / zero;
        (void)result;
        if (!fetestexcept(FE_DIVBYZERO)) return 6;
    }
    if (fesetround(FE_DOWNWARD) || feclearexcept(FE_ALL_EXCEPT)) return 7;
    if (rounded() != 1.0 || !fetestexcept(FE_INEXACT)) return 8;
    return fesetround(original) != 0;
}
