#ifndef MCC_TGMATH_H
#define MCC_TGMATH_H

#include <math.h>
#include <complex.h>

/* Integer arguments select double precision; the controlling expressions
   are unevaluated, so each function argument is evaluated only once. */
#define __MCC_TG_VALUE(x) _Generic((x), \
    float: (float)0, long double: (long double)0, \
    float _Complex: (float _Complex)0, double _Complex: (double _Complex)0, \
    long double _Complex: (long double _Complex)0, default: (double)0)
#define __MCC_TG_REAL(type, name) _Generic((type), \
    float: name##f, long double: name##l, default: name)
#define __MCC_TG_COMPLEX(type, name) _Generic((type), \
    float: name##f, float _Complex: name##f, \
    long double: name##l, long double _Complex: name##l, default: name)
#define __MCC_TG_BOTH(type, real, complex) _Generic((type), \
    float: real##f, long double: real##l, \
    float _Complex: complex##f, double _Complex: complex, \
    long double _Complex: complex##l, default: real)
#define acos(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), acos, cacos)(x)
#define asin(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), asin, casin)(x)
#define atan(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), atan, catan)(x)
#define acosh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), acosh, cacosh)(x)
#define asinh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), asinh, casinh)(x)
#define atanh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), atanh, catanh)(x)
#define cos(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), cos, ccos)(x)
#define sin(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), sin, csin)(x)
#define tan(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), tan, ctan)(x)
#define cosh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), cosh, ccosh)(x)
#define sinh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), sinh, csinh)(x)
#define tanh(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), tanh, ctanh)(x)
#define exp(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), exp, cexp)(x)
#define log(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), log, clog)(x)
#define sqrt(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), sqrt, csqrt)(x)
#define fabs(x) __MCC_TG_BOTH(__MCC_TG_VALUE(x), fabs, cabs)(x)
#define pow(x, y) __MCC_TG_BOTH(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), pow, cpow)(x, y)
#define carg(x) __MCC_TG_COMPLEX(__MCC_TG_VALUE(x), carg)(x)
#define cimag(x) __MCC_TG_COMPLEX(__MCC_TG_VALUE(x), cimag)(x)
#define conj(x) __MCC_TG_COMPLEX(__MCC_TG_VALUE(x), conj)(x)
#define cproj(x) __MCC_TG_COMPLEX(__MCC_TG_VALUE(x), cproj)(x)
#define creal(x) __MCC_TG_COMPLEX(__MCC_TG_VALUE(x), creal)(x)
#define cbrt(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), cbrt)(x)
#define ceil(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), ceil)(x)
#define erf(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), erf)(x)
#define erfc(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), erfc)(x)
#define exp2(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), exp2)(x)
#define expm1(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), expm1)(x)
#define floor(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), floor)(x)
#define ilogb(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), ilogb)(x)
#define lgamma(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), lgamma)(x)
#define llrint(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), llrint)(x)
#define llround(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), llround)(x)
#define log10(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), log10)(x)
#define log1p(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), log1p)(x)
#define log2(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), log2)(x)
#define logb(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), logb)(x)
#define lrint(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), lrint)(x)
#define lround(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), lround)(x)
#define nearbyint(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), nearbyint)(x)
#define rint(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), rint)(x)
#define round(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), round)(x)
#define tgamma(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), tgamma)(x)
#define trunc(x) __MCC_TG_REAL(__MCC_TG_VALUE(x), trunc)(x)
#define atan2(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), atan2)(x, y)
#define copysign(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), copysign)(x, y)
#define fdim(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), fdim)(x, y)
#define fmax(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), fmax)(x, y)
#define fmin(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), fmin)(x, y)
#define fmod(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), fmod)(x, y)
#define hypot(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), hypot)(x, y)
#define nextafter(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), nextafter)(x, y)
#define remainder(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), remainder)(x, y)
#define frexp(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), frexp)(x, y)
#define ldexp(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), ldexp)(x, y)
#define modf(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), modf)(x, y)
#define nexttoward(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), nexttoward)(x, y)
#define scalbn(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), scalbn)(x, y)
#define scalbln(x, y) __MCC_TG_REAL(__MCC_TG_VALUE(x), scalbln)(x, y)
#define remquo(x, y, z) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y), remquo)(x, y, z)
#define fma(x, y, z) __MCC_TG_REAL(__MCC_TG_VALUE(x) + __MCC_TG_VALUE(y) + __MCC_TG_VALUE(z), fma)(x, y, z)

#endif
