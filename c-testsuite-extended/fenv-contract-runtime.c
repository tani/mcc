#include <fenv.h>
#include <float.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC FP_CONTRACT ON

/* The product rounds to one, whereas a fused multiply-subtract is nonzero. */
#define CHECK(type, epsilon) do { \
    volatile type a = (type)1 + (epsilon), b = (type)1 - (epsilon) / 2; \
    if (feclearexcept(FE_ALL_EXCEPT)) return 1; \
    volatile type value = a * b - (type)1; \
    if (value != 0 || !(fetestexcept(FE_INEXACT) & FE_INEXACT)) return 2; \
} while (0)

#define CHECK_ALL() do { \
    CHECK(float, FLT_EPSILON); \
    CHECK(double, DBL_EPSILON); \
    CHECK(long double, LDBL_EPSILON); \
} while (0)

#define STATIC_RESULTS(name) \
    static float name##_f = (1.0f + FLT_EPSILON) * (1.0f - FLT_EPSILON / 2) - 1.0f; \
    static double name##_d = (1.0 + DBL_EPSILON) * (1.0 - DBL_EPSILON / 2) - 1.0; \
    static long double name##_l = (1.0L + LDBL_EPSILON) * (1.0L - LDBL_EPSILON / 2) - 1.0L
#define CHECK_STATIC(name) (name##_f != 0 || name##_d != 0 || name##_l != 0)

STATIC_RESULTS(on);
static int on(void)
{
    CHECK_ALL();
    return 0;
}

#pragma STDC FP_CONTRACT OFF
STATIC_RESULTS(off);
static int off(void)
{
    CHECK_ALL();
    {
        _Pragma("STDC FP_CONTRACT ON")
        CHECK_ALL();
    }
    CHECK_ALL();
    return 0;
}

#pragma STDC FP_CONTRACT DEFAULT
STATIC_RESULTS(default_state);
static int default_state(void)
{
    CHECK_ALL();
    return 0;
}

int main(void)
{
    fenv_t original;
    if (fegetenv(&original) || fesetround(FE_TONEAREST)) return 3;
    int failed = CHECK_STATIC(on) || CHECK_STATIC(off) || CHECK_STATIC(default_state) ||
                 on() || off() || default_state();
    return fesetenv(&original) || failed;
}
