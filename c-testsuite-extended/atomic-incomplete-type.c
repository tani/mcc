#include <stdatomic.h>

/* Complete each tag after forming qualified atomic variants of it. */
#define DEFINE(name, count) \
    struct name; \
    typedef _Atomic(struct name) name##_early; \
    typedef const name##_early name##_const; \
    typedef volatile name##_early name##_volatile; \
    struct name { unsigned char bytes[count]; }; \
    _Static_assert(sizeof(struct name) == (count), "structure has no padding"); \
    typedef _Atomic(struct name) name##_late; \
    _Static_assert(sizeof(name##_early) == sizeof(struct name), "atomic representation size"); \
    _Static_assert(sizeof(name##_early) == sizeof(name##_late), "completed size"); \
    _Static_assert(_Alignof(name##_early) == _Alignof(name##_late), "completed alignment"); \
    _Static_assert(_Alignof(name##_const) == _Alignof(name##_late), "const alignment"); \
    _Static_assert(_Alignof(name##_volatile) == _Alignof(name##_late), "volatile alignment"); \
    _Static_assert(_Generic((name##_early *)0, name##_late *: 1, default: 0), "compatible type"); \
    static int check_##name(void) { \
        name##_early first; \
        name##_volatile second; \
        struct name a = {{0}}, b = {{0}}, expected, result; \
        for (unsigned i = 0; i < count; ++i) { a.bytes[i] = i + 1; b.bytes[i] = i + 41; } \
        atomic_init(&first, a); \
        atomic_init(&second, b); \
        result = atomic_exchange(&first, b); \
        for (unsigned i = 0; i < count; ++i) if (result.bytes[i] != a.bytes[i]) return 1; \
        expected = a; \
        if (atomic_compare_exchange_strong(&first, &expected, a)) return 2; \
        for (unsigned i = 0; i < count; ++i) if (expected.bytes[i] != b.bytes[i]) return 3; \
        if (!atomic_compare_exchange_strong(&first, &expected, a)) return 4; \
        result = atomic_load(&second); \
        for (unsigned i = 0; i < count; ++i) if (result.bytes[i] != b.bytes[i]) return 5; \
        return 0; \
    }

DEFINE(one, 1)
DEFINE(two, 2)
DEFINE(three, 3)
DEFINE(four, 4)
DEFINE(eight, 8)
DEFINE(sixteen, 16)
DEFINE(twentyfour, 24)

#ifdef __MCC__
_Static_assert(_Alignof(eight_early) == 8 && _Alignof(sixteen_early) == 16,
               "mcc completes atomic alignment");
#endif

int main(void)
{
    return check_one() || check_two() || check_three() || check_four() ||
           check_eight() || check_sixteen() || check_twentyfour();
}
