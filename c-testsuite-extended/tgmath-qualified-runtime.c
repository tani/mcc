#include <complex.h>
#include <stdatomic.h>
#include <tgmath.h>

#define TYPE(expression, type) \
    _Static_assert(_Generic((expression), type: 1, default: 0), #expression)

static _Atomic(float) atomic_value = ATOMIC_VAR_INIT(4.0f);
static _Atomic(float _Complex) atomic_complex = ATOMIC_VAR_INIT(CMPLXF(3.0f, 4.0f));
static const volatile float qualified_value = 4.0f;

TYPE(sqrt(atomic_value), float);
TYPE(sqrt(qualified_value), float);
TYPE(pow(atomic_value, 1.0f), float);
TYPE(fabs(atomic_complex), float);
TYPE(conj(atomic_complex), float _Complex);
TYPE(ldexp(atomic_value, 1), float);
TYPE(scalbn(atomic_value, 1), float);
TYPE(scalbln(atomic_value, 1L), float);

static int calls[4];

static float argument(void) { ++calls[0]; return atomic_load(&atomic_value); }
static int exponent(void) { ++calls[1]; return 2; }
static long int long_exponent(void) { ++calls[1]; return 2; }
static float divisor(void) { ++calls[2]; return 2.0f; }
static int *destination(int *p) { ++calls[3]; return p; }

int main(void)
{
    if (sqrt(argument()) != 2.0f || calls[0] != 1) return 1;
    if (ldexp(argument(), exponent()) != 16.0f || calls[0] != 2 || calls[1] != 1) return 2;
    if (scalbn(argument(), exponent()) != 16.0f || calls[0] != 3 || calls[1] != 2) return 3;
    if (scalbln(argument(), long_exponent()) != 16.0f || calls[0] != 4 || calls[1] != 3) return 4;
    int quotient = 0;
    if (remquo(argument(), divisor(), destination(&quotient)) != 0.0f ||
        (quotient & 7) != 2 || calls[0] != 5 || calls[2] != 1 || calls[3] != 1) return 5;
    if (fabs(atomic_complex) != 5.0f || crealf(conj(atomic_complex)) != 3.0f ||
        cimagf(conj(atomic_complex)) != -4.0f) return 6;
    return 0;
}
