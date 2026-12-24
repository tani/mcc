#ifndef MCC_QUAD_H
#define MCC_QUAD_H

#include <stdbool.h>

#ifdef __MCC__
typedef __mcc_float128 Float128;
#else
__extension__ typedef _Float128 Float128;
#endif

void __mcc_quad_complex_binary(void *, const void *, const void *, bool, bool);

#endif
