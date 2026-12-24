#include <float.h>
#include <math.h>
#include <stdio.h>

/* Every power of two from the least subnormal through the largest finite
   power has an exact frexp representation and exact inverse scaling. */
#define CHECK(type, suffix, min_exp, max_exp, digits) do { \
    for (int k=(min_exp)-(digits); k<(max_exp); ++k) { \
        volatile type magnitude=scalbn##suffix((type)1, k); \
        if (!(magnitude>(type)0)) { printf(#suffix " missing exponent %d\n",k); return 1; } \
        for (int sign=0; sign<2; ++sign) { \
            volatile type value=sign ? -magnitude : magnitude; \
            int exponent=0; type fraction=frexp##suffix(value, &exponent); \
            if (exponent!=k+1 || fraction!=(sign ? (type)-0.5 : (type)0.5) || \
                ilogb##suffix(value)!=k || logb##suffix(value)!=(type)k || \
                ldexp##suffix(fraction, exponent)!=value || \
                scalbn##suffix(fraction, exponent)!=value || \
                scalbln##suffix(fraction, (long)exponent)!=value) { \
                printf(#suffix " exponent %d sign %d: returned exponent %d\n",k,sign,exponent); \
                return 2; \
            } \
            if (k>=(min_exp)-1) { \
                volatile type nonpower=value*(type)1.5; \
                if (ilogb##suffix(nonpower)!=k || logb##suffix(nonpower)!=(type)k) { \
                    printf(#suffix " non-power exponent %d sign %d\n",k,sign); return 4; \
                } \
            } \
        } \
    } \
    const type values[]={ (type)0, (type)-0.0, (type)3.75, (type)-3.75, (type)3, (type)-3 }; \
    const type wholes[]={ (type)0, (type)-0.0, (type)3, (type)-3, (type)3, (type)-3 }; \
    const type parts[]={ (type)0, (type)-0.0, (type)0.75, (type)-0.75, (type)0, (type)-0.0 }; \
    for (unsigned i=0;i<sizeof values/sizeof *values;++i) { \
        volatile type input=values[i]; type whole=(type)99; \
        type part=modf##suffix(input, &whole); \
        if (whole!=wholes[i] || part!=parts[i] || \
            !!signbit(whole)!=!!signbit(wholes[i]) || !!signbit(part)!=!!signbit(parts[i])) { \
            printf(#suffix " modf case %u failed\n",i); return 3; \
        } \
    } \
} while (0)
int main(void)
{
    CHECK(float, f, FLT_MIN_EXP, FLT_MAX_EXP, FLT_MANT_DIG);
    CHECK(double, , DBL_MIN_EXP, DBL_MAX_EXP, DBL_MANT_DIG);
    CHECK(long double, l, LDBL_MIN_EXP, LDBL_MAX_EXP, LDBL_MANT_DIG);
    return 0;
}
