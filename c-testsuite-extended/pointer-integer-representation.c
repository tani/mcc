#include <stdint.h>
#include <stddef.h>

static int global;
static int function(int value) { return value + 1; }
static void *static_high = (void *)UINTPTR_MAX;
static void *static_null = (void *)(uintptr_t)0;
static void *static_byte_zero = (void *)(unsigned char)256;
static void *static_short_zero = (void *)(unsigned short)65536;
static void *static_signed = (void *)(signed char)255;
static void *static_unsigned = (void *)(unsigned char)511;

/* Compare translation-time conversion with the same conversion at runtime. */
#define CHECK_STATIC_CAST(type, input) do { \
    static void *converted = (void *)(type)(input); \
    volatile type value = (type)(input); \
    void *runtime = (void *)(intptr_t)value; \
    if ((uintptr_t)converted != (uintptr_t)runtime) return 7; \
} while (0)

#define CHECK_WIDTH(type) do { \
    CHECK_STATIC_CAST(type, 0); \
    CHECK_STATIC_CAST(type, 1); \
    CHECK_STATIC_CAST(type, 127); \
    CHECK_STATIC_CAST(type, 128); \
    CHECK_STATIC_CAST(type, 255); \
    CHECK_STATIC_CAST(type, 256); \
    CHECK_STATIC_CAST(type, 65535); \
    CHECK_STATIC_CAST(type, 65536); \
    CHECK_STATIC_CAST(type, -1); \
    CHECK_STATIC_CAST(type, -129); \
} while (0)

int main(void)
{
    if ((uintptr_t)static_high != UINTPTR_MAX || static_null != NULL ||
        static_byte_zero != NULL || static_short_zero != NULL ||
        (uintptr_t)static_signed != UINTPTR_MAX || (uintptr_t)static_unsigned != 255) return 6;
    CHECK_WIDTH(signed char);
    CHECK_WIDTH(unsigned char);
    CHECK_WIDTH(short);
    CHECK_WIDTH(unsigned short);
    CHECK_WIDTH(int);
    CHECK_WIDTH(unsigned int);
    /* These bit patterns are converted and compared, never dereferenced. */
    const uintptr_t patterns[] = {
        0, 1, 0xff, 0x1000, 0x7fffffff, 0x80000000,
        UINT64_C(0x7fffffffffff), UINT64_C(0x800000000000),
        UINT64_C(0x7fffffffffffffff), UINT64_C(0x8000000000000000), UINTPTR_MAX
    };
    for (size_t i = 0; i < sizeof patterns / sizeof *patterns; ++i) {
        volatile uintptr_t value = patterns[i];
        void *volatile pointer = (void *)value;
        if ((uintptr_t)pointer != value) return 1;
        if ((value == 0) != (pointer == NULL)) return 2;
    }
    const intptr_t signed_patterns[] = {INTPTR_MIN, -4294967296L, -1, 0, 1, INTPTR_MAX};
    for (size_t i = 0; i < sizeof signed_patterns / sizeof *signed_patterns; ++i) {
        volatile intptr_t value = signed_patterns[i];
        void *volatile pointer = (void *)value;
        if ((uintptr_t)pointer != (uintptr_t)value) return 3;
    }
    volatile int negative = -1;
    volatile unsigned int positive = UINT32_MAX;
    if ((uintptr_t)(void *)negative != UINTPTR_MAX ||
        (uintptr_t)(void *)positive != UINT32_MAX) return 4;
    int local = 7;
    void *objects[] = {&global, &local, &objects[0]};
    for (size_t i = 0; i < sizeof objects / sizeof *objects; ++i) {
        uintptr_t bits = (uintptr_t)objects[i];
        intptr_t signed_bits = (intptr_t)objects[i];
        if ((void *)bits != objects[i] || (void *)signed_bits != objects[i]) return 5;
    }
    int (*fp)(int) = function;
    uintptr_t function_bits = (uintptr_t)fp;
    int (*restored)(int) = (int (*)(int))function_bits;
    intptr_t signed_function_bits = (intptr_t)fp;
    int (*signed_restored)(int) = (int (*)(int))signed_function_bits;
    return restored != fp || signed_restored != fp || restored(41) != 42;
}
