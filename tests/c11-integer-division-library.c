#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

/* An unsigned restoring division oracle uses shifts and subtraction, not the
   signed division or remainder operators exercised by the library functions. */
static uintmax_t magnitude(intmax_t value)
{
    return value < 0 ? (uintmax_t)0 - (uintmax_t)value : (uintmax_t)value;
}

static intmax_t signed_magnitude(uintmax_t value, int negative)
{
    if (!value) return 0;
    return negative ? -(intmax_t)(value - 1) - 1 : (intmax_t)value;
}

static void oracle(intmax_t numerator, intmax_t denominator, intmax_t *q, intmax_t *r)
{
    uintmax_t a=magnitude(numerator), b=magnitude(denominator), quotient=0, remainder=0;
    for (unsigned i=sizeof a * CHAR_BIT; i>0; --i) {
        remainder=(remainder << 1) | ((a >> (i-1)) & 1);
        if (remainder >= b) { remainder-=b; quotient |= (uintmax_t)1 << (i-1); }
    }
    *q=signed_magnitude(quotient, (numerator<0)!=(denominator<0));
    *r=signed_magnitude(remainder, numerator<0);
}

/* Skip only the C-undefined MIN/-1 and zero-divisor combinations. */
#define CHECK(type, result_type, function, minimum, maximum) do { \
    const type numerators[] = { (minimum), (minimum)+1, (minimum)/2, -1001, -101, \
        -10, -3, -2, -1, 0, 1, 2, 3, 10, 101, 1001, (maximum)/2, (maximum)-1, (maximum) }; \
    const type divisors[] = { (minimum), -1001, -101, -10, -3, -2, -1, 1, 2, 3, \
        10, 101, 1001, (maximum) }; \
    result_type (*volatile call)(type, type) = (function); \
    for (size_t i=0; i<sizeof numerators/sizeof *numerators; ++i) \
        for (size_t j=0; j<sizeof divisors/sizeof *divisors; ++j) { \
            volatile type a=numerators[i], b=divisors[j]; \
            if (a==(minimum) && b==-1) continue; \
            intmax_t q, r; oracle((intmax_t)a, (intmax_t)b, &q, &r); \
            result_type direct=(function)(a,b), indirect=call(a,b); \
            if (direct.quot!=q || direct.rem!=r || indirect.quot!=q || indirect.rem!=r || \
                a/b!=q || a%b!=r || direct.quot*b+direct.rem!=a || (r && ((r<0)!=(a<0)))) { \
                printf("%s: a=%jd b=%jd q=%jd r=%jd\n", #function, \
                       (intmax_t)a, (intmax_t)b, (intmax_t)direct.quot, (intmax_t)direct.rem); \
                return 1; \
            } \
        } \
} while (0)

#define CHECK_ABS(type, function, maximum) do { \
    type (*volatile call)(type)=(function); \
    const type values[]={-(maximum), -1001, -1, 0, 1, 1001, (maximum)}; \
    for(size_t i=0;i<sizeof values/sizeof *values;i++) { \
        volatile type value=values[i]; type expected=value<0?-value:value; \
        if ((function)(value)!=expected || call(value)!=expected) return 2; \
    } \
} while (0)

int main(void)
{
    CHECK(int, div_t, div, INT_MIN, INT_MAX);
    CHECK(long, ldiv_t, ldiv, LONG_MIN, LONG_MAX);
    CHECK(long long, lldiv_t, lldiv, LLONG_MIN, LLONG_MAX);
    CHECK(intmax_t, imaxdiv_t, imaxdiv, INTMAX_MIN, INTMAX_MAX);
    CHECK_ABS(int, abs, INT_MAX);
    CHECK_ABS(long, labs, LONG_MAX);
    CHECK_ABS(long long, llabs, LLONG_MAX);
    CHECK_ABS(intmax_t, imaxabs, INTMAX_MAX);
    return 0;
}
