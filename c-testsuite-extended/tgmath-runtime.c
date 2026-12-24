#include <complex.h>
#include <fenv.h>
#include <float.h>
#include <math.h>
#include <tgmath.h>

#pragma STDC FENV_ACCESS ON

#define TYPE(expr, type) _Static_assert(_Generic((expr), type: 1, default: 0), #expr)
#if FLT_EVAL_METHOD == 0
TYPE((float_t)0, float);
TYPE((double_t)0, double);
#elif FLT_EVAL_METHOD == 1
TYPE((float_t)0, double);
TYPE((double_t)0, double);
#elif FLT_EVAL_METHOD == 2
TYPE((float_t)0, long double);
TYPE((double_t)0, long double);
#endif
TYPE(atan2(1.0f, 2.0f), float);
TYPE(atan2(1.0f, 2), double);
TYPE(fmax(1.0f, 2.0L), long double);
TYPE(fma(1.0f, 2.0f, 3.0f), float);
TYPE(fma(1.0f, 2.0, 3.0L), long double);
TYPE(pow(1.0f + 1.0f * I, 2.0f), float _Complex);
TYPE(pow(1.0f + 1.0f * I, 2.0), double _Complex);
TYPE(pow(1.0f + 1.0f * I, 2.0L), long double _Complex);
TYPE(fabs(1.0f + 1.0f * I), float);
TYPE(carg(1.0L), long double);
TYPE(creal(1), double);
TYPE(conj(1.0f), float _Complex);
TYPE(ldexp(1.0f, 2), float);
TYPE(nexttoward(1.0f, 2.0L), float);
TYPE(modf(1.0f, &(double){0}), double);
TYPE(modf(1.0L, &(double){0}), double);
/* Parentheses suppress a type-generic macro and select the ordinary function. */
TYPE((sqrt)(1.0f), double);
TYPE((pow)(1.0f, 2.0f), double);
TYPE((carg)(1.0f), double);

static int generic_calls;
static float generic_float(void) { ++generic_calls; return 1.0f; }
static double generic_double(void) { ++generic_calls; return 1.0; }
static long double generic_long_double(void) { ++generic_calls; return 1.0L; }
static float _Complex generic_float_complex(void) { ++generic_calls; return CMPLXF(1.0f, 0.0f); }
static double _Complex generic_double_complex(void) { ++generic_calls; return CMPLX(1.0, 0.0); }
static long double _Complex generic_long_double_complex(void) { ++generic_calls; return CMPLXL(1.0L, 0.0L); }

#define CHECK_ONCE(name, argument) do { \
    generic_calls = 0; \
    (void)name(argument()); \
    if (generic_calls != 1) return 17; \
} while (0)
#define CHECK_REAL(name) do { \
    CHECK_ONCE(name, generic_float); \
    CHECK_ONCE(name, generic_double); \
    CHECK_ONCE(name, generic_long_double); \
} while (0)
#define CHECK_COMPLEX(name) do { \
    CHECK_ONCE(name, generic_float_complex); \
    CHECK_ONCE(name, generic_double_complex); \
    CHECK_ONCE(name, generic_long_double_complex); \
} while (0)

static int pointer_calls;
static int *counter_pointer(int *p) { ++pointer_calls; return p; }
static int step_calls, direction_calls;
static float step_value(void) { ++step_calls; return 1.0f; }
static long double direction_value(void) { ++direction_calls; return 1.0L + LDBL_EPSILON; }

#define CHECK_BINARY(name, a, b, expected) do { \
    float left = (a), right = (b); \
    float result = name(left++, right++); \
    if (result != (expected) || left != (a) + 1 || right != (b) + 1) return 12; \
} while (0)

int main(void)
{
    CHECK_REAL(acos); CHECK_REAL(asin); CHECK_REAL(atan);
    CHECK_REAL(acosh); CHECK_REAL(asinh); CHECK_REAL(atanh); CHECK_REAL(cos); CHECK_REAL(sin);
    CHECK_REAL(tan); CHECK_REAL(cosh); CHECK_REAL(sinh); CHECK_REAL(tanh);
    CHECK_REAL(exp); CHECK_REAL(log); CHECK_REAL(sqrt); CHECK_REAL(fabs);
    CHECK_REAL(cbrt); CHECK_REAL(ceil); CHECK_REAL(erf); CHECK_REAL(erfc);
    CHECK_REAL(exp2); CHECK_REAL(expm1); CHECK_REAL(floor); CHECK_REAL(ilogb);
    CHECK_REAL(lgamma); CHECK_REAL(llrint); CHECK_REAL(llround); CHECK_REAL(log10);
    CHECK_REAL(log1p); CHECK_REAL(log2); CHECK_REAL(logb); CHECK_REAL(lrint);
    CHECK_REAL(lround); CHECK_REAL(nearbyint); CHECK_REAL(rint); CHECK_REAL(round);
    CHECK_REAL(tgamma); CHECK_REAL(trunc);
    CHECK_REAL(carg); CHECK_REAL(cimag); CHECK_REAL(conj); CHECK_REAL(cproj); CHECK_REAL(creal);
    CHECK_COMPLEX(acos); CHECK_COMPLEX(asin); CHECK_COMPLEX(atan);
    CHECK_COMPLEX(acosh); CHECK_COMPLEX(asinh); CHECK_COMPLEX(atanh); CHECK_COMPLEX(cos);
    CHECK_COMPLEX(sin); CHECK_COMPLEX(tan); CHECK_COMPLEX(cosh);
    CHECK_COMPLEX(sinh); CHECK_COMPLEX(tanh); CHECK_COMPLEX(exp);
    CHECK_COMPLEX(log); CHECK_COMPLEX(sqrt); CHECK_COMPLEX(fabs);
    CHECK_COMPLEX(carg); CHECK_COMPLEX(cimag); CHECK_COMPLEX(conj);
    CHECK_COMPLEX(cproj); CHECK_COMPLEX(creal);
    CHECK_BINARY(atan2, 0.0f, 1.0f, 0.0f);
    CHECK_BINARY(copysign, 1.0f, -1.0f, -1.0f);
    CHECK_BINARY(fdim, 4.0f, 2.0f, 2.0f);
    CHECK_BINARY(fmax, 4.0f, 2.0f, 4.0f);
    CHECK_BINARY(fmin, 4.0f, 2.0f, 2.0f);
    CHECK_BINARY(fmod, 7.0f, 2.0f, 1.0f);
    CHECK_BINARY(hypot, 3.0f, 4.0f, 5.0f);
    CHECK_BINARY(nextafter, 1.0f, 2.0f, nextafterf(1.0f, 2.0f));
    CHECK_BINARY(pow, 2.0f, 3.0f, 8.0f);
    CHECK_BINARY(remainder, 7.0f, 2.0f, -1.0f);
    volatile long double extended = 1.0L + LDBL_EPSILON;
    if (fmax(1.0f, extended) != extended || fmin(extended, 1.0f) != 1.0L) return 13;
    float x = 2.0f, y = 3.0f, z = 4.0f;
    if (fma(x++, y++, z++) != 10.0f || x != 3.0f || y != 4.0f || z != 5.0f) return 1;
    int exponent = 0;
    x = 8.0f;
    if (frexp(x++, counter_pointer(&exponent)) != 0.5f || x != 9.0f ||
        exponent != 4 || pointer_calls != 1) return 2;
    double whole = 0, value = 3.25;
    if (modf(value++, &whole) != 0.25 || whole != 3.0 || value != 4.25) return 3;
    float float_value = 2.75f;
    if (modf(float_value++, &whole) != 0.75 || whole != 2.0 || float_value != 3.75f) return 6;
    int quotient = 0;
    if (remquo(7.0, 2.0, counter_pointer(&quotient)) != -1.0 ||
        (quotient & 7) != 4 || pointer_calls != 2) return 4;
    float _Complex c = CMPLXF(3.0f, 4.0f);
    if (fabs(c) != 5.0f || creal(conj(c)) != 3.0f || cimag(conj(c)) != -4.0f) return 5;
    if (ilogb((long double)LDBL_MIN) != LDBL_MIN_EXP - 1) return 7;
    int original = fegetround();
    if (original < 0 || fesetround(FE_TONEAREST)) return 8;
    volatile long double just_above_one = 1.0L + LDBL_EPSILON;
    volatile long double just_below_half = 1.5L - LDBL_EPSILON;
    if (lround(just_below_half) != 1 || llround(just_below_half) != 1) return 9;
    if (fesetround(FE_UPWARD)) return 10;
    int selected = lrint(just_above_one) == 2 && llrint(just_above_one) == 2;
    if (fesetround(original) || !selected) return 11;
    double (*root)(double) = sqrt;
    double (*power)(double, double) = pow;
    double (*argument)(double _Complex) = carg;
    if (root(4.0) != 2.0 || power(2.0, 3.0) != 8.0 || argument(1.0) != 0.0) return 14;
    if ((sqrt)(9.0f) != 3.0 || (pow)(2.0f, 3.0f) != 8.0 || (carg)(1.0f) != 0.0) return 15;
    if (nexttoward(step_value(), direction_value()) != 1.0f + FLT_EPSILON ||
        step_calls != 1 || direction_calls != 1) return 16;
    return nexttoward(1.0f, 2.0L) <= 1.0f;
}
