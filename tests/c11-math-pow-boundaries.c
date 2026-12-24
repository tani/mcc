#include <errno.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>

#pragma STDC FENV_ACCESS ON

/* Characterize the configured Linux libm choices as well as error reporting. */
#define CHECK(type, function) do { \
    type (*volatile operation)(type,type)=function; \
    volatile type bases[]={(type)0,(type)-0.0,(type)0,(type)-0.0,(type)-2}; \
    volatile type powers[]={(type)0,(type)0,(type)-1,(type)-3,(type)0.5}; \
    for(int i=0;i<5;i++) { \
        if(feclearexcept(FE_ALL_EXCEPT))return 2; \
        errno=0;volatile type result=operation(bases[i],powers[i]); \
        int error=errno,flags=fetestexcept(FE_INVALID|FE_DIVBYZERO); \
        int good=i<2 ? result==(type)1 && error==0 && !flags : \
                 i<4 ? isinf(result) && (!!signbit(result)==(i==3)) && \
                       error==ERANGE && (flags&FE_DIVBYZERO) && !(flags&FE_INVALID) : \
                       isnan(result) && error==EDOM && (flags&FE_INVALID) && !(flags&FE_DIVBYZERO); \
        if(!good) {printf("%s case %d errno=%d flags=%x\n",#function,i,error,flags);return 1;} \
    } \
} while(0)
int main(void)
{
    if(math_errhandling!=(MATH_ERRNO|MATH_ERREXCEPT))return 3;
    CHECK(float,powf);CHECK(double,pow);CHECK(long double,powl);
    return 0;
}
