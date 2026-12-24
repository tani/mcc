#include <errno.h>
#include <fenv.h>
#include <math.h>
#include <stdio.h>

#pragma STDC FENV_ACCESS ON

#define CHECK(type, function) do { \
    type (*volatile operation)(type,type) = function; \
    volatile type numerators[] = {(type)1, (type)-1, (type)INFINITY}; \
    volatile type denominators[] = {(type)0, (type)-0.0, (type)2}; \
    for (int i=0;i<3;i++) { \
        if(feclearexcept(FE_ALL_EXCEPT))return 2; \
        errno=0; volatile type result=operation(numerators[i],denominators[i]); \
        int error=errno, invalid=fetestexcept(FE_INVALID); \
        if(!isnan(result) || ((math_errhandling&MATH_ERRNO) && error!=EDOM) || \
           ((math_errhandling&MATH_ERREXCEPT) && !invalid)) { \
            printf("%s case %d nan=%d errno=%d invalid=%d mode=%d\n", \
                   #function,i,!!isnan(result),error,!!invalid,math_errhandling);return 1; \
        } \
    } \
} while(0)
int main(void)
{
    if (math_errhandling != (MATH_ERRNO | MATH_ERREXCEPT)) return 3;
    CHECK(float,fmodf); CHECK(double,fmod); CHECK(long double,fmodl);
    CHECK(float,remainderf); CHECK(double,remainder); CHECK(long double,remainderl);
    return 0;
}
