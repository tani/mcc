#include <fenv.h>
#include <float.h>
#include <complex.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

static int check_exceptions(void)
{
    volatile double one = 1.0, zero = 0.0;
    if (feclearexcept(FE_ALL_EXCEPT)) return 1;
    (void)(one / zero);
    if (!fetestexcept(FE_DIVBYZERO)) return 2;
    if (feclearexcept(FE_ALL_EXCEPT)) return 3;
    (void)(zero / zero);
    if (!fetestexcept(FE_INVALID)) return 4;
    if (feclearexcept(FE_ALL_EXCEPT)) return 5;
    (void)(1.0 / 0.0);
    if (!fetestexcept(FE_DIVBYZERO)) return 6;
    if (feclearexcept(FE_ALL_EXCEPT)) return 7;
    (void)(0 && (one / zero));
    (void)(1 || (zero / zero));
    if (fetestexcept(FE_DIVBYZERO | FE_INVALID)) return 8;
    if (feclearexcept(FE_ALL_EXCEPT)) return 9;
    (void)(float)16777217.0;
    if (!fetestexcept(FE_INEXACT)) return 10;
    return 0;
}

/* Initializer expressions for automatic aggregates observe the environment. */
static int check_aggregate_initializers(void)
{
    if (feclearexcept(FE_ALL_EXCEPT)) return 1;
    float invalid[] = {0.0 / 0.0};
    if (invalid[0] == invalid[0] || !fetestexcept(FE_INVALID)) return 2;
    if (feclearexcept(FE_ALL_EXCEPT)) return 3;
    struct values { float f; double d; long double l; } divide = {
        1.0f / 0.0f, 1.0 / 0.0, 1.0L / 0.0L
    };
    if (!(divide.f > 0 && divide.d > 0 && divide.l > 0) ||
        !fetestexcept(FE_DIVBYZERO)) return 4;
    if (feclearexcept(FE_ALL_EXCEPT)) return 5;
    float rounded[] = {16777217.0};
    if (rounded[0] != 16777218.0f || !fetestexcept(FE_INEXACT)) return 6;
    return 0;
}

/* Control flow must not be decided using translation-time rounding. */
static int check_control(int mode, int expected)
{
    if (fesetround(mode)) return 1;
    if (feclearexcept(FE_ALL_EXCEPT)) return 2;
    if (((1.0 + DBL_EPSILON / 2.0) > 1.0) != expected ||
        !fetestexcept(FE_INEXACT)) return 3;
    if (feclearexcept(FE_ALL_EXCEPT)) return 4;
    int selected;
    switch ((int)(((1.0 + DBL_EPSILON / 2.0) - 1.0) / DBL_EPSILON)) {
    case 0: selected = 0; break;
    case 1: selected = 1; break;
    default: return 5;
    }
    if (selected != expected || !fetestexcept(FE_INEXACT)) return 6;
    if (feclearexcept(FE_ALL_EXCEPT)) return 7;
    selected = (1.0 + DBL_EPSILON / 2.0) > 1.0 ? 1 : 0;
    if (selected != expected || !fetestexcept(FE_INEXACT)) return 8;
    return 0;
}

/* Control-flow simplification must retain exceptions from evaluated casts. */
#define CHECK_CONTROL_CAST(type, half, one_half) do { \
    volatile type input = half; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    if ((int)input) return 2; \
    int expected_flags = fetestexcept(FE_ALL_EXCEPT); \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    if ((int)(half)) return 4; \
    if (fetestexcept(FE_ALL_EXCEPT) != expected_flags) return 5; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 6; \
    int value = (int)(half) ? 10 : 20; \
    if (value != 20 || fetestexcept(FE_ALL_EXCEPT) != expected_flags) return 7; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 8; \
    switch ((int)(half)) { case 0: value = 30; break; default: return 9; } \
    if (value != 30 || fetestexcept(FE_ALL_EXCEPT) != expected_flags) return 10; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 11; \
    input = -(one_half); \
    if ((int)input != -1) return 12; \
    expected_flags = fetestexcept(FE_ALL_EXCEPT); \
    if (feclearexcept(FE_ALL_EXCEPT)) return 13; \
    if ((int)-(one_half) != -1 || fetestexcept(FE_ALL_EXCEPT) != expected_flags) return 14; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 15; \
    if (!(1 || (int)(one_half)) || (0 && (int)(one_half))) return 12; \
    if (fetestexcept(FE_ALL_EXCEPT)) return 16; \
} while (0)

static int check_control_casts(void)
{
    CHECK_CONTROL_CAST(float, 0.5f, 1.5f);
    CHECK_CONTROL_CAST(double, 0.5, 1.5);
    CHECK_CONTROL_CAST(long double, 0.5L, 1.5L);
    return 0;
}

/* Rounding-sensitive constant expressions remain runtime operations even
   when nested in short-circuit and loop conditions. */
#define CHECK_ROUNDING_FLOW(one, epsilon, upward) do { \
    int calls = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    int result = ((one + (epsilon) / 2) > one) && (++calls, 1); \
    if (result != (upward) || calls != (upward) || !fetestexcept(FE_INEXACT)) return 2; \
    calls = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    result = ((one + (epsilon) / 2) > one) || (++calls, 0); \
    if (result != (upward) || calls != !(upward) || !fetestexcept(FE_INEXACT)) return 4; \
    calls = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
    for (int i = 0; ((one + (epsilon) / 2) > one) && i < 2; ++i) ++calls; \
    if (calls != 2 * (upward) || !fetestexcept(FE_INEXACT)) return 6; \
    calls = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 7; \
    while (((one + (epsilon) / 2) > one) && calls < 2) ++calls; \
    if (calls != 2 * (upward) || !fetestexcept(FE_INEXACT)) return 8; \
} while (0)

static int check_rounding_flow(int mode)
{
    if (fesetround(mode)) return 1;
    int upward = mode == FE_UPWARD;
    CHECK_ROUNDING_FLOW(1.0f, FLT_EPSILON, upward);
    CHECK_ROUNDING_FLOW(1.0, DBL_EPSILON, upward);
    CHECK_ROUNDING_FLOW(1.0L, LDBL_EPSILON, upward);
    return 0;
}

/* Complex constant operands in an automatic initializer are evaluated in the
   active environment, including the inexact imaginary addition. */
#define CHECK_COMPLEX(type, make, imag, one, epsilon, upward) do { \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    volatile type complex result = make(one, one) * make(one, (epsilon) / 2); \
    if (imag(result) != ((upward) ? (one) + (epsilon) : (one)) || \
        !(fetestexcept(FE_INEXACT) & FE_INEXACT)) return 2; \
} while (0)

static int check_complex_rounding(int mode)
{
    if (fesetround(mode)) return 1;
    int upward = mode == FE_UPWARD;
    CHECK_COMPLEX(float, CMPLXF, cimagf, 1.0f, FLT_EPSILON, upward);
    CHECK_COMPLEX(double, CMPLX, cimag, 1.0, DBL_EPSILON, upward);
    CHECK_COMPLEX(long double, CMPLXL, cimagl, 1.0L, LDBL_EPSILON, upward);
    return 0;
}

/* Exact cancellation has a negative zero under downward rounding on the
   supported IEEE targets. Constant operands must observe the same mode as
   operations on volatile values, without raising an inexact exception. */
#define CHECK_CANCEL(type, one, zero) do { \
    volatile type input = one; \
    volatile type positive = zero, negative = -(zero); \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    type runtime = input - input; \
    type constant = (one) - (one); \
    type sum = (one) + -(one); \
    type zeros = (zero) + -(zero); \
    type runtime_zeros = positive + negative; \
    if (runtime != 0 || constant != 0 || sum != 0 || zeros != 0 || \
        !!signbit(runtime) != downward || !!signbit(constant) != downward || \
        !!signbit(sum) != downward || !!signbit(zeros) != downward || \
        !!signbit(runtime_zeros) != downward || fetestexcept(FE_ALL_EXCEPT)) return 2; \
} while (0)

static int check_cancel(int mode)
{
    if (fesetround(mode)) return 1;
    int downward = mode == FE_DOWNWARD;
    CHECK_CANCEL(float, 1.0f, 0.0f);
    CHECK_CANCEL(double, 1.0, 0.0);
    CHECK_CANCEL(long double, 1.0L, 0.0L);
    return 0;
}

/* Automatic initializers and conditions must use the active environment. */
int main(void)
{
    int original = fegetround();
    if (original < 0) return 1;
    if (check_cancel(FE_TONEAREST) || check_cancel(FE_DOWNWARD) ||
        check_cancel(FE_UPWARD) || check_cancel(FE_TOWARDZERO)) return 33;
    if (check_rounding_flow(FE_TONEAREST) || check_rounding_flow(FE_DOWNWARD) ||
        check_rounding_flow(FE_UPWARD) || check_rounding_flow(FE_TOWARDZERO)) return 31;
    if (check_complex_rounding(FE_TONEAREST) || check_complex_rounding(FE_DOWNWARD) ||
        check_complex_rounding(FE_UPWARD) || check_complex_rounding(FE_TOWARDZERO)) return 32;
    if (check_control(FE_UPWARD, 1) || check_control(FE_DOWNWARD, 0)) return 8;
    if (fesetround(FE_UPWARD) || feclearexcept(FE_ALL_EXCEPT)) return 2;
    if (check_aggregate_initializers()) return 19;
    double up = 1.0 + DBL_EPSILON / 2.0;
    if (up != 1.0 + DBL_EPSILON || !fetestexcept(FE_INEXACT)) return 3;
    if ((1.0 + DBL_EPSILON / 2.0) == 1.0) return 4;
    if (fesetround(FE_DOWNWARD) || feclearexcept(FE_ALL_EXCEPT)) return 5;
    double down = 1.0 + DBL_EPSILON / 2.0;
    if (down != 1.0 || !fetestexcept(FE_INEXACT)) return 6;
    if ((1.0 + DBL_EPSILON / 2.0) != 1.0) return 7;
    int exceptions = check_exceptions();
    if (exceptions) return 10 + exceptions;
    if (check_control_casts()) return 30;
    return fesetround(original) != 0;
}
