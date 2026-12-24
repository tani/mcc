#include <complex.h>
#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC CX_LIMITED_RANGE OFF

/* The exact real component is half the least positive subnormal. */
#define DEFINE_CHECK(name, type, make, real, imag, tiny) \
static int check_##name(int mode, int negative, int divide) { \
    volatile type x = negative ? -(tiny) : (tiny); \
    volatile type factor = divide ? 2 : 0.5; \
    volatile type complex a = make(x, 0), b = make(factor, 0); \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    type complex result = divide ? a / b : a * b; \
    int flags = fetestexcept(FE_ALL_EXCEPT); \
    type expected = negative ? (mode == FE_DOWNWARD ? -(tiny) : -0.0) : \
                                  (mode == FE_UPWARD ? (tiny) : 0.0); \
    if (real(result) != expected || !!signbit(real(result)) != !!negative || \
        imag(result) != 0) return 2; \
    if ((flags & (FE_UNDERFLOW | FE_INEXACT)) != (FE_UNDERFLOW | FE_INEXACT) || \
        (flags & (FE_OVERFLOW | FE_INVALID | FE_DIVBYZERO))) return 3; \
    return 0; \
}

DEFINE_CHECK(f, float, CMPLXF, crealf, cimagf, FLT_TRUE_MIN)
DEFINE_CHECK(d, double, CMPLX, creal, cimag, DBL_TRUE_MIN)
DEFINE_CHECK(l, long double, CMPLXL, creall, cimagl, LDBL_TRUE_MIN)

int main(void)
{
    const int modes[] = { FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO };
    fenv_t original;
    if (fegetenv(&original)) return 1;
    int failed = 0;
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
        if (fesetround(modes[i])) return 2;
        for (int negative = 0; negative < 2; ++negative)
            for (int divide = 0; divide < 2; ++divide)
                if (check_f(modes[i], negative, divide) ||
                    check_d(modes[i], negative, divide) ||
                    check_l(modes[i], negative, divide)) failed = 1;
    }
    return fesetenv(&original) || failed;
}
