#include <fenv.h>
#include <stdatomic.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON

/* Byte-array structures have no padding, so a bytewise comparison is an
   unambiguous comparison of their object representations. */
#define CHECK(size) do { \
    struct item { unsigned char bytes[size]; }; \
    struct object_guard { unsigned char left[16]; volatile _Atomic(struct item) value; \
                          unsigned char right[16]; } object; \
    struct value_guard { unsigned char left[16]; struct item value; unsigned char right[16]; }; \
    struct value_guard expected, desired; \
    struct item initial = {{0}}, wrong = {{0}}, replacement = {{0}}; \
    _Static_assert(sizeof(struct item) == (size), "no padding"); \
    for (size_t j = 0; j < (size); ++j) { \
        initial.bytes[j] = (unsigned char)(j * 7u + 1u); \
        wrong.bytes[j] = (unsigned char)(j * 7u + 2u); \
        replacement.bytes[j] = (unsigned char)(j * 11u + 3u); \
    } \
    memset(object.left, 0xa1, sizeof object.left); \
    memset(object.right, 0xb2, sizeof object.right); \
    memset(expected.left, 0xc3, sizeof expected.left); \
    memset(expected.right, 0xd4, sizeof expected.right); \
    memset(desired.left, 0xe5, sizeof desired.left); \
    memset(desired.right, 0xf6, sizeof desired.right); \
    desired.value = replacement; \
    for (int method = 0; method < 3; ++method) { \
        atomic_init(&object.value, initial); \
        expected.value = method == 2 ? initial : wrong; \
        int object_calls = 0, expected_calls = 0, desired_calls = 0; \
        int success_calls = 0, failure_calls = 0; \
        if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_DIVBYZERO | FE_INEXACT)) return 1; \
        int before = fetestexcept(FE_ALL_EXCEPT); \
        _Bool exchanged; \
        if (method == 1) \
            exchanged = atomic_compare_exchange_weak_explicit( \
                (++object_calls, &object.value), (++expected_calls, &expected.value), \
                (++desired_calls, desired.value), (++success_calls, memory_order_acq_rel), \
                (++failure_calls, memory_order_acquire)); \
        else \
            exchanged = atomic_compare_exchange_strong_explicit( \
                (++object_calls, &object.value), (++expected_calls, &expected.value), \
                (++desired_calls, desired.value), (++success_calls, memory_order_acq_rel), \
                (++failure_calls, memory_order_acquire)); \
        int after = fetestexcept(FE_ALL_EXCEPT); \
        if (exchanged != (method == 2) || object_calls != 1 || expected_calls != 1 || \
            desired_calls != 1 || success_calls != 1 || failure_calls != 1 || before != after || \
            memcmp(&expected.value, &initial, sizeof initial) || \
            memcmp(&desired.value, &replacement, sizeof replacement)) return 2; \
        struct item actual = atomic_load(&object.value); \
        if (memcmp(&actual, method == 2 ? &replacement : &initial, sizeof actual)) return 3; \
        for (size_t j = 0; j < 16; ++j) \
            if (object.left[j] != 0xa1 || object.right[j] != 0xb2 || \
                expected.left[j] != 0xc3 || expected.right[j] != 0xd4 || \
                desired.left[j] != 0xe5 || desired.right[j] != 0xf6) return 4; \
    } \
} while (0)

int main(void)
{
    fenv_t original;
    if (fegetenv(&original)) return 5;
    CHECK(1); CHECK(2); CHECK(3); CHECK(4); CHECK(5); CHECK(7); CHECK(8);
    CHECK(9); CHECK(15); CHECK(16); CHECK(17); CHECK(31); CHECK(33); CHECK(64); CHECK(257);
    return fesetenv(&original) != 0;
}
