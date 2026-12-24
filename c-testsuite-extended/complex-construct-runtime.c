#include <complex.h>
#include <fenv.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

static float complex unit = _Complex_I;
static float complex single = CMPLXF(-0.0f, 0.0f);
static double complex extended = CMPLX(0.0, -0.0);
static _Thread_local long double complex thread_value = CMPLXL(-0.0L, -0.0L);
static float complex static_product_f = (3.0f + 4.0f * I) * (1.0f + I);
static double complex static_product = (3.0 + 4.0 * I) * (1.0 + I);
static double complex static_quotient = (3.0 + 4.0 * I) / (1.0 + I);
static long double complex static_product_l = (3.0L + 4.0L * I) * (1.0L + I);
static long double complex static_quotient_l = (3.0L + 4.0L * I) / (1.0L + I);
_Static_assert(_Generic(_Complex_I, float complex: 1, default: 0), "imaginary unit value type");

#define CHECK_TYPE(value, real, imag) do { \
    if ((real)(value) != 0 || (imag)(value) != 0 || \
        !signbit((real)(value)) || !signbit((imag)(value))) return 1; \
} while (0)

int main(void)
{
    if (crealf(unit) != 0 || cimagf(unit) != 1) return 2;
    if (!signbit(crealf(single)) || signbit(cimagf(single)) || \
        signbit(creal(extended)) || !signbit(cimag(extended))) return 3;
    CHECK_TYPE(thread_value, creall, cimagl);
    int real_calls = 0, imag_calls = 0;
    float complex f = CMPLXF(++real_calls, ++imag_calls);
    double complex d = CMPLX(++real_calls, ++imag_calls);
    long double complex l = CMPLXL(++real_calls, ++imag_calls);
    if (real_calls != 3 || imag_calls != 3 || crealf(f) != 1 || cimagf(f) != 1 ||
        creal(d) != 2 || cimag(d) != 2 || creall(l) != 3 || cimagl(l) != 3) return 4;
    volatile float qnan = NAN, inf = INFINITY;
    if (feclearexcept(FE_ALL_EXCEPT)) return 5;
    f = CMPLXF(qnan, inf);
    if (!isnan(crealf(f)) || !isinf(cimagf(f)) || fetestexcept(FE_INVALID)) return 6;
    if (static_product_f != -1.0f + 7.0f * I || static_product != -1.0 + 7.0 * I ||
        static_quotient != 3.5 + 0.5 * I || static_product_l != -1.0L + 7.0L * I ||
        static_quotient_l != 3.5L + 0.5L * I) return 7;
    return 0;
}
