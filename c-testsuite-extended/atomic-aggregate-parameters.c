#include <stdatomic.h>
#include <stdint.h>

/* Verify the target ABI adds no structure padding to the byte arrays. */
#define DEFINE(n) \
struct item##n { unsigned char bytes[n]; }; \
_Static_assert(sizeof(struct item##n) == (n), "structure has no padding"); \
_Static_assert(sizeof(_Atomic(struct item##n)) == sizeof(struct item##n), "atomic representation size"); \
static int check##n(_Atomic(struct item##n) object) { \
    if ((uintptr_t)&object % _Alignof(_Atomic(struct item##n))) return 1; \
    struct item##n copy = atomic_load(&object); \
    for (int i = 0; i < (n); ++i) if (copy.bytes[i] != i + 1) return 2; \
    copy.bytes[(n) - 1] += 3; \
    atomic_store(&object, copy); \
    copy = atomic_load(&object); \
    return copy.bytes[(n) - 1] != (n) + 3; \
} \
static int spilled##n(long a, long b, long c, long d, long e, long f, long g, long h, \
                      _Atomic(struct item##n) object, long tail) { \
    return a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || \
           g != 7 || h != 8 || tail != 9 || check##n(object); \
}

DEFINE(1) DEFINE(2) DEFINE(3) DEFINE(4) DEFINE(8) DEFINE(16) DEFINE(17)

#define CHECK(n) do { \
    struct item##n value; \
    for (int i = 0; i < (n); ++i) value.bytes[i] = (unsigned char)(i + 1); \
    if (check##n(value) || spilled##n(1, 2, 3, 4, 5, 6, 7, 8, value, 9)) return (n); \
    for (int i = 0; i < (n); ++i) if (value.bytes[i] != i + 1) return (n) + 20; \
} while (0)

int main(void)
{
    CHECK(1); CHECK(2); CHECK(3); CHECK(4); CHECK(8); CHECK(16); CHECK(17);
    return 0;
}
