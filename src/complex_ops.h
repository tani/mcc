#ifndef MCC_COMPLEX_OPS_H
#define MCC_COMPLEX_OPS_H

#include <float.h>
#include <limits.h>
#include <stdbool.h>

#ifdef MCC_COMPLEX_QUAD
#include "quad.h"
typedef Float128 ComplexReal;
enum { COMPLEX_MANTISSA = 113 };
#else
typedef long double ComplexReal;
enum { COMPLEX_MANTISSA = LDBL_MANT_DIG };
#endif

typedef struct { ComplexReal real, imaginary; } ComplexNumber;
typedef struct { ComplexReal significand; int exponent; } ScaledReal;

typedef union {
    ComplexReal value;
    unsigned char bytes[sizeof(ComplexReal)];
} ComplexRealBits;

/* The supported Linux targets use little-endian binary128 or 80-bit extended
   precision, with the latter stored in 16 bytes. */
enum {
    COMPLEX_EXP_BYTE = COMPLEX_MANTISSA == 64 ? 8 : 14,
    COMPLEX_EXP_BIAS = 16383,
    COMPLEX_EXP_MAX = 32767,
    COMPLEX_SCALE_STEP = 8192
};

static inline unsigned complex_exponent(ComplexRealBits bits)
{
    return ((unsigned)(bits.bytes[COMPLEX_EXP_BYTE + 1] & 127) << 8) |
           bits.bytes[COMPLEX_EXP_BYTE];
}

static inline ComplexRealBits complex_set_exponent(ComplexRealBits bits, unsigned exponent)
{
    bits.bytes[COMPLEX_EXP_BYTE] = (unsigned char)exponent;
    bits.bytes[COMPLEX_EXP_BYTE + 1] =
        (unsigned char)((bits.bytes[COMPLEX_EXP_BYTE + 1] & 128) | (exponent >> 8));
    return bits;
}

static inline ComplexReal complex_with_sign(ComplexReal magnitude, ComplexReal sign)
{
    ComplexRealBits output = {.value = magnitude}, source = {.value = sign};
    unsigned index = COMPLEX_EXP_BYTE + 1;
    output.bytes[index] = (unsigned char)((output.bytes[index] & 127) | (source.bytes[index] & 128));
    return output.value;
}

static inline ComplexReal complex_binary_power(unsigned biased_exponent)
{
    ComplexRealBits bits = {.bytes = {0}};
    if (COMPLEX_MANTISSA == 64)
        bits.bytes[7] = 128;
    return complex_set_exponent(bits, biased_exponent).value;
}

static inline ComplexReal complex_infinity(void)
{
    return complex_binary_power(COMPLEX_EXP_MAX);
}

static inline bool complex_is_infinite(ComplexReal x)
{
    ComplexReal infinity = complex_infinity();
    return x == infinity || x == -infinity;
}

static inline bool complex_is_finite(ComplexReal x)
{
    return complex_exponent((ComplexRealBits){.value = x}) != COMPLEX_EXP_MAX;
}

static inline ComplexReal complex_scale(ComplexReal significand, int exponent)
{
    if (significand == (ComplexReal)0)
        return significand;
    while (exponent > COMPLEX_SCALE_STEP) {
        significand *= complex_binary_power(COMPLEX_EXP_BIAS + COMPLEX_SCALE_STEP);
        exponent -= COMPLEX_SCALE_STEP;
    }
    while (exponent < -COMPLEX_SCALE_STEP) {
        significand *= complex_binary_power(COMPLEX_EXP_BIAS - COMPLEX_SCALE_STEP);
        exponent += COMPLEX_SCALE_STEP;
    }
    return significand * complex_binary_power((unsigned)(COMPLEX_EXP_BIAS + exponent));
}

static inline ScaledReal complex_split_exponent(ComplexReal number)
{
    if (number == (ComplexReal)0)
        return (ScaledReal){number, 0};
    ComplexRealBits bits = {.value = number};
    int adjustment = 0;
    unsigned exponent = complex_exponent(bits);
    if (!exponent) {
        bits.value *= complex_binary_power(COMPLEX_EXP_BIAS + COMPLEX_MANTISSA);
        exponent = complex_exponent(bits);
        adjustment = -COMPLEX_MANTISSA;
    }
    bits = complex_set_exponent(bits, COMPLEX_EXP_BIAS - 1);
    return (ScaledReal){bits.value, (int)exponent - (COMPLEX_EXP_BIAS - 1) + adjustment};
}

static inline ScaledReal complex_scaled_product(ComplexReal x, ComplexReal y)
{
    ScaledReal a = complex_split_exponent(x), b = complex_split_exponent(y);
    return (ScaledReal){a.significand * b.significand, a.exponent + b.exponent};
}

/* Products of two binary128 significands can require 226 bits. When two
   similarly scaled products have opposite signs, rounding them separately
   can erase a representable difference. Keep the integer products exact until
   after subtraction, then round their difference in the active FP mode. */
typedef struct { unsigned int word[8]; } ComplexWide;
_Static_assert(CHAR_BIT == 8 && sizeof(unsigned int) == 4 && sizeof(unsigned long long) == 8,
               "complex wide arithmetic requires 32-bit and 64-bit words");

static inline bool complex_sign(ComplexReal value)
{
    return ((ComplexRealBits){.value = value}).bytes[15] >> 7;
}

static inline ComplexWide complex_integer_product(ComplexReal a, ComplexReal b)
{
    ComplexRealBits left = {.value = a}, right = {.value = b};
    unsigned int x[4] = {0}, y[4] = {0};
    ComplexWide product = {{0}};
    for (unsigned i = 0; i < 14; ++i) {
        x[i / 4] |= (unsigned int)left.bytes[i] << (8 * (i % 4));
        y[i / 4] |= (unsigned int)right.bytes[i] << (8 * (i % 4));
    }
    x[3] |= 1u << 16;
    y[3] |= 1u << 16;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned long long carry = 0;
        for (unsigned j = 0; j < 4; ++j) {
            unsigned long long value = (unsigned long long)x[i] * y[j] +
                                       product.word[i + j] + carry;
            product.word[i + j] = (unsigned int)value;
            carry = value >> 32;
        }
        product.word[i + 4] = (unsigned int)carry;
    }
    return product;
}

static inline void complex_wide_shift_one(ComplexWide *value)
{
    unsigned carry = 0;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned next = value->word[i] >> 31;
        value->word[i] = (value->word[i] << 1) | carry;
        carry = next;
    }
}

static inline int complex_wide_compare(ComplexWide a, ComplexWide b)
{
    for (int i = 7; i >= 0; --i)
        if (a.word[i] != b.word[i])
            return a.word[i] > b.word[i] ? 1 : -1;
    return 0;
}

static inline ComplexWide complex_wide_subtract(ComplexWide a, ComplexWide b)
{
    unsigned long long borrow = 0;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned long long subtrahend = (unsigned long long)b.word[i] + borrow;
        unsigned long long word = a.word[i];
        a.word[i] = (unsigned int)(word - subtrahend);
        borrow = word < subtrahend;
    }
    return a;
}

static inline bool complex_wide_bit(ComplexWide value, int bit)
{
    return bit >= 0 && ((value.word[bit / 32] >> (bit % 32)) & 1u);
}

/* Build a normalized binary128 fraction from a range of integer bits. A
   discarded nonzero tail is jammed into the low bit; this retains whether the
   final addition is exactly at or strictly beyond a rounding midpoint. */
static inline ComplexReal complex_wide_fraction(ComplexWide value, int top,
                                                 unsigned exponent, bool negative,
                                                 bool jam)
{
    ComplexRealBits bits = {.bytes = {0}};
    for (int i = 1; i <= 112; ++i) {
        int target = 112 - i;
        if (complex_wide_bit(value, top - i))
            bits.bytes[target / 8] |= (unsigned char)(1u << (target % 8));
    }
    if (jam)
        for (int i = top - 113; i >= 0; --i)
            if (complex_wide_bit(value, i)) {
                bits.bytes[0] |= 1;
                break;
            }
    if (negative)
        bits.bytes[15] = 0x80;
    return complex_set_exponent(bits, exponent).value;
}

static inline bool complex_exact_product_difference(ComplexReal a, ComplexReal b,
                                                    ComplexReal c, ComplexReal d,
                                                    bool narrow, ScaledReal *result)
{
    if (COMPLEX_MANTISSA != 113 || a == 0 || b == 0 || c == 0 || d == 0 ||
        (complex_sign(a) == complex_sign(b)) == (complex_sign(c) == complex_sign(d)))
        return false;
    ScaledReal left_a = complex_split_exponent(a), left_b = complex_split_exponent(b);
    ScaledReal right_a = complex_split_exponent(c), right_b = complex_split_exponent(d);
    int left_exp = left_a.exponent + left_b.exponent;
    int right_exp = right_a.exponent + right_b.exponent;
    if (left_exp - right_exp > 1 || right_exp - left_exp > 1)
        return false;
    ComplexWide left = complex_integer_product(left_a.significand, left_b.significand);
    ComplexWide right = complex_integer_product(right_a.significand, right_b.significand);
    int exponent = left_exp < right_exp ? left_exp : right_exp;
    if (left_exp > right_exp) complex_wide_shift_one(&left);
    if (right_exp > left_exp) complex_wide_shift_one(&right);
    int order = complex_wide_compare(left, right);
    if (!order) {
        volatile ComplexReal positive = (ComplexReal)0.5;
        volatile ComplexReal negative = -(ComplexReal)0.5;
        *result = (ScaledReal){positive + negative, 0};
        return true;
    }
    bool negative = order > 0 ? complex_sign(a) != complex_sign(b) :
                                complex_sign(c) != complex_sign(d);
    ComplexWide difference = order > 0 ? complex_wide_subtract(left, right) :
                                         complex_wide_subtract(right, left);
    int top = 255;
    while (!complex_wide_bit(difference, top)) --top;
    ComplexReal high = complex_wide_fraction(difference, top, COMPLEX_EXP_BIAS - 1,
                                              negative, false);
    int tail = top - 113;
    while (tail >= 0 && !complex_wide_bit(difference, tail)) --tail;
    if (tail >= 0 && narrow) {
        /* Round to odd at the intermediate precision. A later conversion to
           a narrower destination can then distinguish a true midpoint from a
           value that only rounded to one in binary128. */
        high = complex_wide_fraction(difference, top, COMPLEX_EXP_BIAS - 1,
                                     negative, true);
    } else if (tail >= 0) {
        unsigned tail_exponent = (unsigned)(COMPLEX_EXP_BIAS + tail - top - 1);
        ComplexReal low = complex_wide_fraction(difference, tail, tail_exponent,
                                               negative, true);
        high += low;
    }
    *result = (ScaledReal){high, exponent + top + 1 - 226};
    return true;
}

/* Align the two products individually. Scaling a whole complex operand by
   its larger component would discard smaller components that can contribute
   to the final result. */
static inline ScaledReal complex_sum_products(ComplexReal a, ComplexReal b,
                                              ComplexReal c, ComplexReal d, bool narrow)
{
    ScaledReal exact;
    if (complex_exact_product_difference(a, b, c, d, narrow, &exact))
        return exact;
    ScaledReal first = complex_scaled_product(a, b), second = complex_scaled_product(c, d);
    if (first.significand == (ComplexReal)0)
        return second.significand == (ComplexReal)0 ?
               (ScaledReal){first.significand + second.significand, 0} : second;
    if (second.significand == (ComplexReal)0)
        return first;
    if (second.exponent > first.exponent) {
        ScaledReal swap = first;
        first = second;
        second = swap;
    }
    int gap = second.exponent - first.exponent;
    /* A nonzero contribution this small can affect directed rounding but
       cannot change a nearest-rounded result. Keep it in the normal range. */
    if (gap < -COMPLEX_MANTISSA - 4)
        gap = -COMPLEX_MANTISSA - 4;
    first.significand += complex_scale(second.significand, gap);
    return first;
}

static inline bool complex_has_infinity(ComplexNumber z)
{
    return complex_is_infinite(z.real) || complex_is_infinite(z.imaginary);
}

static inline bool complex_is_finite_pair(ComplexNumber z)
{
    return complex_is_finite(z.real) && complex_is_finite(z.imaginary);
}

static inline ComplexNumber complex_infinite_direction(ComplexNumber z)
{
    return (ComplexNumber){
        complex_with_sign(complex_is_infinite(z.real) ? (ComplexReal)1 : (ComplexReal)0, z.real),
        complex_with_sign(complex_is_infinite(z.imaginary) ? (ComplexReal)1 : (ComplexReal)0, z.imaginary)
    };
}

static inline ComplexNumber complex_zero_nans(ComplexNumber z)
{
    if (z.real != z.real)
        z.real = complex_with_sign((ComplexReal)0, z.real);
    if (z.imaginary != z.imaginary)
        z.imaginary = complex_with_sign((ComplexReal)0, z.imaginary);
    return z;
}

static inline ComplexNumber complex_product(ComplexNumber a, ComplexNumber b, bool narrow)
{
    if (complex_is_finite_pair(a) && complex_is_finite_pair(b)) {
        ScaledReal real = complex_sum_products(a.real, b.real, -a.imaginary, b.imaginary, narrow);
        ScaledReal imag = complex_sum_products(a.real, b.imaginary, a.imaginary, b.real, narrow);
        return (ComplexNumber){complex_scale(real.significand, real.exponent),
                               complex_scale(imag.significand, imag.exponent)};
    }
    ComplexNumber product = {a.real * b.real - a.imaginary * b.imaginary,
                             a.real * b.imaginary + a.imaginary * b.real};
    if (product.real == product.real || product.imaginary == product.imaginary)
        return product;
    bool inf_a = complex_has_infinity(a), inf_b = complex_has_infinity(b);
    if (inf_a || inf_b) {
        a = inf_a ? complex_infinite_direction(a) : complex_zero_nans(a);
        b = inf_b ? complex_infinite_direction(b) : complex_zero_nans(b);
        ScaledReal real = complex_sum_products(a.real, b.real, -a.imaginary, b.imaginary, false);
        ScaledReal imag = complex_sum_products(a.real, b.imaginary, a.imaginary, b.real, false);
        ComplexReal infinity = complex_infinity();
        return (ComplexNumber){infinity * real.significand, infinity * imag.significand};
    }
    return product;
}

static inline ComplexNumber complex_quotient(ComplexNumber a, ComplexNumber b)
{
    bool finite_a = complex_is_finite_pair(a), finite_b = complex_is_finite_pair(b);
    if (b.real == (ComplexReal)0 && b.imaginary == (ComplexReal)0) {
        ComplexReal infinity = complex_with_sign(complex_infinity(), b.real);
        return (ComplexNumber){infinity * a.real, infinity * a.imaginary};
    }
    if (finite_a && finite_b) {
        ScaledReal real = complex_sum_products(a.real, b.real, a.imaginary, b.imaginary, false);
        ScaledReal imag = complex_sum_products(a.imaginary, b.real, -a.real, b.imaginary, false);
        ScaledReal norm = complex_sum_products(b.real, b.real, b.imaginary, b.imaginary, false);
        return (ComplexNumber){
            complex_scale(real.significand / norm.significand, real.exponent - norm.exponent),
            complex_scale(imag.significand / norm.significand, imag.exponent - norm.exponent)
        };
    }
    if (finite_b && complex_has_infinity(a)) {
        a = complex_infinite_direction(a);
        ScaledReal real = complex_sum_products(a.real, b.real, a.imaginary, b.imaginary, false);
        ScaledReal imag = complex_sum_products(a.imaginary, b.real, -a.real, b.imaginary, false);
        ComplexReal infinity = complex_infinity();
        return (ComplexNumber){infinity * real.significand, infinity * imag.significand};
    }
    if (finite_a && complex_has_infinity(b)) {
        b = complex_infinite_direction(b);
        ScaledReal real = complex_sum_products(a.real, b.real, a.imaginary, b.imaginary, false);
        ScaledReal imag = complex_sum_products(a.imaginary, b.real, -a.real, b.imaginary, false);
        return (ComplexNumber){complex_with_sign((ComplexReal)0, real.significand),
                               complex_with_sign((ComplexReal)0, imag.significand)};
    }
    ComplexReal norm = b.real * b.real + b.imaginary * b.imaginary;
    return (ComplexNumber){(a.real * b.real + a.imaginary * b.imaginary) / norm,
                           (a.imaginary * b.real - a.real * b.imaginary) / norm};
}

#endif
