#include <errno.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>

#pragma STDC FENV_ACCESS ON

#define CHECK(type, function, acos_function) do { \
    type (*volatile operation)(type,type)=function; \
    type (*volatile get_pi)(type)=acos_function; \
    volatile type zero=(type)0, negative_zero=(type)-0.0, negative_one=(type)-1; \
    volatile type pi=get_pi(negative_one); \
    for(int i=0;i<4;i++) { \
        if(feclearexcept(FE_ALL_EXCEPT))return 2; \
        errno=0;volatile type result=operation(i&2?negative_zero:zero,i&1?negative_zero:zero); \
        int error=errno,flags=fetestexcept(FE_INVALID|FE_DIVBYZERO); \
        if(error || flags || (!!signbit(result)!=!!(i&2)) || \
           ((i&1) ? (i&2 ? result!=-pi : result!=pi) : result!=(type)0)) { \
            printf("%s case %d errno=%d flags=%x sign=%d\n",#function,i,error,flags,!!signbit(result));return 1; \
        } \
    } \
} while(0)
int main(void)
{
    CHECK(float,atan2f,acosf);CHECK(double,atan2,acos);CHECK(long double,atan2l,acosl);
    return 0;
}
