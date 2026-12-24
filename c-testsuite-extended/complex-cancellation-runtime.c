#include <complex.h>
#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC CX_LIMITED_RANGE OFF

static double complex static_real =
    CMPLX(0x1.0000000000001p0, 1.0) * CMPLX(0x1.ffffffffffffep-1, 1.0);
static double complex static_imag =
    CMPLX(0x1.0000000000001p0, 1.0) * CMPLX(1.0, -0x1.ffffffffffffep-1);
static double complex static_nested =
    (CMPLX(0x1.0000000000001p0, 1.0) * CMPLX(0x1.ffffffffffffep-1, 1.0)) * CMPLX(1.0, 0.0);
static long double complex static_long =
    CMPLXL(1.0L + LDBL_EPSILON, 1.0L) * CMPLXL(1.0L - LDBL_EPSILON, 1.0L);

/* All these exact results are representable despite extreme intermediates. */
static float complex static_high_f = CMPLXF(FLT_MAX, FLT_MAX) * CMPLXF(0.5f, -0.5f);
static double complex static_high_d = CMPLX(DBL_MAX, DBL_MAX) * CMPLX(0.5, -0.5);
static long double complex static_high_l = CMPLXL(LDBL_MAX, LDBL_MAX) * CMPLXL(0.5L, -0.5L);
static float complex static_low_f = CMPLXF(FLT_TRUE_MIN, FLT_TRUE_MIN) / CMPLXF(FLT_TRUE_MIN, FLT_TRUE_MIN);
static double complex static_low_d = CMPLX(DBL_TRUE_MIN, DBL_TRUE_MIN) / CMPLX(DBL_TRUE_MIN, DBL_TRUE_MIN);
static long double complex static_low_l = CMPLXL(LDBL_TRUE_MIN, LDBL_TRUE_MIN) / CMPLXL(LDBL_TRUE_MIN, LDBL_TRUE_MIN);

/* (1 + d) * (1 - d) - 1 is exactly -d*d. Scaling both operands
   keeps every expected result exactly representable. */
static int check_double(void)
{
    for (int exponent = -100; exponent <= 100; exponent += 100)
        for (int bit = 1; bit < DBL_MANT_DIG; bit++) {
            double delta = scalbn(1.0, -bit);
            volatile double one = scalbn(1.0, exponent);
            volatile double plus = scalbn(1.0 + delta, exponent);
            volatile double minus = scalbn(1.0 - delta, exponent);
            double tiny = scalbn(1.0, 2 * (exponent - bit));
            double large = scalbn(1.0, 2 * exponent + 1);
            double complex left = CMPLX(plus, one);
            double complex result = left * CMPLX(minus, one);
            if (creal(result) != -tiny || cimag(result) != large) return 1;
            result = left * CMPLX(one, -minus);
            if (creal(result) != large || cimag(result) != tiny) return 2;
        }
    return 0;
}

static int check_float(void)
{
    for (int exponent = -10; exponent <= 10; exponent += 10)
        for (int bit = 1; bit < FLT_MANT_DIG; bit++) {
            float delta = scalbnf(1.0f, -bit);
            volatile float one = scalbnf(1.0f, exponent);
            volatile float plus = scalbnf(1.0f + delta, exponent);
            volatile float minus = scalbnf(1.0f - delta, exponent);
            float tiny = scalbnf(1.0f, 2 * (exponent - bit));
            float large = scalbnf(1.0f, 2 * exponent + 1);
            float complex left = CMPLXF(plus, one);
            float complex result = left * CMPLXF(minus, one);
            if (crealf(result) != -tiny || cimagf(result) != large) return 1;
            result = left * CMPLXF(one, -minus);
            if (crealf(result) != large || cimagf(result) != tiny) return 2;
        }
    return 0;
}

static int check_zero_sign(void)
{
    volatile long double one = 1.0L;
    volatile long double zero = one - one;
    long double complex value = CMPLXL(one, one) * CMPLXL(one, one);
    return creall(value) != 0 || !!signbit(creall(value)) != !!signbit(zero);
}

static int check_subnormal_cancellation(void)
{
    volatile long double tiny = LDBL_TRUE_MIN, one = 1.0L;
    long double complex value = CMPLXL(3 * tiny, 2 * tiny) * CMPLXL(one, one);
    return creall(value) != tiny || cimagl(value) != 5 * tiny;
}

static int check_long_cancellation(void)
{
    volatile long double delta = LDBL_EPSILON, one = 1.0L;
    volatile long double plus = one + delta, minus = one - delta;
    long double expected = -(delta * delta);
    if (feclearexcept(FE_ALL_EXCEPT)) return 1;
    long double complex value = CMPLXL(plus, one) * CMPLXL(minus, one);
    int raised = fetestexcept(FE_ALL_EXCEPT);
    return creall(value) != expected || cimagl(value) != 2.0L || raised;
}

int main(void)
{
    if (creal(static_real) != -0x1p-104 || cimag(static_real) != 2.0 ||
        creal(static_imag) != 2.0 || cimag(static_imag) != 0x1p-104 ||
        creal(static_nested) != -0x1p-104 || cimag(static_nested) != 2.0 ||
        creall(static_long) != -(LDBL_EPSILON * LDBL_EPSILON) || cimagl(static_long) != 2.0L) return 2;
    if (crealf(static_high_f) != FLT_MAX || cimagf(static_high_f) != 0 ||
        creal(static_high_d) != DBL_MAX || cimag(static_high_d) != 0 ||
        creall(static_high_l) != LDBL_MAX || cimagl(static_high_l) != 0 ||
        crealf(static_low_f) != 1 || cimagf(static_low_f) != 0 ||
        creal(static_low_d) != 1 || cimag(static_low_d) != 0 ||
        creall(static_low_l) != 1 || cimagl(static_low_l) != 0) return 3;
    fenv_t original;
    if (fegetenv(&original)) return 1;
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    int failed = 0;
    for (unsigned i = 0; i < sizeof modes / sizeof *modes; i++)
        if (fesetround(modes[i]) || check_float() || check_double() ||
            check_zero_sign() || check_subnormal_cancellation() || check_long_cancellation()) {
            failed = 1;
            break;
        }
    return fesetenv(&original) || failed;
}
