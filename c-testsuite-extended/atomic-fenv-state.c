#include <fenv.h>
#include <stdalign.h>

/* Exercise the runtime's retry boundary deterministically, complementing the
   contended C expression test where failed compare-exchanges are timing dependent. */
void __mcc_fenv_hold(void *);
void __mcc_fenv_finish(void *, int);

static int check(int mode)
{
    alignas(8) unsigned char state[32];
    if (fesetround(mode) || feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INVALID)) return 1;
    __mcc_fenv_hold(state);
    if (fegetround() != mode || fetestexcept(FE_ALL_EXCEPT)) return 2;
    if (feraiseexcept(FE_DIVBYZERO)) return 3;
    __mcc_fenv_finish(state, 0);
    if (fegetround() != mode ||
        (fetestexcept(FE_INVALID | FE_DIVBYZERO) != FE_INVALID)) return 4;
    __mcc_fenv_hold(state);
    if (feraiseexcept(FE_DIVBYZERO)) return 5;
    __mcc_fenv_finish(state, 1);
    if (fegetround() != mode ||
        (fetestexcept(FE_INVALID | FE_DIVBYZERO) != (FE_INVALID | FE_DIVBYZERO))) return 6;

    /* On x86-64 long-double arithmetic uses x87 rather than the SSE status. */
    volatile long double one = 1.0L, zero = 0.0L, result;
    if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INVALID)) return 7;
    __mcc_fenv_hold(state);
    result = one / zero;
    if (!fetestexcept(FE_DIVBYZERO) || result <= 0) return 8;
    __mcc_fenv_finish(state, 0);
    if (fetestexcept(FE_INVALID | FE_DIVBYZERO) != FE_INVALID) return 9;
    __mcc_fenv_hold(state);
    result = one / zero;
    __mcc_fenv_finish(state, 1);
    if (result <= 0 || fegetround() != mode ||
        fetestexcept(FE_INVALID | FE_DIVBYZERO) != (FE_INVALID | FE_DIVBYZERO)) return 10;
    return 0;
}

int main(void)
{
    fenv_t saved;
    if (fegetenv(&saved)) return 1;
    int failed = check(FE_TONEAREST) || check(FE_UPWARD) ||
                 check(FE_DOWNWARD) || check(FE_TOWARDZERO);
    if (fesetenv(&saved)) return 2;
    return failed ? 3 : 0;
}
