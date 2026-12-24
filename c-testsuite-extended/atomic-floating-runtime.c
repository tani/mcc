#include <stdatomic.h>
#include <complex.h>

int main(void)
{
    volatile _Atomic(long double) wide = ATOMIC_VAR_INIT(1.5L);
    if (atomic_load_explicit(&wide, memory_order_acquire) != 1.5L) return 1;
    if (atomic_exchange_explicit(&wide, -2.25L, memory_order_acq_rel) != 1.5L) return 2;
    atomic_store_explicit(&wide, 7.5L, memory_order_release);
    if (atomic_load(&wide) != 7.5L) return 3;

    volatile _Atomic(double complex) z = ATOMIC_VAR_INIT(CMPLX(1.5, -2.25));
    double complex result = atomic_exchange(&z, CMPLX(-3.0, 4.0));
    if (creal(result) != 1.5 || cimag(result) != -2.25) return 4;
    result = atomic_load(&z);
    if (creal(result) != -3.0 || cimag(result) != 4.0) return 5;
    atomic_store(&z, CMPLX(5.0, 6.0));
    result = atomic_load_explicit(&z, memory_order_relaxed);
    return creal(result) != 5.0 || cimag(result) != 6.0;
}
