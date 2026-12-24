#include <stdatomic.h>

int main(void)
{
    int rows[2][3] = {{1, 2, 3}, {4, 5, 9}};
    int n = 3, calls = 0;
    int (*next)[3] = atomic_load_explicit(
        &(_Atomic(int (*)[n++])){(calls++, &rows[0])}, memory_order_relaxed) + 1;
    if (n != 4 || calls != 1 || next != &rows[1] || (*next)[2] != 9)
        return 1;

    n = 3;
    calls = 0;
    int (*expected)[3] = &rows[0];
    if (!atomic_compare_exchange_strong(
            &(_Atomic(int (*)[n++])){(calls++, &rows[0])},
            &expected, &rows[1]) || n != 4 || calls != 1 || expected != &rows[0])
        return 2;

    n = 3;
    int width = 3;
    _Atomic(int (*)[width]) *object = &(_Atomic(int (*)[n++])){&rows[0]};
    if (n != 4)
        return 3;
    width = 2;
    n = 99;
    int (*old)[3] = atomic_fetch_add(object, 1);
    if (old != &rows[0] || atomic_load(object) != &rows[1])
        return 4;

    n = 3;
    calls = 0;
    if (0 && atomic_load(&(_Atomic(int (*)[n++])){(calls++, &rows[0])}))
        return 5;
    return n != 3 || calls != 0;
}
