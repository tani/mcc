#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <uchar.h>
#include <limits.h>

#define CHECK_ATOMIC(T) do { \
    volatile _Atomic(T) a = ATOMIC_VAR_INIT(5); \
    T expected = 4; \
    if (atomic_load_explicit(&a, memory_order_relaxed) != 5 || \
        atomic_load_explicit(&a, memory_order_consume) != 5 || \
        atomic_load_explicit(&a, memory_order_acquire) != 5) return 1; \
    if (atomic_compare_exchange_strong_explicit(&a, &expected, 9, \
            memory_order_acq_rel, memory_order_acquire) || expected != 5) return 2; \
    while (!atomic_compare_exchange_weak_explicit(&a, &expected, 9, \
            memory_order_release, memory_order_relaxed)) \
        if (expected != 5) return 3; \
    if (atomic_fetch_add_explicit(&a, 3, memory_order_relaxed) != 9) return 4; \
    if (atomic_fetch_sub_explicit(&a, 2, memory_order_acquire) != 12) return 5; \
    if (atomic_fetch_and_explicit(&a, 6, memory_order_release) != 10) return 6; \
    if (atomic_fetch_or_explicit(&a, 1, memory_order_acq_rel) != 2) return 7; \
    if (atomic_fetch_xor_explicit(&a, 7, memory_order_seq_cst) != 3) return 8; \
    if (atomic_exchange_explicit(&a, 8, memory_order_acquire) != 4) return 9; \
    atomic_store_explicit(&a, 6, memory_order_release); \
    if (atomic_load_explicit(&a, memory_order_seq_cst) != 6) return 10; \
} while (0)

/* A macro value of 0 or 2 must agree with every corresponding object. */
#define CHECK_LOCK_FREE(T, macro) do { \
    _Atomic(T) first = ATOMIC_VAR_INIT(0); \
    volatile _Atomic(T) second = ATOMIC_VAR_INIT(0); \
    int a = atomic_is_lock_free(&first); \
    int b = atomic_is_lock_free(&second); \
    if ((macro) < 0 || (macro) > 2 || \
        ((macro) == 0 && (a || b)) || ((macro) == 2 && (!a || !b))) return 12; \
} while (0)

/* C11 defines signed atomic fetch arithmetic using two's complement. */
#define CHECK_SIGNED_WRAP(T, minimum, maximum) do { \
    _Atomic(T) value = ATOMIC_VAR_INIT(maximum); \
    if (atomic_fetch_add(&value, 1) != (maximum) || atomic_load(&value) != (minimum)) return 15; \
    if (atomic_fetch_sub(&value, 1) != (minimum) || atomic_load(&value) != (maximum)) return 16; \
} while (0)

static int object_calls, expected_calls, desired_calls, success_calls, failure_calls;
static atomic_int target = ATOMIC_VAR_INIT(7);
static int expected_value = 7;
static atomic_int *object_arg(void) { ++object_calls; return &target; }
static int *expected_arg(void) { ++expected_calls; return &expected_value; }
static int desired_arg(void) { ++desired_calls; return 9; }
static memory_order success_arg(void) { ++success_calls; return memory_order_acq_rel; }
static memory_order failure_arg(void) { ++failure_calls; return memory_order_acquire; }
static int init_object_calls, init_value_calls, flag_calls, order_calls;
static atomic_int initial;
static atomic_flag side_flag = ATOMIC_FLAG_INIT;
static atomic_int *init_object(void) { ++init_object_calls; return &initial; }
static int init_value(void) { ++init_value_calls; return 17; }
static atomic_flag *flag_arg(void) { ++flag_calls; return &side_flag; }
static memory_order order_arg(void) { ++order_calls; return memory_order_seq_cst; }

int main(void)
{
    CHECK_ATOMIC(signed char);
    CHECK_ATOMIC(unsigned char);
    CHECK_ATOMIC(short);
    CHECK_ATOMIC(unsigned short);
    CHECK_ATOMIC(int);
    CHECK_ATOMIC(unsigned int);
    CHECK_ATOMIC(long);
    CHECK_ATOMIC(unsigned long);
    CHECK_ATOMIC(long long);
    CHECK_ATOMIC(unsigned long long);
    CHECK_SIGNED_WRAP(signed char, SCHAR_MIN, SCHAR_MAX);
    CHECK_SIGNED_WRAP(short, SHRT_MIN, SHRT_MAX);
    CHECK_SIGNED_WRAP(int, INT_MIN, INT_MAX);
    CHECK_SIGNED_WRAP(long, LONG_MIN, LONG_MAX);
    CHECK_SIGNED_WRAP(long long, LLONG_MIN, LLONG_MAX);
    if (!atomic_compare_exchange_strong_explicit(object_arg(), expected_arg(), desired_arg(),
                                                success_arg(), failure_arg())) return 17;
    if (object_calls != 1 || expected_calls != 1 || desired_calls != 1 ||
        success_calls != 1 || failure_calls != 1 || atomic_load(&target) != 9) return 18;
    atomic_init(init_object(), init_value());
    if (init_object_calls != 1 || init_value_calls != 1 || atomic_load(&initial) != 17) return 19;
    if (atomic_flag_test_and_set_explicit(flag_arg(), order_arg()) ||
        flag_calls != 1 || order_calls != 1) return 20;
    atomic_flag_clear_explicit(flag_arg(), order_arg());
    if (flag_calls != 2 || order_calls != 2) return 21;
    atomic_thread_fence(order_arg());
    atomic_signal_fence(order_arg());
    if (order_calls != 4) return 22;
    atomic_bool b = ATOMIC_VAR_INIT(0);
    if (atomic_exchange(&b, 1) || !atomic_load(&b)) return 11;
    CHECK_LOCK_FREE(_Bool, ATOMIC_BOOL_LOCK_FREE);
    CHECK_LOCK_FREE(char, ATOMIC_CHAR_LOCK_FREE);
    CHECK_LOCK_FREE(signed char, ATOMIC_CHAR_LOCK_FREE);
    CHECK_LOCK_FREE(unsigned char, ATOMIC_CHAR_LOCK_FREE);
    CHECK_LOCK_FREE(char16_t, ATOMIC_CHAR16_T_LOCK_FREE);
    CHECK_LOCK_FREE(char32_t, ATOMIC_CHAR32_T_LOCK_FREE);
    CHECK_LOCK_FREE(wchar_t, ATOMIC_WCHAR_T_LOCK_FREE);
    CHECK_LOCK_FREE(short, ATOMIC_SHORT_LOCK_FREE);
    CHECK_LOCK_FREE(unsigned short, ATOMIC_SHORT_LOCK_FREE);
    CHECK_LOCK_FREE(int, ATOMIC_INT_LOCK_FREE);
    CHECK_LOCK_FREE(unsigned int, ATOMIC_INT_LOCK_FREE);
    CHECK_LOCK_FREE(long, ATOMIC_LONG_LOCK_FREE);
    CHECK_LOCK_FREE(unsigned long, ATOMIC_LONG_LOCK_FREE);
    CHECK_LOCK_FREE(long long, ATOMIC_LLONG_LOCK_FREE);
    CHECK_LOCK_FREE(unsigned long long, ATOMIC_LLONG_LOCK_FREE);
    CHECK_LOCK_FREE(int *, ATOMIC_POINTER_LOCK_FREE);
    CHECK_LOCK_FREE(void *, ATOMIC_POINTER_LOCK_FREE);
    atomic_flag flag = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&flag) || !atomic_flag_test_and_set(&flag)) return 13;
    atomic_flag_clear_explicit(&flag, memory_order_release);
    if (atomic_flag_test_and_set_explicit(&flag, memory_order_acquire)) return 14;
    atomic_thread_fence(memory_order_relaxed);
    atomic_thread_fence(memory_order_acquire);
    atomic_thread_fence(memory_order_release);
    atomic_thread_fence(memory_order_acq_rel);
    atomic_thread_fence(memory_order_seq_cst);
    atomic_signal_fence(memory_order_seq_cst);
    return 0;
}
