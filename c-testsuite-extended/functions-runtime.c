#include <stdarg.h>

typedef int Callback(int);
static int twice(int x) { return x * 2; }
static int apply(Callback function, const int values[static 2]);
static int apply(int (*function)(int), const int *values)
{
    return function(values[0]) + function(values[1]);
}

static double collect(int first, ...)
{
    va_list args;
    va_start(args, first);
    int next = va_arg(args, int);
    double floating = va_arg(args, double);
    va_end(args);
    return first + next + floating;
}

static double old();
static int (*select_old(n))(int) int n; { return n ? twice : 0; }
static int total(const int, int *const);
static int total(int n, int *p) { return n + *p; }

int main(void)
{
    int values[] = {2, 3};
    signed char small = -4;
    float fraction = 1.25f;
    if (apply(twice, values) != 10 || total(3, values) != 5) return 1;
    if (collect(4, small, fraction) != 1.25) return 2;
    if (old(fraction, small) != -2.75 || select_old(1)(4) != 8) return 3;
    int (*call)(Callback, const int *) = apply;
    return call(twice, values) != 10;
}

static double old(floating, integer) float floating; short integer;
{
    return floating + integer;
}
