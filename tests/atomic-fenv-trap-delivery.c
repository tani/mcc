#include <fenv.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

/* This target-specific test uses glibc exception controls and checks division
   by zero only when the target delivers an enabled trap for ordinary division. */
int feenableexcept(int);
int fedisableexcept(int);

#pragma STDC FENV_ACCESS ON

static void trap_handler(int signal_number)
{
    (void)signal_number;
    _Exit(99);
}

static void attempt(int precision, int atomic_update)
{
    if (signal(SIGFPE, trap_handler) == SIG_ERR) _Exit(78);
    if (fedisableexcept(FE_ALL_EXCEPT) < 0 || feclearexcept(FE_ALL_EXCEPT) ||
        feenableexcept(FE_DIVBYZERO) < 0) _Exit(77);
    if (precision == 0) {
        volatile float one = 1.0f, zero = 0.0f, result;
        if (atomic_update) { volatile _Atomic(float) value = ATOMIC_VAR_INIT(1.0f); result = (value /= zero); }
        else result = one / zero;
        (void)result;
    } else if (precision == 1) {
        volatile double one = 1.0, zero = 0.0, result;
        if (atomic_update) { volatile _Atomic(double) value = ATOMIC_VAR_INIT(1.0); result = (value /= zero); }
        else result = one / zero;
        (void)result;
    } else {
        volatile long double one = 1.0L, zero = 0.0L, result;
        if (atomic_update) { volatile _Atomic(long double) value = ATOMIC_VAR_INIT(1.0L); result = (value /= zero); }
        else result = one / zero;
        (void)result;
    }
    _Exit(0);
}

static int outcome(int precision, int atomic_update)
{
    pid_t child = fork();
    if (child < 0) return -1;
    if (!child) attempt(precision, atomic_update);
    int status;
    if (waitpid(child, &status, 0) != child) return -1;
    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGFPE) return 1;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 99) return 1;
    if (WIFEXITED(status) && WEXITSTATUS(status) == 77) return 0;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

int main(void)
{
    int skipped = 0;
    for (int precision = 0; precision < 3; ++precision) {
        int baseline = outcome(precision, 0);
        if (baseline < 0) return 1;
        if (!baseline) { ++skipped; continue; }
        int atomic = outcome(precision, 1);
        if (atomic != 1) {
            printf("ordinary division traps, atomic division does not (precision %d)\n", precision);
            return 2;
        }
    }
    if (skipped) {
        printf("ordinary division does not deliver an enabled trap for %d precision(s)\n", skipped);
        return 77;
    }
    return 0;
}
