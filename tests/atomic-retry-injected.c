#include <fenv.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>

#pragma STDC FENV_ACCESS ON

extern _Atomic(float) retry_float;
extern _Atomic(double) retry_double;
extern _Atomic(long double) retry_long_double;
extern int retry_attempts, retry_kind, retry_replacement;

#ifdef TEST_RETRY_HOOK
bool __mcc_atomic_compare(size_t, volatile void *, void *, const void *);
bool mcc_test_compare(size_t size, volatile void *object, void *expected, const void *desired)
{
    if (++retry_attempts == 1) {
        if (retry_kind == 0) atomic_store(&retry_float, (float)retry_replacement);
        else if (retry_kind == 1) atomic_store(&retry_double, (double)retry_replacement);
        else atomic_store(&retry_long_double, (long double)retry_replacement);
    }
    return __mcc_atomic_compare(size, object, expected, desired);
}
#else
_Atomic(float) retry_float;
_Atomic(double) retry_double;
_Atomic(long double) retry_long_double;
int retry_attempts, retry_kind, retry_replacement;

#define CHECK(object, type, kind, initial) do { \
    retry_kind = (kind); retry_replacement = !(initial); retry_attempts = 0; \
    atomic_store(&(object), (type)(initial)); \
    volatile type zero = 0; \
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INEXACT)) return 1; \
    type result = ((object) /= zero); \
    int flags = fetestexcept(FE_ALL_EXCEPT); \
    int expected = FE_INEXACT | ((initial) ? FE_INVALID : FE_DIVBYZERO); \
    if (retry_attempts != 2 || (flags & (FE_INEXACT | FE_INVALID | FE_DIVBYZERO)) != expected || \
        ((initial) ? !isnan(result) : !isinf(result))) return 2; \
} while (0)

int main(void)
{
    fenv_t saved;
    if (fegetenv(&saved)) return 3;
    const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    for (unsigned i = 0; i < sizeof modes / sizeof *modes; ++i) {
        if (fesetround(modes[i])) return 4;
        CHECK(retry_float, float, 0, 0);
        CHECK(retry_float, float, 0, 1);
        CHECK(retry_double, double, 1, 0);
        CHECK(retry_double, double, 1, 1);
        CHECK(retry_long_double, long double, 2, 0);
        CHECK(retry_long_double, long double, 2, 1);
        if (fegetround() != modes[i]) return 5;
    }
    return fesetenv(&saved) != 0;
}
#endif
