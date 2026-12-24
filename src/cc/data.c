#include "elf_tools.h"
#include "int128_float.h"
#include "int128_math.h"
#include "quad.h"
#include "quad_bits.h"

#include <float.h>
#include <inttypes.h>
#include <string.h>

uint64_t float_bits(long double value, unsigned format)
{
    if (format == 4) {
        float converted = (float)value;
        uint32_t bits;
        memcpy(&bits, &converted, sizeof bits);
        return bits;
    }
    double converted = (double)value;
    uint64_t bits;
    memcpy(&bits, &converted, sizeof bits);
    return bits;
}

bool extended_float_bits(Context *c, long double value, uint64_t bits[2], Loc loc)
{
    if (sizeof value != 16 || (LDBL_MANT_DIG != 64 && LDBL_MANT_DIG != 113)) {
        error(c, loc, "unsupported host long double format");
        return false;
    }
    Integer128 raw;
    unsigned flags = 0;
    memcpy(&raw, &value, sizeof value);
    if (LDBL_MANT_DIG == 64) {
        raw.hi &= 0xffff;
        if (c->target == &aarch64_linux)
            raw = quad_from_x87(raw, &flags);
    } else if (c->target == &x86_64_linux) {
        raw = quad_to_x87(raw, FP_NEAREST, &flags);
    }
    bits[0] = raw.lo;
    bits[1] = raw.hi;
    return true;
}

static void padding(FILE *out, size_t size)
{
    if (size)
        fprintf(out, "\t.zero %zu\n", size);
}

static void bytes(FILE *out, const unsigned char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        fputs(i % 16 ? "," : "\t.byte ", out);
        fprintf(out, "%u", data[i]);
        if (i % 16 == 15 || i + 1 == len)
            fputc('\n', out);
    }
}

static bool static_address(Context *c, Node *n, Symbol **sym, uint64_t *add)
{
    if ((n->kind == N_SYMBOL || n->kind == N_COMPOUND) && !n->symbol->local &&
        !n->symbol->thread_local_storage) {
        *sym = n->symbol;
        return true;
    }
    if (n->kind == N_DEREF)
        return address_constant(c, n->left, sym, add);
    if (n->kind == N_MEMBER && !n->right && static_address(c, n->left, sym, add)) {
        *add += n->integer;
        return true;
    }
    return false;
}

static bool address_condition(Context *c, Node *n, bool *result)
{
    if (constant_truth(c, n, result))
        return true;
    if (n->type->kind != TY_PTR)
        return false;
    Symbol *symbol = NULL;
    uint64_t addend = 0;
    if (!address_constant(c, n, &symbol, &addend))
        return false;
    *result = symbol || addend != 0;
    return true;
}

bool address_constant(Context *c, Node *n, Symbol **sym, uint64_t *add)
{
    uint64_t value;
    if (constant_int(c, n, &value)) {
        *add += value;
        return true;
    }
    if (n->kind == N_ADDR)
        return static_address(c, n->left, sym, add);
    if (n->kind == N_CAST)
        return address_constant(c, n->left, sym, add);
    if (n->kind == N_COND) {
        bool selected;
        return address_condition(c, n->left, &selected) &&
               address_constant(c, selected ? n->right : n->third, sym, add);
    }
    if (n->kind == N_BINARY && (n->op == '+' || n->op == '-') &&
        constant_int(c, n->right, &value) && address_constant(c, n->left, sym, add)) {
        *add += n->op == '+' ? value : 0 - value;
        return true;
    }
    return false;
}

static Float128 quad_value(Integer128 bits)
{
    Float128 value;
    memcpy(&value, &bits, sizeof value);
    return value;
}

static bool quad_is_zero(Integer128 bits)
{
    return !((bits.hi >> 48) & 0x7fff) && !(bits.lo || (bits.hi & UINT64_C(0xffffffffffff)));
}

static bool quad_is_nan(Integer128 bits)
{
    return ((bits.hi >> 48) & 0x7fff) == 0x7fff &&
           (bits.lo || (bits.hi & UINT64_C(0xffffffffffff)));
}

static Integer128 quad_special_bits(bool nan, bool negative)
{
    uint64_t high = ((negative ? UINT64_C(1) : 0) << 63) |
                    (nan ? UINT64_C(0x7fff800000000000) : UINT64_C(0x7fff000000000000));
    return (Integer128){0, high};
}

bool quad_constant(Context *c, Node *n, Integer128 *result)
{
    Float128 value;
    if (!binary128(c->target, n->type)) {
        if (n->type->kind == TY_INT || n->type->kind == TY_BOOL) {
            uint64_t raw;
            if (!constant_int(c, n, &raw))
                return false;
            Integer128 integer = {raw, !n->type->uns && (raw >> 63) ? UINT64_MAX : 0};
            *result = wide_float_bits(integer, 16, n->type->uns);
            return true;
        }
        long double real;
        if (!real_constant(c, n, &real))
            return false;
        value = (Float128)real;
    } else if (n->kind == N_FLOAT) {
        if (n->flags & FLOAT_BITS_LITERAL) {
            *result = (Integer128){n->integer, n->integer_high};
            return true;
        }
        value = (Float128)n->real;
    } else if ((n->kind == N_CAST || n->kind == N_MEMBER) && n->left->type->kind == TY_COMPLEX) {
        Node *part = constant_component(c, n->left, n->kind == N_MEMBER && n->integer != 0);
        return part && quad_constant(c, part, result);
    } else if (n->kind == N_CAST) {
        return quad_constant(c, n->left, result);
    } else if (n->kind == N_COND) {
        bool test;
        return constant_truth(c, n->left, &test) &&
               quad_constant(c, test ? n->right : n->third, result);
    } else if (n->kind == N_UNARY && n->op == '-') {
        if (!quad_constant(c, n->left, result))
            return false;
        result->hi ^= UINT64_C(1) << 63;
        return true;
    } else if (n->kind == N_BINARY) {
        Integer128 left, right;
        if (!quad_constant(c, n->left, &left) ||
            !quad_constant(c, n->right, &right))
            return false;
        Float128 a = quad_value(left), b = quad_value(right);
        switch (n->op) {
        case '+': value = a + b; break;
        case '-': value = a - b; break;
        case '*': value = a * b; break;
        case '/':
            if (quad_is_zero(right)) {
                bool nan = quad_is_zero(left) || quad_is_nan(left) || quad_is_nan(right);
                bool negative = ((left.hi >> 63) ^ (right.hi >> 63)) != 0;
                *result = quad_special_bits(nan, negative);
                return true;
            }
            value = a / b;
            break;
        default: return false;
        }
    } else {
        return false;
    }
    memcpy(result, &value, sizeof value);
    return true;
}

static long double quad_as_real(Integer128 bits, unsigned format)
{
    Float128 quad = quad_value(bits);
    if (format == 4)
        return (long double)(float)quad;
    if (format == 8)
        return (long double)(double)quad;
    if (format == 10 && LDBL_MANT_DIG != 64) {
        unsigned flags = 0;
        bits = quad_from_x87(quad_to_x87(bits, FP_NEAREST, &flags), &flags);
        quad = quad_value(bits);
    }
    return (long double)quad;
}

static bool real_negative(long double value)
{
    return (float_bits(value, 8) >> 63) != 0;
}

static long double real_special(bool nan, bool negative)
{
    uint64_t high = (negative ? UINT64_C(1) << 63 : 0) |
                    (nan ? UINT64_C(0x7fff800000000000) : UINT64_C(0x7fff000000000000));
    return quad_as_real((Integer128){0, high}, 16);
}

static long double binary_as_real(Integer128 bits, unsigned format)
{
    if (format == 4) {
        float value;
        memcpy(&value, &bits, sizeof value);
        return value;
    }
    if (format == 8) {
        double value;
        memcpy(&value, &bits, sizeof value);
        return value;
    }
    if (format == 10) {
        if (LDBL_MANT_DIG == 64) {
            long double value;
            memcpy(&value, &bits, sizeof value);
            return value;
        }
        unsigned flags = 0;
        bits = quad_from_x87(bits, &flags);
    }
    return quad_as_real(bits, 16);
}

static Integer128 shift_right_jam(Integer128 value, unsigned shift)
{
    if (!shift)
        return value;
    if (shift >= 128)
        return (Integer128){wide_nonzero(value), 0};
    Integer128 shifted = wide_shift_right(value, shift, true);
    Integer128 discarded = wide_binary(value, wide_mask(shift), WIDE_AND, true);
    shifted.lo |= wide_nonzero(discarded);
    return shifted;
}

/* Keep guard, round, and sticky bits while aligning x87 operands. */
static bool x87_sum(Context *c, long double left, long double right, bool subtract,
                    long double *result, Loc loc)
{
    uint64_t a[2], b[2];
    if (!extended_float_bits(c, left, a, loc) || !extended_float_bits(c, right, b, loc))
        return false;
    unsigned ae = (unsigned)a[1] & 0x7fff, be = (unsigned)b[1] & 0x7fff;
    if (ae == 0x7fff || be == 0x7fff)
        return false;
    unsigned as = (unsigned)a[1] & 0x8000;
    unsigned bs = ((unsigned)b[1] & 0x8000) ^ (subtract ? 0x8000u : 0u);
    if (!a[0] || !b[0]) {
        if (!a[0] && !b[0])
            *result = binary_as_real((Integer128){0, as & bs}, 10);
        else
            *result = binary_as_real((Integer128){a[0] ? a[0] : b[0],
                                     a[0] ? as | ae : bs | be}, 10);
        return true;
    }
    int aexp = (ae ? (int)ae : 1) - 16383;
    int bexp = (be ? (int)be : 1) - 16383;
    while (!(a[0] >> 63)) { a[0] <<= 1; aexp--; }
    while (!(b[0] >> 63)) { b[0] <<= 1; bexp--; }
    if (aexp < bexp || (aexp == bexp && a[0] < b[0])) {
        uint64_t sig = a[0]; a[0] = b[0]; b[0] = sig;
        int exp = aexp; aexp = bexp; bexp = exp;
        unsigned sign = as; as = bs; bs = sign;
    }
    Integer128 first = wide_shift_left((Integer128){a[0], 0}, 3);
    Integer128 second = shift_right_jam(wide_shift_left((Integer128){b[0], 0}, 3),
                                        (unsigned)(aexp - bexp));
    Integer128 sum = wide_binary(first, second, as == bs ? WIDE_ADD : WIDE_SUB, true);
    if (!wide_nonzero(sum)) {
        *result = binary_as_real((Integer128){0, 0}, 10);
        return true;
    }
    if (sum.hi & 8) {
        sum = shift_right_jam(sum, 1);
        aexp++;
    } else {
        while (!(sum.hi & 4)) { sum = wide_shift_left(sum, 1); aexp--; }
    }
    unsigned biased;
    if (aexp < -16382) {
        sum = shift_right_jam(sum, (unsigned)(-16382 - aexp));
        biased = 0;
    } else if (aexp > 16383) {
        *result = binary_as_real((Integer128){UINT64_C(1) << 63, as | 0x7fff}, 10);
        return true;
    } else {
        biased = (unsigned)(aexp + 16383);
    }
    uint64_t significand = wide_shift_right(sum, 3, true).lo;
    unsigned tail = (unsigned)sum.lo & 7;
    if (tail > 4 || (tail == 4 && (significand & 1))) {
        if (++significand == 0) {
            significand = UINT64_C(1) << 63;
            biased++;
        }
    }
    if (!biased && (significand >> 63))
        biased = 1;
    *result = binary_as_real((Integer128){significand, as | biased}, 10);
    return true;
}

/* Multiply two finite x87 values without first rounding their 128-bit product
   to the host's binary128 precision. The latter can create an x87 midpoint. */
static bool x87_product(Context *c, long double left, long double right,
                        long double *result, Loc loc)
{
    uint64_t a[2], b[2];
    if (!extended_float_bits(c, left, a, loc) || !extended_float_bits(c, right, b, loc))
        return false;
    unsigned ae = (unsigned)a[1] & 0x7fff, be = (unsigned)b[1] & 0x7fff;
    if (ae == 0x7fff || be == 0x7fff)
        return false;
    unsigned sign = (unsigned)(a[1] ^ b[1]) & 0x8000;
    Integer128 product = {a[0] * b[0], wide_product_high(a[0], b[0])};
    if (!wide_nonzero(product)) {
        *result = binary_as_real((Integer128){0, sign}, 10);
        return true;
    }
    unsigned top = product.hi ? 64 : 0;
    for (uint64_t word = product.hi ? product.hi : product.lo; word > 1; word >>= 1)
        top++;
    int exponent = (ae ? (int)ae : 1) + (be ? (int)be : 1) - 2 * 16383 - 126 + (int)top;
    if (exponent > 16383) {
        *result = binary_as_real((Integer128){UINT64_C(1) << 63, sign | 0x7fff}, 10);
        return true;
    }
    if (exponent < -16446) {
        *result = binary_as_real((Integer128){0, sign}, 10);
        return true;
    }
    unsigned keep = exponent < -16382 ? (unsigned)(exponent + 16446) : 64;
    int shift = (int)top + 1 - (int)keep;
    Integer128 rounded;
    if (shift <= 0) {
        rounded = wide_shift_left(product, (unsigned)-shift);
    } else {
        unsigned discard = (unsigned)shift;
        rounded = discard == 128 ? (Integer128){0, 0} : wide_shift_right(product, discard, true);
        Integer128 remainder = wide_binary(product, wide_mask(discard), WIDE_AND, true);
        Integer128 halfway = wide_shift_left((Integer128){1, 0}, discard - 1);
        int comparison = wide_compare(remainder, halfway, true);
        if (comparison > 0 || (comparison == 0 && (rounded.lo & 1)))
            rounded = wide_binary(rounded, (Integer128){1, 0}, WIDE_ADD, true);
    }
    unsigned biased = exponent < -16382 ? 0 : (unsigned)(exponent + 16383);
    if (rounded.hi) {
        rounded.lo = UINT64_C(1) << 63;
        biased++;
    } else if (!biased && (rounded.lo >> 63)) {
        biased = 1;
    }
    *result = binary_as_real((Integer128){rounded.lo, sign | biased}, 10);
    return true;
}

/* Divide finite x87 values using the exact quotient and remainder so that a
   binary128 intermediate cannot turn a near-midpoint into a tie. */
static bool x87_quotient(Context *c, long double left, long double right,
                         long double *result, Loc loc)
{
    uint64_t a[2], b[2];
    if (!extended_float_bits(c, left, a, loc) || !extended_float_bits(c, right, b, loc))
        return false;
    unsigned ae = (unsigned)a[1] & 0x7fff, be = (unsigned)b[1] & 0x7fff;
    if (ae == 0x7fff || be == 0x7fff || !b[0])
        return false;
    unsigned sign = (unsigned)(a[1] ^ b[1]) & 0x8000;
    if (!a[0]) {
        *result = binary_as_real((Integer128){0, sign}, 10);
        return true;
    }
    int aexp = (ae ? (int)ae : 1) - 16383;
    int bexp = (be ? (int)be : 1) - 16383;
    while (!(a[0] >> 63)) { a[0] <<= 1; aexp--; }
    while (!(b[0] >> 63)) { b[0] <<= 1; bexp--; }
    bool smaller = a[0] < b[0];
    int exponent = aexp - bexp - (int)smaller;
    if (exponent > 16383) {
        *result = binary_as_real((Integer128){UINT64_C(1) << 63, sign | 0x7fff}, 10);
        return true;
    }
    if (exponent < -16446) {
        *result = binary_as_real((Integer128){0, sign}, 10);
        return true;
    }
    Integer128 numerator = wide_shift_left((Integer128){a[0], 0}, smaller ? 64 : 63);
    Integer128 divisor = {b[0], 0};
    uint64_t quotient = wide_divide(numerator, divisor, true, false).lo;
    uint64_t remainder = wide_divide(numerator, divisor, true, true).lo;
    unsigned biased = exponent < -16382 ? 0 : (unsigned)(exponent + 16383);
    if (!biased) {
        unsigned shift = (unsigned)(-16382 - exponent);
        bool guard = (quotient >> (shift - 1)) & 1;
        uint64_t low_mask = (UINT64_C(1) << (shift - 1)) - 1;
        bool sticky = (quotient & low_mask) || remainder;
        quotient = shift == 64 ? 0 : quotient >> shift;
        if (guard && (sticky || (quotient & 1)))
            quotient++;
        if (quotient >> 63)
            biased = 1;
    } else {
        uint64_t complement = b[0] - remainder;
        if (remainder > complement || (remainder == complement && (quotient & 1))) {
            if (++quotient == 0) {
                quotient = UINT64_C(1) << 63;
                biased++;
            }
        }
    }
    *result = binary_as_real((Integer128){quotient, sign | biased}, 10);
    return true;
}

/* Evaluate narrow operations in their own type, avoiding double rounding when
 * the host long double has less than twice the precision of the result. */
#define DEFINE_REAL_BINARY(name, type) \
static type name(int op, type a, type b) \
{ \
    switch (op) { \
    case '+': return a + b; \
    case '-': return a - b; \
    case '*': return a * b; \
    default: return a / b; \
    } \
}

DEFINE_REAL_BINARY(float_binary, float)
DEFINE_REAL_BINARY(double_binary, double)
#undef DEFINE_REAL_BINARY

bool real_constant(Context *c, Node *n, long double *result)
{
    if (binary128(c->target, n->type)) {
        Integer128 bits;
        if (!quad_constant(c, n, &bits))
            return false;
        *result = quad_as_real(bits, 16);
        return true;
    }
    if (n->kind == N_CAST && n->type->kind == TY_FLOAT && binary128(c->target, n->left->type)) {
        Integer128 bits;
        if (!quad_constant(c, n->left, &bits))
            return false;
        *result = quad_as_real(bits, floating_format(c->target, n->type));
        return true;
    }
    uint64_t value;
    long double a, b;
    if (constant_int(c, n, &value)) {
        *result = n->type->uns ? (long double)value : (long double)(int64_t)value;
    } else if ((n->kind == N_MEMBER || n->kind == N_CAST) && n->left->type->kind == TY_COMPLEX) {
        Node *part = constant_component(c, n->left, n->kind == N_MEMBER && n->integer != 0);
        if (!part || !real_constant(c, part, result))
            return false;
    } else if (n->kind == N_FLOAT) {
        *result = n->flags & FLOAT_BITS_LITERAL ?
                  binary_as_real((Integer128){n->integer, n->integer_high}, floating_format(c->target, n->type)) :
                  n->real;
    } else if (n->kind == N_CAST && real_constant(c, n->left, &a)) {
        *result = a;
    } else if (n->kind == N_UNARY && n->op == '-' && real_constant(c, n->left, &a)) {
        *result = -a;
    } else if (n->kind == N_COND) {
        bool test;
        if (!constant_truth(c, n->left, &test) ||
            !real_constant(c, test ? n->right : n->third, result))
            return false;
    } else if (n->kind == N_BINARY && real_constant(c, n->left, &a) &&
               real_constant(c, n->right, &b)) {
        if (n->op != '+' && n->op != '-' && n->op != '*' && n->op != '/')
            return false;
        if (n->op == '/' && b == 0) {
            bool nan = (a != a) || a == 0;
            bool negative = real_negative(a) != real_negative(b);
            *result = real_special(nan, negative);
        } else if (n->type->kind == TY_FLOAT && n->type->size == 4) {
            *result = (long double)float_binary(n->op, (float)a, (float)b);
        } else if (n->type->kind == TY_FLOAT && n->type->size == 8) {
            *result = (long double)double_binary(n->op, (double)a, (double)b);
        } else switch (n->op) {
        case '+': case '-':
            if (n->type->kind != TY_FLOAT || floating_format(c->target, n->type) != 10 ||
                LDBL_MANT_DIG == 64 ||
                !x87_sum(c, a, b, n->op == '-', result, n->loc))
                *result = n->op == '+' ? a + b : a - b;
            break;
        case '*':
            if (n->type->kind != TY_FLOAT || floating_format(c->target, n->type) != 10 ||
                LDBL_MANT_DIG == 64 ||
                !x87_product(c, a, b, result, n->loc))
                *result = a * b;
            break;
        case '/':
            if (n->type->kind != TY_FLOAT || floating_format(c->target, n->type) != 10 ||
                LDBL_MANT_DIG == 64 ||
                !x87_quotient(c, a, b, result, n->loc))
                *result = a / b;
            break;
        default: return false;
        }
    } else {
        return false;
    }
    if (n->type->kind == TY_FLOAT && n->type->size == 4)
        *result = (float)*result;
    else if (n->type->kind == TY_FLOAT && n->type->size == 8)
        *result = (double)*result;
    else if (n->type->kind == TY_FLOAT && floating_format(c->target, n->type) == 10 &&
             LDBL_MANT_DIG != 64) {
        uint64_t bits[2];
        if (!extended_float_bits(c, *result, bits, n->loc))
            return false;
        *result = binary_as_real((Integer128){bits[0], bits[1]}, 10);
    }
    return true;
}

static bool binary_constant_bits(Context *c, Node *n, Integer128 *bits)
{
    Type *t = n->type;
    if (n->kind == N_FLOAT && (n->flags & FLOAT_BITS_LITERAL)) {
        *bits = (Integer128){n->integer, n->integer_high};
        return true;
    }
    if (binary128(c->target, t))
        return quad_constant(c, n, bits);
    unsigned format = floating_format(c->target, t);
    if (n->kind == N_UNARY && n->op == '-') {
        if (!binary_constant_bits(c, n->left, bits))
            return false;
        Integer128 sign = wide_shift_left((Integer128){1, 0}, format * 8 - 1);
        bits->lo ^= sign.lo;
        bits->hi ^= sign.hi;
        return true;
    }
    if (n->kind == N_CAST && n->left->type->kind == TY_FLOAT &&
        floating_format(c->target, n->left->type) == format)
        return binary_constant_bits(c, n->left, bits);
    if (n->kind == N_COND) {
        bool test;
        return constant_truth(c, n->left, &test) &&
               binary_constant_bits(c, test ? n->right : n->third, bits);
    }
    long double real;
    if (!real_constant(c, n, &real))
        return false;
    if (t->size == 16) {
        uint64_t words[2];
        if (!extended_float_bits(c, real, words, n->loc))
            return false;
        *bits = (Integer128){words[0], words[1]};
    } else {
        *bits = (Integer128){float_bits(real, format), 0};
    }
    return true;
}

typedef struct {
    size_t offset;
    unsigned partial;
    bool pending;
} DataCursor;

static void flush_data_byte(FILE *out, DataCursor *cursor)
{
    if (cursor->pending) {
        fprintf(out, "\t.byte %u\n", cursor->partial);
        cursor->offset++;
        cursor->partial = 0;
        cursor->pending = false;
    }
}

static void seek_data(FILE *out, DataCursor *cursor, size_t offset)
{
    if (offset != cursor->offset) {
        flush_data_byte(out, cursor);
        padding(out, offset - cursor->offset);
        cursor->offset = offset;
    }
}

static bool data_bit_field(Context *c, FILE *out, DataCursor *cursor, Member member, Node *init)
{
    Node converted, floating;
    if (init->kind == N_CAST && init->left->type->kind == TY_FLOAT && init->left->kind != N_FLOAT) {
        long double real;
        if (!real_constant(c, init->left, &real)) {
            error(c, init->loc, "bit-field initializer is not an arithmetic constant");
            return false;
        }
        floating = (Node){.kind = N_FLOAT, .loc = init->left->loc, .type = init->left->type, .real = real};
        converted = *init;
        converted.left = &floating;
        init = &converted;
    }
    uint64_t value;
    if (!constant_int(c, init, &value)) {
        error(c, init->loc, "bit-field initializer is not an integer constant");
        return false;
    }
    /* Layout uses low-to-high bits on both supported little-endian targets. */
    for (unsigned done = 0; done < member.width;) {
        unsigned at = member.bit + done;
        unsigned position = at % 8;
        unsigned count = 8 - position;
        if (count > member.width - done)
            count = member.width - done;
        seek_data(out, cursor, member.offset + at / 8);
        unsigned part = (unsigned)(value >> done) & ((1u << count) - 1);
        cursor->partial |= part << position;
        cursor->pending = true;
        done += count;
    }
    return true;
}

static void data_initializer(Context *c, FILE *out, Type *t, Node *n)
{
    if (!n) {
        padding(out, t->size);
        return;
    }
    if (t->kind == TY_COMPLEX) {
        Node *real = constant_component(c, n, false);
        Node *imaginary = constant_component(c, n, true);
        if (!real || !imaginary) {
            error(c, n->loc, "unsupported or nonconstant complex initializer");
            return;
        }
        data_initializer(c, out, t->base, real);
        data_initializer(c, out, t->base, imaginary);
        return;
    }
    if (n->kind == N_INIT) {
        if (n->left) {
            error(c, n->loc, "unsupported or nonconstant static initializer");
            return;
        }
        DataCursor cursor = {0};
        for (size_t i = 0; i < n->list.len; i++) {
            Node *item = n->list.data[i];
            size_t index = item->integer;
            Member m = indexed_elements(t) ? (Member){.type=t->base, .offset=index * t->base->size}
                                          : t->members.data[index];
            if (m.bit_field) {
                if (!data_bit_field(c, out, &cursor, m, item->left))
                    return;
                continue;
            }
            seek_data(out, &cursor, m.offset);
            data_initializer(c, out, m.type, item->left);
            cursor.offset = m.offset + m.type->size;
        }
        flush_data_byte(out, &cursor);
        if (t->size > cursor.offset)
            padding(out, t->size - cursor.offset);
        return;
    }
    if (t->kind == TY_ARRAY && n->kind == N_SYMBOL && n->symbol->bytes) {
        size_t length = n->symbol->byte_count < t->size ? n->symbol->byte_count : t->size;
        bytes(out, n->symbol->bytes, length);
        padding(out, t->size - length);
        return;
    }
    if (t->kind == TY_FLOAT) {
        Integer128 bits;
        if (!binary_constant_bits(c, n, &bits))
            error(c, n->loc, "unsupported or nonconstant floating-point initializer");
        else if (t->size == 16)
            fprintf(out, "\t.quad %" PRIu64 ", %" PRIu64 "\n", bits.lo, bits.hi);
        else
            fprintf(out, "\t%s %" PRIu64 "\n",
                    t->size == 2 ? ".hword" : t->size == 4 ? ".long" : ".quad", bits.lo);
        return;
    }
    uint64_t value = 0;
    Symbol *sym = NULL;
    bool valid = t->kind == TY_PTR ? address_constant(c, n, &sym, &value) : constant_int(c, n, &value);
    if (!valid) {
        error(c, n->loc, "unsupported or nonconstant static initializer");
        return;
    }
    if (sym) {
        fprintf(out, "\t.quad %s%+" PRId64 "\n", sym->assembly, (int64_t)value);
        return;
    }
    const char *directive = t->size == 1 ? ".byte" : t->size == 2 ? ".hword" :
                            t->size == 4 ? ".long" : ".quad";
    if (t->size < 8)
        value &= (UINT64_C(1) << (8 * t->size)) - 1;
    fprintf(out, "\t%s %" PRIu64 "\n", directive, value);
}

void validate_static_initializer(Context *c, Type *t, Node *n)
{
    FILE *out = tmpfile();
    if (!out) {
        error(c, n->loc, "cannot create temporary file for initializer validation");
        return;
    }
    data_initializer(c, out, t, n);
    fclose(out);
}

bool symbol_may_be_preempted(const Symbol *s)
{
    return !s->internal;
}

void emit_function_entry(Context *c, FILE *out, Symbol *s)
{
    bool arm = c->target == &aarch64_linux;
    fputs("\t.text\n", out);
    unsigned alignment = arm ? 4 : 16;
    fprintf(out, "\t.balign %u\n", s->alignment > alignment ? s->alignment : alignment);
    if (!s->internal)
        fprintf(out, "\t.%s %s\n", arm ? "global" : "globl", s->assembly);
    fprintf(out, "\t.type %s, %cfunction\n%s:\n", s->assembly, arm ? '%' : '@', s->assembly);
}

void emit_static_data(Context *c, FILE *out, Symbol *s)
{
    Type *t = s->type;
    if (!t->complete) {
        if (t->kind == TY_ARRAY && s->tentative) {
            t->length = 1;
            t->complete = true;
            t->size = t->base->size;
        } else {
            error(c, s->loc, "object '%s' has incomplete type", s->name);
            return;
        }
    }
    fputs(s->thread_local_storage ? (s->init ? "\t.section .tdata,\"awT\",%progbits\n"
                                            : "\t.section .tbss,\"awT\",%nobits\n") :
          s->read_only ? "\t.section .rodata\n" :
          s->init ? "\t.data\n" : "\t.bss\n", out);
    if (!s->internal)
        fprintf(out, "\t.global %s\n", s->assembly);
    fprintf(out, "\t.balign %u\n\t.type %s, %%%s\n%s:\n", symbol_alignment(s), s->assembly,
            s->thread_local_storage ? "tls_object" : "object", s->assembly);
    if (s->bytes)
        bytes(out, s->bytes, s->byte_count);
    else
        data_initializer(c, out, t, s->init);
    fprintf(out, "\t.size %s, .-%s\n", s->assembly, s->assembly);
}
