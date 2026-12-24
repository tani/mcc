#include "types.h"
#define MCC_COMPLEX_QUAD
#include "../complex_ops.h"

#ifdef __MCC__
typedef __mcc_float128 QuadABI;
typedef __mcc_float128 _Complex ComplexQuadABI;
#elif defined(__aarch64__)
typedef long double QuadABI;
typedef long double _Complex ComplexQuadABI;
#else
__extension__ typedef _Float128 QuadABI;
__extension__ typedef _Float128 _Complex ComplexQuadABI;
#endif
ComplexQuadABI __multc3(QuadABI, QuadABI, QuadABI, QuadABI);
ComplexQuadABI __divtc3(QuadABI, QuadABI, QuadABI, QuadABI);

void __mcc_quad_complex_binary(void *out, const void *left, const void *right, bool divide, bool narrow)
{
    ComplexNumber a, b;
    memcpy(&a, left, sizeof a);
    memcpy(&b, right, sizeof b);
    ComplexNumber result = divide ? complex_quotient(a, b) : complex_product(a, b, narrow);
    memcpy(out, &result, sizeof result);
}

ComplexQuadABI __multc3(QuadABI ar, QuadABI ai, QuadABI br, QuadABI bi)
{
    ComplexNumber result = complex_product((ComplexNumber){ar, ai}, (ComplexNumber){br, bi}, false);
    QuadABI parts[2] = {(QuadABI)result.real, (QuadABI)result.imaginary};
    ComplexQuadABI value;
    memcpy(&value, parts, sizeof value);
    return value;
}

ComplexQuadABI __divtc3(QuadABI ar, QuadABI ai, QuadABI br, QuadABI bi)
{
    ComplexNumber result = complex_quotient((ComplexNumber){ar, ai}, (ComplexNumber){br, bi});
    QuadABI parts[2] = {(QuadABI)result.real, (QuadABI)result.imaginary};
    ComplexQuadABI value;
    memcpy(&value, parts, sizeof value);
    return value;
}
