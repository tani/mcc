#include <fenv.h>
#include <float.h>
#include <math.h>

/* No FENV_ACCESS pragma: mcc selects ON as its implementation default. */
#define CHECK(type, one, epsilon, upward) do { \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    volatile type result = (one) + (epsilon) / 2; \
    int flags = fetestexcept(FE_ALL_EXCEPT); \
    if (result != ((upward) ? (one) + (epsilon) : (one)) || \
        !(flags & FE_INEXACT) || (flags & (FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW))) \
        return 2; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 3; \
    volatile type zero = (one) - (one); \
    if (zero != (type)0 || !!signbit(zero) != !(upward) || fetestexcept(FE_ALL_EXCEPT)) return 4; \
} while (0)

static int check(int mode)
{
    if (fesetround(mode)) return 5;
    int upward = mode == FE_UPWARD;
    CHECK(float, 1.0f, FLT_EPSILON, upward);
    CHECK(double, 1.0, DBL_EPSILON, upward);
    CHECK(long double, 1.0L, LDBL_EPSILON, upward);
    return 0;
}

int main(void)
{
    int original = fegetround();
    if (original < 0) return 6;
    int up = check(FE_UPWARD), down = check(FE_DOWNWARD);
    if (fesetround(original)) return 7;
    return up ? up : down;
}
