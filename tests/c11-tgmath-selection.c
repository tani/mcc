#include <complex.h>
#include <tgmath.h>

/* C11 7.25: test the selected function through its result type. The
   controlling expression of _Generic is not evaluated. */
#define TYPE(expression, type) \
    _Static_assert(_Generic((expression), type: 1, default: 0), #expression)
#define REAL_UNARY(name) \
    TYPE(name(1.0f), float); TYPE(name(1.0), double); \
    TYPE(name(1.0L), long double); TYPE(name(1), double)
#define FIXED_UNARY(name, type) \
    TYPE(name(1.0f), type); TYPE(name(1.0), type); \
    TYPE(name(1.0L), type); TYPE(name(1), type)
#define BOTH_UNARY(name) \
    REAL_UNARY(name); \
    TYPE(name((float _Complex)1), float _Complex); \
    TYPE(name((double _Complex)1), double _Complex); \
    TYPE(name((long double _Complex)1), long double _Complex)
#define REAL_COMPLEX_RESULT(name) \
    REAL_UNARY(name); \
    TYPE(name((float _Complex)1), float); \
    TYPE(name((double _Complex)1), double); \
    TYPE(name((long double _Complex)1), long double)
#define COMPLEX_RESULT(name) \
    TYPE(name(1.0f), float _Complex); TYPE(name(1.0), double _Complex); \
    TYPE(name(1.0L), long double _Complex); TYPE(name(1), double _Complex); \
    TYPE(name((float _Complex)1), float _Complex); \
    TYPE(name((double _Complex)1), double _Complex); \
    TYPE(name((long double _Complex)1), long double _Complex)
#define REAL_BINARY(name) \
    TYPE(name(1.0f, 1.0f), float); TYPE(name(1.0f, 1.0), double); \
    TYPE(name(1.0, 1.0f), double); TYPE(name(1.0L, 1.0f), long double); \
    TYPE(name(1.0f, 1.0L), long double); TYPE(name(1.0f, 1), double); \
    TYPE(name(1, 1.0f), double)

BOTH_UNARY(acos); BOTH_UNARY(asin); BOTH_UNARY(atan);
BOTH_UNARY(acosh); BOTH_UNARY(asinh); BOTH_UNARY(atanh);
BOTH_UNARY(cos); BOTH_UNARY(sin); BOTH_UNARY(tan);
BOTH_UNARY(cosh); BOTH_UNARY(sinh); BOTH_UNARY(tanh);
BOTH_UNARY(exp); BOTH_UNARY(log); BOTH_UNARY(sqrt);
REAL_COMPLEX_RESULT(fabs);
REAL_UNARY(cbrt); REAL_UNARY(ceil); REAL_UNARY(erf); REAL_UNARY(erfc);
REAL_UNARY(exp2); REAL_UNARY(expm1); REAL_UNARY(floor); REAL_UNARY(lgamma);
REAL_UNARY(log10); REAL_UNARY(log1p); REAL_UNARY(log2); REAL_UNARY(logb);
REAL_UNARY(nearbyint); REAL_UNARY(rint); REAL_UNARY(round); REAL_UNARY(tgamma);
REAL_UNARY(trunc);
FIXED_UNARY(ilogb, int); FIXED_UNARY(lrint, long); FIXED_UNARY(lround, long);
FIXED_UNARY(llrint, long long); FIXED_UNARY(llround, long long);
REAL_COMPLEX_RESULT(carg); REAL_COMPLEX_RESULT(cimag); REAL_COMPLEX_RESULT(creal);
COMPLEX_RESULT(conj); COMPLEX_RESULT(cproj);
REAL_BINARY(atan2); REAL_BINARY(copysign); REAL_BINARY(fdim); REAL_BINARY(fmax);
REAL_BINARY(fmin); REAL_BINARY(fmod); REAL_BINARY(hypot); REAL_BINARY(nextafter);
REAL_BINARY(remainder);

TYPE(pow(1.0f, 1.0f), float);
TYPE(pow((float _Complex)1, 1.0f), float _Complex);
TYPE(pow(1.0f, (double _Complex)1), double _Complex);
TYPE(pow((float _Complex)1, 1), double _Complex);
TYPE(pow((float _Complex)1, 1.0L), long double _Complex);
TYPE(fma(1.0f, 1.0f, 1.0f), float);
TYPE(fma(1.0, 1.0f, 1.0f), double);
TYPE(fma(1.0f, 1.0L, 1.0f), long double);
TYPE(fma(1.0f, 1.0f, 1), double);
TYPE(frexp(1.0f, &(int){0}), float);
TYPE(frexp(1.0L, &(int){0}), long double);
TYPE(remquo(1.0f, 1.0f, &(int){0}), float);
TYPE(remquo(1.0f, 1.0L, &(int){0}), long double);
TYPE(ldexp(1.0f, 1), float); TYPE(ldexp(1.0L, 1), long double);
TYPE(scalbn(1.0f, 1), float); TYPE(scalbn(1.0L, 1), long double);
TYPE(scalbln(1.0f, 1L), float); TYPE(scalbln(1.0L, 1L), long double);
TYPE(nexttoward(1.0f, 1.0L), float); TYPE(nexttoward(1.0, 1.0L), double);
TYPE(nexttoward(1.0L, 1.0L), long double);
/* modf is deliberately excluded from type-generic macros in C11. */
TYPE(modf(1.0f, &(double){0}), double);
int main(void) { return 0; }
