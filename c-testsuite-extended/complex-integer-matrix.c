#include <complex.h>

/* Every expected component is an integer or half-integer, exactly representable
   in each real type. Volatile inputs force the runtime arithmetic paths. */
#define DEFINE_CHECK(name, type, make, real, imag) \
static int check_##name(void) { \
    for (int ar = -4; ar <= 4; ++ar) \
        for (int ai = -4; ai <= 4; ++ai) \
            for (int br = -1; br <= 1; br += 2) \
                for (int bi = -1; bi <= 1; bi += 2) { \
                    volatile type x = (type)ar, y = (type)ai; \
                    volatile type u = (type)br, v = (type)bi; \
                    type _Complex a = make(x, y), b = make(u, v), result; \
                    result = a + b; \
                    if (real(result) != ar + br || imag(result) != ai + bi) return 1; \
                    result = a - b; \
                    if (real(result) != ar - br || imag(result) != ai - bi) return 2; \
                    result = a * b; \
                    if (real(result) != ar * br - ai * bi || \
                        imag(result) != ar * bi + ai * br) return 3; \
                    result = a / b; \
                    if (real(result) != (type)(ar * br + ai * bi) / 2 || \
                        imag(result) != (type)(ai * br - ar * bi) / 2) return 4; \
                } \
    return 0; \
}

DEFINE_CHECK(f, float, CMPLXF, crealf, cimagf)
DEFINE_CHECK(d, double, CMPLX, creal, cimag)
DEFINE_CHECK(l, long double, CMPLXL, creall, cimagl)

int main(void)
{
    return check_f() || check_d() || check_l();
}
