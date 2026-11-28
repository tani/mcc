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

bool address_constant(Context *c, Node *n, Symbol **sym, uint64_t *add)
{
    uint64_t value;
    if (n->kind == N_ADDR)
        return static_address(c, n->left, sym, add);
    if (n->kind == N_CAST)
        return address_constant(c, n->left, sym, add);
    if (constant_int(c, n, &value)) {
        *add += value;
        return true;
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

bool quad_constant(Context *c, Node *n, Integer128 *result)
{
    Float128 value;
    if (!binary128(c->target, n->type)) {
        if (n->type->kind == TY_INT || n->type->kind == TY_BOOL) {
            Integer128 integer;
            if (!constant_integer(c, n, &integer))
                return false;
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
            if (b == (Float128)0)
                return false;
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
    Node *wide = n->kind == N_CAST && n->type->kind == TY_FLOAT && integer128(n->left->type) ?
                 n->left : integer128(n->type) ? n : NULL;
    if (wide) {
        Integer128 integer;
        if (!constant_integer(c, wide, &integer))
            return false;
        unsigned format = n->type->kind == TY_FLOAT && n->type->size < 16 ?
                          floating_format(c->target, n->type) : LDBL_MANT_DIG == 64 ? 10 : 16;
        Integer128 bits = wide_float_bits(integer, format, wide->type->uns);
        *result = binary_as_real(bits, format);
        return true;
    }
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
        switch (n->op) {
        case '+': *result = a + b; break;
        case '-': *result = a - b; break;
        case '*': *result = a * b; break;
        case '/':
            if (b == 0)
                return false;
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
    if (n->kind == N_CAST && integer128(n->left->type)) {
        Integer128 integer;
        if (!constant_integer(c, n->left, &integer))
            return false;
        *bits = wide_float_bits(integer, format, n->left->type->uns);
        return true;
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
    Integer128 value;
    if (!constant_integer(c, init, &value)) {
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
        unsigned part = (unsigned)wide_shift_right(value, done, true).lo & ((1u << count) - 1);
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
    if (integer128(t)) {
        Integer128 value;
        if (!constant_integer(c, n, &value))
            error(c, n->loc, "128-bit initializer is not an integer constant");
        else
            fprintf(out, "\t.quad %" PRIu64 ", %" PRIu64 "\n", value.lo, value.hi);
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
