#include <stdatomic.h>

typedef int (*Function)(int);
static int one(int x) { return x + 1; }
static int two(int x) { return x + 2; }
static _Atomic(Function) target = ATOMIC_VAR_INIT(one);

int main(void)
{
    int calls = 0;
    _Atomic(Function) *objects[] = {&target};
    Function old = atomic_exchange_explicit(objects[calls++], two, memory_order_acq_rel);
    if (calls != 1 || old(5) != 6 || atomic_load(&target)(5) != 7) return 1;

    Function expected = two;
    if (!atomic_compare_exchange_strong(&target, &expected, one) || expected != two) return 2;
    expected = two;
    if (atomic_compare_exchange_weak(&target, &expected, two) || expected != one) return 3;
    return atomic_load_explicit(&target, memory_order_relaxed)(4) != 5;
}
