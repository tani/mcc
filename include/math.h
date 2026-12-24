#ifndef _MATH_H
#define _MATH_H 1

#include <limits.h>
#include <bits/fp-logb.h>

typedef float float_t;
typedef double double_t;

#define HUGE_VAL 1e10000
#define HUGE_VALF 1e10000f
#define HUGE_VALL 1e10000L
#define INFINITY HUGE_VALF
#define NAN __mcc_nan
#if __FP_LOGB0_IS_MIN
#define FP_ILOGB0 INT_MIN
#else
#define FP_ILOGB0 (-INT_MAX)
#endif
#if __FP_LOGBNAN_IS_MIN
#define FP_ILOGBNAN INT_MIN
#else
#define FP_ILOGBNAN INT_MAX
#endif
#define MATH_ERRNO 1
#define MATH_ERREXCEPT 2
#define math_errhandling (MATH_ERRNO | MATH_ERREXCEPT)
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4

#define __MCC_MATH_DECLARE(type, suffix) \
    type acos##suffix(type); \
    type asin##suffix(type); \
    type atan##suffix(type); \
    type acosh##suffix(type); \
    type asinh##suffix(type); \
    type atanh##suffix(type); \
    type cos##suffix(type); \
    type sin##suffix(type); \
    type tan##suffix(type); \
    type cosh##suffix(type); \
    type sinh##suffix(type); \
    type tanh##suffix(type); \
    type exp##suffix(type); \
    type exp2##suffix(type); \
    type expm1##suffix(type); \
    type log##suffix(type); \
    type log10##suffix(type); \
    type log1p##suffix(type); \
    type log2##suffix(type); \
    type logb##suffix(type); \
    type cbrt##suffix(type); \
    type fabs##suffix(type); \
    type sqrt##suffix(type); \
    type ceil##suffix(type); \
    type floor##suffix(type); \
    type nearbyint##suffix(type); \
    type rint##suffix(type); \
    type round##suffix(type); \
    type trunc##suffix(type); \
    type erf##suffix(type); \
    type erfc##suffix(type); \
    type lgamma##suffix(type); \
    type tgamma##suffix(type); \
    type atan2##suffix(type, type); \
    type pow##suffix(type, type); \
    type hypot##suffix(type, type); \
    type fmod##suffix(type, type); \
    type remainder##suffix(type, type); \
    type copysign##suffix(type, type); \
    type fdim##suffix(type, type); \
    type fmax##suffix(type, type); \
    type fmin##suffix(type, type); \
    type nextafter##suffix(type, type); \
    type fma##suffix(type, type, type); \
    type frexp##suffix(type, int *); \
    int ilogb##suffix(type); \
    type ldexp##suffix(type, int); \
    long long int llrint##suffix(type); \
    long long int llround##suffix(type); \
    long int lrint##suffix(type); \
    long int lround##suffix(type); \
    type modf##suffix(type, type *); \
    type nan##suffix(const char *); \
    type nexttoward##suffix(type, long double); \
    type remquo##suffix(type, type, int *); \
    type scalbn##suffix(type, int); \
    type scalbln##suffix(type, long int);

__MCC_MATH_DECLARE(float, f)
__MCC_MATH_DECLARE(double, )
__MCC_MATH_DECLARE(long double, l)
#undef __MCC_MATH_DECLARE

/* The target C library supplies these classification functions. */
int __fpclassifyf(float);
int __fpclassify(double);
int __fpclassifyl(long double);
int __signbitf(float);
int __signbit(double);
int __signbitl(long double);

#define __MCC_MATH_SELECT(x, name) _Generic((x), \
    float: name##f, long double: name##l, default: name)
#define fpclassify(x) __MCC_MATH_SELECT((x), __fpclassify)(x)
#define signbit(x) __MCC_MATH_SELECT((x), __signbit)(x)
#define isfinite(x) (fpclassify(x) > FP_INFINITE)
#define isnormal(x) (fpclassify(x) == FP_NORMAL)
#define isnan(x) (fpclassify(x) == FP_NAN)
#define isinf(x) (fpclassify(x) == FP_INFINITE)

/* Preserve each operand's type until after the quiet NaN check. Converting a
   signaling NaN to a wider type can itself raise the invalid exception. */
#define __MCC_MATH_COMPARE(left, right, suffix) \
    static inline int __mcc_isunordered##suffix(left x, right y) { \
        return isnan(x) | isnan(y); \
    } \
    static inline int __mcc_isgreater##suffix(left x, right y) { \
        return !__mcc_isunordered##suffix(x, y) && x > y; \
    } \
    static inline int __mcc_isgreaterequal##suffix(left x, right y) { \
        return !__mcc_isunordered##suffix(x, y) && x >= y; \
    } \
    static inline int __mcc_isless##suffix(left x, right y) { \
        return !__mcc_isunordered##suffix(x, y) && x < y; \
    } \
    static inline int __mcc_islessequal##suffix(left x, right y) { \
        return !__mcc_isunordered##suffix(x, y) && x <= y; \
    } \
    static inline int __mcc_islessgreater##suffix(left x, right y) { \
        return !__mcc_isunordered##suffix(x, y) && x != y; \
    }

__MCC_MATH_COMPARE(float, float, ff)
__MCC_MATH_COMPARE(float, double, fd)
__MCC_MATH_COMPARE(float, long double, fl)
__MCC_MATH_COMPARE(double, float, df)
__MCC_MATH_COMPARE(double, double, dd)
__MCC_MATH_COMPARE(double, long double, dl)
__MCC_MATH_COMPARE(long double, float, lf)
__MCC_MATH_COMPARE(long double, double, ld)
__MCC_MATH_COMPARE(long double, long double, ll)
#undef __MCC_MATH_COMPARE

#define __MCC_MATH_PAIR(x, y, name) _Generic((x), \
    float: _Generic((y), float: name##ff, long double: name##fl, default: name##fd), \
    long double: _Generic((y), float: name##lf, long double: name##ll, default: name##ld), \
    default: _Generic((y), float: name##df, long double: name##dl, default: name##dd))
#define isunordered(x, y) __MCC_MATH_PAIR((x), (y), __mcc_isunordered)(x, y)
#define isgreater(x, y) __MCC_MATH_PAIR((x), (y), __mcc_isgreater)(x, y)
#define isgreaterequal(x, y) __MCC_MATH_PAIR((x), (y), __mcc_isgreaterequal)(x, y)
#define isless(x, y) __MCC_MATH_PAIR((x), (y), __mcc_isless)(x, y)
#define islessequal(x, y) __MCC_MATH_PAIR((x), (y), __mcc_islessequal)(x, y)
#define islessgreater(x, y) __MCC_MATH_PAIR((x), (y), __mcc_islessgreater)(x, y)

#endif
