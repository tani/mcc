#include <stdint.h>

struct pair { int x, y; };
static int *file_value = &(_Alignas(64) int){17};
static int (*file_array)[3] = &(_Alignas(128) int[]){1, 2, 3};
static struct pair *file_pair = &(_Alignas(32) struct pair){4, 5};

static int aligned(const volatile void *p, uintptr_t n)
{
    return (uintptr_t)p % n == 0;
}

int main(void)
{
    if (!aligned(file_value, 64) || *file_value != 17 ||
        !aligned(file_array, 128) || (*file_array)[2] != 3 ||
        !aligned(file_pair, 32) || file_pair->x != 4 || file_pair->y != 5) return 1;
    int *scalar = &(_Alignas(16) _Alignas(256) int){23};
    const struct pair *record = &(_Alignas(64) const struct pair){6, 7};
    int (*array)[3] = &(_Alignas(128) int[]){8, 9, 10};
    int *natural = &(_Alignas(0) int){11};
    int *maximum = &(_Alignas(65536) int){19};
    if (!aligned(maximum, 65536) || *maximum != 19) return 5;
    if (!aligned(scalar, 256) || *scalar != 23 ||
        !aligned(record, 64) || record->y != 7 ||
        !aligned(array, 128) || (*array)[1] != 9 ||
        !aligned(natural, _Alignof(int)) || *natural != 11) return 2;
    for (int i = 0; i < 10; ++i) {
        int *value = &(_Alignas(64) int){i};
        if (!aligned(value, 64) || *value != i) return 3;
    }
    int bound = 3;
    int values[3] = {12, 13, 14};
    int (**pointer)[bound] = &(_Alignas(64) int (*)[bound]){&values};
    if (!aligned(pointer, 64) || (**pointer)[2] != 14) return 4;
    return 0;
}
