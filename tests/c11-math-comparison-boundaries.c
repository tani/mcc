#include <fenv.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON

_Static_assert(sizeof(float) == sizeof(uint32_t) && sizeof(double) == sizeof(uint64_t) &&
               FLT_RADIX == 2 && FLT_MANT_DIG == 24 && DBL_MANT_DIG == 53,
               "random finite-bit generator requires binary32 and binary64");

/* Expected order: -inf < -1 < either signed zero < 1 < +inf; NaN is unordered. */
#define CHECK(left_type, right_type) do { \
    volatile left_type left[]={-(left_type)INFINITY,(left_type)-1,(left_type)-0.0, \
                               (left_type)0,(left_type)1,(left_type)INFINITY,(left_type)NAN}; \
    volatile right_type right[]={-(right_type)INFINITY,(right_type)-1,(right_type)-0.0, \
                                 (right_type)0,(right_type)1,(right_type)INFINITY,(right_type)NAN}; \
    const int ranks[]={0,1,2,2,3,4,5}; \
    for(int i=0;i<7;i++)for(int j=0;j<7;j++) { \
        int unordered=i==6||j==6,lc=0,rc=0; \
        if(feclearexcept(FE_ALL_EXCEPT))return 2; \
        int got[]={isunordered((++lc,left[i]),(++rc,right[j])), \
                   isgreater((++lc,left[i]),(++rc,right[j])), \
                   isgreaterequal((++lc,left[i]),(++rc,right[j])), \
                   isless((++lc,left[i]),(++rc,right[j])), \
                   islessequal((++lc,left[i]),(++rc,right[j])), \
                   islessgreater((++lc,left[i]),(++rc,right[j]))}; \
        const int expected[]={unordered,!unordered&&ranks[i]>ranks[j], \
                              !unordered&&ranks[i]>=ranks[j],!unordered&&ranks[i]<ranks[j], \
                              !unordered&&ranks[i]<=ranks[j],!unordered&&ranks[i]!=ranks[j]}; \
        for(int k=0;k<6;k++)if(!!got[k]!=expected[k]) { \
            printf("%s/%s pair %d/%d op %d got %d expected %d\n", \
                   #left_type,#right_type,i,j,k,got[k],expected[k]);return 1; \
        } \
        if(lc!=6 || rc!=6 || fetestexcept(FE_INVALID)) { \
            printf("%s/%s pair %d/%d eval %d/%d invalid %d\n", \
                   #left_type,#right_type,i,j,lc,rc,!!fetestexcept(FE_INVALID));return 1; \
        } \
    } \
} while(0)
#define ROW(type) CHECK(type,float);CHECK(type,double);CHECK(type,long double)

static uint32_t random_state = UINT32_C(0x6a09e667);
static uint32_t next_random(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}
static float finite_float(void)
{
    uint32_t bits = next_random();
    if ((bits & UINT32_C(0x7f800000)) == UINT32_C(0x7f800000))
        bits ^= UINT32_C(0x00800000);
    float value;
    memcpy(&value, &bits, sizeof value);
    return value;
}
static double finite_double(void)
{
    uint64_t bits = ((uint64_t)next_random() << 32) | next_random();
    if ((bits & UINT64_C(0x7ff0000000000000)) == UINT64_C(0x7ff0000000000000))
        bits ^= UINT64_C(0x0010000000000000);
    double value;
    memcpy(&value, &bits, sizeof value);
    return value;
}
static long double finite_long_double(void)
{
    long double value = 1.0L + (long double)(next_random() & 65535u) / 65536.0L;
    int exponent = (int)(next_random() % 32001u) - 16000;
    if (next_random() & 1u) value = -value;
    return ldexpl(value, exponent);
}

/* For finite operands the ordinary comparison operators are an independent
   statement of the six macros' specified results. */
#define CHECK_FINITE(left, right) do { \
    int expected[] = {(left) > (right), (left) >= (right), (left) < (right), \
                      (left) <= (right), (left) != (right), 0}; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 2; \
    int got[] = {isgreater((left), (right)), isgreaterequal((left), (right)), \
                 isless((left), (right)), islessequal((left), (right)), \
                 islessgreater((left), (right)), isunordered((left), (right))}; \
    for (int k = 0; k < 6; ++k) if (!!got[k] != expected[k]) { \
        printf("finite pair %d, operation %d\n", i, k); return 3; \
    } \
    if (fetestexcept(FE_INVALID)) return 4; \
} while (0)

int main(void)
{
    ROW(float);ROW(double);ROW(long double);
    for (int i = 0; i < 1024; ++i) {
        volatile float fa = finite_float(), fb = finite_float();
        volatile double da = finite_double(), db = finite_double();
        volatile long double la = finite_long_double(), lb = finite_long_double();
        CHECK_FINITE(fa, fb); CHECK_FINITE(fa, db); CHECK_FINITE(fa, lb);
        CHECK_FINITE(da, fb); CHECK_FINITE(da, db); CHECK_FINITE(da, lb);
        CHECK_FINITE(la, fb); CHECK_FINITE(la, db); CHECK_FINITE(la, lb);
    }
    return 0;
}
