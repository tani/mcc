#include <stdarg.h>
#include <stdatomic.h>
#include <stddef.h>

/* The atomic type specifier makes the va_arg type name suitable for appending
   another '*' as required by C11 7.16.1.1. */
static _Atomic(int (*)[3]) argument(int (*value)[3])
{
    return value;
}

static _Atomic(int (*)[2][3]) matrix_argument(int (*value)[2][3])
{
    return value;
}

static int check(int n, ...)
{
    va_list lists[2];
    va_start(lists[0], n);
    va_copy(lists[1], lists[0]);
    int index = 0, bound = n;
    int (*first)[n] = va_arg(lists[index++], _Atomic(int (*)[bound++]));
    if (index != 1 || bound != n + 1 || (*first)[2] != 7) return 1;
    if (va_arg(lists[0], int) != 42) return 2;

    bound = n;
    int (*second)[n] = va_arg(lists[1], _Atomic(int (*)[bound++])) + 1;
    if (bound != n + 1 || (*second)[2] != 13 || va_arg(lists[1], int) != 42) return 3;
    va_end(lists[0]);
    va_end(lists[1]);
    return 0;
}

static int unevaluated(int n, ...)
{
    va_list ap;
    va_start(ap, n);
    int bound = n;
    if (0 && va_arg(ap, _Atomic(int (*)[bound++]))) return 4;
    if (bound != n) return 5;
    int selected = _Generic(va_arg(ap, _Atomic(int (*)[bound++])), default: 7);
    if (selected != 7 || bound != n) return 6;
    int (*first)[n] = va_arg(ap, _Atomic(int (*)[bound++]));
    int result = bound != n + 1 || (*first)[2] != 7;
    va_end(ap);
    return result;
}

static int dimensions(int n, ...)
{
    va_list ap;
    va_start(ap, n);
    int rows = 2, columns = 3;
    int (*next)[2][3] = va_arg(ap, _Atomic(int (*)[rows++][columns++])) + 1;
    int tail = va_arg(ap, int);
    va_end(ap);
    return rows != 3 || columns != 4 || (*next)[1][2] != 42 || tail != n;
}

static int measured(int n, ...)
{
    va_list ap;
    va_start(ap, n);
    int bound = n;
    size_t width = sizeof *va_arg(ap, _Atomic(int (*)[bound++]));
    int tail = va_arg(ap, int);
    va_end(ap);
    return width != 3 * sizeof(int) || bound != n + 1 || tail != 42;
}

int main(void)
{
    int rows[2][3] = {{1, 2, 7}, {3, 5, 13}};
    int cubes[2][2][3] = {{{1, 2, 3}, {4, 5, 6}}, {{7, 8, 9}, {10, 11, 42}}};
    return check(3, argument(&rows[0]), 42) || unevaluated(3, argument(&rows[0])) ||
           dimensions(9, matrix_argument(&cubes[0]), 9) || measured(3, argument(&rows[0]), 42);
}
