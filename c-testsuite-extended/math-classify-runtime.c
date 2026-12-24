#include <fenv.h>
#include <float.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

#define CHECK_COMPARE_ONCE(op) do { \
    int left = 6, right = 7; \
    (void)op(value[left++], value[right++]); \
    if (left != 7 || right != 8) return 9; \
} while (0)

#define CHECK_CLASSIFY_ONCE(op) do { \
    int index = 0; \
    (void)op(value[index++]); \
    if (index != 1) return 10; \
} while (0)

#define CHECK_TYPE(type, normal_min, subnormal_min) do { \
    volatile type value[] = {0, -(type)0, (normal_min), (subnormal_min), \
                             (type)INFINITY, (type)NAN, -1, 1}; \
    if (fpclassify(value[0]) != FP_ZERO || fpclassify(value[1]) != FP_ZERO || \
        fpclassify(value[2]) != FP_NORMAL || fpclassify(value[3]) != FP_SUBNORMAL || \
        fpclassify(value[4]) != FP_INFINITE || fpclassify(value[5]) != FP_NAN) return 1; \
    if (signbit(value[0]) || !signbit(value[1]) || !signbit(value[6]) || signbit(value[7])) return 2; \
    if (!isfinite(value[0]) || !isfinite(value[3]) || isfinite(value[4]) || isfinite(value[5]) || \
        !isnormal(value[2]) || isnormal(value[3]) || !isinf(value[4]) || !isnan(value[5])) return 3; \
    int i = 6, j = 7; \
    if (!isless(value[i++], value[j++]) || i != 7 || j != 8) return 4; \
    if (!isgreater(value[7], value[6]) || !isgreaterequal(value[7], value[7]) || \
        !islessequal(value[6], value[6]) || !islessgreater(value[6], value[7]) || \
        islessgreater(value[0], value[1]) || isunordered(value[6], value[7])) return 5; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 6; \
    if (!isunordered(value[5], value[7]) || !isunordered(value[7], value[5]) || \
        isgreater(value[5], value[7]) || isgreaterequal(value[7], value[5]) || \
        isless(value[5], value[7]) || islessequal(value[7], value[5]) || \
        islessgreater(value[5], value[7])) return 7; \
    if (fetestexcept(FE_INVALID)) return 8; \
    volatile type negative_nan = -(type)NAN, negative_infinity = -(type)INFINITY; \
    if (!signbit(negative_nan) || !isnan(negative_nan) || \
        !signbit(negative_infinity) || !isinf(negative_infinity)) return 11; \
    CHECK_COMPARE_ONCE(isunordered); \
    CHECK_COMPARE_ONCE(isgreater); \
    CHECK_COMPARE_ONCE(isgreaterequal); \
    CHECK_COMPARE_ONCE(isless); \
    CHECK_COMPARE_ONCE(islessequal); \
    CHECK_COMPARE_ONCE(islessgreater); \
    CHECK_CLASSIFY_ONCE(fpclassify); \
    CHECK_CLASSIFY_ONCE(signbit); \
    CHECK_CLASSIFY_ONCE(isfinite); \
    CHECK_CLASSIFY_ONCE(isnormal); \
    CHECK_CLASSIFY_ONCE(isinf); \
    CHECK_CLASSIFY_ONCE(isnan); \
} while (0)

int main(void)
{
    CHECK_TYPE(float, FLT_MIN, FLT_TRUE_MIN);
    CHECK_TYPE(double, DBL_MIN, DBL_TRUE_MIN);
    CHECK_TYPE(long double, LDBL_MIN, LDBL_TRUE_MIN);
    volatile long double extended = 1.0L + LDBL_EPSILON;
    volatile double one = 1.0;
    return !isgreater(extended, one) || !isless(one, extended);
}
