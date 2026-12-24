#include <float.h>
#include <complex.h>
#include <iso646.h>
#include <limits.h>
#include <stdalign.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdnoreturn.h>

#if __STDC_HOSTED__ != 0 || __STDC_VERSION__ != 201112L
#error incorrect freestanding predefined macros
#endif

struct item { char tag; int value; };
_Static_assert(CHAR_BIT >= 8 && FLT_RADIX >= 2, "numeric limits");
_Static_assert(offsetof(struct item, value) >= sizeof(char), "member offset");
#define CHECK_ALIGNMENT(type) \
    _Static_assert(alignof(max_align_t) >= alignof(type), "maximum alignment: " #type)
CHECK_ALIGNMENT(_Bool);
CHECK_ALIGNMENT(char);
CHECK_ALIGNMENT(short);
CHECK_ALIGNMENT(int);
CHECK_ALIGNMENT(long);
CHECK_ALIGNMENT(long long);
CHECK_ALIGNMENT(float);
CHECK_ALIGNMENT(double);
CHECK_ALIGNMENT(long double);
CHECK_ALIGNMENT(float _Complex);
CHECK_ALIGNMENT(double _Complex);
CHECK_ALIGNMENT(long double _Complex);
CHECK_ALIGNMENT(void *);
CHECK_ALIGNMENT(int (*)(void));
CHECK_ALIGNMENT(_Atomic(int));
CHECK_ALIGNMENT(_Atomic(long double));
#undef CHECK_ALIGNMENT
_Static_assert(_Generic(sizeof(int), size_t: 1, default: 0), "size_t type");
_Static_assert(_Generic((int *)0 - (int *)0, ptrdiff_t: 1, default: 0), "ptrdiff_t type");
_Static_assert(_Generic(L'a', wchar_t: 1, default: 0), "wchar_t type");
_Static_assert(__alignas_is_defined == 1 && __alignof_is_defined == 1 &&
               __bool_true_false_are_defined == 1, "standard header macros");
_Static_assert(UINT32_MAX >= 4294967295U, "stdint limits");

static int sum(int count, ...)
{
    va_list args, copy;
    va_start(args, count);
    va_copy(copy, args);
    int total = 0;
    for (int i = 0; i < count; i++) total += va_arg(args, int);
    int first = va_arg(copy, int);
    va_end(copy);
    va_end(args);
    return total + first;
}

struct variadic_item { alignas(32) long first; long second, third; };

static int mixed_arguments(int marker, ...)
{
    va_list args, copy;
    va_start(args, marker);
    int valid = marker == 7;
    for (int i = 1; i <= 7; ++i) if (va_arg(args, int) != i) valid = 0;
    for (int i = 1; i <= 8; ++i) if (va_arg(args, double) != i) valid = 0;
    va_copy(copy, args);
    struct variadic_item a = va_arg(args, struct variadic_item);
    long double _Complex z = va_arg(args, long double _Complex);
    int tail = va_arg(args, int);
    struct variadic_item b = va_arg(copy, struct variadic_item);
    long double _Complex w = va_arg(copy, long double _Complex);
    int copied_tail = va_arg(copy, int);
    va_end(copy);
    va_end(args);
    return !valid || a.first != 11 || a.second != 13 || a.third != 17 ||
           b.first != 11 || b.second != 13 || b.third != 17 ||
           z != CMPLXL(2.5L, -3.5L) || w != z || tail != 19 || copied_tail != 19;
}

static int check_atomics(void)
{
    volatile atomic_flag flag = ATOMIC_FLAG_INIT;
    _Bool (*set_flag)(volatile atomic_flag *) = &atomic_flag_test_and_set;
    void (*clear_flag)(volatile atomic_flag *) = &atomic_flag_clear;
    void (*fence)(memory_order) = &atomic_thread_fence;
    if (set_flag(&flag) || !set_flag(&flag)) return 4;
    clear_flag(&flag);
    if (set_flag(&flag)) return 5;
    clear_flag(&flag);
    fence(memory_order_seq_cst);
    struct pair { unsigned long first, second; };
    _Atomic(int) value = ATOMIC_VAR_INIT(3);
    _Atomic(struct pair) object = ATOMIC_VAR_INIT(((struct pair){2, 3}));
    struct pair result = atomic_load(&object);
    result.first += atomic_fetch_add(&value, 4);
    atomic_store(&object, result);
    result = atomic_load(&object);
    if (result.first != 5 || result.second != 3 || atomic_load(&value) != 7)
        return 1;
    struct pair expected = {5, 3}, desired = {9, 7};
    if (!atomic_compare_exchange_strong(&object, &expected, desired)) return 2;
    expected = (struct pair){0, 0};
    if (atomic_compare_exchange_strong(&object, &expected, desired)) return 3;
    if (expected.first != 9 || expected.second != 7) return 4;

    _Atomic(unsigned long long) integer = ATOMIC_VAR_INIT(0xffffffffffffffffULL);
    if (atomic_fetch_add(&integer, 2) != 0xffffffffffffffffULL ||
        atomic_load(&integer) != 1) return 5;
    _Atomic(double) real = ATOMIC_VAR_INIT(1.5);
    real += 2.25;
    if (atomic_load(&real) != 3.75) return 6;
    _Atomic(long double) wide = ATOMIC_VAR_INIT(2.5L);
    wide *= 2.0L;
    if (atomic_load(&wide) != 5.0L) return 7;
    _Atomic(double _Complex) complex_value = ATOMIC_VAR_INIT(CMPLX(1.0, -2.0));
    complex_value += CMPLX(2.0, 3.0);
    if (atomic_load(&complex_value) != CMPLX(3.0, 1.0)) return 9;
    char values[4];
    _Atomic(char *) cursor = ATOMIC_VAR_INIT(values);
    if (atomic_fetch_add(&cursor, 2) != values || atomic_load(&cursor) != values + 2)
        return 8;
    atomic_thread_fence(memory_order_seq_cst);
    atomic_signal_fence(memory_order_acq_rel);
    return 0;
}

static int check_storage(int n)
{
    struct payload { int value; unsigned char bytes[1024]; };
    struct payload first = {.value = 11, .bytes = {[0] = 3, [1023] = 9}};
    struct payload copy = first;
    alignas(64) int rows[2][n];
    if ((uintptr_t)rows % 64 || sizeof rows != (size_t)(2 * n) * sizeof(int)) return 1;
    for (int row = 0; row < 2; row++)
        for (int column = 0; column < n; column++)
            rows[row][column] = row * n + column;
    copy.bytes[0] = 7;
    return rows[0][n - 1] != n - 1 || rows[1][n - 1] != 2 * n - 1 ||
           copy.value != 11 || copy.bytes[0] != 7 || copy.bytes[1023] != 9 ||
           first.bytes[0] != 3 || first.bytes[1] != 0;
}

/* These operations must link and run with the mcc runtime but no libc. */
static int check_numeric(void)
{
    volatile float fa = 3.0f, fb = 4.0f, fc = 2.0f;
    volatile double da = 3.0, db = 4.0, dc = 2.0;
    volatile long double la = 3.0L, lb = 4.0L, lc = 2.0L;
    float _Complex f = CMPLXF(fa, fb) / CMPLXF(fc, fc);
    double _Complex d = CMPLX(da, db) / CMPLX(dc, dc);
    long double _Complex l = CMPLXL(la, lb) / CMPLXL(lc, lc);
    if (f != CMPLXF(1.75f, 0.25f) || d != CMPLX(1.75, 0.25) ||
        l != CMPLXL(1.75L, 0.25L)) return 1;
    volatile long double quotient = (la + lb) / lc;
    if (quotient != 3.5L || quotient * lc != 7.0L || quotient - la != 0.5L) return 2;
    volatile unsigned long long big = 0xfedcba9876543210ULL;
    volatile long double exact = big;
    if ((unsigned long long)exact != big) return 3;
    volatile float tiny = 0x1p-149f;
    volatile double tiny_double = 0x1p-1074;
    volatile long double tiny_long = LDBL_TRUE_MIN;
    return tiny == 0 || tiny_double == 0 || tiny_long == 0;
}

int main(void)
{
    alignas(16) struct item value = {'x', 7};
    uintptr_t address = (uintptr_t)&value;
    bool valid = address % 16 == 0 and value.tag == 'x' and value.value == 7;
    volatile double a = 2, b = 3;
    double _Complex product = CMPLX(a, b) * CMPLX(b, a);
    volatile float fa = 2, fb = 3;
    float _Complex float_product = CMPLXF(fa, fb) * CMPLXF(fb, fa);
    volatile long double la = 2, lb = 3;
    long double _Complex long_product = CMPLXL(la, lb) * CMPLXL(lb, la);
    volatile unsigned long long integer = 1234567890123ULL;
    volatile long double converted = integer;
    struct variadic_item item = {11, 13, 17};
    return not valid or sum(3, 1, 2, 3) != 7 or
           mixed_arguments(7, 1, 2, 3, 4, 5, 6, 7, 1.0, 2.0, 3.0, 4.0,
                           5.0, 6.0, 7.0, 8.0, item, CMPLXL(2.5L, -3.5L), 19) or
           product != 13.0 * I or
           float_product != 13.0f * I or long_product != 13.0L * I or
           (unsigned long long)converted != integer or check_atomics() or check_storage(7) or
           check_numeric();
}
