#include <stdatomic.h>

struct Record {
    union {
        struct { _Atomic int value; _Atomic int elements[2]; };
        long other;
    };
};

#define TYPES(name, qualifiers, pointer, array_pointer) \
static int name(qualifiers struct Record *p) { \
    _Static_assert(_Generic(&p->value, pointer: 1, default: 0), "atomic scalar member"); \
    _Static_assert(_Generic(p->elements, pointer: 1, default: 0), "atomic array decay"); \
    _Static_assert(_Generic(&p->elements, array_pointer: 1, default: 0), "atomic array address"); \
    return atomic_load(&p->value) + atomic_load(&p->elements[1]); \
}

TYPES(read_plain, , _Atomic int *, _Atomic int (*)[2])
TYPES(read_const, const, const _Atomic int *, const _Atomic int (*)[2])
TYPES(read_volatile, volatile, volatile _Atomic int *, volatile _Atomic int (*)[2])
TYPES(read_both, const volatile, const volatile _Atomic int *, const volatile _Atomic int (*)[2])

static int calls;
static struct Record *once(struct Record *p) { calls++; return p; }

int main(void)
{
    struct Record record;
    atomic_init(&record.value, 3);
    atomic_init(&record.elements[0], 5);
    atomic_init(&record.elements[1], 7);
    if (read_plain(&record) != 10 || read_const(&record) != 10 ||
        read_volatile(&record) != 10 || read_both(&record) != 10) return 1;
    if (atomic_fetch_add(&once(&record)->elements[1], 2) != 7 || calls != 1) return 2;
    volatile struct Record *p = &record;
    if (++p->value != 4 || atomic_load(&record.value) != 4 ||
        atomic_load(&record.elements[0]) != 5 || atomic_load(&record.elements[1]) != 9) return 3;
    return 0;
}
