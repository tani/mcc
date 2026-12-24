#include <complex.h>
#include <fenv.h>
#include <math.h>
#include <stdatomic.h>

#pragma STDC FENV_ACCESS ON

/* Compound assignment evaluates the floating operation before converting its
   result to _Bool. In particular, 0 * infinity and 0 / 0 are NaNs, which
   convert to true, while retaining the corresponding floating exceptions. */
#define CHECK(variable, infinity, zero) do { \
    int evaluations = 0; \
    (variable) = 0; \
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INEXACT)) return 1; \
    _Bool result = (*(++evaluations, &(variable)) *= (infinity)); \
    int flags = fetestexcept(FE_ALL_EXCEPT); \
    if (!result || !(variable) || evaluations != 1 || \
        (flags & (FE_INVALID | FE_INEXACT)) != (FE_INVALID | FE_INEXACT)) return 2; \
    evaluations = 0; \
    (variable) = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    result = (*(++evaluations, &(variable)) /= (zero)); \
    flags = fetestexcept(FE_ALL_EXCEPT); \
    if (!result || !(variable) || evaluations != 1 || !(flags & FE_INVALID)) return 4; \
    evaluations = 0; \
    (variable) = 1; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
    result = (*(++evaluations, &(variable)) /= (zero)); \
    flags = fetestexcept(FE_ALL_EXCEPT); \
    if (!result || !(variable) || evaluations != 1 || \
        !(flags & FE_DIVBYZERO) || (flags & FE_INVALID)) return 6; \
    evaluations = 0; \
    (variable) = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 7; \
    if ((0 && (*(++evaluations, &(variable)) *= (infinity))) || \
        !(1 || (*(++evaluations, &(variable)) /= (zero))) || evaluations || \
        (variable) || fetestexcept(FE_ALL_EXCEPT)) return 8; \
} while (0)

#define DEFINE_CHECK(name, type) \
static int name(void) \
{ \
    volatile type infinity = (type)INFINITY, zero = (type)0; \
    volatile _Bool ordinary = 0; \
    volatile _Atomic(_Bool) atomic = 0; \
    CHECK(ordinary, infinity, zero); \
    CHECK(atomic, infinity, zero); \
    return 0; \
}

DEFINE_CHECK(check_float, float)
DEFINE_CHECK(check_double, double)
DEFINE_CHECK(check_long_double, long double)

static int nan_truth(void)
{
    volatile float f = NAN;
    volatile double d = NAN;
    volatile long double l = NAN;
    volatile float complex fc = CMPLXF(NAN, 0);
    volatile double complex dc = CMPLX(0, NAN);
    volatile long double complex lc = CMPLXL(NAN, NAN);
    if (!(_Bool)f || !(_Bool)d || !(_Bool)l || !(_Bool)fc || !(_Bool)dc || !(_Bool)lc)
        return 1;
    int calls = 0;
    if (!(f && ++calls) || !(d && ++calls) || !(l && ++calls) ||
        !(fc && ++calls) || !(dc && ++calls) || !(lc && ++calls) || calls != 6) return 2;
    if (!(f || ++calls) || !(dc || ++calls) || calls != 6) return 3;
    return 0;
}

int main(void)
{
    fenv_t original;
    if (fegetenv(&original)) return 1;
    const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    for (unsigned i = 0; i < sizeof modes / sizeof *modes; ++i) {
        if (fesetround(modes[i])) return 2;
        if (check_float() || check_double() || check_long_double() || nan_truth()) return 3;
    }
    return fesetenv(&original) != 0;
}
