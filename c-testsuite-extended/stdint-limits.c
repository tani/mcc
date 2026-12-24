#include <limits.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#define TYPE_CODE(x) _Generic((x), int: 1, unsigned int: 2, long: 3, \
                              unsigned long: 4, long long: 5, unsigned long long: 6)
#define CHECK_TYPES(S, U, LO, HI, TOP, BITS) \
    _Static_assert(sizeof(S) * CHAR_BIT >= (BITS) && sizeof(U) * CHAR_BIT >= (BITS), "width"); \
    _Static_assert((LO) < 0 && (HI) > 0 && (TOP) > 0, "limits"); \
    _Static_assert((S)(LO) == (LO) && (S)(HI) == (HI) && (U)(TOP) == (TOP), "range"); \
    _Static_assert(TYPE_CODE(LO) == TYPE_CODE(+(S)0), "minimum type"); \
    _Static_assert(TYPE_CODE(HI) == TYPE_CODE(+(S)0), "maximum type"); \
    _Static_assert(TYPE_CODE(TOP) == TYPE_CODE(+(U)0), "unsigned maximum type")

CHECK_TYPES(int8_t, uint8_t, INT8_MIN, INT8_MAX, UINT8_MAX, 8);
CHECK_TYPES(int16_t, uint16_t, INT16_MIN, INT16_MAX, UINT16_MAX, 16);
CHECK_TYPES(int32_t, uint32_t, INT32_MIN, INT32_MAX, UINT32_MAX, 32);
CHECK_TYPES(int64_t, uint64_t, INT64_MIN, INT64_MAX, UINT64_MAX, 64);
CHECK_TYPES(int_least8_t, uint_least8_t, INT_LEAST8_MIN, INT_LEAST8_MAX, UINT_LEAST8_MAX, 8);
CHECK_TYPES(int_least16_t, uint_least16_t, INT_LEAST16_MIN, INT_LEAST16_MAX, UINT_LEAST16_MAX, 16);
CHECK_TYPES(int_least32_t, uint_least32_t, INT_LEAST32_MIN, INT_LEAST32_MAX, UINT_LEAST32_MAX, 32);
CHECK_TYPES(int_least64_t, uint_least64_t, INT_LEAST64_MIN, INT_LEAST64_MAX, UINT_LEAST64_MAX, 64);
CHECK_TYPES(int_fast8_t, uint_fast8_t, INT_FAST8_MIN, INT_FAST8_MAX, UINT_FAST8_MAX, 8);
CHECK_TYPES(int_fast16_t, uint_fast16_t, INT_FAST16_MIN, INT_FAST16_MAX, UINT_FAST16_MAX, 16);
CHECK_TYPES(int_fast32_t, uint_fast32_t, INT_FAST32_MIN, INT_FAST32_MAX, UINT_FAST32_MAX, 32);
CHECK_TYPES(int_fast64_t, uint_fast64_t, INT_FAST64_MIN, INT_FAST64_MAX, UINT_FAST64_MAX, 64);
CHECK_TYPES(intmax_t, uintmax_t, INTMAX_MIN, INTMAX_MAX, UINTMAX_MAX, 64);

#define CHECK_CONSTANT(N) \
    _Static_assert(TYPE_CODE(INT##N##_C(1)) == TYPE_CODE(+(int_least##N##_t)0), "signed constant type"); \
    _Static_assert(TYPE_CODE(UINT##N##_C(1)) == TYPE_CODE(+(uint_least##N##_t)0), "unsigned constant type")
CHECK_CONSTANT(8);
CHECK_CONSTANT(16);
CHECK_CONSTANT(32);
CHECK_CONSTANT(64);
_Static_assert(TYPE_CODE(INTMAX_C(1)) == TYPE_CODE(+(intmax_t)0), "intmax constant type");
_Static_assert(TYPE_CODE(UINTMAX_C(1)) == TYPE_CODE(+(uintmax_t)0), "uintmax constant type");
_Static_assert(TYPE_CODE(PTRDIFF_MIN) == TYPE_CODE(+(ptrdiff_t)0), "ptrdiff limit type");
_Static_assert(TYPE_CODE(SIZE_MAX) == TYPE_CODE(+(size_t)0), "size limit type");
_Static_assert(TYPE_CODE(SIG_ATOMIC_MAX) == TYPE_CODE(+(sig_atomic_t)0), "signal limit type");
_Static_assert(TYPE_CODE(WCHAR_MAX) == TYPE_CODE(+(wchar_t)0), "wide character limit type");
_Static_assert(TYPE_CODE(WINT_MAX) == TYPE_CODE(+(wint_t)0), "wide input limit type");

#if INT8_MIN != -128 || UINT16_MAX != 65535 || INT32_MAX != 2147483647 || UINT64_MAX != 18446744073709551615ULL
#error integer limit macros must be usable in preprocessing expressions
#endif

int main(void)
{
    int object = 7;
    void *pointer = &object;
    return (void *)(intptr_t)pointer != pointer || (void *)(uintptr_t)pointer != pointer;
}
