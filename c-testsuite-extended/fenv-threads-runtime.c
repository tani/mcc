#include <fenv.h>
#include <float.h>
#include <stdatomic.h>
#include <threads.h>

#pragma STDC FENV_ACCESS ON

enum { rounds = 64 };
static atomic_int ready[2];

struct thread_arg { int index, mode; };
struct inheritance_arg { int mode, flags; };

/* A grandchild must inherit the creating thread's current environment, and
   subsequently changing its environment must not modify the parent's. */
static int grandchild(void *pointer)
{
    struct inheritance_arg *arg = pointer;
    if (fegetround() != arg->mode ||
        (fetestexcept(FE_ALL_EXCEPT) & FE_ALL_EXCEPT) != arg->flags) return 1;
    if (fesetround(FE_TONEAREST) || feclearexcept(FE_ALL_EXCEPT)) return 2;
    if (feraiseexcept(FE_OVERFLOW)) return 3;
    return fegetround() != FE_TONEAREST || !fetestexcept(FE_OVERFLOW);
}

static int parent(void *pointer)
{
    struct inheritance_arg *arg = pointer;
    if (fegetround() != arg->mode ||
        (fetestexcept(FE_ALL_EXCEPT) & FE_ALL_EXCEPT) != arg->flags) return 1;
    thrd_t child;
    if (thrd_create(&child, grandchild, arg) != thrd_success) return 2;
    int result;
    if (thrd_join(child, &result) != thrd_success || result) return 3;
    return fegetround() != arg->mode ||
           (fetestexcept(FE_ALL_EXCEPT) & FE_ALL_EXCEPT) != arg->flags;
}

static int check_inheritance(void)
{
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    const int flags[] = {0, FE_INVALID, FE_DIVBYZERO | FE_INEXACT, FE_UNDERFLOW};
    for (int i = 0; i < 4; ++i) {
        if (fesetround(modes[i]) || feclearexcept(FE_ALL_EXCEPT) ||
            (flags[i] && feraiseexcept(flags[i]))) return 1;
        struct inheritance_arg arg = {modes[i], fetestexcept(FE_ALL_EXCEPT)};
        thrd_t thread;
        if (thrd_create(&thread, parent, &arg) != thrd_success) return 2;
        int result;
        if (thrd_join(thread, &result) != thrd_success || result) return 3;
        if (fegetround() != arg.mode || fetestexcept(FE_ALL_EXCEPT) != arg.flags) return 4;
    }
    return 0;
}

#define CHECK_ROUND(type, epsilon, upward) do { \
    volatile type one = 1, half = (epsilon) / 2; \
    volatile type result = one + half; \
    if (result != ((upward) ? one + (epsilon) : one)) failed = 1; \
} while (0)

static int worker(void *pointer)
{
    struct thread_arg *arg = pointer;
    int failed = fegetround() != FE_TONEAREST ||
                 !(fetestexcept(FE_INVALID) & FE_INVALID) || fetestexcept(FE_INEXACT);
    if (fesetround(arg->mode)) failed = 1;
    for (int i = 1; i <= rounds; ++i) {
        if (feclearexcept(FE_ALL_EXCEPT)) failed = 1;
        atomic_store(&ready[arg->index], i);
        while (atomic_load(&ready[1 - arg->index]) < i) thrd_yield();
        if (fegetround() != arg->mode) failed = 1;
        int upward = arg->mode == FE_UPWARD;
        CHECK_ROUND(float, FLT_EPSILON, upward);
        CHECK_ROUND(double, DBL_EPSILON, upward);
        CHECK_ROUND(long double, LDBL_EPSILON, upward);
        if (!(fetestexcept(FE_INEXACT) & FE_INEXACT)) failed = 1;
    }
    return failed;
}

int main(void)
{
    fenv_t original;
    if (fegetenv(&original) || check_inheritance() || fesetround(FE_TONEAREST) ||
        feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_INVALID)) return 1;
    struct thread_arg args[] = {{0, FE_UPWARD}, {1, FE_DOWNWARD}};
    thrd_t threads[2];
    if (thrd_create(&threads[0], worker, &args[0]) != thrd_success) return 2;
    if (thrd_create(&threads[1], worker, &args[1]) != thrd_success) return 3;
    int first, second;
    if (thrd_join(threads[0], &first) != thrd_success ||
        thrd_join(threads[1], &second) != thrd_success) return 4;
    int result = first || second || fegetround() != FE_TONEAREST ||
                 !(fetestexcept(FE_INVALID) & FE_INVALID) || fetestexcept(FE_INEXACT);
    return fesetenv(&original) || result;
}
