#include <fenv.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON

_Static_assert(_Generic(INFINITY, float: 1, default: 0), "INFINITY type");
_Static_assert(_Generic(HUGE_VALF, float: 1, default: 0), "HUGE_VALF type");
_Static_assert(_Generic(HUGE_VAL, double: 1, default: 0), "HUGE_VAL type");
_Static_assert(_Generic(HUGE_VALL, long double: 1, default: 0), "HUGE_VALL type");

static const float static_f = 0x1p-200f;
static const double static_d = 0x1p-1200;
static const long double static_l = 0x1p-17000L;

int main(void)
{
    if (feclearexcept(FE_ALL_EXCEPT)) return 1;
    volatile float f = 0x1p-200f, infinity = INFINITY, huge_f = HUGE_VALF;
    volatile double d = 0x1p-1200, huge_d = HUGE_VAL;
    volatile long double l = 0x1p-17000L, huge_l = HUGE_VALL;
    volatile float edge_f = 0x1.000001p-150f;
    volatile double edge_d = 0x1.0000000000001p-1075;
    float copy_f = edge_f;
    double copy_d = edge_d;
    uint32_t bits_f;
    uint64_t bits_d;
    memcpy(&bits_f, &copy_f, sizeof bits_f);
    memcpy(&bits_d, &copy_d, sizeof bits_d);
    if (fetestexcept(FE_ALL_EXCEPT)) return 2;
    if (f != static_f || d != static_d || l != static_l) return 3;
    if (!isinf(infinity) || !isinf(huge_f) || !isinf(huge_d) || !isinf(huge_l) ||
        signbit(infinity) || signbit(huge_f) || signbit(huge_d) || signbit(huge_l)) return 4;
    if (bits_f != UINT32_C(1) || bits_d != UINT64_C(1)) return 5;
    return 0;
}
