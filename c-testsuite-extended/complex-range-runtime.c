#include <complex.h>
#include <float.h>

#pragma STDC CX_LIMITED_RANGE OFF

/* Each mathematical result is representable in the corresponding type. */
#define CHECK_RANGE(name, type, make, real, imag, maximum, minimum) \
static int check_##name(void) { \
    volatile type high = (maximum), low = (minimum), one = 1, half = 0.5; \
    type complex z = make(high, high), r; \
    r = z / z; \
    if (real(r) != 1 || imag(r) != 0) return 1; \
    r = z * make(half, -half); \
    if (real(r) != high || imag(r) != 0) return 2; \
    z = make(low, low); \
    r = z / make(one, 0); \
    if (real(r) != low || imag(r) != low) return 3; \
    r = z / z; \
    if (real(r) != 1 || imag(r) != 0) return 4; \
    return 0; \
}

CHECK_RANGE(f, float, CMPLXF, crealf, cimagf, FLT_MAX, FLT_TRUE_MIN)
CHECK_RANGE(d, double, CMPLX, creal, cimag, DBL_MAX, DBL_TRUE_MIN)
CHECK_RANGE(l, long double, CMPLXL, creall, cimagl, LDBL_MAX, LDBL_TRUE_MIN)

/* Pair distant exponents as well as equal ones, including both signs. */
#define CHECK_PAIRS(name, type, make, real, imag, maximum, minimum, tiny) \
static int check_pairs_##name(void) { \
    volatile type samples[] = {0, 1, -1, (maximum), -(maximum), \
                               (minimum), -(minimum), (tiny), -(tiny)}; \
    for (unsigned i = 0; i < sizeof samples / sizeof samples[0]; ++i) { \
        for (unsigned j = 0; j < sizeof samples / sizeof samples[0]; ++j) { \
            type x = samples[i], y = samples[j]; \
            type complex z = make(x, y); \
            type complex product = z * make(1, 0); \
            type complex quotient = z / make(1, 0); \
            if (real(product) != x || imag(product) != y || \
                real(quotient) != x || imag(quotient) != y) return 1; \
            product = z * make(0, 1); \
            quotient = z / make(0, 1); \
            if (real(product) != -y || imag(product) != x || \
                real(quotient) != y || imag(quotient) != -x) return 3; \
            if (x || y) { \
                quotient = z / z; \
                if (real(quotient) != 1 || imag(quotient) != 0) return 2; \
            } \
        } \
    } \
    return 0; \
}

CHECK_PAIRS(f, float, CMPLXF, crealf, cimagf, FLT_MAX, FLT_MIN, FLT_TRUE_MIN)
CHECK_PAIRS(d, double, CMPLX, creal, cimag, DBL_MAX, DBL_MIN, DBL_TRUE_MIN)
CHECK_PAIRS(l, long double, CMPLXL, creall, cimagl, LDBL_MAX, LDBL_MIN, LDBL_TRUE_MIN)

int main(void)
{
    int result = check_f();
    if (result) return result;
    result = check_d();
    if (result) return 10 + result;
    result = check_l();
    if (result) return 20 + result;
    if (check_pairs_f()) return 31;
    if (check_pairs_d()) return 32;
    return check_pairs_l() ? 33 : 0;
}
