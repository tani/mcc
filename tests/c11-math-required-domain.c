#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <math.h>
#include <stdio.h>

#pragma STDC FENV_ACCESS ON

/* C11 7.12.1 and the function descriptions require these domain errors.
   Valid controls have exact, finite results and must leave errno unchanged. */
#define CHECK(type, function, invalid, valid, expected) do { \
    type (*volatile operation)(type) = function; \
    volatile type bad = (type)(invalid), good = (type)(valid); \
    for (int mode = 0; mode < 4; ++mode) { \
        const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO}; \
        if (fesetround(modes[mode]) || feclearexcept(FE_ALL_EXCEPT) || \
            feraiseexcept(FE_DIVBYZERO)) return 2; \
        errno = 0; \
        volatile type result = operation(bad); \
        (void)result; \
        int error = errno, flags = fetestexcept(FE_ALL_EXCEPT); \
        if (((math_errhandling & MATH_ERRNO) && error != EDOM) || \
            ((math_errhandling & MATH_ERREXCEPT) && !(flags & FE_INVALID)) || \
            !(flags & FE_DIVBYZERO)) { \
            printf(#function " invalid mode %d: errno=%d flags=%x\n", mode, error, flags); \
            return 1; \
        } \
        if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_DIVBYZERO)) return 2; \
        errno = ERANGE; \
        result = operation(good); \
        error = errno; flags = fetestexcept(FE_ALL_EXCEPT); \
        if (result != (type)(expected) || error != ERANGE || \
            (flags & (FE_INVALID | FE_OVERFLOW)) || !(flags & FE_DIVBYZERO)) { \
            printf(#function " valid mode %d: errno=%d flags=%x\n", mode, error, flags); \
            return 1; \
        } \
    } \
} while (0)

#define GROUP(type, suffix, epsilon, minimum, smallest) do { \
    CHECK(type, acos##suffix, 2, 1, 0); \
    CHECK(type, asin##suffix, -2, 0, 0); \
    CHECK(type, acosh##suffix, 0, 1, 0); \
    CHECK(type, atanh##suffix, 2, 0, 0); \
    CHECK(type, log##suffix, -1, 1, 0); \
    CHECK(type, log10##suffix, -1, 1, 0); \
    CHECK(type, log1p##suffix, -2, 0, 0); \
    CHECK(type, log2##suffix, -1, 1, 0); \
    CHECK(type, sqrt##suffix, -1, 4, 2); \
    CHECK(type, acos##suffix, 1 + (epsilon), 1, 0); \
    CHECK(type, acos##suffix, -1 - (epsilon), 1, 0); \
    CHECK(type, asin##suffix, 1 + (epsilon), 0, 0); \
    CHECK(type, asin##suffix, -1 - (epsilon), 0, 0); \
    CHECK(type, acosh##suffix, 1 - (epsilon) / 2, 1, 0); \
    CHECK(type, atanh##suffix, -1 - (epsilon), 0, 0); \
    CHECK(type, log##suffix, -(minimum), 1, 0); \
    CHECK(type, log10##suffix, -(minimum), 1, 0); \
    CHECK(type, log1p##suffix, -1 - (epsilon), 0, 0); \
    CHECK(type, log2##suffix, -(minimum), 1, 0); \
    CHECK(type, sqrt##suffix, -(minimum), 4, 2); \
    CHECK(type, log##suffix, -(smallest), 1, 0); \
    CHECK(type, log10##suffix, -(smallest), 1, 0); \
    CHECK(type, log2##suffix, -(smallest), 1, 0); \
    CHECK(type, sqrt##suffix, -(smallest), 4, 2); \
} while (0)

int main(void)
{
    fenv_t original;
    if (fegetenv(&original)) return 2;
    GROUP(float, f, FLT_EPSILON, FLT_MIN, FLT_TRUE_MIN);
    GROUP(double, , DBL_EPSILON, DBL_MIN, DBL_TRUE_MIN);
    GROUP(long double, l, LDBL_EPSILON, LDBL_MIN, LDBL_TRUE_MIN);
    return fesetenv(&original) != 0;
}
