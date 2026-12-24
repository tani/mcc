#include <complex.h>
#include <fenv.h>
#include <float.h>

#pragma STDC FENV_ACCESS ON

static _Bool float_zero = (_Bool)0.0f, float_tiny = (_Bool)FLT_TRUE_MIN;
static _Bool double_zero = (_Bool)-0.0, double_tiny = (_Bool)-DBL_TRUE_MIN;
static _Bool long_zero = (_Bool)-0.0L, long_tiny = (_Bool)LDBL_TRUE_MIN;
static _Bool complex_zero = (_Bool)CMPLX(0.0, -0.0);
static _Bool complex_tiny = (_Bool)CMPLX(0.0, 0x1p-1074);

int main(void)
{
    volatile float f = FLT_TRUE_MIN;
    volatile double d = DBL_TRUE_MIN;
    volatile long double l = LDBL_TRUE_MIN;
    volatile double complex z = CMPLX(0.0, d);
    volatile double zero = -0.0;
    volatile double complex zero_complex = CMPLX(zero, zero);
    if (float_zero || !float_tiny || double_zero || !double_tiny ||
        long_zero || !long_tiny || complex_zero || !complex_tiny)
        return 1;

    int original = fegetround();
    int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    if (original < 0)
        return 2;
    for (unsigned i = 0; i < sizeof modes / sizeof *modes; i++) {
        if (fesetround(modes[i]))
            return 3;
        if (!(_Bool)f || !(_Bool)-f || !(_Bool)d || !(_Bool)-d ||
            !(_Bool)l || !(_Bool)-l || !(_Bool)z || (_Bool)zero ||
            (_Bool)zero_complex)
            return 4;
    }
    return fesetround(original) != 0;
}
