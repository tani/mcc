#include <fenv.h>
#include <float.h>
#include <complex.h>
#include <stdatomic.h>

#pragma STDC FENV_ACCESS ON

/* Half an ulp at one distinguishes the directed rounding modes. */
#define CHECK(type, epsilon) do { \
    volatile _Atomic(type) value = ATOMIC_VAR_INIT((type)1); \
    volatile type half = (epsilon) / 2; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    type result = (value += half); \
    type expected = mode == FE_UPWARD ? (type)1 + (epsilon) : (type)1; \
    if (result != expected || atomic_load(&value) != expected || \
        !(fetestexcept(FE_INEXACT) & FE_INEXACT)) return 2; \
    atomic_store(&value, (type)-1); \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    result = (value -= half); \
    expected = mode == FE_DOWNWARD ? -(type)1 - (epsilon) : -(type)1; \
    if (result != expected || atomic_load(&value) != expected || \
        !(fetestexcept(FE_INEXACT) & FE_INEXACT)) return 4; \
    atomic_store(&value, (type)1); \
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INVALID)) return 5; \
    result = (value += half); \
    expected = mode == FE_UPWARD ? (type)1 + (epsilon) : (type)1; \
    if (result != expected || atomic_load(&value) != expected || fegetround() != mode || \
        (fetestexcept(FE_INVALID | FE_INEXACT) & (FE_INVALID | FE_INEXACT)) != \
        (FE_INVALID | FE_INEXACT)) return 6; \
} while (0)

#define CHECK_COMPLEX(type, make, real, imag, epsilon) do { \
    volatile _Atomic(type _Complex) value = ATOMIC_VAR_INIT(make((type)1, (type)-1)); \
    volatile type half = (epsilon) / 2; \
    type _Complex operand = make(half, -half); \
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_DIVBYZERO)) return 1; \
    type _Complex result = (value += operand); \
    type positive = mode == FE_UPWARD ? (type)1 + (epsilon) : (type)1; \
    type negative = mode == FE_DOWNWARD ? -(type)1 - (epsilon) : -(type)1; \
    if (real(result) != positive || imag(result) != negative || \
        real(atomic_load(&value)) != positive || imag(atomic_load(&value)) != negative || \
        fegetround() != mode || \
        (fetestexcept(FE_DIVBYZERO | FE_INEXACT) & (FE_DIVBYZERO | FE_INEXACT)) != \
        (FE_DIVBYZERO | FE_INEXACT)) return 2; \
} while (0)

static int check_mode(int mode)
{
    if (fesetround(mode)) return 1;
    CHECK(float, FLT_EPSILON);
    CHECK(double, DBL_EPSILON);
    CHECK(long double, LDBL_EPSILON);
    CHECK_COMPLEX(float, CMPLXF, crealf, cimagf, FLT_EPSILON);
    CHECK_COMPLEX(double, CMPLX, creal, cimag, DBL_EPSILON);
    CHECK_COMPLEX(long double, CMPLXL, creall, cimagl, LDBL_EPSILON);

    /* Integer compound assignment can still perform floating-point work. */
    volatile _Atomic(int) integer = ATOMIC_VAR_INIT(1);
    volatile double fraction = 0.5, one = 1.0;
    if (feclearexcept(FE_ALL_EXCEPT)) return 2;
    volatile int expected = (int)(one + fraction);
    int flags = fetestexcept(FE_ALL_EXCEPT);
    if (feclearexcept(FE_ALL_EXCEPT)) return 3;
    int result = (integer += fraction);
    if (result != expected || atomic_load(&integer) != expected ||
        fetestexcept(FE_ALL_EXCEPT) != flags || fegetround() != mode) return 4;
    return 0;
}

int main(void)
{
    fenv_t saved;
    if (fegetenv(&saved)) return 1;
    int failed = check_mode(FE_TONEAREST) || check_mode(FE_UPWARD) ||
                 check_mode(FE_DOWNWARD) || check_mode(FE_TOWARDZERO);
    if (fesetenv(&saved)) return 2;
    return failed ? 3 : 0;
}
