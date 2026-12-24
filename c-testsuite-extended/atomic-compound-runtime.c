#include <stdatomic.h>

struct state { long x, y, z; };
static _Atomic(int) *scalar = &(_Atomic(int)){7};
static _Atomic(struct state) *aggregate = &(_Atomic(struct state)){1, 2, 3};

int main(void)
{
    int n = 3;
    _Atomic(int) *p = &(_Atomic(int)){ATOMIC_VAR_INIT(n++)};
    if (n != 4 || atomic_fetch_add(p, 2) != 3 || atomic_load(p) != 5) return 1;
    if (atomic_fetch_add(scalar, 1) != 7 || atomic_load(scalar) != 8) return 2;

    _Atomic(struct state) *q = &(_Atomic(struct state)){0};
    atomic_init(q, ((struct state){n++, 5, 6}));
    struct state a = atomic_load(q), b = atomic_load(aggregate);
    if (n != 5 || a.x != 4 || a.y != 5 || a.z != 6 ||
        b.x != 1 || b.y != 2 || b.z != 3) return 3;
    atomic_store(q, ((struct state){8, 9, 10}));
    a = atomic_exchange(q, b);
    if (a.x != 8 || a.y != 9 || a.z != 10) return 4;

    int count = 0;
    _Atomic(int) *saved = 0;
again:
    p = &(_Atomic(int)){ATOMIC_VAR_INIT(++count)};
    if (saved && (saved != p || atomic_load(saved) != 2)) return 5;
    if (!saved) { saved = p; atomic_store(saved, 42); goto again; }
    return count != 2;
}
