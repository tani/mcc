#include <limits.h>
#include <stdio.h>

_Static_assert(-7 / 3 == -2 && -7 % 3 == -1, "negative dividend");
_Static_assert(7 / -3 == -2 && 7 % -3 == 1, "negative divisor");
_Static_assert(-7 / -3 == 2 && -7 % -3 == -1, "both negative");
_Static_assert((-7 >> 1) == -4, "signed right shift on supported targets");
_Static_assert((INT_MIN >> 31) == -1 && (INT_MIN >> 30) == -2,
               "int minimum right shift");
_Static_assert((LONG_MIN >> 63) == -1 && (LONG_MIN >> 62) == -2,
               "long minimum right shift");
_Static_assert((LLONG_MIN >> 63) == -1 && (-1LL >> 63) == -1,
               "long long right shift");
_Static_assert((UINT_MAX >> 1) == UINT_MAX / 2, "unsigned shift");
_Static_assert((ULLONG_MAX >> 1) == ULLONG_MAX / 2, "wide unsigned shift");
_Static_assert((signed char)UCHAR_MAX == -1, "signed char conversion");
_Static_assert((short)USHRT_MAX == -1, "short conversion");
_Static_assert((int)UINT_MAX == -1, "int conversion");
_Static_assert((long)ULONG_MAX == -1, "long conversion");
_Static_assert((long long)ULLONG_MAX == -1, "long long conversion");

static int signed_conversions(void)
{
    volatile unsigned long long all = ULLONG_MAX;
    volatile unsigned long long sign32 = 0x80000000ULL;
    volatile int below_char = -129, below_short = -32769;
    return (signed char)all != -1 || (short)all != -1 || (int)all != -1 ||
           (long)all != -1 || (long long)all != -1 || (int)sign32 != INT_MIN ||
           (signed char)below_char != SCHAR_MAX || (short)below_short != SHRT_MAX;
}

#define SIGNED_CASES(type, minimum, maximum) do { \
    const type values[] = {minimum, (minimum) + 1, -100, -7, -1, 0, 1, 7, 100, maximum}; \
    const type divisors[] = {-7, -3, -1, 1, 3, 7}; \
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) { \
        for (unsigned j = 0; j < sizeof divisors / sizeof *divisors; j++) { \
            volatile type a = values[i], b = divisors[j]; \
            if (a == (minimum) && b == -1) continue; \
            type q = a / b, r = a % b; \
            if (q * b + r != a || (r != 0 && ((r < 0) != (a < 0))) || \
                r <= -7 || r >= 7) return 1; \
            printf("%lld:%lld;", (long long)q, (long long)r); \
        } \
    } \
} while (0)

#define UNSIGNED_CASES(type, maximum) do { \
    const type values[] = {0, 1, 7, (maximum) / 2, (maximum) - 1, maximum}; \
    const type divisors[] = {1, 2, 3, 7, maximum}; \
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) { \
        for (unsigned j = 0; j < sizeof divisors / sizeof *divisors; j++) { \
            volatile type a = values[i], b = divisors[j]; \
            type q = a / b, r = a % b; \
            if (q * b + r != a || r >= b) return 2; \
            printf("%llu:%llu;", (unsigned long long)q, (unsigned long long)r); \
        } \
    } \
} while (0)

#define SHIFT_CASES(type, maximum) do { \
    const type values[] = {0, 1, 3, (maximum) / 2, maximum}; \
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) { \
        for (unsigned j = 0; j < sizeof(type) * CHAR_BIT; j++) { \
            volatile type value = values[i]; \
            volatile unsigned count = j; \
            type left = value, right = value; \
            for (unsigned k = 0; k < j; k++) { left *= 2; right /= 2; } \
            if ((value << count) != left || (value >> count) != right) return 3; \
        } \
    } \
} while (0)

#define NEGATIVE_SHIFT_CASES(type, unsigned_type, minimum) do { \
    const type values[] = {minimum, (minimum) + 1, -1234567, -257, -7, -2, -1}; \
    for (unsigned i = 0; i < sizeof values / sizeof *values; i++) { \
        for (unsigned j = 0; j < sizeof(type) * CHAR_BIT; j++) { \
            volatile type value = values[i]; \
            volatile unsigned count = j; \
            unsigned_type magnitude = (unsigned_type)(-(value + 1)); \
            type expected = -1 - (type)(magnitude >> count); \
            if ((value >> count) != expected) return 5; \
        } \
    } \
} while (0)

int main(void)
{
    if (signed_conversions()) return 4;
    SIGNED_CASES(int, INT_MIN, INT_MAX);
    SIGNED_CASES(long, LONG_MIN, LONG_MAX);
    SIGNED_CASES(long long, LLONG_MIN, LLONG_MAX);
    UNSIGNED_CASES(unsigned int, UINT_MAX);
    UNSIGNED_CASES(unsigned long, ULONG_MAX);
    UNSIGNED_CASES(unsigned long long, ULLONG_MAX);
    SHIFT_CASES(unsigned int, UINT_MAX);
    SHIFT_CASES(unsigned long, ULONG_MAX);
    SHIFT_CASES(unsigned long long, ULLONG_MAX);
    NEGATIVE_SHIFT_CASES(int, unsigned int, INT_MIN);
    NEGATIVE_SHIFT_CASES(long, unsigned long, LONG_MIN);
    NEGATIVE_SHIFT_CASES(long long, unsigned long long, LLONG_MIN);
    volatile int negative = -7;
    volatile unsigned shift = 1;
    /* Negative signed right shift is implementation-defined on these targets. */
    printf("%d", negative >> shift);
    return 0;
}
