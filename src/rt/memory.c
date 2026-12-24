#include "types.h"

void *__mcc_memcpy(void *restrict destination, const void *restrict source, size_t size)
{
    unsigned char *out = destination;
    const unsigned char *in = source;
    for (size_t i = 0; i < size; i++)
        out[i] = in[i];
    return destination;
}
