#include <complex.h>
#include <math.h>

_Static_assert(_Generic((float complex)1 + 2, float complex: 1, default: 0), "float complex and int");
_Static_assert(_Generic((float complex)1 + 2.0, double complex: 1, default: 0), "complex widening");
_Static_assert(_Generic((double complex)1 * 2.0L, long double complex: 1, default: 0), "long double complex");
_Static_assert(_Generic((float complex)1 + (double complex)1, double complex: 1, default: 0), "mixed complex");

/* Use all three interfaces and force runtime arithmetic through volatile inputs. */
#define CHECK_COMPLEX(name, suffix, type, make)                                     \
static int check_##name(void)                                               \
{                                                                            \
    volatile type a = 3, b = 4, one = 1;                                    \
    type complex z = make(a, b), w = make(one, one), r;                      \
    r = z + w;                                                               \
    if (creal##suffix(r) != 4 || cimag##suffix(r) != 5) return 1;            \
    r = z - w;                                                               \
    if (creal##suffix(r) != 2 || cimag##suffix(r) != 3) return 2;            \
    r = z * w;                                                               \
    if (creal##suffix(r) != -1 || cimag##suffix(r) != 7) return 3;           \
    r = z / w;                                                               \
    if (creal##suffix(r) != 3.5 || cimag##suffix(r) != 0.5) return 4;        \
    if (z == w || z != make(3, 4) || cabs##suffix(z) != 5) return 5;        \
    r = conj##suffix(z);                                                     \
    if (creal##suffix(r) != 3 || cimag##suffix(r) != -4) return 6;           \
    r = make(-0.0, -0.0);                                                    \
    if (!signbit(creal##suffix(r)) || !signbit(cimag##suffix(r))) return 7;  \
    r = conj##suffix(r);                                                     \
    if (!signbit(creal##suffix(r)) || signbit(cimag##suffix(r))) return 8;   \
    r = cproj##suffix(make(INFINITY, -2));                                    \
    if (!isinf(creal##suffix(r)) || signbit(creal##suffix(r)) ||             \
        cimag##suffix(r) != 0 || !signbit(cimag##suffix(r))) return 9;        \
    r = cproj##suffix(make(-2, INFINITY));                                   \
    if (!isinf(creal##suffix(r)) || signbit(creal##suffix(r)) ||             \
        cimag##suffix(r) != 0 || signbit(cimag##suffix(r))) return 10;        \
    r = cproj##suffix(z);                                                    \
    if (creal##suffix(r) != 3 || cimag##suffix(r) != 4) return 11;           \
    r = csqrt##suffix(make(-4, 0.0));                                        \
    if (creal##suffix(r) != 0 || cimag##suffix(r) != 2) return 12;           \
    r = csqrt##suffix(make(-4, -0.0));                                       \
    if (creal##suffix(r) != 0 || cimag##suffix(r) != -2) return 13;          \
    r = z + one;                                                             \
    if (creal##suffix(r) != 4 || cimag##suffix(r) != 4) return 14;           \
    r = one + z;                                                             \
    if (creal##suffix(r) != 4 || cimag##suffix(r) != 4) return 15;           \
    r = z - one;                                                             \
    if (creal##suffix(r) != 2 || cimag##suffix(r) != 4) return 16;           \
    r = one - z;                                                             \
    if (creal##suffix(r) != -2 || cimag##suffix(r) != -4) return 17;         \
    r = z * 2;                                                               \
    if (creal##suffix(r) != 6 || cimag##suffix(r) != 8) return 18;           \
    r = 2 * z;                                                               \
    if (creal##suffix(r) != 6 || cimag##suffix(r) != 8) return 19;           \
    r = z / 2;                                                               \
    if (creal##suffix(r) != 1.5 || cimag##suffix(r) != 2) return 20;         \
    r = 2 / w;                                                               \
    if (creal##suffix(r) != 1 || cimag##suffix(r) != -1) return 21;          \
    if (!make(0, 1) || make(0, 0) || make(3, 0) != a || z == a) return 22; \
    w = make(one, -0.0);                                                     \
    r = w + one;                                                             \
    if (!signbit(cimag##suffix(r))) return 23;                                \
    r = one + w;                                                             \
    if (!signbit(cimag##suffix(r))) return 24;                                \
    r = w - one;                                                             \
    if (!signbit(cimag##suffix(r))) return 25;                                \
    r = one - w;                                                             \
    if (signbit(cimag##suffix(r))) return 26;                                 \
    return 0;                                                                \
}

CHECK_COMPLEX(f, f, float, CMPLXF)
CHECK_COMPLEX(d, , double, CMPLX)
CHECK_COMPLEX(l, l, long double, CMPLXL)

static int check_conversions(void)
{
    volatile float _Complex imaginary = CMPLXF(0.0f, 2.0f);
    volatile double _Complex fraction = CMPLX(-3.75, 100.0);
    volatile long double _Complex negative_zero = CMPLXL(-0.0L, 4.0L);
    volatile double _Complex zero = CMPLX(-0.0, 0.0);
    volatile double _Complex nan_imaginary = CMPLX(0.0, NAN);
    _Bool b1 = imaginary, b2 = zero, b3 = nan_imaginary;
    int integer = fraction;
    long double real = negative_zero;
    float _Complex widened_source = CMPLXF(3.0f, -4.0f);
    long double _Complex widened = widened_source;
    volatile double negative_real_zero = -0.0;
    double _Complex promoted = negative_real_zero;
    if (!b1 || b2 || !b3 || integer != -3) return 1;
    if (real != 0.0L || !signbit(real)) return 2;
    if (creall(widened) != 3.0L || cimagl(widened) != -4.0L) return 3;
    if (!signbit(creal(promoted)) || cimag(promoted) != 0.0 || signbit(cimag(promoted))) return 4;
    return 0;
}

int main(void)
{
    int result = check_f();
    if (result) return result;
    result = check_d();
    if (result) return 20 + result;
    result = check_l();
    if (result) return 40 + result;
    result = check_conversions();
    if (result) return 80 + result;
    return 0;
}
