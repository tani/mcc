#include <stdbool.h>
#include <stdatomic.h>

static int object;
static int array[3];
static int function(void) { return 42; }
extern int external_object;
int external_object;

/* Address constants are valid static initializers and convert to bool. */
static _Bool values[] = {
    &object, array, &array[1], array + 3, "text", function, &function,
    (void *)0, (int (*)(void))0
};
static _Thread_local _Bool thread_values[] = {&object, &array[2], (void *)0};
static _Bool narrowed_null = (void *)(unsigned char)256;
static _Bool narrowed_nonnull = (void *)(unsigned char)257;
static _Atomic(_Bool) atomic_value = &external_object;
static struct {
    _Bool object : 1;
    _Bool function : 1;
    _Bool null : 1;
} bits = {&object, function, (void *)0};

int main(void)
{
    for (unsigned i = 0; i < 7; ++i)
        if (!values[i]) return 1;
    if (values[7] || values[8]) return 2;
    if (!thread_values[0] || !thread_values[1] || thread_values[2] ||
        narrowed_null || !narrowed_nonnull) return 3;
    return !bits.object || !bits.function || bits.null || !atomic_load(&atomic_value);
}
