#include <fenv.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON

#define UNORDERED(left, right) do { \
    if (!isunordered((left), (right)) || isgreater((left), (right)) || \
        isgreaterequal((left), (right)) || isless((left), (right)) || \
        islessequal((left), (right)) || islessgreater((left), (right))) return 2; \
} while (0)

#define CHECK(left_type, right_type) do { \
    volatile left_type left_nan = (left_type)NAN, left_one = 1, left_zero = 0; \
    volatile right_type right_nan = (right_type)NAN, right_one = 1, right_zero = 0; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    UNORDERED(left_nan, right_one); UNORDERED(left_one, right_nan); \
    UNORDERED(left_nan, right_nan); \
    if (fetestexcept(FE_INVALID)) return 4; \
    if (!isgreater(left_one, right_zero) || !isgreaterequal(left_one, right_one) || \
        !isless(left_zero, right_one) || !islessequal(left_one, right_one) || \
        !islessgreater(left_zero, right_one) || isunordered(left_zero, right_zero)) return 5; \
    int left_calls = 0, right_calls = 0; \
    if (!isless((++left_calls, left_zero), (++right_calls, right_one)) || \
        left_calls != 1 || right_calls != 1) return 6; \
} while (0)

#define ROW(type) do { \
    CHECK(type, float); CHECK(type, double); CHECK(type, long double); \
} while (0)

int main(void)
{
    ROW(float);
    ROW(double);
    ROW(long double);
#ifdef MCC_TEST_SIGNALING_NAN
    /* IEEE signaling NaNs must be classified before the narrower operand is
       converted to the wider comparison type. */
    uint32_t fbits = UINT32_C(0x7f800001);
    uint64_t dbits = UINT64_C(0x7ff0000000000001);
    uint64_t lbits[2] = {1, UINT64_C(0x7fff000000000000)};
#if LDBL_MANT_DIG == 64
    lbits[0] = UINT64_C(0x8000000000000001);
    lbits[1] = 0x7fff;
#endif
    float fsnan;
    double dsnan;
    long double lsnan;
    memcpy(&fsnan, &fbits, sizeof fsnan);
    memcpy(&dsnan, &dbits, sizeof dsnan);
    memcpy(&lsnan, lbits, sizeof lsnan);
    volatile float f = 1.0f;
    volatile double d = 1.0;
    volatile long double l = 1.0L;
    if (feclearexcept(FE_ALL_EXCEPT)) return 7;
    UNORDERED(fsnan, d); UNORDERED(d, fsnan);
    UNORDERED(fsnan, l); UNORDERED(l, fsnan);
    UNORDERED(dsnan, l); UNORDERED(l, dsnan);
    UNORDERED(lsnan, f); UNORDERED(f, lsnan);
    UNORDERED(lsnan, d); UNORDERED(d, lsnan);
    UNORDERED(lsnan, l); UNORDERED(l, lsnan);
    if (fetestexcept(FE_INVALID)) return 8;
#endif
    return 0;
}
