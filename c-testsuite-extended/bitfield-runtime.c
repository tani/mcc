#include <limits.h>
#include <stddef.h>
#include <stdarg.h>

#define CHECK(width, maximum) do { \
    struct Bits { signed int s:width; unsigned int u:width; _Bool b:1; }; \
    static struct Bits initial = {-1, 1, 1}; \
    struct Bits a = initial; \
    if (a.s != -1 || a.u != 1 || a.b != 1) return 1; \
    unsigned int mask = (maximum); \
    if ((a.u = mask) != mask || a.u != mask) return 2; \
    if (a.u++ != mask || a.u != 0) return 3; \
    if ((a.u -= 1) != mask || a.u != mask) return 4; \
    if ((a.b += 1) != 1 || a.b != 1) return 5; \
    struct Bits copy = a; \
    if (copy.s != -1 || copy.u != mask || copy.b != 1) return 6; \
} while (0)

struct Mixed {
    unsigned first:3;
    signed neg:5;
    _Bool truth:1;
    unsigned :0;
    unsigned tail:7;
    int plain:4;
};
static struct Mixed initial = {.first = 7, .neg = -7, .truth = 1, .tail = 100, .plain = -3};

struct Layout {
    unsigned first:3, second:5, third:6;
    unsigned :0;
    unsigned last:4;
    char tail;
};

struct StaticWide {
    unsigned long long low:3, high:61, whole:64;
    signed long long negative:33;
    _Bool flag:1;
};
static struct StaticWide static_wide = {
    .negative = -4294967296LL, .whole = ULLONG_MAX,
    .high = 0x1fffffffffffffffULL, .flag = 1, .low = 5
};
union BitsUnion {
    struct { unsigned first:5, second:7; } bits;
    unsigned value;
};
static union BitsUnion static_union = {.bits = {.second = 95, .first = 23}};

static int static_fields(void)
{
    struct StaticWide copy = static_wide;
    union BitsUnion other = static_union;
    if (copy.low != 5 || copy.high != 0x1fffffffffffffffULL || copy.whole != ULLONG_MAX ||
        copy.negative != -4294967296LL || !copy.flag) return 1;
    if (other.bits.first != 23 || other.bits.second != 95) return 2;
    copy.low = 2;
    copy.high = 3;
    other.bits.second = 4;
    if (static_wide.low != 5 || static_wide.high != 0x1fffffffffffffffULL ||
        static_union.bits.second != 95 || copy.low != 2 || copy.high != 3 ||
        other.bits.first != 23 || other.bits.second != 4) return 3;
    return 0;
}

static int layout(void)
{
    struct Layout item = {.first = 5, .second = 17, .third = 42, .last = 9, .tail = 'x'};
    const unsigned char *bytes = (const unsigned char *)&item;
    if (sizeof item != 8 || _Alignof(struct Layout) != 4 || offsetof(struct Layout, tail) != 5)
        return 1;
    if (bytes[0] != 0x8d || (bytes[1] & 0x3f) != 42 || (bytes[4] & 0x0f) != 9)
        return 2;
    item.first = 2;
    item.second = 31;
    if (item.first != 2 || item.second != 31 || item.third != 42 || item.last != 9 ||
        item.tail != 'x' || bytes[0] != 0xfa) return 3;
    return 0;
}

static int promoted_arguments(int count, ...)
{
    va_list args;
    va_start(args, count);
    int narrow = va_arg(args, int);
    unsigned int wide = va_arg(args, unsigned int);
    int negative = va_arg(args, int);
    va_end(args);
    return count != 3 || narrow != 123 || wide != UINT_MAX || negative != -1;
}

static int promotions(void)
{
    struct { unsigned int narrow:31, wide:32; signed int signed_bit:1; _Bool flag:1; } b;
    b.narrow = 123;
    b.wide = UINT_MAX;
    b.signed_bit = -1;
    b.flag = 1;
    _Static_assert(_Generic(+b.narrow, int: 1, default: 0), "31-bit unsigned promotion");
    _Static_assert(_Generic(+b.wide, unsigned int: 1, default: 0), "32-bit unsigned promotion");
    _Static_assert(_Generic(+b.signed_bit, int: 1, default: 0), "signed promotion");
    _Static_assert(_Generic(+b.flag, int: 1, default: 0), "bool promotion");
    _Static_assert(_Generic(1 ? b.narrow : -1, int: 1, default: 0), "narrow conditional");
    _Static_assert(_Generic(1 ? b.wide : -1, unsigned int: 1, default: 0), "wide conditional");
    if (b.narrow < -1 || !(b.wide > -2) || b.signed_bit != -1 || !b.flag) return 1;
    if ((b.narrow << 1) != 246 || promoted_arguments(3, b.narrow, b.wide, b.signed_bit)) return 2;
    return 0;
}

static int wide_fields(void)
{
    struct Wide {
        signed long long s:33;
        unsigned long long u:33;
        unsigned long long large:63;
        unsigned long long full:64;
    } b = {-4294967296LL, 0x1ffffffffULL, 0x7fffffffffffffffULL, ULLONG_MAX};
    if (b.s != -4294967296LL || b.u != 0x1ffffffffULL ||
        b.large != 0x7fffffffffffffffULL || b.full != ULLONG_MAX) return 1;
    if (b.u++ != 0x1ffffffffULL || b.u != 0 || b.large++ != 0x7fffffffffffffffULL ||
        b.large != 0 || b.full++ != ULLONG_MAX || b.full != 0) return 2;
    b.s = -1;
    if (b.s != -1 || ++b.s != 0 || --b.s != -1) return 3;
    return 0;
}

int main(void)
{
    CHECK(1, 1U);
    CHECK(2, 3U);
    CHECK(3, 7U);
    CHECK(7, 127U);
    CHECK(8, 255U);
    CHECK(15, 32767U);
    CHECK(16, 65535U);
    CHECK(31, 2147483647U);
    CHECK(32, UINT_MAX);
    struct Mixed x = initial;
    _Static_assert(_Generic(x.first + 0, int: 1, default: 0), "unsigned promotion");
    _Static_assert(_Generic(x.neg + 0, int: 1, default: 0), "signed promotion");
    if (x.first != 7 || x.neg != -7 || x.truth != 1 || x.tail != 100 || x.plain != -3) return 7;
    if ((x.first = 9) != 1 || x.first != 1 || initial.first != 7) return 8;
    if ((x.first += 7) != 0 || x.first != 0) return 9;
    if (x.neg++ != -7 || x.neg != -6 || --x.neg != -7) return 10;
    if ((x.truth = 5) != 1 || x.truth != 1) return 11;
    if (layout()) return 12;
    if (promotions()) return 13;
    if (wide_fields()) return 14;
    return static_fields() ? 15 : 0;
}
