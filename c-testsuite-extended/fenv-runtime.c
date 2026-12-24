#include <fenv.h>
#include <float.h>

#pragma STDC FENV_ACCESS ON

#define CHECK_ROUNDING(type, epsilon) do { \
    volatile type one = 1; \
    volatile type half_ulp = (epsilon) / 2; \
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT)) return 1; \
    type up = one + half_ulp; \
    if (up != 1 + (epsilon) || !fetestexcept(FE_INEXACT)) return 2; \
    if (fesetround(FE_DOWNWARD) || feclearexcept(FE_ALL_EXCEPT)) return 3; \
    type down = one + half_ulp; \
    if (down != 1 || !fetestexcept(FE_INEXACT)) return 4; \
} while (0)

static int check_conversions(int mode, float positive, float negative)
{
    volatile int input = 16777217;
    volatile double real = 16777217.0;
    if (fesetround(mode) || feclearexcept(FE_ALL_EXCEPT)) return 1;
    float a = input;
    float b = -input;
    if (a != positive || b != negative || !fetestexcept(FE_INEXACT)) return 2;
    if (feclearexcept(FE_ALL_EXCEPT)) return 3;
    a = real;
    b = -real;
    if (a != positive || b != negative || !fetestexcept(FE_INEXACT)) return 4;
    volatile double fraction = -2.75;
    if ((int)fraction != -2) return 5;
    return 0;
}

int main(void)
{
    int old = fegetround();
    if (old < 0) return 10;
    CHECK_ROUNDING(float, FLT_EPSILON);
    CHECK_ROUNDING(double, DBL_EPSILON);
    CHECK_ROUNDING(long double, LDBL_EPSILON);
    if (check_conversions(FE_TONEAREST, 16777216.0f, -16777216.0f)) return 14;
    if (check_conversions(FE_UPWARD, 16777218.0f, -16777216.0f)) return 15;
    if (check_conversions(FE_DOWNWARD, 16777216.0f, -16777218.0f)) return 16;
    if (check_conversions(FE_TOWARDZERO, 16777216.0f, -16777216.0f)) return 17;
    if (fesetround(FE_TONEAREST) || feclearexcept(FE_ALL_EXCEPT)) return 11;
    volatile double x = 1.0, zero = 0.0;
    volatile double quotient = x / zero;
    (void)quotient;
    if (!fetestexcept(FE_DIVBYZERO)) return 12;
    if (feclearexcept(FE_ALL_EXCEPT) || fetestexcept(FE_ALL_EXCEPT)) return 13;
    return fesetround(old) != 0;
}
