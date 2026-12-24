#include <tgmath.h>

#define TYPE(expr, type) _Static_assert(_Generic((expr), type: 1, default: 0), #expr)
#define REAL1(f) \
    TYPE(f(1.0f), float); TYPE(f(1.0), double); \
    TYPE(f(1.0L), long double); TYPE(f(1), double)
#define BOTH1(f) \
    REAL1(f); TYPE(f((float _Complex)1), float _Complex); \
    TYPE(f((double _Complex)1), double _Complex); \
    TYPE(f((long double _Complex)1), long double _Complex)
#define REAL2(f) \
    TYPE(f(1.0f, 2.0f), float); TYPE(f(1.0f, 2), double); \
    TYPE(f(1.0, 2.0f), double); TYPE(f(1.0f, 2.0L), long double); \
    TYPE(f(1.0L, 2.0), long double)
#define INTEGER1(f, result) \
    TYPE(f(1.0f), result); TYPE(f(1.0), result); \
    TYPE(f(1.0L), result); TYPE(f(1), result)
#define COMPLEX_REAL(f) \
    TYPE(f((float _Complex)1), float); TYPE(f((double _Complex)1), double); \
    TYPE(f((long double _Complex)1), long double); TYPE(f(1.0f), float); \
    TYPE(f(1), double)
#define COMPLEX_COMPLEX(f) \
    TYPE(f((float _Complex)1), float _Complex); TYPE(f((double _Complex)1), double _Complex); \
    TYPE(f((long double _Complex)1), long double _Complex); TYPE(f(1.0f), float _Complex); \
    TYPE(f(1), double _Complex)

BOTH1(acos); BOTH1(asin); BOTH1(atan); BOTH1(acosh); BOTH1(asinh); BOTH1(atanh);
BOTH1(cos); BOTH1(sin); BOTH1(tan); BOTH1(cosh); BOTH1(sinh); BOTH1(tanh);
BOTH1(exp); BOTH1(log); BOTH1(sqrt);
REAL1(cbrt); REAL1(ceil); REAL1(erf); REAL1(erfc); REAL1(exp2); REAL1(expm1); REAL1(fabs);
REAL1(floor); REAL1(lgamma); REAL1(log10); REAL1(log1p); REAL1(log2); REAL1(logb);
REAL1(nearbyint); REAL1(rint); REAL1(round); REAL1(tgamma); REAL1(trunc);
INTEGER1(ilogb, int); INTEGER1(lrint, long); INTEGER1(lround, long);
INTEGER1(llrint, long long); INTEGER1(llround, long long);
REAL2(atan2); REAL2(copysign); REAL2(fdim); REAL2(fmax); REAL2(fmin);
REAL2(fmod); REAL2(hypot); REAL2(nextafter); REAL2(remainder); REAL2(pow);
COMPLEX_REAL(carg); COMPLEX_REAL(cimag); COMPLEX_REAL(creal);
COMPLEX_COMPLEX(conj); COMPLEX_COMPLEX(cproj);
TYPE(fabs((float _Complex)1), float);
TYPE(fabs((double _Complex)1), double);
TYPE(fabs((long double _Complex)1), long double);
TYPE(pow((float _Complex)1, 2.0f), float _Complex);
TYPE(pow(2.0f, (float _Complex)1), float _Complex);
TYPE(pow((float _Complex)1, 2), double _Complex);
TYPE(pow(2, (float _Complex)1), double _Complex);
TYPE(pow((float _Complex)1, 2.0L), long double _Complex);
TYPE(pow(2.0L, (float _Complex)1), long double _Complex);
TYPE(fma(1.0f, 2.0f, 3.0f), float);
TYPE(fma(1.0f, 2, 3.0f), double);
TYPE(fma(1.0f, 2.0, 3.0L), long double);
TYPE(frexp(1.0f, &(int){0}), float);
TYPE(frexp(1.0, &(int){0}), double);
TYPE(frexp(1.0L, &(int){0}), long double);
TYPE(frexp(1, &(int){0}), double);
TYPE(ldexp(1.0f, 1), float);
TYPE(ldexp(1.0L, 1), long double);
TYPE(scalbn(1.0f, 1), float);
TYPE(scalbn(1.0L, 1), long double);
TYPE(scalbln(1.0f, 1L), float);
TYPE(scalbln(1.0L, 1L), long double);
TYPE(nexttoward(1.0f, 1.0L), float);
TYPE(nexttoward(1.0, 1.0L), double);
TYPE(nexttoward(1.0L, 1.0L), long double);
TYPE(remquo(1.0f, 2.0f, &(int){0}), float);
TYPE(remquo(1.0f, 2, &(int){0}), double);
TYPE(remquo(1.0f, 2.0L, &(int){0}), long double);

int main(void) { return 0; }
