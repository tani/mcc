#include <fenv.h>
#include <math.h>

#pragma STDC FENV_ACCESS ON

/* The configured targets provide quiet NaNs and signed zero. */
#define CHECK(type) do { \
    volatile type nan_value = (type)NAN, one = 1, zero = 0, negative_zero = -zero; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    if (nan_value == nan_value || !(nan_value != nan_value) || \
        !(_Bool)nan_value || !nan_value || zero != negative_zero || \
        zero < negative_zero || zero > negative_zero) return 2; \
    if (fetestexcept(FE_INVALID)) return 3; \
    if (nan_value < one || nan_value <= one || nan_value > one || nan_value >= one || \
        one < nan_value || one <= nan_value || one > nan_value || one >= nan_value) return 4; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 5; \
    if ((nan_value < one) && (one / zero)) return 6; \
    if (fetestexcept(FE_DIVBYZERO)) return 7; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 8; \
    if (!isunordered(nan_value, one) || isgreater(nan_value, one) || \
        isgreaterequal(nan_value, one) || isless(nan_value, one) || \
        islessequal(nan_value, one) || islessgreater(nan_value, one)) return 9; \
    if (fetestexcept(FE_INVALID)) return 10; \
} while (0)

int main(void)
{
    CHECK(float);
    CHECK(double);
    CHECK(long double);
    return 0;
}
