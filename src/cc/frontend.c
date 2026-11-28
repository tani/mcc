#include "compiler.h"
#include "parser.h"
#include "int128_math.h"
#include "int128_float.h"
#include "complex_ops.h"
#include "quad.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#if !defined(__aarch64__)
extern Float128 strtof128(const char *restrict, char **restrict);
#endif

unsigned floating_format(const Target *target, Type *t)
{
    return t->size == 16 && target == &x86_64_linux && !t->private_quad ? 10 : t->size;
}

bool binary128(const Target *target, Type *t)
{
    return t->kind == TY_FLOAT && floating_format(target, t) == 16;
}

typedef struct { const char *name; Type *type; } Tag;
struct Scope {
    Scope *parent;
    Symbols names, bound_locals;
    VECTOR(Tag) tags;
    bool parameters;
};
struct EnumDefinition {
    EnumDefinition *previous;
    Type *type;
    Type *last_constant_type;
    Symbols constants;
    Loc loc;
    Integer128 next, largest, negative_magnitude;
    bool next_negative, next_overflow, has_wide_value;
};

static Symbol *frame_local(Context *, Symbol *, const char *, Type *, Loc);
static Type *save_array_sizes(Context *, Type *, Nodes *, Loc);
static bool variably_modified(Type *);

static Type *type(Context *c, TypeKind kind, unsigned size, unsigned align)
{
    Type *t = alloc(c, sizeof *t);
    *t = (Type){.kind = kind, .size = size, .align = align, .complete = true};
    return t;
}

Type *type_int(Context *c, unsigned rank, bool uns)
{
    const Target *t = c->target;
    unsigned sizes[] = {1, t->char_size, t->short_size, t->int_size, t->long_size, t->long_long_size, 16};
    Type *result = type(c, rank ? TY_INT : TY_BOOL, sizes[rank], sizes[rank]);
    result->rank = rank;
    result->uns = uns || !rank;
    return result;
}

Type *type_float(Context *c, unsigned size)
{
    return type(c, TY_FLOAT, size, size);
}

Type *type_binary128(Context *c)
{
    Type *t = type_float(c, 16);
    t->private_quad = true;
    return t;
}

Type *pointer(Context *c, Type *base)
{
    Type *t = type(c, TY_PTR, c->target->pointer_size, c->target->pointer_size);
    t->base = base;
    t->uns = true;
    return t;
}

static Type *array(Context *c, Type *base, size_t length, bool complete, Loc loc)
{
    if (base->kind == TY_VOID || base->kind == TY_FUNC || !base->complete)
        error(c, loc, "invalid array element type");
    if (base->size % base->align)
        error(c, loc, "array element size is not a multiple of its alignment");
    if (length && base->size > UINT_MAX / length) {
        error(c, loc, "array size is too large");
        length = 0;
    }
    Type *t = type(c, TY_ARRAY, (unsigned)(base->size * length), base->align);
    t->base = base;
    t->length = length;
    t->complete = complete;
    t->variable_size = base->variable_size;
    return t;
}

static Type *complex_type(Context *c, Type *base)
{
    Type *t = type(c, TY_COMPLEX, base->size * 2, base->align);
    t->base = unqualified_type(c, base);
    return t;
}

bool scalar(Type *t)
{
    return integer_type(t) || (t && (t->kind == TY_PTR || t->kind == TY_FLOAT ||
                                    t->kind == TY_COMPLEX));
}

static bool default_float_promotion(Type *t)
{
    return t->kind == TY_FLOAT && t->size == 4;
}

static bool promoted_parameter(Type *t)
{
    return (integer_type(t) && t->rank < 3) || default_float_promotion(t);
}

static bool compatible_array_lengths(Type *a, Type *b)
{
    return !a->complete || !b->complete || a->variable_bound || b->variable_bound ||
           a->array_star || b->array_star || a->length == b->length;
}

static bool compatible(Type *, Type *, bool);

static bool compatible(Type *a, Type *b, bool check_qualifiers)
{
    if (a == b)
        return true;
    if (!a || !b || a->kind != b->kind ||
        (check_qualifiers && a->qualifiers != b->qualifiers))
        return false;
    if (a->enumeration && b->enumeration)
        return a->base == b->base;
    switch (a->kind) {
    case TY_PTR: return compatible(a->base, b->base, true);
    case TY_COMPLEX: return compatible(a->base, b->base, false);
    case TY_ARRAY: return compatible_array_lengths(a, b) && compatible(a->base, b->base, true);
    case TY_FUNC:
        if (!compatible(a->base, b->base, true))
            return false;
        if (!a->prototype && !b->prototype)
            return true;
        if (!a->prototype || !b->prototype) {
            Type *prototype = a->prototype ? a : b;
            if (prototype->variadic)
                return false;
            for (size_t i = 0; i < prototype->members.len; i++)
                if (promoted_parameter(prototype->members.data[i].type))
                    return false;
            return true;
        }
        if (a->variadic != b->variadic || a->members.len != b->members.len)
            return false;
        for (size_t i = 0; i < a->members.len; i++) {
            Type *left = a->members.data[i].type;
            Type *right = b->members.data[i].type;
            if (!compatible(left, right, false))
                return false;
        }
        return true;
    case TY_STRUCT: case TY_UNION: return a->base && a->base == b->base;
    default: return a->size == b->size && a->uns == b->uns && a->rank == b->rank &&
                    a->plain_char == b->plain_char &&
                    a->private_quad == b->private_quad;
    }
}

bool same_type(Type *a, Type *b)
{
    return compatible(a, b, false);
}

static void set_qualifiers(Type *t, unsigned qualifiers)
{
    if (t->qualifiers & S_ATOMIC)
        t->align = t->nonatomic_align;
    t->qualifiers = qualifiers;
    if (qualifiers & S_ATOMIC) {
        t->nonatomic_align = t->align;
        if (t->size && t->size <= 16 && !(t->size & (t->size - 1)) && t->size > t->align)
            t->align = t->size;
    }
}

static bool tagged_type(Type *t)
{
    return t->kind == TY_STRUCT || t->kind == TY_UNION || t->enumeration;
}

static Type *tagged_variant(Context *c, Type *definition, unsigned qualifiers)
{
    for (Type *t = definition; t; t = t->qualified_next)
        if (t->qualifiers == qualifiers)
            return t;
    Type *result = alloc(c, sizeof *result);
    *result = *definition;
    set_qualifiers(result, qualifiers);
    definition->qualified_next = result;
    return result;
}

static Type *qualified(Context *c, Type *t, unsigned qualifiers)
{
    if (t->kind == TY_ARRAY && qualifiers) {
        Type *array_type = alloc(c, sizeof *array_type);
        *array_type = *t;
        array_type->base = qualified(c, t->base, t->base->qualifiers | qualifiers);
        return array_type;
    }
    if (t->qualifiers == qualifiers)
        return t;
    if (tagged_type(t))
        return tagged_variant(c, t->base, qualifiers);
    Type *result = alloc(c, sizeof *result);
    *result = *t;
    set_qualifiers(result, qualifiers);
    return result;
}

Type *unqualified_type(Context *c, Type *t)
{
    if (t->kind != TY_ARRAY)
        return qualified(c, t, 0);
    Type *base = unqualified_type(c, t->base);
    if (base == t->base)
        return t;
    Type *result = alloc(c, sizeof *result);
    *result = *t;
    result->base = base;
    return result;
}

static void update_qualified_types(Type *definition)
{
    for (Type *t = definition->qualified_next; t; t = t->qualified_next) {
        Type *next = t->qualified_next;
        unsigned qualifiers = t->qualifiers;
        *t = *definition;
        set_qualifiers(t, qualifiers);
        t->qualified_next = next;
    }
}

Type *atomic_type(Context *c, Type *t, Loc loc)
{
    if (t->qualifiers || t->variable_size || t->kind == TY_ARRAY || t->kind == TY_FUNC || t->kind == TY_VOID) {
        error(c, loc, "_Atomic requires an unqualified object type");
        return t;
    }
    return qualified(c, t, S_ATOMIC);
}

static void check_restrict(Context *c, Type *t, unsigned qualifiers, Loc loc)
{
    if ((qualifiers & S_RESTRICT) && (t->kind != TY_PTR || t->base->kind == TY_FUNC))
        error(c, loc, "restrict requires a pointer to an object or incomplete type");
}

static Type *composite_type(Context *c, Type *a, Type *b, bool expression)
{
    if (a == b)
        return a;
    switch (a->kind) {
    case TY_PTR: {
        Type *base = composite_type(c, a->base, b->base, expression);
        if (a->base == base)
            return a;
        Type *result = pointer(c, base);
        set_qualifiers(result, a->qualifiers);
        return result;
    }
    case TY_ARRAY: {
        Type *shape = a->complete ? a : b;
        Type *base = composite_type(c, a->base, b->base, expression);
        if (shape->base == base)
            return shape;
        Type *result = alloc(c, sizeof *result);
        *result = *shape;
        result->base = base;
        result->align = base->align;
        return result;
    }
    case TY_FUNC: {
        Type *signature = a->prototype ? a : b;
        Type *result = alloc(c, sizeof *result);
        *result = *signature;
        result->base = composite_type(c, a->base, b->base, expression);
        if (a->prototype && b->prototype) {
            result->members = (Members){0};
            for (size_t i = 0; i < a->members.len; i++) {
                Member parameter = a->members.data[i];
                Type *other = b->members.data[i].type;
                if (compatible(parameter.type, other, false))
                    parameter.type = composite_type(c, parameter.type, other, expression);
                PUSH(c, result->members, parameter);
            }
        }
        return result;
    }
    default:
        return a;
    }
}

Specs merge_specs(Context *c, Specs a, Specs b, Loc loc)
{
    unsigned builtin = S_CONST - 1u;
    if ((a.type && (b.flags & builtin)) || (b.type && (a.flags & builtin)))
        error(c, loc, "invalid combination of type specifiers");
    if (b.type) {
        if (a.type)
            error(c, loc, "duplicate type specifier");
        a.type = b.type;
    }
    if (b.flags == S_LONG && (a.flags & S_LONG)) {
        if (a.flags & S_LLONG)
            error(c, loc, "too many 'long' specifiers");
        a.flags |= S_LLONG;
    } else {
        if (a.flags & b.flags)
            error(c, loc, "duplicate type specifier");
        a.flags |= b.flags;
    }
    return a;
}

Type *spec_type(Context *c, Specs s, Loc loc)
{
    unsigned f = s.flags & (S_CONST - 1u);
    bool complex = (s.flags & S_COMPLEX) != 0;
    Type *t = s.type;
    if (s.flags & S_ENUM_FORWARD)
        error(c, loc, "a fixed enum forward declaration must stand alone");
    if (((s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER)) &
         ((s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER)) - 1)) != 0)
        error(c, loc, "conflicting storage classes");
    if (!t) {
        bool uns = f & S_UNSIGNED;
        bool bad = (f & S_SIGNED) && uns;
        if (f & S_VOID) {
            bad |= f != S_VOID;
            t = type(c, TY_VOID, 0, 1);
        } else if (f & S_BOOL) {
            bad |= f != S_BOOL;
            t = type_int(c, 0, true);
        } else if (f & (S_FLOAT | S_DOUBLE)) {
            unsigned width = f & S_LONG ? c->target->long_double_size : f == S_FLOAT ? 4 : 8;
            bad |= f != S_FLOAT && f != S_DOUBLE && f != (S_LONG | S_DOUBLE);
            t = type(c, TY_FLOAT, width, width);
        } else if (f & S_CHAR) {
            bad |= (f & ~(unsigned)(S_CHAR | S_SIGNED | S_UNSIGNED)) != 0;
            t = type_int(c, 1, uns || (!(f & S_SIGNED) && c->target->char_unsigned));
            t->plain_char = !(f & (S_SIGNED | S_UNSIGNED));
        } else if (f & S_SHORT) {
            bad |= (f & (S_LONG | S_LLONG)) != 0;
            t = type_int(c, 2, uns);
        } else {
            t = type_int(c, f & S_LLONG ? 5 : f & S_LONG ? 4 : 3, uns);
        }
        if (bad)
            error(c, loc, "invalid combination of type specifiers");
    }
    if (complex) {
        if (t->kind != TY_FLOAT) {
            error(c, loc, "invalid base type for _Complex");
            t = type(c, TY_FLOAT, 8, 8);
        }
        t = complex_type(c, t);
    }
    unsigned qualifiers = s.flags & S_QUALIFIERS;
    check_restrict(c, t, qualifiers, loc);
    if ((qualifiers & S_ATOMIC) && (t->kind == TY_ARRAY || t->kind == TY_FUNC || t->kind == TY_VOID)) {
        error(c, loc, "_Atomic cannot qualify an array, function, or void");
        return t;
    }
    return qualified(c, t, t->qualifiers | qualifiers);
}

Decl *decl(Context *c, DeclKind kind, Decl *inner, Loc loc)
{
    Decl *d = alloc(c, sizeof *d);
    *d = (Decl){.kind = kind, .inner = inner, .loc = loc};
    return d;
}

Decl *decl_name(Decl *d)
{
    while (d && d->kind != D_NAME)
        d = d->inner;
    return d;
}

Type *apply_decl(Context *c, Type *base, Decl *d)
{
    if (!d)
        return base;
    Type *t = base;
    switch (d->kind) {
    case D_NAME: return base;
    case D_POINTER:
        t = pointer(c, base);
        set_qualifiers(t, d->qualifiers);
        check_restrict(c, t, t->qualifiers, d->loc);
        break;
    case D_ARRAY: {
        uint64_t count = 0;
        bool variable = d->bound && !constant_int(c, d->bound, &count);
        if (variable && integer_type(d->bound->type) && c->dialect.standard == C90)
            warning_at(c, WARNING_PEDANTIC, d->loc, "ISO C90 forbids variable length arrays");
        if (variable && !integer_type(d->bound->type))
            error(c, d->loc, "array bound must be an integer expression");
        else if (!variable && d->bound && (int64_t)count <= 0) {
            error(c, d->loc, "array bound must be positive");
            count = 0;
        }
        t = array(c, base, (size_t)count, d->bound || d->array_star, d->loc);
        if (d->array_star && !c->scope->parameters)
            error(c, d->loc, "[*] requires function prototype scope");
        t->array_star = d->array_star;
        t->variable_size |= d->array_star;
        if (variable) {
            t->variable_size = true;
            t->variable_bound = d->bound;
        }
        t->qualifiers = d->qualifiers;
        break;
    }
    case D_FUNCTION:
        if (base->kind == TY_ARRAY || base->kind == TY_FUNC)
            error(c, d->loc, "function cannot return an array or a function");
        t = type(c, TY_FUNC, 0, 1);
        t->base = base;
        t->prototype = d->prototype;
        t->variadic = d->variadic;
        t->members = d->params;
        t->parameter_scope = d->parameter_scope;
        if (t->members.len == 1 && t->members.data[0].type->kind == TY_VOID &&
            !t->members.data[0].name && !t->variadic)
            t->members.len = 0;
        for (size_t i = 0; i < t->members.len; i++)
            if (t->members.data[i].type->kind == TY_VOID)
                error(c, d->loc, "parameter cannot have void type");
        break;
    }
    return apply_decl(c, t, d->inner);
}

Type *declaration_type(Context *c, Specs s, Decl *d, Loc loc)
{
    return apply_decl(c, spec_type(c, s, loc), d);
}

void enter_scope(Context *c)
{
    Scope *scope = alloc(c, sizeof *scope);
    scope->parent = c->scope;
    c->scope = scope;
}

void enter_parameter_scope(Context *c)
{
    enter_scope(c);
    c->scope->parameters = true;
}

void leave_scope(Context *c)
{
    c->scope = c->scope->parent;
}

static Symbol *find_in(Scope *scope, const char *name)
{
    for (size_t i = scope->names.len; i; i--)
        if (equal(scope->names.data[i - 1]->name, name))
            return scope->names.data[i - 1];
    return NULL;
}

static Symbol *find(Context *c, const char *name)
{
    for (Scope *s = c->scope; s; s = s->parent) {
        Symbol *result = find_in(s, name);
        if (result)
            return result;
    }
    return NULL;
}

Type *reference_typedef(Context *c, Token token)
{
    Symbol *symbol = find(c, token.text);
    if (!symbol || !symbol->is_typedef)
        return NULL;
    return symbol->type;
}

Type *find_typedef(Context *c, const char *name)
{
    Symbol *s = find(c, name);
    return s && s->is_typedef ? s->type : NULL;
}

static Symbol *symbol(Context *c, const char *name, Type *t, Loc loc)
{
    Symbol *s = alloc(c, sizeof *s);
    *s = (Symbol){.name = name, .assembly = name, .type = t, .loc = loc};
    return s;
}

Type *enum_type(Context *c, const char *name, Type *underlying, bool definition, Loc loc)
{
    Type *t = NULL;
    if (underlying && (!integer_type(underlying) || underlying->enumeration)) {
        error(c, loc, "invalid enum underlying type");
        underlying = type_int(c, 3, false);
    }
    if (name) {
        for (Scope *s = c->scope; s && !t; s = (definition || underlying) ? NULL : s->parent)
            for (size_t i = 0; i < s->tags.len; i++)
                if (equal(s->tags.data[i].name, name)) {
                    t = s->tags.data[i].type;
                    break;
                }
    }
    if (t && (!t->enumeration || (definition && t->enum_defined))) {
        error(c, loc, "conflicting declaration of enum '%s'", name);
        return underlying ? underlying : type_int(c, 3, false);
    }
    if (t && ((underlying && (!t->fixed_enum || !same_type(t, underlying))) ||
              (definition && !underlying && t->fixed_enum))) {
        error(c, loc, "conflicting underlying type for enum '%s'", name);
        return underlying ? underlying : type_int(c, 3, false);
    }
    if (!t && !definition && !underlying) {
        error(c, loc, "unknown enum tag '%s'", name);
        return type_int(c, 3, false);
    }
    if (!t) {
        Type *base = underlying ? unqualified_type(c, underlying) : type_int(c, 3, true);
        t = type(c, base->kind, base->size, base->align);
        t->rank = base->rank;
        t->uns = base->uns;
        t->plain_char = base->plain_char;
        t->enumeration = true;
        t->fixed_enum = underlying != NULL;
        t->base = t;
        t->complete = t->fixed_enum;
        if (name) {
            Tag item = {name, t};
            PUSH(c, c->scope->tags, item);
        }
    }
    return t;
}

void begin_enum(Context *c, const char *name, Type *underlying, Loc loc)
{
    EnumDefinition *enumeration = alloc(c, sizeof *enumeration);
    enumeration->previous = c->enumeration;
    enumeration->type = enum_type(c, name, underlying, true, loc);
    enumeration->loc = loc;
    c->enumeration = enumeration;
}

Type *end_enum(Context *c)
{
    EnumDefinition *enumeration = c->enumeration;
    c->enumeration = enumeration->previous;
    Type *t = enumeration->type;
    if (!t->enumeration)
        return t;
    if (!t->fixed_enum) {
        bool negative = wide_nonzero(enumeration->negative_magnitude);
        Type *base = NULL;
        for (unsigned rank = 3; rank <= 6; rank++) {
            base = type_int(c, rank, !negative);
            unsigned width = base->size * CHAR_BIT;
            if (wide_compare(enumeration->largest, wide_limit(width, negative, false), true) <= 0 &&
                wide_compare(enumeration->negative_magnitude, wide_limit(width, negative, true), true) <= 0)
                break;
            if (rank == 6)
                error(c, enumeration->loc, "enum values require an integer wider than 128 bits");
        }
        t->rank = base->rank;
        t->uns = base->uns;
        t->size = base->size;
        t->align = base->align;
        if (enumeration->has_wide_value)
            for (size_t i = 0; i < enumeration->constants.len; i++)
                enumeration->constants.data[i]->type = t;
    }
    t->complete = t->enum_defined = true;
    update_qualified_types(t);
    return t;
}

static void layout_record(Context *c, Type *t, Loc loc)
{
    bool is_union = t->kind == TY_UNION;
    size_t cursor = 0, alignment = 1;
    for (size_t i = 0; i < t->members.len; i++) {
        Member *m = &t->members.data[i];
        bool zero_width = m->bit_field && !m->width;
        unsigned align = m->type->align;
        if (m->requested_alignment > align)
            align = m->requested_alignment;
        m->offset = m->bit = 0;
        if ((!m->bit_field || m->name || c->target == &aarch64_linux) && align > alignment)
            alignment = align;
        if (zero_width) {
            if (!is_union)
                cursor = align_to(cursor, align * 8);
        } else if (m->bit_field) {
            if (is_union) {
                if (m->width > cursor)
                    cursor = m->width;
            } else {
                if (m->requested_alignment)
                    cursor = align_to(cursor, m->requested_alignment * 8);
                size_t boundary = align * 8;
                size_t start = cursor / boundary * boundary;
                if (cursor - start + m->width > m->type->size * 8) {
                    cursor = align_to(cursor, boundary);
                    start = cursor;
                }
                m->offset = start / 8;
                m->bit = (unsigned)(cursor - start);
                cursor += m->width;
            }
        } else if (is_union) {
            if (m->type->size * (size_t)8 > cursor)
                cursor = m->type->size * (size_t)8;
        } else {
            m->offset = align_to((cursor + 7) / 8, align);
            cursor = (m->offset + m->type->size) * 8;
        }
    }
    size_t size = align_to((cursor + 7) / 8, alignment);
    if (size > UINT_MAX)
        error(c, loc, "aggregate size is too large");
    t->size = (unsigned)size;
    t->align = (unsigned)alignment;
    update_qualified_types(t);
}

Type *record_type(Context *c, bool is_union, const char *tag, Members *members, Loc loc)
{
    TypeKind kind = is_union ? TY_UNION : TY_STRUCT;
    Type *t = NULL;
    if (tag) {
        for (Scope *s = c->scope; s && !t; s = members ? NULL : s->parent)
            for (size_t i = 0; i < s->tags.len; i++)
                if (equal(s->tags.data[i].name, tag)) {
                    t = s->tags.data[i].type;
                    break;
                }
    }
    if (!t) {
        t = type(c, kind, 0, 1);
        t->base = t;
        t->complete = false;
        if (tag) {
            Tag item = {tag, t};
            PUSH(c, c->scope->tags, item);
        }
    } else if (t->kind != kind) {
        error(c, loc, "tag '%s' used with the wrong aggregate kind", tag);
        return t;
    }
    if (!members)
        return t;
    if (t->complete) {
        error(c, loc, "redefinition of aggregate '%s'", tag);
        return t;
    }
    for (size_t i = 0; i < members->len; i++) {
        Member *m = &members->data[i];
        if (!m->name && !m->bit_field && m->type->kind != TY_STRUCT && m->type->kind != TY_UNION)
            error(c, loc, "unnamed member must be a structure or union");
        for (size_t j = 0; j < i; j++)
            if (m->name && members->data[j].name && equal(m->name, members->data[j].name))
                error(c, loc, "duplicate member '%s'", m->name);
        if (variably_modified(m->type)) {
            error(c, loc, "member '%s' has variably modified type", m->name);
            return t;
        }
        bool flexible = m->type->kind == TY_ARRAY && !m->type->complete && !is_union && i &&
                        i + 1 == members->len;
        if (m->type->kind == TY_VOID || m->type->kind == TY_FUNC ||
            (!m->type->complete && !flexible)) {
            error(c, loc, "member '%s' has an incomplete or invalid type", m->name);
            return t;
        }
    }
    t->members = *members;
    t->complete = true;
    layout_record(c, t, loc);
    return t;
}

static unsigned requested_alignment(Context *c, Specs s, Type *t, Loc loc)
{
    if (s.iso_alignment && s.iso_alignment < t->align)
        error(c, loc, "_Alignas cannot reduce the natural alignment of an object or member");
    return s.iso_alignment;
}

static void apply_noreturn(Context *c, Type *t, Specs *specs, bool parameter, Loc loc)
{
    if (specs->noreturn_specifier &&
        (t->kind != TY_FUNC || (specs->flags & S_TYPEDEF) || parameter))
        error(c, loc, "_Noreturn is only permitted on function declarations");
}

void add_member(Context *c, Members *list, Specs s, Decl *d, bool parameter, Loc loc)
{
    Decl *name = decl_name(d);
    Member m = {.name = name ? name->name : NULL};
    m.type = declaration_type(c, s, d, loc);
    apply_noreturn(c, m.type, &s, parameter, loc);
    if (d && d->bit_width) {
        uint64_t width = 0;
        m.bit_field = true;
        if (!integer_type(m.type) || (m.type->qualifiers & S_ATOMIC) ||
            !constant_int(c, d->bit_width, &width) ||
            width > (m.type->kind == TY_BOOL ? 1u : m.type->size * 8) || (!width && m.name))
            error(c, loc, "invalid bit-field width or type");
        else
            m.width = (unsigned)width;
    }
    if (parameter && s.has_alignas)
        error(c, loc, "alignment cannot be specified for a parameter");
    else if (m.bit_field && s.has_alignas)
        error(c, loc, "_Alignas cannot be specified for a bit-field");
    else
        m.requested_alignment = requested_alignment(c, s, m.type, loc);
    PUSH(c, *list, m);
}

void add_parameter(Context *c, Decl *function, Specs specs, Decl *d, Loc loc)
{
    add_member(c, &function->params, specs, d, true, loc);
    Member *m = &function->params.data[function->params.len - 1];
    if (m->type->kind == TY_ARRAY) {
        m->parameter_array = m->type;
        m->type = pointer(c, m->parameter_array->base);
        m->type->qualifiers = m->parameter_array->qualifiers;
    } else if (m->type->kind == TY_FUNC) {
        m->type = pointer(c, m->type);
    }
    if (!m->name)
        return;

    if (find_in(c->scope, m->name)) {
        error(c, loc, "duplicate parameter name '%s'", m->name);
        return;
    }
    m->parameter = symbol(c, m->name, m->type, loc);
    m->parameter->register_storage = (specs.flags & S_REGISTER) != 0;
    PUSH(c, c->scope->names, m->parameter);
}

Decl *finish_parameters(Context *c, Decl *function)
{
    function->parameter_scope = c->scope;
    leave_scope(c);
    return function;
}

static const char *const builtins[] = {
    [BUILTIN_VA_ARG] = "__mcc_va_arg",
    [BUILTIN_VA_START] = "__mcc_va_start",
    [BUILTIN_VA_END] = "__mcc_va_end",
    [BUILTIN_VA_COPY] = "__mcc_va_copy",
    [BUILTIN_OFFSETOF] = "__mcc_offsetof",
    [BUILTIN_COMPLEX] = "__mcc_complex",
};

typedef struct { const char *name; unsigned operation, arguments; } AtomicBuiltin;

static const AtomicBuiltin atomic_builtins[] = {
    {"__mcc_atomic_value_load", AT_LOAD, 2},
    {"__mcc_atomic_value_store", AT_STORE, 3},
    {"__mcc_atomic_value_exchange", AT_EXCHANGE, 3},
    {"__mcc_atomic_value_compare", AT_COMPARE, 6},
    {"__mcc_atomic_value_add", AT_ADD, 3}, {"__mcc_atomic_value_sub", AT_SUB, 3},
    {"__mcc_atomic_value_and", AT_AND, 3}, {"__mcc_atomic_value_or", AT_OR, 3},
    {"__mcc_atomic_value_xor", AT_XOR, 3},
    {"__mcc_atomic_object_lock_free", AT_LOCK_FREE, 1},
    {"__mcc_atomic_thread_fence", AT_THREAD_FENCE, 1},
    {"__mcc_atomic_signal_fence", AT_SIGNAL_FENCE, 1},
};

static const AtomicBuiltin *find_atomic_builtin(const char *name)
{
    for (size_t i = 0; i < sizeof atomic_builtins / sizeof *atomic_builtins; i++)
        if (equal(name, atomic_builtins[i].name))
            return &atomic_builtins[i];
    return NULL;
}

bool function_noreturn(const Symbol *s)
{
    return s && s->type->kind == TY_FUNC && s->noreturn;
}

Builtin builtin_kind(const char *name)
{
    for (unsigned i = 1; i < sizeof builtins / sizeof *builtins; i++)
        if (builtins[i] && equal(name, builtins[i]))
            return (Builtin)i;
    return find_atomic_builtin(name) ? BUILTIN_ATOMIC : BUILTIN_NONE;
}

void setup_types(Context *c)
{
    enter_scope(c);
    Members fields = {0};
    bool array_va_list = c->target == &x86_64_linux;
    Type *p = pointer(c, type(c, TY_VOID, 0, 1));
    Type *offset_type = type_int(c, 3, array_va_list);
    const Member aarch64_fields[] = {
        {.name="__stack",.type=p}, {.name="__gr_top",.type=p}, {.name="__vr_top",.type=p},
        {.name="__gr_offs",.type=offset_type}, {.name="__vr_offs",.type=offset_type}
    };
    const Member x86_64_fields[] = {
        {.name="gp_offset",.type=offset_type}, {.name="fp_offset",.type=offset_type},
        {.name="overflow_arg_area",.type=p}, {.name="reg_save_area",.type=p}
    };
    const Member *members = array_va_list ? x86_64_fields : aarch64_fields;
    size_t count = array_va_list ? sizeof x86_64_fields / sizeof *x86_64_fields :
                                   sizeof aarch64_fields / sizeof *aarch64_fields;
    for (size_t n = 0; n < count; n++)
        PUSH(c, fields, members[n]);
    Type *va_record = record_type(c, false, NULL, &fields, (Loc){0});
    c->va_list_type = array_va_list ? array(c, va_record, 1, true, (Loc){0}) : va_record;
    Symbol *s = symbol(c, "__mcc_va_list", c->va_list_type, (Loc){0});
    s->is_typedef = true;
    PUSH(c, c->scope->names, s);
    Type *nothing = type(c, TY_VOID, 0, 1);
    static const Builtin special_calls[] = {
        BUILTIN_VA_START, BUILTIN_VA_END, BUILTIN_VA_COPY,
    };
    Type *builtin = type(c, TY_FUNC, 0, 1);
    builtin->base = nothing;
    for (size_t j = 0; j < sizeof special_calls / sizeof *special_calls; j++) {
        s = symbol(c, builtins[special_calls[j]], builtin, (Loc){0});
        PUSH(c, c->scope->names, s);
    }
    for (size_t j = 0; j < sizeof atomic_builtins / sizeof *atomic_builtins; j++) {
        s = symbol(c, atomic_builtins[j].name, builtin, (Loc){0});
        PUSH(c, c->scope->names, s);
    }

}

Node *node(Context *c, NodeKind kind, Loc loc, Node *left, Node *right)
{
    Node *n = alloc(c, sizeof *n);
    *n = (Node){.kind = kind, .loc = loc, .left = left, .right = right};
    return n;
}

Node *integer(Context *c, Loc loc, uint64_t value, Type *t)
{
    Node *n = node(c, N_INT, loc, NULL, NULL);
    n->type = t;
    n->integer = value;
    if (integer128(t) && !t->uns && value >> 63)
        n->integer_high = UINT64_MAX;
    return n;
}

static unsigned escape(Context *c, const char **text, Loc loc)
{
    const unsigned char *p = (const unsigned char *)*text;
    unsigned value = *p++;
    if (value == '\\') {
        value = *p++;
        switch (value) {
        case '\\': case '\'': case '"': case '?': break;
        case 'a': value = '\a'; break;
        case 'b': value = '\b'; break;
        case 'f': value = '\f'; break;
        case 'n': value = '\n'; break;
        case 'r': value = '\r'; break;
        case 't': value = '\t'; break;
        case 'v': value = '\v'; break;
        case 'u': case 'U': {
            unsigned digits = value == 'u' ? 4 : 8;
            value = 0;
            for (unsigned i = 0; i < digits; i++) {
                if (!isxdigit(*p)) {
                    error(c, loc, "incomplete universal character name");
                    break;
                }
                unsigned digit = isdigit(*p) ? *p - '0' : tolower(*p) - 'a' + 10;
                value = value * 16 + digit;
                p++;
            }
            if (value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
                error(c, loc, "invalid universal character name");
            break;
        }
        case 'x':
            value = 0;
            if (!isxdigit(*p))
                error(c, loc, "expected hexadecimal escape digits");
            while (isxdigit(*p)) {
                unsigned digit = isdigit(*p) ? *p - '0' : tolower(*p) - 'a' + 10;
                value = value * 16 + digit;
                p++;
            }
            break;
        default:
            if (value >= '0' && value <= '7') {
                value -= '0';
                for (int i = 0; i < 2 && *p >= '0' && *p <= '7'; i++)
                    value = value * 8 + *p++ - '0';
            } else {
                error(c, loc, "unsupported escape sequence");
            }
        }
    }
    *text = (const char *)p;
    return value;
}

static unsigned utf8(Context *c, const char **text, Loc loc)
{
    const unsigned char *p = (const unsigned char *)*text;
    unsigned value = *p;
    unsigned width = value < 0x80 ? 1 : value >= 0xc2 && value <= 0xdf ? 2 :
                     value >= 0xe0 && value <= 0xef ? 3 :
                     value >= 0xf0 && value <= 0xf4 ? 4 : 0;
    if (!width) {
        error(c, loc, "invalid UTF-8 in literal");
        (*text)++;
        return 0;
    }
    if (width > 1) {
        value &= (1u << (7 - width)) - 1;
        for (unsigned i = 1; i < width; i++) {
            if ((p[i] & 0xc0) != 0x80) {
                error(c, loc, "invalid UTF-8 in literal");
                (*text)++;
                return 0;
            }
            value = (value << 6) | (p[i] & 0x3f);
        }
        if ((width == 3 && value < 0x800) || (width == 4 && value < 0x10000) ||
            value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
            error(c, loc, "invalid UTF-8 in literal");
    }
    *text += width;
    return value;
}

Node *literal(Context *c, Token token)
{
    const char *s = token.text;
    if (token.kind == CHARACTER) {
        uint64_t value = 0;
        unsigned rank = 3;
        bool uns = false;
        bool wide = strchr("LuU", *s) != NULL;
        if (wide) {
            rank = *s == 'u' ? 2 : 3;
            uns = *s != 'L' || c->target->wchar_unsigned;
            s++;
        }
        if (*s != '\'' || s[1] == '\'')
            error(c, token.loc, "invalid or unsupported character constant");
        else if (wide) {
            const char *p = s + 1;
            value = *p == '\\' ? escape(c, &p, token.loc) : utf8(c, &p, token.loc);
            if (*p != '\'' || (rank == 2 && value > UINT16_MAX))
                error(c, token.loc, "invalid wide character constant");
        }
        else {
            const char *p = s + 1;
            while (*p && *p != '\'')
                value = (value << 8) | (escape(c, &p, token.loc) & 255);
        }
        return integer(c, token.loc, value, type_int(c, rank, uns));
    }
    bool hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    if (strchr(s, '.') || strpbrk(s, hex ? "pP" : "eE")) {
        char *end;
        long double real = strtold(s, &end);
        unsigned width = 8;
        if (*end && (end[0] == 'f' || end[0] == 'F')) {
            width = 4;
            real = strtof(s, NULL);
            end++;
        }
        else if (*end && (end[0] == 'l' || end[0] == 'L')) {
            width = c->target->long_double_size;
            end++;
        } else {
            real = strtod(s, NULL);
        }
        if (end == s || *end)
            error(c, token.loc, "invalid floating constant '%s'", s);
        Node *n = node(c, N_FLOAT, token.loc, NULL, NULL);
        n->type = type_float(c, width);
        n->real = real;
        if (binary128(c->target, n->type)) {
#if defined(__aarch64__)
            Float128 quad = (Float128)real;
#else
            Float128 quad = strtof128(s, NULL);
#endif
            Integer128 bits;
            memcpy(&bits, &quad, sizeof bits);
            n->integer = bits.lo;
            n->integer_high = bits.hi;
            n->flags |= FLOAT_BITS_LITERAL;
        }
        return n;
    }
    char *end;
    errno = 0;
    unsigned base = 0;
    const char *start = s;
    if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        if (c->dialect.standard < C23)
            extension(c, token.loc, "binary literal");
        start += 2;
        base = 2;
    }
    uint64_t value = strtoull(start, &end, (int)base);
    if (end == start || errno == ERANGE)
        error(c, token.loc, "invalid integer constant '%s'", s);
    char suffix[4] = {0};
    size_t length = strlen(end);
    if (length < sizeof suffix)
        for (size_t i = 0; i < length; i++)
            suffix[i] = (char)tolower((unsigned char)end[i]);
    if (length >= sizeof suffix ||
        (*suffix && !equal(suffix,"u") && !equal(suffix,"l") && !equal(suffix,"ll") &&
         !equal(suffix,"ul") && !equal(suffix,"lu") && !equal(suffix,"ull") && !equal(suffix,"llu")))
        error(c, token.loc, "invalid integer suffix in '%s'", s);
    bool uns = strchr(suffix, 'u') != NULL;
    unsigned rank = strstr(suffix, "ll") ? 5 : strchr(suffix, 'l') ? 4 : 3;
    if (rank == 3 && value > (uns ? UINT32_MAX : INT32_MAX)) {
        if (s[0] == '0' && value <= UINT32_MAX)
            uns = true;
        else
            rank = 4;
    }
    if (value > INT64_MAX && !uns) {
        if (s[0] != '0')
            error(c, token.loc, "decimal constant is too large for a signed integer");
        uns = true;
    }
    return integer(c, token.loc, value, type_int(c, rank, uns));
}

static char string_prefix(const char *text)
{
    if (text[0] == 'u' && text[1] == '8')
        return '8';
    return strchr("LuU", text[0]) ? text[0] : 0;
}

static size_t decode_string(Context *c, Token token, unsigned width, unsigned char *bytes)
{
    char prefix = string_prefix(token.text);
    const char *s = token.text + (prefix == '8' ? 2 : prefix ? 1 : 0);
    s++;
    size_t length = 0;
    while (*s && *s != '"') {
        bool universal = s[0] == '\\' && (s[1] == 'u' || s[1] == 'U');
        unsigned cp = width == 1 || *s == '\\' ? escape(c, &s, token.loc) : utf8(c, &s, token.loc);
        if (width == 1 && universal && cp > 0x7f) {
            unsigned n = cp <= 0x7ff ? 2 : cp <= 0xffff ? 3 : 4;
            bytes[length++] = (unsigned char)(((0xff << (8 - n)) & 0xff) | (cp >> (6 * (n - 1))));
            for (unsigned i = n - 1; i; i--)
                bytes[length++] = (unsigned char)(0x80 | ((cp >> (6 * (i - 1))) & 0x3f));
            continue;
        }
        if (width == 2 && cp > UINT16_MAX) {
            unsigned first = 0xd800 + ((cp - 0x10000) >> 10);
            bytes[length++] = (unsigned char)first;
            bytes[length++] = (unsigned char)(first >> 8);
            cp = 0xdc00 + ((cp - 0x10000) & 0x3ff);
        }
        for (unsigned i = 0; i < width; i++)
            bytes[length++] = (unsigned char)(cp >> (i * 8));
    }
    return length;
}

static Node *string_literal(Context *c, Type *element, const unsigned char *bytes, size_t length, Loc loc)
{
    Type *t = array(c, element, length / element->size, true, loc);
    Symbol *sym = symbol(c, format(c, ".Lstr%u", c->unique++), t, loc);
    sym->defined = sym->internal = sym->read_only = true;
    sym->bytes = bytes;
    sym->byte_count = length;
    PUSH(c, c->globals, sym);
    Node *n = node(c, N_SYMBOL, loc, NULL, NULL);
    n->type = t;
    n->symbol = sym;
    return n;
}

Node *strings(Context *c, Tokens tokens)
{
    Loc loc = tokens.data[0].loc;
    char prefix = 0;
    size_t capacity = 1;
    for (size_t i = 0; i < tokens.len; i++) {
        Token token = tokens.data[i];
        char current = string_prefix(token.text);
        if (current && prefix && current != prefix)
            error(c, token.loc, "incompatible string literal prefixes");
        if (current)
            prefix = current;
        size_t length = strlen(token.text);
        if (length > SIZE_MAX / 4 - capacity) {
            error(c, token.loc, "string literal is too large");
            return integer(c, loc, 0, type_int(c, 3, false));
        }
        capacity += length;
    }
    unsigned width = prefix == 'u' ? 2 : prefix == 'U' || prefix == 'L' ? 4 : 1;
    bool uns = width == 1 ? c->target->char_unsigned : prefix != 'L' || c->target->wchar_unsigned;
    unsigned char *bytes = alloc(c, capacity * width);
    size_t length = 0;
    for (size_t i = 0; i < tokens.len; i++)
        length += decode_string(c, tokens.data[i], width, bytes + length);
    length += width;
    Type *element = type_int(c, width == 1 ? 1 : width == 2 ? 2 : 3, uns);
    element->plain_char = width == 1;
    return string_literal(c, element, bytes, length, loc);
}

static Symbol *predefined_function_name(Context *c, const char *name, Loc loc)
{
    if (!c->function || !equal(name, "__func__"))
        return NULL;
    Symbol *s = c->function->function_name;
    if (!s) {
        Token token = {.kind = STRING, .text = format(c, "\"%s\"", c->function->name), .loc = loc};
        s = strings(c, (Tokens){.data = &token, .len = 1})->symbol;
        s->type = qualified(c, s->type, S_CONST);
        c->function->function_name = s;
    }
    return s;
}

Node *reference(Context *c, const char *name, Loc loc)
{
    Symbol *s = find(c, name);
    if (!s)
        s = predefined_function_name(c, name, loc);
    if (!s || s->is_typedef) {
        error(c, loc, "use of undeclared identifier '%s'", name);
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    if (s->enum_constant) {
        Node *n = integer(c, loc, s->enum_value.lo, s->type);
        n->integer_high = s->enum_value.hi;
        return n;
    }
    Node *n = node(c, N_SYMBOL, loc, NULL, NULL);
    n->symbol = s;
    n->type = s->type;
    return n;
}

static bool lvalue(Node *n)
{
    if (n->kind == N_MEMBER)
        return lvalue(n->left);
    return n->kind == N_SYMBOL || n->kind == N_DEREF || n->kind == N_COMPOUND;
}

static bool const_subobject(Type *t)
{
    if (t->qualifiers & S_CONST)
        return true;
    if (t->kind == TY_ARRAY)
        return const_subobject(t->base);
    if (t->kind == TY_STRUCT || t->kind == TY_UNION)
        for (size_t i = 0; i < t->members.len; i++)
            if (const_subobject(t->members.data[i].type))
                return true;
    return false;
}

static Node *address(Context *c, Node *n, Type *t, Loc loc)
{
    Node *result = node(c, N_ADDR, loc, n, NULL);
    result->type = pointer(c, t);
    return result;
}

static Symbol *find_label(Symbols labels, const char *name)
{
    for (size_t i = 0; i < labels.len; i++)
        if (equal(labels.data[i]->name, name))
            return labels.data[i];
    return NULL;
}

static Symbol *new_label_symbol(Context *c, const char *name, Loc loc)
{
    Symbol *s = symbol(c, name, type(c, TY_VOID, 0, 1), loc);
    s->assembly = format(c, ".Lmcc_label_%u", c->unique++);
    s->internal = true;
    s->owner = c->function;
    return s;
}

static Symbol *resolve_label(Context *c, const char *name, Loc loc)
{
    Symbol *s = find_label(c->function->labels, name);
    if (s)
        return s;
    s = new_label_symbol(c, name, loc);
    PUSH(c, c->function->labels, s);
    return s;
}

Node *labeled_statement(Context *c, const char *name, Node *statement, bool definition, Loc loc)
{
    Symbol *s = resolve_label(c, name, loc);
    NodeKind kind = definition ? N_LABEL : N_GOTO;
    if (definition) {
        if (s->defined)
            error(c, loc, "duplicate label '%s'", name);
        s->defined = true;
    } else {
        s->label_referenced = true;
    }
    Node *result = node(c, kind, loc, statement, NULL);
    result->symbol = s;
    return result;
}

Node *decay(Context *c, Node *n)
{
    if (n->type->kind == TY_ARRAY)
        return address(c, n, n->type->base, n->loc);
    if (n->type->kind == TY_FUNC)
        return address(c, n, n->type, n->loc);
    return n;
}

Node *convert(Context *c, Node *n, Type *to, Loc loc)
{
    n = decay(c, n);
    if (compatible(n->type, to, true) ||
        (aggregate(to) && same_type(n->type, to)))
        return n;
    Type *from = n->type;
    bool from_noninteger = from->kind == TY_FLOAT || from->kind == TY_COMPLEX;
    bool to_noninteger = to->kind == TY_FLOAT || to->kind == TY_COMPLEX;
    if (to->kind != TY_VOID && (!scalar(n->type) || !scalar(to) ||
        (from_noninteger && to->kind == TY_PTR) || (n->type->kind == TY_PTR && to_noninteger))) {
        error(c, loc, "invalid conversion");
        return n;
    }
    Node *cast = node(c, N_CAST, loc, n, NULL);
    cast->type = to;
    return cast;
}

static bool object_type(Type *t)
{
    return t->kind != TY_VOID && t->kind != TY_FUNC;
}

static Node *with_type_evaluations(Context *c, Nodes evaluations, Node *expr, Loc loc)
{
    for (size_t i = evaluations.len; i > 0; i--)
        expr = comma_expression(c, evaluations.data[i - 1], expr, loc);
    return expr;
}

Node *cast_expression(Context *c, Node *n, Type *to, Loc loc)
{
    n = decay(c, n);
    if (to->kind != TY_VOID && (!scalar(to) || !scalar(n->type))) {
        error(c, loc, "cast requires scalar types");
        return n;
    }
    to = qualified(c, to, 0);
    Nodes evaluations = {0};
    if (c->function || c->scope->parameters)
        to = save_array_sizes(c, to, &evaluations, loc);
    Node *value = convert(c, n, to, loc);
    if (value == n && (lvalue(n) || (n->type != to && variably_modified(to)))) {
        value = node(c, N_CAST, loc, n, NULL);
        value->type = to;
    }
    return with_type_evaluations(c, evaluations, value, loc);
}

static Node *promote(Context *c, Node *n)
{
    return integer_type(n->type) && (n->type->rank < 3 ||
                                     (n->width && n->width < c->target->int_size * 8)) ?
        convert(c, n, type_int(c, 3, false), n->loc) : n;
}

Node *comma_expression(Context *c, Node *left, Node *right, Loc loc)
{
    Node *value = right;
    Node *result = node(c, N_SEQUENCE, loc, left, value);
    result->type = value->type;
    return result;
}

static Type *common_type(Context *c, Type *a, Type *b)
{
    if (a->kind == TY_COMPLEX || b->kind == TY_COMPLEX)
        return complex_type(c, common_type(c, a->kind == TY_COMPLEX ? a->base : a,
                                          b->kind == TY_COMPLEX ? b->base : b));
    if (a->kind == TY_FLOAT && b->kind == TY_FLOAT && a->size == b->size) {
        return a->private_quad ? a : b;
    }
    if (a->kind == TY_FLOAT || b->kind == TY_FLOAT)
        return b->kind != TY_FLOAT || (a->kind == TY_FLOAT && a->size >= b->size) ? a : b;
    if (a->rank < b->rank) {
        Type *tmp = a;
        a = b;
        b = tmp;
    }
    bool uns = a->uns || (b->uns && a->size <= b->size);
    return type_int(c, a->rank, uns);
}

static bool integer_constant_operands(Node *n)
{
    if (!integer_type(n->type))
        return false;
    switch (n->kind) {
    case N_INT:
        return true;
    case N_CAST:
        return n->left->kind == N_FLOAT || integer_constant_operands(n->left);
    case N_UNARY:
        return integer_constant_operands(n->left);
    case N_BINARY:
        return integer_constant_operands(n->left) && integer_constant_operands(n->right);
    case N_COND:
        return integer_constant_operands(n->left) && integer_constant_operands(n->right) &&
               integer_constant_operands(n->third);
    default:
        return false;
    }
}

static bool constant_pointer(Context *, Node *, uint64_t *);

static bool null_pointer_constant(Context *c, Node *n)
{
    if (n->kind == N_CAST && n->type->kind == TY_PTR &&
        n->type->base->kind == TY_VOID && !n->type->base->qualifiers)
        n = n->left;
    uint64_t value;
    return integer_constant_operands(n) && constant_int(c, n, &value) && value == 0;
}

static bool void_object_pair(Type *a, Type *b)
{
    return (a->kind == TY_VOID && object_type(b)) ||
           (b->kind == TY_VOID && object_type(a));
}

static unsigned pointed_to_qualifiers(Type *t)
{
    while (t->kind == TY_ARRAY)
        t = t->base;
    return t->qualifiers;
}

static bool compatible_pointer_targets(Type *a, Type *b)
{
    while (a->kind == TY_ARRAY && b->kind == TY_ARRAY) {
        if (!compatible_array_lengths(a, b))
            return false;
        a = a->base;
        b = b->base;
    }
    return same_type(a, b) && !((a->qualifiers ^ b->qualifiers) & S_ATOMIC);
}

static void diagnose_array_qualification(Context *c, Type *a, Type *b, Loc loc)
{
    if (a->kind == TY_ARRAY && b->kind == TY_ARRAY && c->dialect.standard < C23 &&
        pointed_to_qualifiers(a) != pointed_to_qualifiers(b))
        extension(c, loc, "pointer conversion between arrays with different qualifiers");
}

static Node *implicitly(Context *c, Node *n, Type *to, Loc loc)
{
    n = decay(c, n);
    if (to->kind == TY_PTR && !null_pointer_constant(c, n)) {
        if (n->type->kind == TY_PTR) {
            Type *dest = to->base, *source = n->type->base;
            if (!compatible_pointer_targets(dest, source) && !void_object_pair(dest, source))
                error(c, loc, "incompatible pointer conversion");
            else {
                diagnose_array_qualification(c, dest, source, loc);
                if ((pointed_to_qualifiers(source) & ~pointed_to_qualifiers(dest) & ~(unsigned)S_ATOMIC))
                    error(c, loc, "pointer conversion discards qualifiers");
            }
        } else {
            error(c, loc, "expected a compatible pointer or null pointer constant");
        }
    } else if (integer_type(to) && to->kind != TY_BOOL && n->type->kind == TY_PTR) {
        error(c, loc, "implicit conversion from pointer to integer");
    }
    return convert(c, n, to, loc);
}

static Type *common_pointer(Context *c, Node *a, Node *b, bool allow_null_void, Loc loc)
{
    Type *left = a->type, *right = b->type;
    if (allow_null_void) {
        if (left->kind == TY_PTR && null_pointer_constant(c, b))
            return qualified(c, left, 0);
        if (right->kind == TY_PTR && null_pointer_constant(c, a))
            return qualified(c, right, 0);
    }
    if (left->kind != TY_PTR || right->kind != TY_PTR) {
        error(c, loc, "invalid pointer operands");
        return NULL;
    }
    Type *x = left->base, *y = right->base, *base;
    if (compatible_pointer_targets(x, y)) {
        diagnose_array_qualification(c, x, y, loc);
        if (!allow_null_void && !object_type(x)) {
            error(c, loc, "ordered comparison requires pointers to object types");
            return NULL;
        }
        base = composite_type(c, x, y, true);
    } else if (allow_null_void && void_object_pair(x, y)) {
        base = x->kind == TY_VOID ? x : y;
    } else {
        error(c, loc, "incompatible pointer operands");
        return NULL;
    }
    unsigned qualifiers = pointed_to_qualifiers(x) | pointed_to_qualifiers(y);
    if (base->kind == TY_VOID)
        qualifiers &= ~(unsigned)S_ATOMIC;
    Type *result = pointer(c, qualified(c, base, qualifiers));
    return result;
}

Node *unary(Context *c, int op, Node *n, Loc loc)
{
    if (op == '&') {
        Node *object = n;
        while (object->kind == N_MEMBER)
            object = object->left;
        if (n->width)
            error(c, loc, "cannot take address of bit-field");
        else if (object->kind == N_SYMBOL && object->symbol->register_storage)
            error(c, loc, "cannot take address of register variable");
        else if (!lvalue(n))
            error(c, loc, "operand of '&' is not an lvalue or function");
        return address(c, n, n->type, loc);
    }
    n = decay(c, n);
    if (op == '*') {
        Node *result = node(c, N_DEREF, loc, n, NULL);
        if (n->type->kind != TY_PTR) {
            error(c, loc, "operand of '*' is not a pointer");
            result->type = type_int(c, 3, false);
        } else {
            result->type = n->type->base;
        }
        return result;
    }
    n = promote(c, n);
    if (!scalar(n->type) || (op == '~' && !integer_type(n->type)) ||
        (op != '!' && n->type->kind == TY_PTR))
        error(c, loc, "invalid unary operand");
    if (op == '+')
        return n;
    Node *result = node(c, N_UNARY, loc, n, NULL);
    result->op = op;
    result->type = op == '!' ? type_int(c, 3, false) : result->left->type;
    return result;
}

Node *complex_builtin(Context *c, Node *real, Node *imaginary, Loc loc)
{
    if (real->type->kind != TY_FLOAT || !same_type(real->type, imaginary->type)) {
        error(c, loc, "__mcc_complex requires two operands of the same real floating type");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    Node *result = node(c, N_COMPLEX, loc, real, imaginary);
    result->type = complex_type(c, real->type);
    return result;
}

static Node *fold_float_complex(Context *c, Node *n, bool imaginary)
{
    Node *ar = constant_component(c, n->left, false);
    Node *ai = constant_component(c, n->left, true);
    Node *br = constant_component(c, n->right, false);
    Node *bi = constant_component(c, n->right, true);
    if (binary128(c->target, n->type->base)) {
        Integer128 a[2], b[2], result[2];
        if (!ar || !ai || !br || !bi || !quad_constant(c, ar, &a[0]) ||
            !quad_constant(c, ai, &a[1]) || !quad_constant(c, br, &b[0]) ||
            !quad_constant(c, bi, &b[1]))
            return NULL;
        __mcc_quad_complex_binary(result, a, b, n->op == '/');
        Node *part = node(c, N_FLOAT, n->loc, NULL, NULL);
        part->type = n->type->base;
        part->integer = result[imaginary].lo;
        part->integer_high = result[imaginary].hi;
        part->flags = FLOAT_BITS_LITERAL;
        return part;
    }
    ComplexNumber a, b;
    if (!ar || !ai || !br || !bi || !real_constant(c, ar, &a.real) ||
        !real_constant(c, ai, &a.imaginary) || !real_constant(c, br, &b.real) ||
        !real_constant(c, bi, &b.imaginary))
        return NULL;
    ComplexNumber result = n->op == '*' ? complex_product(a, b) : complex_quotient(a, b);
    Node *part = node(c, N_FLOAT, n->loc, NULL, NULL);
    part->type = n->type->base;
    part->real = imaginary ? result.imaginary : result.real;
    return part;
}

Node *constant_component(Context *c, Node *n, bool imaginary)
{
    if (n->type->kind != TY_COMPLEX)
        return imaginary ? convert(c, integer(c, n->loc, 0, type_int(c, 3, false)), n->type, n->loc)
                         : n;
    switch (n->kind) {
    case N_COMPLEX:
        return imaginary ? n->right : n->left;
    case N_CAST: {
        Node *part = constant_component(c, n->left, imaginary);
        return part ? convert(c, part, n->type->base, n->loc) : NULL;
    }
    case N_UNARY: {
        Node *part = constant_component(c, n->left, imaginary);
        if (part && n->op == '-')
            return unary(c, '-', part, n->loc);
        return part;
    }
    case N_COND: {
        bool test;
        if (constant_truth(c, n->left, &test))
            return constant_component(c, test ? n->right : n->third, imaginary);
        return NULL;
    }
    case N_BINARY: {
        bool left_complex = n->left->type->kind == TY_COMPLEX;
        bool right_complex = n->right->type->kind == TY_COMPLEX;
        if (n->op == '+' || n->op == '-') {
            Node *a = constant_component(c, n->left, imaginary);
            Node *b = constant_component(c, n->right, imaginary);
            if (!a || !b)
                return NULL;
            if (imaginary && !right_complex)
                return a;
            if (imaginary && !left_complex)
                return n->op == '-' ? unary(c, '-', b, n->loc) : b;
            return binary(c, n->op, a, b, n->loc);
        }
        if (n->op == '/' && right_complex)
            return fold_float_complex(c, n, imaginary);
        if ((n->op == '*' && (!left_complex || !right_complex)) || n->op == '/') {
            Node *a = constant_component(c, n->left, imaginary && left_complex);
            Node *b = constant_component(c, n->right, imaginary && right_complex);
            return a && b ? binary(c, n->op, a, b, n->loc) : NULL;
        }
        return n->op == '*' ? fold_float_complex(c, n, imaginary) : NULL;
    }
    default:
        return NULL;
    }
}

static Node *operation(Context *c, int op, Node *a, Node *b, Type *result, Loc loc)
{
    Node *n = node(c, N_BINARY, loc, a, b);
    n->op = op;
    n->type = result;
    return n;
}

static Node *size_expression(Context *c, Type *t, Loc loc)
{
    Type *size_type = type_int(c, 4, true);
    if (!t->variable_size)
        return integer(c, loc, t->size, size_type);
    if (t->runtime_size) {
        Node *n = node(c, N_SYMBOL, loc, NULL, NULL);
        n->symbol = t->runtime_size;
        n->type = size_type;
        return n;
    }
    if (t->kind != TY_ARRAY)
        return integer(c, loc, 0, size_type);
    Node *count = t->variable_bound ? convert(c, t->variable_bound, size_type, loc) :
                                     integer(c, loc, t->length, size_type);
    return operation(c, '*', count, size_expression(c, t->base, loc), size_type, loc);
}

static bool variably_modified(Type *t)
{
    while (t->kind == TY_PTR || t->kind == TY_ARRAY) {
        if (t->variable_size)
            return true;
        t = t->base;
    }
    return false;
}

Type *typeof_expression(Context *c, Node *expr, bool unqualified)
{
    Type *t = unqualified ? unqualified_type(c, expr->type) : expr->type;
    if (!variably_modified(t))
        return t;
    Type *result = alloc(c, sizeof *result);
    *result = *t;
    result->typeof_operand = expr;
    return result;
}

static Node *save_layout_value(Context *c, Nodes *evaluations, const char *name, Node *value, Loc loc)
{
    Symbol *local;
    if (c->scope->parameters) {
        local = symbol(c, name, value->type, loc);
        local->local = true;
        PUSH(c, c->scope->bound_locals, local);
    } else {
        local = frame_local(c, c->function, name, value->type, loc);
    }
    Node *slot = node(c, N_SYMBOL, loc, NULL, NULL);
    slot->symbol = local;
    slot->type = local->type;
    PUSH(c, *evaluations, assign(c, '=', slot, value, false, loc));
    return slot;
}

static Type *save_array_sizes(Context *c, Type *t, Nodes *evaluations, Loc loc)
{
    Type *base = t->base;
    if (t->kind == TY_PTR || t->kind == TY_ARRAY)
        base = save_array_sizes(c, base, evaluations, loc);
    if (t->typeof_operand || base != t->base) {
        if (t->typeof_operand)
            PUSH(c, *evaluations, decay(c, t->typeof_operand));
        Type *clean = alloc(c, sizeof *clean);
        *clean = *t;
        clean->base = base;
        clean->typeof_operand = NULL;
        t = clean;
    }
    if (t->kind == TY_ARRAY && t->complete && t->variable_size && !t->runtime_size && !t->array_star) {
        Node *slot = save_layout_value(c, evaluations, "array size", size_expression(c, t, loc), loc);
        t->runtime_size = slot->symbol;
    }
    return t;
}

static Node *layout_number(Context *c, Loc loc, size_t number)
{
    return integer(c, loc, number, type_int(c, 4, true));
}

static Node *layout_op(Context *c, int op, Node *a, Node *b, Loc loc)
{
    Node *expr = operation(c, op, a, b, a->type, loc);
    uint64_t value;
    return constant_int(c, expr, &value) ? layout_number(c, loc, value) : expr;
}

Node *binary(Context *c, int op, Node *a, Node *b, Loc loc)
{
    a = decay(c, a);
    b = decay(c, b);
    a = promote(c, a);
    b = promote(c, b);
    Type *i = type_int(c, 3, false), *wide = type_int(c, 4, false);
    bool comparison = op == EQ || op == NE || op == '<' || op == '>' || op == LE || op == GE;
    if ((!scalar(a->type) || !scalar(b->type))) {
        error(c, loc, "invalid binary operands");
        return integer(c, loc, 0, i);
    }
    if (op == AND || op == OR)
        return operation(c, op, a, b, i, loc);
    if (a->type->kind == TY_COMPLEX || b->type->kind == TY_COMPLEX) {
        if (a->type->kind == TY_PTR || b->type->kind == TY_PTR ||
            (op != '+' && op != '-' && op != '*' && op != '/' && op != EQ && op != NE)) {
            error(c, loc, "invalid operator or operand for complex arithmetic");
            return integer(c, loc, 0, i);
        }
        Type *t = common_type(c, a->type, b->type);
        a = a->type->kind == TY_COMPLEX ? convert(c, a, t, loc) :
                                         convert(c, a, t->base, loc);
        b = b->type->kind == TY_COMPLEX ? convert(c, b, t, loc) :
                                         convert(c, b, t->base, loc);
        Node *result = operation(c, op, a, b, comparison ? i : t, loc);
        result->operand_type = t;
        return result;
    }
    if (a->type->kind == TY_PTR || b->type->kind == TY_PTR) {
        if (op == '+' && b->type->kind == TY_PTR && integer_type(a->type)) {
            Node *tmp = a; a = b; b = tmp;
        }
        if (comparison) {
            Type *common = common_pointer(c, a, b, op == EQ || op == NE, loc);
            if (!common)
                return integer(c, loc, 0, i);
            return operation(c, op, convert(c, a, common, loc), convert(c, b, common, loc),
                             i, loc);
        }
        Type *base = a->type->kind == TY_PTR ? a->type->base : NULL;
        if (base && (!object_type(base) || !base->complete)) {
            error(c, loc, "arithmetic requires a complete pointed-to object type");
            return integer(c, loc, 0, i);
        }
        Node *scale = base && base->variable_size ? convert(c, size_expression(c, base, loc), wide, loc) :
                      integer(c, loc, base ? base->size : 0, wide);
        if (a->type->kind == TY_PTR && b->type->kind == TY_PTR && op == '-' &&
            compatible_pointer_targets(base, b->type->base) && b->type->base->complete) {
            diagnose_array_qualification(c, base, b->type->base, loc);
            Node *difference = operation(c, '-', convert(c, a, wide, loc),
                                        convert(c, b, wide, loc), wide, loc);
            return scale->kind == N_INT && scale->integer == 1 ?
                   difference : operation(c, '/', difference, scale, wide, loc);
        }
        if (a->type->kind == TY_PTR && integer_type(b->type) && (op == '+' || op == '-')) {
            b = operation(c, '*', convert(c, b, wide, loc), scale, wide, loc);
            return operation(c, op, a, b, qualified(c, a->type, 0), loc);
        }
        error(c, loc, "invalid pointer operands");
        return integer(c, loc, 0, i);
    }
    if ((op == '%' || op == '&' || op == '|' || op == '^' || op == SHL || op == SHR) &&
        (!integer_type(a->type) || !integer_type(b->type))) {
        error(c, loc, "operator requires integer operands");
        return integer(c, loc, 0, i);
    }
    Type *semantic = op == SHL || op == SHR ? a->type : common_type(c, a->type, b->type);
    Type *t = semantic;
    Node *result = operation(c, op, convert(c, a, t, loc),
                             convert(c, b, t, loc), comparison ? i : t, loc);
    return result;
}

Node *subscript(Context *c, Node *left, Node *right, Loc loc)
{
    Node *n = unary(c, '*', binary(c, '+', left, right, loc), loc);
    if (left->type->kind != TY_ARRAY && right->type->kind != TY_ARRAY)
        return n;
    n->flags |= SUBSCRIPT_ARRAY;
    return n;
}

Node *assign(Context *c, int op, Node *lhs, Node *rhs, bool postfix, Loc loc)
{
    if (!lvalue(lhs) || const_subobject(lhs->type) || lhs->type->kind == TY_ARRAY ||
        lhs->type->kind == TY_FUNC || lhs->type->kind == TY_VOID)
        error(c, loc, "assignment requires a modifiable lvalue");
    Node *operand = rhs;
    if (op != '=')
        rhs = binary(c, op, lhs, rhs, loc);
    Node *n = node(c, op == '=' ? N_ASSIGN : N_UPDATE, loc, lhs, implicitly(c, rhs, lhs->type, loc));
    n->type = qualified(c, lhs->type, 0);
    n->third = operand;
    n->postfix = postfix;
    return n;
}

Node *conditional(Context *c, Node *test, Node *yes, Node *no, Loc loc)
{
    test = decay(c, test);
    if (!scalar(test->type))
        error(c, loc, "condition must have scalar type");
    Node *a = decay(c, yes);
    no = decay(c, no);
    Type *t;
    if (a->type->kind == TY_VOID && no->type->kind == TY_VOID) {
        t = type(c, TY_VOID, 0, 1);
    } else if (a->type->kind == TY_PTR || no->type->kind == TY_PTR) {
        t = common_pointer(c, a, no, true, loc);
        if (!t)
            return integer(c, loc, 0, type_int(c, 3, false));
    } else if (scalar(a->type) && scalar(no->type)) {
        t = qualified(c, common_type(c, promote(c, a)->type, promote(c, no)->type), 0);
    } else if (same_type(a->type, no->type)) {
        t = qualified(c, composite_type(c, a->type, no->type, true), 0);
    } else {
        error(c, loc, "incompatible conditional operands");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    Type *eval = t;
    Node *n = node(c, N_COND, loc, test, convert(c, a, eval, loc));
    n->third = convert(c, no, eval, loc);
    n->type = eval;
    return n;
}

static Node *va_object(Context *c, Node *n)
{
    Type *list_type = c->va_list_type;
    if (list_type->kind == TY_ARRAY) {
        if ((n->type->kind == TY_ARRAY || n->type->kind == TY_PTR) &&
            same_type(n->type->base, list_type->base))
            return unary(c, '*', decay(c, n), n->loc);
    } else if (lvalue(n) && same_type(n->type, list_type)) {
        return n;
    }
    return NULL;
}

static void atomic_pointer_argument(Context *c, Nodes args, size_t index, Type *value,
                                    bool writable, Loc loc)
{
    Node *arg = args.data[index] = decay(c, args.data[index]);
    if (arg->type->kind != TY_PTR || !same_type(arg->type->base, value) ||
        (writable && (arg->type->base->qualifiers & S_CONST)))
        error(c, loc, "incompatible pointer argument in atomic operation");
}

static bool atomic_order(Context *c, Node **arg, unsigned operation, bool failure,
                         uint64_t *order, Loc loc)
{
    if (!integer_type((*arg)->type))
        error(c, loc, "atomic memory order must be an integer");
    *arg = convert(c, *arg, type_int(c, 3, false), loc);
    if (!constant_int(c, *arg, order))
        return false;
    bool load_only = operation == AT_LOAD || failure;
    bool store_only = operation == AT_STORE;
    if (*order > 5 || (load_only && (*order == 3 || *order == 4)) ||
        (store_only && (*order == 1 || *order == 2 || *order == 4)))
        warning(c, loc, "invalid memory order for atomic operation");
    return true;
}

static Node *atomic_builtin(Context *c, const AtomicBuiltin *builtin, Nodes args, Loc loc)
{
    unsigned operation = builtin->operation;
    if (args.len != builtin->arguments) {
        error(c, loc, "%s requires %u arguments", builtin->name, builtin->arguments);
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    Type *nothing = type(c, TY_VOID, 0, 1);
    Type *boolean = type_int(c, 0, true);
    Node *result = node(c, N_ATOMIC, loc, NULL, NULL);
    result->op = (int)operation;
    result->type = nothing;
    result->list = args;
    uint64_t order = 0;
    if (operation == AT_THREAD_FENCE || operation == AT_SIGNAL_FENCE) {
        atomic_order(c, &args.data[0], operation, false, &order, loc);
        return result;
    }
    Node *object = args.data[0] = decay(c, args.data[0]);
    if (object->type->kind != TY_PTR || !object->type->base ||
        !object_type(object->type->base) || !object->type->base->complete ||
        object->type->base->variable_size || !object->type->base->size) {
        error(c, loc, "%s requires a pointer to a complete object", builtin->name);
        return integer(c, loc, 0, boolean);
    }
    Type *qualified_value = object->type->base;
    if (!(qualified_value->qualifiers & S_ATOMIC))
        error(c, loc, "C11 atomic operation requires an atomic object");
    if (operation != AT_LOAD && operation != AT_LOCK_FREE && (qualified_value->qualifiers & S_CONST))
        error(c, loc, "atomic operation modifies a const object");
    Type *value = unqualified_type(c, qualified_value);
    result->operand_type = value;
    if (operation == AT_LOCK_FREE) {
        result->type = boolean;
        return result;
    }
    bool rmw = operation >= AT_ADD && operation <= AT_XOR;
    if (rmw && !integer_type(value) && value->kind != TY_PTR)
        error(c, loc, "%s requires an integer or pointer object", builtin->name);
    if (operation == AT_COMPARE) {
        atomic_pointer_argument(c, args, 1, value, true, loc);
        args.data[2] = implicitly(c, args.data[2], value, loc);
        args.data[3] = convert(c, args.data[3], boolean, loc);
        uint64_t success = 0;
        bool known = atomic_order(c, &args.data[4], operation, false, &success, loc);
        if (atomic_order(c, &args.data[5], operation, true, &order, loc) && known &&
            order <= 5 && success <= 5 &&
            (order > success || ((order == 1 || order == 2) && success == 3)))
            warning(c, loc, "compare-exchange failure order is stronger than success order");
        result->type = boolean;
        return result;
    }
    atomic_order(c, &args.data[args.len - 1], operation, false, &order, loc);
    if (operation == AT_STORE || operation == AT_EXCHANGE || rmw) {
        if (rmw && value->kind == TY_PTR) {
            Type *wide = type_int(c, 4, false);
            Node *amount = implicitly(c, args.data[1], wide, loc);
            if ((operation != AT_ADD && operation != AT_SUB) || !object_type(value->base) ||
                !value->base->complete)
                error(c, loc, "invalid C11 atomic pointer arithmetic");
            args.data[1] = binary(c, '*', amount, integer(c, loc, value->base->size, wide), loc);
        } else {
            args.data[1] = implicitly(c, args.data[1], value, loc);
        }
    }
    if (operation == AT_LOAD || operation == AT_EXCHANGE || rmw)
        result->type = value;
    return result;
}

Node *call(Context *c, Node *callee, Nodes args, Loc loc)
{
    Symbol *direct = callee->kind == N_SYMBOL ? callee->symbol : NULL;
    const char *name = direct ? direct->name : "";
    Builtin builtin = direct && direct->type->kind == TY_FUNC ? builtin_kind(name) : BUILTIN_NONE;
    const AtomicBuiltin *atomic = builtin == BUILTIN_ATOMIC ? find_atomic_builtin(name) : NULL;
    if (atomic)
        return atomic_builtin(c, atomic, args, loc);
    bool start = builtin == BUILTIN_VA_START, end = builtin == BUILTIN_VA_END;
    bool copy_list = builtin == BUILTIN_VA_COPY;
    if (start || end || copy_list) {
        size_t count = end ? 1 : 2;
        Type *void_type = type(c, TY_VOID, 0, 1);
        Node *list = args.len == count ? va_object(c, args.data[0]) : NULL;
        Node *copy_from = list && copy_list ? va_object(c, args.data[1]) : NULL;
        if (!list || (copy_list && !copy_from) ||
            (start && (!c->function || !c->function->type->variadic))) {
            error(c, loc, "invalid operands to '%s'", name);
            return integer(c, loc, 0, type_int(c, 3, false));
        }
        if (start && (!c->function->params.len || args.data[1]->kind != N_SYMBOL ||
            args.data[1]->symbol != c->function->params.data[c->function->params.len - 1]))
            error(c, loc, "va_start must name the last fixed parameter");
        if (copy_list)
            return convert(c, assign(c, '=', list, copy_from, false, loc), void_type, loc);
        Node *result = node(c, start ? N_VA_START : N_VA_END, loc, list, NULL);
        result->type = void_type;
        return result;
    }
    callee = decay(c, callee);
    Type *fn = callee->type->kind == TY_PTR ? callee->type->base : NULL;
    if (!fn || fn->kind != TY_FUNC) {
        error(c, loc, "called expression is not a function");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    if (fn->prototype && (args.len < fn->members.len || (!fn->variadic && args.len != fn->members.len)))
        error(c, loc, "incorrect number of function arguments");
    for (size_t i = 0; i < args.len; i++) {
        Node *arg = decay(c, args.data[i]);
        if (i < fn->members.len) {
            Type *parameter = fn->members.data[i].type;
            arg = implicitly(c, arg, parameter, loc);
        } else if (default_float_promotion(arg->type))
            arg = convert(c, arg, type(c, TY_FLOAT, 8, 8), loc);
        else
            arg = promote(c, arg);
        args.data[i] = arg;
    }
    if (c->function) {
        c->function->has_variable_temporary |= fn->base->variable_size;
        for (size_t i = 0; i < args.len; i++)
            c->function->has_variable_temporary |= args.data[i]->type->variable_size;
    }
    Node *n = node(c, N_CALL, loc, callee, NULL);
    n->list = args;
    n->type = fn->base;
    return n;
}

Node *va_argument(Context *c, Node *list, Type *t, Loc loc)
{
    Node *object = va_object(c, list);
    if (!object)
        error(c, loc, "va_arg requires a va_list object");
    if ((!scalar(t) && !(t->complete && (t->kind == TY_STRUCT || t->kind == TY_UNION))) ||
        promoted_parameter(t))
        error(c, loc, "va_arg requires a supported type after default argument promotions");
    Node *result = node(c, N_VA_ARG, loc, object ? object : list, NULL);
    result->type = t;
    return result;
}

static bool find_member(Context *c, Type *t, const char *name, Member *match, const Member **declaration)
{
    if (t->kind != TY_STRUCT && t->kind != TY_UNION)
        return false;
    for (size_t i = 0; i < t->members.len; i++) {
        Member m = t->members.data[i];
        if (m.name && equal(m.name, name)) {
            *match = m;
            if (declaration)
                *declaration = &t->members.data[i];
            return true;
        }
        if (!m.name && !m.bit_field && find_member(c, m.type, name, match, declaration)) {
            match->offset += m.offset;
            return true;
        }
    }
    return false;
}

Node *member_offset(Context *c, Type *t, Node *path, Loc loc)
{
    Node *offset = layout_number(c, loc, 0);
    for (; path; path = path->right) {
        if (path->name) {
            Member member;
            if (!find_member(c, t, path->name, &member, NULL) || member.bit_field) {
                error(c, path->loc, "invalid offsetof member '%s'", path->name);
                break;
            }
            offset = layout_op(c, '+', offset, layout_number(c, loc, member.offset), loc);
            t = member.type;
        } else {
            if (t->kind != TY_ARRAY || !integer_type(path->left->type)) {
                error(c, path->loc, "offsetof requires an integer array subscript");
                break;
            }
            Node *index = convert(c, path->left, offset->type, loc);
            Node *stride = layout_op(c, '*', size_expression(c, t->base, loc), index, loc);
            offset = layout_op(c, '+', offset, stride, loc);
            t = t->base;
        }
    }
    return offset;
}

Node *field(Context *c, Node *n, const char *name, bool indirect, Loc loc)
{
    if (indirect)
        n = unary(c, '*', n, loc);
    if (n->type->qualifiers & S_ATOMIC)
        error(c, loc, "a member of an atomic object cannot be accessed directly");
    Member m;
    const Member *member;
    if (find_member(c, n->type, name, &m, &member)) {
        Node *field_node = node(c, N_MEMBER, loc, n, NULL);
        field_node->member = member;
        field_node->integer = m.offset;
        field_node->bit = m.bit;
        field_node->width = m.width;
        field_node->type = qualified(c, m.type, m.type->qualifiers |
                                     (n->type->qualifiers & (S_CONST | S_VOLATILE)));
        return field_node;
    }
    error(c, loc, "no member named '%s'", name);
    return integer(c, loc, 0, type_int(c, 3, false));
}

Node *measure(Context *c, Type *t, bool alignment, Loc loc)
{
    if (!object_type(t) || !t->complete)
        error(c, loc, "operand requires a complete object type");
    if (t->variable_size && !alignment)
        return size_expression(c, t, loc);
    return integer(c, loc, alignment ? t->align : t->size, type_int(c, 4, true));
}

Node *measure_expression(Context *c, Node *expr, Loc loc)
{
    Node *size = measure(c, expr->type, false, loc);
    return expr->type->variable_size ? comma_expression(c, expr, size, loc) : size;
}

Node *measure_type(Context *c, Type *t, Loc loc)
{
    Nodes evaluations = {0};
    if (t->variable_size && (c->function || c->scope->parameters))
        t = save_array_sizes(c, t, &evaluations, loc);
    return with_type_evaluations(c, evaluations, measure(c, t, false, loc), loc);
}

unsigned alignment_value(Context *c, Node *n, Loc loc)
{
    uint64_t value = 0;
    if (!integer_type(n->type) || !constant_int(c, n, &value) ||
        value > 65536 || (value & (value - 1))) {
        error(c, loc, "alignment must be zero or a supported power of two");
        return 0;
    }
    return (unsigned)value;
}

static bool constant_complex(Context *c, Node *expression, long double *real, long double *imaginary)
{
    Node *a = constant_component(c, expression, false);
    Node *b = constant_component(c, expression, true);
    return a && b && real_constant(c, a, real) &&
           real_constant(c, b, imaginary);
}

static uint64_t normalize(Type *t, uint64_t n)
{
    if (t->kind == TY_BOOL)
        return n != 0;
    unsigned bits = t->size * 8;
    if (!integer_type(t) || bits >= 64)
        return n;
    uint64_t sign = UINT64_C(1) << (bits - 1);
    n &= (sign << 1) - 1;
    return t->uns ? n : (n ^ sign) - sign;
}

static bool constant_object_offset(Context *c, Node *n, uint64_t *value)
{
    if (n->kind == N_DEREF)
        return constant_pointer(c, n->left, value);
    if (n->kind == N_MEMBER && !n->right && constant_object_offset(c, n->left, value)) {
        *value += n->integer;
        return true;
    }
    return false;
}

static bool constant_pointer(Context *c, Node *n, uint64_t *value)
{
    if (n->kind == N_CAST)
        return n->left->type->kind == TY_PTR ? constant_pointer(c, n->left, value) :
               constant_int(c, n->left, value) && *value == 0;
    if (n->kind == N_ADDR)
        return constant_object_offset(c, n->left, value);
    uint64_t delta;
    if (n->kind == N_BINARY && (n->op == '+' || n->op == '-') &&
        constant_pointer(c, n->left, value) && constant_int(c, n->right, &delta)) {
        *value += n->op == '+' ? delta : 0 - delta;
        return true;
    }
    return false;
}

bool wide_operation(int op, WideOperation *operation)
{
    switch (op) {
    case '+': *operation = WIDE_ADD; break;
    case '-': *operation = WIDE_SUB; break;
    case '*': *operation = WIDE_MUL; break;
    case '/': *operation = WIDE_DIV; break;
    case '%': *operation = WIDE_REM; break;
    case '&': *operation = WIDE_AND; break;
    case '|': *operation = WIDE_OR; break;
    case '^': *operation = WIDE_XOR; break;
    case SHL: *operation = WIDE_SHL; break;
    case SHR: *operation = WIDE_SHR; break;
    case '<': *operation = WIDE_LT; break;
    case LE: *operation = WIDE_LE; break;
    case '>': *operation = WIDE_GT; break;
    case GE: *operation = WIDE_GE; break;
    case EQ: *operation = WIDE_EQ; break;
    case NE: *operation = WIDE_NE; break;
    default: return false;
    }
    return true;
}

static bool constant_wide_binary(Context *c, Node *n, Integer128 *result)
{
    Integer128 a, b;
    WideOperation op;
    if (!wide_operation(n->op, &op) || !constant_integer(c, n->left, &a) ||
        !constant_integer(c, n->right, &b))
        return false;
    if ((op == WIDE_DIV || op == WIDE_REM) && !wide_nonzero(b))
        return false;
    if ((op == WIDE_SHL || op == WIDE_SHR) && (b.hi || b.lo >= 128))
        return false;
    *result = wide_binary(a, b, op, n->left->type->uns);
    return true;
}

static bool quad_integer_constant(Context *c, Node *n, Integer128 *result)
{
    Integer128 bits;
    if (!quad_constant(c, n->left, &bits))
        return false;
    if (n->type->kind == TY_BOOL) {
        bits.hi &= UINT64_MAX >> 1;
        *result = (Integer128){wide_nonzero(bits), 0};
        return true;
    }
    if (!wide_integer_bits(bits, 16, n->type->uns, result))
        return false;
    if (integer128(n->type))
        return true;
    bool negative = !n->type->uns && (result->hi >> 63);
    unsigned width = n->type->size * CHAR_BIT;
    Integer128 magnitude = negative ? wide_negate(*result) : *result;
    return wide_compare(magnitude, wide_limit(width, !n->type->uns, negative), true) <= 0;
}

bool constant_integer(Context *c, Node *n, Integer128 *result)
{
    if (!n || !integer_type(n->type))
        return false;
    if (!integer128(n->type)) {
        uint64_t low;
        if (!constant_int(c, n, &low))
            return false;
        *result = (Integer128){low, !n->type->uns && (low >> 63) ? UINT64_MAX : 0};
        return true;
    }
    switch (n->kind) {
    case N_INT:
        *result = (Integer128){n->integer, n->integer_high};
        return true;
    case N_CAST:
        if (n->left->type->kind == TY_PTR) {
            result->hi = 0;
            return constant_pointer(c, n->left, &result->lo);
        }
        if (n->left->type->kind == TY_FLOAT) {
            if (binary128(c->target, n->left->type))
                return quad_integer_constant(c, n, result);
            long double value;
            Type *source = n->left->type;
            unsigned format = floating_format(c->target, source);
            if (!real_constant(c, n->left, &value))
                return false;
            uint64_t words[2] = {0};
            if (source->size == 16) {
                if (!extended_float_bits(c, value, words, n->loc))
                    return false;
            } else {
                words[0] = float_bits(value, format);
            }
            return wide_integer_bits((Integer128){words[0], words[1]},
                                     format, n->type->uns, result);
        }
        return constant_integer(c, n->left, result);
    case N_COND: {
        bool test;
        return constant_truth(c, n->left, &test) &&
               constant_integer(c, test ? n->right : n->third, result);
    }
    case N_UNARY:
        if (!constant_integer(c, n->left, result))
            return false;
        *result = n->op == '-' ? wide_negate(*result) : (Integer128){~result->lo, ~result->hi};
        return true;
    case N_BINARY:
        return constant_wide_binary(c, n, result);
    default:
        return false;
    }
}

bool constant_truth(Context *c, Node *n, bool *truth)
{
    n = n;
    if (binary128(c->target, n->type)) {
        Integer128 bits;
        if (!quad_constant(c, n, &bits))
            return false;
        bits.hi &= UINT64_MAX >> 1;
        *truth = wide_nonzero(bits);
        return true;
    }
    if (n->type->kind == TY_FLOAT) {
        long double real;
        if (!real_constant(c, n, &real))
            return false;
        *truth = real != 0;
        return true;
    }
    if (n->type->kind == TY_COMPLEX) {
        long double a, b;
        if (!constant_complex(c, n, &a, &b))
            return false;
        *truth = a != 0 || b != 0;
        return true;
    }
    Integer128 value;
    if (!constant_integer(c, n, &value))
        return false;
    *truth = wide_nonzero(value);
    return true;
}

bool constant_int(Context *c, Node *n, uint64_t *value)
{
    if (!n || !integer_type(n->type))
        return false;
    if (integer128(n->type)) {
        Integer128 v;
        if (!constant_integer(c, n, &v) ||
            v.hi != (!n->type->uns && (v.lo >> 63) ? UINT64_MAX : 0))
            return false;
        *value = v.lo;
        return true;
    }
    uint64_t a = 0, b = 0, result;
    switch (n->kind) {
    case N_INT: result = n->integer; break;
    case N_MEMBER: {
        if (n->left->type->kind != TY_COMPLEX)
            return false;
        Node *part = constant_component(c, n->left, n->integer != 0);
        return part && constant_int(c, part, value);
    }
    case N_CAST:
        if (n->left->type->kind == TY_COMPLEX) {
            if (n->type->kind == TY_BOOL) {
                bool truth;
                if (!constant_truth(c, n->left, &truth))
                    return false;
                result = truth;
            } else {
                Node *part = constant_component(c, n->left, false);
                return part && constant_int(c, convert(c, part, n->type, n->loc), value);
            }
        } else if (integer128(n->left->type)) {
            Integer128 wide;
            if (!constant_integer(c, n->left, &wide))
                return false;
            result = n->type->kind == TY_BOOL ? wide_nonzero(wide) : wide.lo;
        } else if (n->left->type->kind == TY_PTR) {
            if (!constant_pointer(c, n->left, &result))
                return false;
        } else if (binary128(c->target, n->left->type)) {
            Integer128 quad_integer;
            if (!quad_integer_constant(c, n, &quad_integer))
                return false;
            result = quad_integer.lo;
        } else if (n->left->type->kind == TY_FLOAT) {
            long double real;
            if (!real_constant(c, n->left, &real))
                return false;
            if (n->type->kind == TY_BOOL) {
                result = real != 0;
            } else {
                unsigned bits = n->type->size * CHAR_BIT;
                unsigned exponent = bits - !n->type->uns;
                long double upper = exponent == 64 ? 0x1p64L :
                                    (long double)(UINT64_C(1) << exponent);
                long double lower = n->type->uns ? -1 : -upper - 1;
                if (!(real > lower && real < upper))
                    return false;
                result = n->type->uns ? (uint64_t)real : (uint64_t)(int64_t)real;
            }
        } else if (!constant_int(c, n->left, &result)) {
            return false;
        }
        break;
    case N_COND: {
        bool test;
        if (!constant_truth(c, n->left, &test))
            return false;
        return constant_int(c, test ? n->right : n->third, value);
    }
    case N_UNARY:
        if (n->op == '!') {
            bool test;
            if (!constant_truth(c, n->left, &test))
                return false;
            result = !test;
            break;
        }
        if (!constant_int(c, n->left, &a))
            return false;
        result = n->op == '-' ? 0 - a : ~a;
        break;
    case N_BINARY: {
        if (n->op == AND || n->op == OR) {
            bool test;
            if (!constant_truth(c, n->left, &test))
                return false;
            if (test != (n->op == OR) && !constant_truth(c, n->right, &test))
                return false;
            result = test;
            break;
        }
        if (integer128(n->left->type)) {
            Integer128 wide;
            if (!constant_wide_binary(c, n, &wide))
                return false;
            result = wide.lo;
            break;
        }
        if (binary128(c->target, n->left->type)) {
            Integer128 raw_a, raw_b;
            if (!quad_constant(c, n->left, &raw_a) || !quad_constant(c, n->right, &raw_b))
                return false;
            Float128 left, right;
            memcpy(&left, &raw_a, sizeof left);
            memcpy(&right, &raw_b, sizeof right);
            switch (n->op) {
            case EQ: result = left == right; break;
            case NE: result = left != right; break;
            case '<': result = left < right; break;
            case LE: result = left <= right; break;
            case '>': result = left > right; break;
            case GE: result = left >= right; break;
            default: return false;
            }
            break;
        }
        if (!constant_int(c, n->left, &a))
            return false;
        if (!constant_int(c, n->right, &b))
            return false;
        bool uns = n->left->type->uns;
        int64_t sa = (int64_t)a, sb = (int64_t)b;
        switch (n->op) {
        case '+': result = a+b; break; case '-': result = a-b; break;
        case '*': result = a*b; break; case '&': result = a&b; break;
        case '|': result = a|b; break; case '^': result = a^b; break;
        case EQ: result = a==b; break; case NE: result = a!=b; break;
        case '<': result = uns ? a<b : sa<sb; break;
        case '>': result = uns ? a>b : sa>sb; break;
        case LE: result = uns ? a<=b : sa<=sb; break;
        case GE: result = uns ? a>=b : sa>=sb; break;
        case SHL: case SHR:
            if (b >= n->left->type->size * 8)
                return false;
            result = n->op == SHL ? a << b : uns ? a >> b : (uint64_t)(sa >> b);
            break;
        case '/': case '%':
            if (!b || (!uns && sa == INT64_MIN && sb == -1))
                return false;
            result = n->op == '/' ? (uns ? a/b : (uint64_t)(sa/sb))
                                   : (uns ? a%b : (uint64_t)(sa%sb));
            break;
        default: return false;
        }
        break;
    }
    default: return false;
    }
    *value = normalize(n->type, result);
    return true;
}

static Type *implicit_enumerator_type(Context *c, Type *prior, bool negative, Integer128 magnitude)
{
    bool uns = prior && prior->uns;
    unsigned first_rank = prior ? prior->rank : 3;
    for (unsigned rank = first_rank; rank <= 6; rank++) {
        Type *candidate = type_int(c, rank, uns);
        if (wide_compare(magnitude, wide_limit(candidate->size * CHAR_BIT, !uns, negative), true) <= 0)
            return candidate;
    }
    return type_int(c, 6, !negative);
}

void define_enumerator(Context *c, const char *name, Node *expr, Loc loc)
{
    EnumDefinition *enumeration = c->enumeration;
    Type *t = enumeration->type;
    Integer128 value = enumeration->next;
    bool negative = enumeration->next_negative;
    if (expr) {
        if (!constant_integer(c, expr, &value))
            error(c, loc, "enumerator requires an integer constant expression");
        negative = !expr->type->uns && (value.hi >> 63);
    } else if (enumeration->next_overflow) {
        error(c, loc, "enumerator value exceeds the largest supported integer");
    }
    Type *constant_type = t;
    Integer128 magnitude = negative ? wide_negate(value) : value;
    if (t->fixed_enum) {
        unsigned width = t->kind == TY_BOOL ? 1u : t->size * CHAR_BIT;
        if (wide_compare(magnitude, wide_limit(width, !t->uns, negative), true) > 0)
            error(c, loc, "enumerator value is outside the range of the enum underlying type");
    } else {
        Integer128 *maximum = negative ? &enumeration->negative_magnitude : &enumeration->largest;
        if (wide_compare(magnitude, *maximum, true) > 0)
            *maximum = magnitude;
        bool wide = magnitude.hi || magnitude.lo > (uint64_t)INT32_MAX + negative;
        if (wide && c->dialect.standard < C23)
            extension(c, loc, "enumerator outside int range");
        enumeration->has_wide_value |= wide;
        if (!wide)
            constant_type = type_int(c, 3, false);
        else if (expr && expr->type->rank >= 3)
            constant_type = unqualified_type(c, expr->type);
        else
            constant_type = implicit_enumerator_type(c, enumeration->last_constant_type, negative,
                                                     magnitude);
    }
    if (find_in(c->scope, name))
        error(c, loc, "redeclaration of '%s'", name);
    Symbol *s = symbol(c, name, constant_type, loc);
    s->enum_constant = true;
    s->enum_value = value;
    PUSH(c, c->scope->names, s);
    PUSH(c, enumeration->constants, s);
    enumeration->last_constant_type = constant_type;
    enumeration->next = wide_binary(value, (Integer128){1, 0}, WIDE_ADD, true);
    enumeration->next_negative = negative && wide_nonzero(enumeration->next);
    enumeration->next_overflow = !negative && !wide_nonzero(enumeration->next);
}

static Symbol *global(Context *c, const char *name, Type *t, unsigned flags,
                      unsigned alignment, Loc loc)
{
    Scope *outer = c->scope;
    while (outer->parent)
        outer = outer->parent;
    Symbol *s = find_in(outer, name);
    if (!s) {
        s = symbol(c, name, t, loc);
        s->alignment = alignment;
        s->internal = flags & S_STATIC;
        s->thread_local_storage = (flags & S_THREAD) != 0;
        PUSH(c, outer->names, s);
        PUSH(c, c->globals, s);
    } else if (s->is_typedef || s->enum_constant || !compatible(s->type, t, true) ||
               s->thread_local_storage != ((flags & S_THREAD) != 0)) {
        error(c, loc, "conflicting declaration of '%s'", name);
    } else {
        unsigned prior = symbol_alignment(s);
        unsigned current = alignment ? alignment : t->align;
        bool explicit_alignment = alignment || s->alignment;
        if (t->complete || s->type->complete)
            s->type = composite_type(c, t->complete ? t : s->type, t->complete ? s->type : t, false);
        if (explicit_alignment) {
            unsigned strongest = prior > current ? prior : current;
            s->alignment = strongest == s->type->align ? 0 : strongest;
        }
    }
    if (c->scope != outer && !find_in(c->scope, name))
        PUSH(c, c->scope->names, s);
    return s;
}

static Symbol *frame_local(Context *c, Symbol *function, const char *name, Type *t, Loc loc)
{
    Symbol *s = symbol(c, name, t, loc);
    s->local = true;
    s->owner = function;
    PUSH(c, function->locals, s);
    return s;
}

static void declare_inline(Symbol *s, unsigned flags, bool file_scope)
{
    if (file_scope && (!(flags & S_INLINE) || (flags & S_EXTERN)))
        s->iso_external = true;
}

static void declare_noreturn(Symbol *s, bool noreturn)
{
    if (!s->is_typedef)
        s->noreturn |= noreturn;
}

Node *type_declaration(Context *c, Specs specs, Loc loc)
{
    if (specs.noreturn_specifier)
        error(c, loc, "_Noreturn is not permitted in an empty declaration");
    declaration_type(c, specs, NULL, loc);
    return NULL;
}

Node *declare(Context *c, Specs specs, Decl *d, Node *init, Loc loc)
{
    Decl *name = decl_name(d);
    const char *id = name->name;
    Type *t = declaration_type(c, specs, d, loc);
    apply_noreturn(c, t, &specs, false, loc);
    bool is_typedef = specs.flags & S_TYPEDEF;
    bool file_scope = c->scope->parent == NULL;
    if (file_scope && (specs.flags & S_REGISTER))
        error(c, loc, "register storage is not permitted at file scope");
    bool local = !file_scope && t->kind != TY_FUNC && !(specs.flags & S_EXTERN);
    bool tls = (specs.flags & S_THREAD) != 0;
    Symbol *s = NULL;
    if (specs.has_alignas && (is_typedef || t->kind == TY_FUNC || (specs.flags & S_REGISTER)))
        error(c, loc, "_Alignas cannot be used with a typedef, function, or register declaration");
    unsigned alignment = requested_alignment(c, specs, t, loc);
    if ((specs.flags & S_INLINE) && (is_typedef || t->kind != TY_FUNC))
        error(c, loc, "inline applies to a function declaration");
    if (t->kind == TY_VOID && !is_typedef)
        error(c, loc, "object '%s' cannot have void type", id);
    if (tls && (is_typedef || t->kind == TY_FUNC ||
        (!file_scope && !(specs.flags & (S_STATIC | S_EXTERN))) ||
        (specs.flags & (S_AUTO | S_REGISTER))))
        error(c, loc, "invalid thread-local declaration of '%s'", id);
    bool modified = variably_modified(t);
    if (modified && (!local || !c->function))
        error(c, loc, "variably modified declaration requires block or prototype scope and no linkage");
    if (t->variable_size && !is_typedef && (specs.flags & (S_STATIC | S_THREAD)))
        error(c, loc, "variable-sized object requires automatic storage");
    Nodes evaluations = {0};
    if (modified && local && c->function)
        t = save_array_sizes(c, t, &evaluations, loc);
    if (is_typedef || local) {
        Symbol *prior = find_in(c->scope, id);
        if (prior && !(is_typedef && prior->is_typedef && !modified && compatible(prior->type, t, true)))
            error(c, loc, "redeclaration of '%s'", id);
        s = symbol(c, id, t, loc);
        s->alignment = alignment;
        s->is_typedef = is_typedef;
        s->register_storage = (specs.flags & S_REGISTER) != 0;
        PUSH(c, c->scope->names, s);
        if (!is_typedef) {
            if (specs.flags & S_STATIC) {
                s->assembly = format(c, ".Lstatic%u", c->unique++);
                s->internal = s->defined = true;
                s->thread_local_storage = tls;
                s->owner = c->function;
                PUSH(c, c->globals, s);
            } else {
                s->local = true;
                s->owner = c->function;
                PUSH(c, c->function->locals, s);
            }
        }
    } else if (!file_scope && t->kind == TY_FUNC && (specs.flags & S_AUTO)) {
        error(c, loc, "invalid storage class for function '%s'", id);
        s = global(c, id, t, specs.flags, alignment, loc);
    } else {
        s = global(c, id, t, specs.flags, alignment, loc);
        if (t->kind == TY_FUNC)
            declare_inline(s, specs.flags, file_scope);
        else if (file_scope && !(specs.flags & S_EXTERN))
            s->tentative = true;
    }
    declare_noreturn(s, specs.noreturn_specifier);
    Node *n = node(c, N_DECL, loc, NULL, NULL);
    n->symbol = s;
    if (modified && local && c->function)
        n->flags |= DECL_VARIABLY_MODIFIED;
    n->list = evaluations;
    if (init)
        set_initializer(c, n, init);
    return n;
}

static bool string_initializer(Type *t, Node *n)
{
    return t->kind == TY_ARRAY && n->kind == N_SYMBOL && n->symbol->bytes &&
           t->base->kind == TY_INT && t->base->size == n->type->base->size;
}

static Type *subobject(Type *t, size_t index)
{
    return indexed_elements(t) ? t->base : t->members.data[index].type;
}

static size_t elements(Type *t)
{
    if (indexed_elements(t))
        return t->complete ? t->length : SIZE_MAX;
    if (t->kind == TY_UNION)
        return t->members.len ? 1 : 0;
    return t->members.len;
}

static Node *initializer(Context *, Type **, Node *);

static Node *init_slot(Context *c, Node *list, size_t index, Loc loc)
{
    size_t n = 0, end = list->list.len;
    while (n < end) {
        size_t middle = n + (end - n) / 2;
        if (list->list.data[middle]->integer < index)
            n = middle + 1;
        else
            end = middle;
    }
    if (n < list->list.len && list->list.data[n]->integer == index)
        return list->list.data[n];
    Node *item = node(c, N_DESIGNATE, loc, NULL, NULL);
    item->integer = index;
    PUSH(c, list->list, item);
    memmove(list->list.data + n + 1, list->list.data + n,
            (list->list.len - n - 1) * sizeof *list->list.data);
    list->list.data[n] = item;
    return item;
}

static bool choose_member(Context *c, Type *t, const char *name, size_t *index, bool *anonymous)
{
    for (size_t i = 0; i < t->members.len; i++) {
        Member member = t->members.data[i];
        Member nested;
        if ((member.name && equal(member.name, name)) ||
            (!member.name && !member.bit_field && find_member(c, member.type, name, &nested, NULL))) {
            *index = i;
            *anonymous = !member.name;
            return true;
        }
    }
    return false;
}

typedef struct { Type *type; Node *init; size_t index; } InitPosition;
typedef VECTOR(InitPosition) InitPositions;

static bool elides_initializer_braces(Type *t, Node *init)
{
    return aggregate(t) && init->kind != N_INIT &&
           !string_initializer(t, init) && !same_type(t, init->type);
}

static size_t next_initializable(Type *t, size_t index, size_t limit)
{
    if (t->kind == TY_STRUCT || t->kind == TY_UNION)
        while (index < limit && t->members.data[index].bit_field && !t->members.data[index].name)
            index++;
    return index;
}

static size_t designate(Context *, Type *, Node *, Node *, Node *, InitPositions *);

static Node *nested_initializer(Context *c, Type *t, Node *previous, Loc loc)
{
    if (previous && previous->kind == N_INIT)
        return previous;

    Node *init = node(c, N_INIT, loc, NULL, NULL);
    init->type = t;
    if (!previous)
        return init;
    if (string_initializer(t, previous)) {
        Symbol *literal = previous->symbol;
        size_t width = t->base->size;
        size_t count = literal->byte_count / width;
        if (t->complete && count > t->length)
            count = t->length;
        for (size_t i = 0; i < count; i++) {
            uint64_t value = 0;
            for (size_t b = 0; b < width; b++)
                value |= (uint64_t)(unsigned char)literal->bytes[i * width + b] << (8 * b);
            if (value)
                init_slot(c, init, i, loc)->left = integer(c, loc, value, t->base);
        }
    } else if (t->kind != TY_STRUCT && t->kind != TY_UNION) {
        error(c, loc, "nested designator cannot override this initializer");
    }
    return init;
}

static void designate_element(Context *c, Type *t, Node *list, size_t index, Node *next,
                              Node *value, Loc loc, InitPositions *continuation)
{
    if (t->kind == TY_UNION && list->list.len && list->list.data[0]->integer != index)
        list->list.len = 0;
    Node *slot = init_slot(c, list, index, loc);
    Type *child = subobject(t, index);
    if (next) {
        slot->left = nested_initializer(c, child, slot->left, loc);
        if (c->failed)
            return;
        size_t following = designate(c, child, slot->left, next, value, continuation) + 1;
        if (continuation)
            PUSH(c, *continuation, ((InitPosition){child, slot->left, following}));
    } else if (elides_initializer_braces(child, value)) {
        size_t limit = child->kind == TY_UNION ? child->members.len : elements(child);
        size_t first = next_initializable(child, 0, limit);
        if (first == limit) {
            error(c, loc, "cannot initialize an empty aggregate without braces");
            return;
        }
        slot->left = nested_initializer(c, child, slot->left, loc);
        if (c->failed)
            return;
        designate_element(c, child, slot->left, first, NULL, value, loc, continuation);
        if (continuation)
            PUSH(c, *continuation, ((InitPosition){child, slot->left, first + 1}));
    } else {
        slot->left = initializer(c, &child, value);
    }
}

static size_t designate(Context *c, Type *t, Node *list, Node *selector, Node *value,
                        InitPositions *continuation)
{
    size_t index;
    Node *next = selector->right;
    if (selector->name) {
        bool anonymous;
        if ((t->kind != TY_STRUCT && t->kind != TY_UNION) ||
            !choose_member(c, t, selector->name, &index, &anonymous)) {
            error(c, selector->loc, "unknown member designator '%s'", selector->name);
            return 0;
        }
        if (anonymous)
            next = selector;
    } else {
        uint64_t n;
        if (t->kind != TY_ARRAY || !constant_int(c, selector->left, &n) ||
            (int64_t)n < 0 || n >= elements(t) || n >= UINT_MAX) {
            error(c, selector->loc, "invalid array designator");
            return 0;
        }
        index = (size_t)n;
    }
    designate_element(c, t, list, index, next, value, selector->loc, continuation);
    return index;
}

static Node *aggregate_init(Context *, Type **, Nodes, size_t *, bool, Loc);

static bool positional_initializer(Context *c, Type *t, Node *result, size_t *index,
                                   size_t limit, Nodes entries, size_t *cursor)
{
    *index = next_initializable(t, *index, limit);
    if (*index >= limit)
        return false;
    Node *item = entries.data[*cursor];
    Type *child = subobject(t, *index);
    Node *value;
    if (elides_initializer_braces(child, item)) {
        size_t previous = *cursor;
        value = aggregate_init(c, &child, entries, cursor, false, item->loc);
        if (*cursor == previous) {
            error(c, item->loc, "cannot initialize an empty aggregate without braces");
            return false;
        }
    } else {
        (*cursor)++;
        value = initializer(c, &child, item);
    }
    init_slot(c, result, (*index)++, item->loc)->left = value;
    return true;
}

static void continue_initializer(Context *c, InitPositions positions, Nodes entries, size_t *cursor)
{
    for (size_t i = 0; i < positions.len; i++) {
        InitPosition position = positions.data[i];
        size_t limit = position.type->kind == TY_UNION ? 0 : elements(position.type);
        while (*cursor < entries.len && !c->failed && entries.data[*cursor]->kind != N_DESIGNATE)
            if (!positional_initializer(c, position.type, position.init, &position.index,
                                        limit, entries, cursor))
                break;
    }
}

static Type *complete_array_initializer(Context *c, Type *t, Node *init)
{
    size_t length = init->list.len ? init->list.data[init->list.len - 1]->integer + 1 : 0;
    return array(c, t->base, length, true, init->loc);
}

static Node *aggregate_init(Context *c, Type **destination, Nodes entries, size_t *cursor,
                            bool explicit_braces, Loc loc)
{
    Type *t = *destination;
    Node *result = node(c, N_INIT, loc, NULL, NULL);
    size_t index = 0, limit = elements(t);
    if (t->kind == TY_UNION && limit) {
        index = next_initializable(t, 0, t->members.len);
        limit = index < t->members.len ? index + 1 : index;
    }
    while (*cursor < entries.len && !c->failed) {
        Node *item = entries.data[*cursor];
        if (item->kind == N_DESIGNATE) {
            if (!explicit_braces)
                break;
            InitPositions continuation = {0};
            index = designate(c, t, result, item->left, item->right, &continuation) + 1;
            (*cursor)++;
            continue_initializer(c, continuation, entries, cursor);
            continue;
        }
        if (!positional_initializer(c, t, result, &index, limit, entries, cursor)) {
            if (explicit_braces && !c->failed)
                error(c, item->loc, "too many initializer elements");
            break;
        }
    }
    if (t->kind == TY_ARRAY && !t->complete) {
        *destination = t = complete_array_initializer(c, t, result);
    }
    result->type = t;
    return result;
}

static Node *initializer(Context *c, Type **destination, Node *init)
{
    Type *t = *destination;
    if (t->kind == TY_ARRAY && init->kind == N_INIT && init->list.len == 1 &&
        string_initializer(t, init->list.data[0]))
        init = init->list.data[0];
    if (string_initializer(t, init)) {
        if (!t->complete)
            *destination = array(c, t->base, init->type->length, true, init->loc);
        else if (t->length + 1 < init->type->length)
            error(c, init->loc, "string is too long for array initializer");
        return init;
    }
    if (init->kind != N_INIT) {
        if (t->kind == TY_ARRAY)
            error(c, init->loc, "array initializer requires braces or a string");
        return implicitly(c, init, t, init->loc);
    }
    if (!aggregate(t)) {
        if (init->list.len != 1 || init->list.data[0]->kind == N_DESIGNATE) {
            if (!init->list.len && c->dialect.standard >= C23 && scalar(t))
                return convert(c, integer(c, init->loc, 0, type_int(c, 3, false)), t, init->loc);
            error(c, init->loc, "scalar initializer requires one element");
            return init;
        }
        return initializer(c, destination, init->list.data[0]);
    }
    size_t start = 0;
    return aggregate_init(c, destination, init->list, &start, true, init->loc);
}

void set_initializer(Context *c, Node *declaration, Node *init)
{
    Symbol *s = declaration->symbol;
    if (s->is_typedef || s->type->kind == TY_FUNC || (!s->local && s->init)) {
        error(c, init->loc, "invalid or duplicate initializer for '%s'", s->name);
        return;
    }
    if (s->type->variable_size) {
        if (init->kind != N_INIT || init->list.len) {
            error(c, init->loc, "variable-sized object requires an empty initializer");
            return;
        }
        if (c->dialect.standard < C23) {
            error(c, init->loc, "variable length array initializer requires C23");
            return;
        }
        s->init = init;
        s->defined = true;
        return;
    }
    s->init = initializer(c, &s->type, init);
    if (!s->type->complete)
        error(c, init->loc, "cannot determine initializer size");
    s->defined = true;
}

Node *compound_literal(Context *c, Type *t, Nodes entries, Loc loc)
{
    if (t->variable_size) {
        error(c, loc, "compound literal cannot have variable length type");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    Node *raw = node(c, N_INIT, loc, NULL, NULL);
    raw->list = entries;
    Node *init = initializer(c, &t, raw);
    Symbol *s = symbol(c, format(c, ".Lliteral%u", c->unique++), t, loc);
    s->internal = s->defined = true;
    s->local = c->function != NULL;
    s->owner = c->function;
    s->init = init;
    if (s->local)
        PUSH(c, c->function->locals, s);
    else
        PUSH(c, c->globals, s);
    Node *n = node(c, N_COMPOUND, loc, NULL, NULL);
    n->symbol = s;
    n->type = t;
    return n;
}

Node *generic_selection(Context *c, Node *control, Nodes entries, Loc loc)
{
    Type type = *decay(c, control)->type;
    type.qualifiers = 0;
    Node *selected = NULL, *fallback = NULL;
    for (size_t i = 0; i < entries.len; i++) {
        Node *entry = entries.data[i];
        if (!entry->type) {
            if (fallback)
                error(c, entry->loc, "duplicate generic default association");
            fallback = entry->left;
            continue;
        }
        for (size_t j = 0; j < i; j++)
            if (entries.data[j]->type && compatible(entry->type, entries.data[j]->type, true))
                error(c, entry->loc, "duplicate compatible generic association");
        if (compatible(&type, entry->type, true))
            selected = entry->left;
    }
    if (selected || fallback)
        return selected ? selected : fallback;
    error(c, loc, "no matching generic association");
    return integer(c, loc, 0, type_int(c, 3, false));
}

Node *begin_function(Context *c, Specs specs, Decl *d, Loc loc)
{
    Type *t = declaration_type(c, specs, d, loc);
    apply_noreturn(c, t, &specs, false, loc);
    const char *name = decl_name(d)->name;
    if (specs.has_alignas)
        error(c, loc, "_Alignas cannot be used with a function definition");
    if (t->kind != TY_FUNC || (specs.flags & (S_TYPEDEF | S_THREAD))) {
        error(c, loc, "invalid function definition");
        t = type(c, TY_FUNC, 0, 1);
        t->base = type_int(c, 3, false);
    }
    Symbol *s = global(c, name, t, specs.flags, 0, loc);
    declare_inline(s, specs.flags, true);
    if (s->defined)
        error(c, loc, "redefinition of function '%s'", name);
    s->inline_definition = !s->internal && (specs.flags & S_INLINE);
    s->type = t;
    declare_noreturn(s, specs.noreturn_specifier);
    s->defined = true;
    c->function = s;
    if (t->parameter_scope) {
        c->scope = t->parameter_scope;
        c->scope->parameters = false;
    } else {
        enter_scope(c);
    }
    Symbols bounds = c->scope->bound_locals;
    for (size_t i = 0; i < bounds.len; i++) {
        bounds.data[i]->owner = s;
        PUSH(c, s->locals, bounds.data[i]);
    }
    for (size_t i = 0; i < t->members.len; i++) {
        Member m = t->members.data[i];
        Symbol *param = m.parameter;
        if (!param) {
            error(c, loc, "missing parameter name");
            continue;
        }
        param->local = true;
        param->owner = s;
        PUSH(c, s->locals, param);
        PUSH(c, s->params, param);
    }
    for (size_t i = 0; i < t->members.len; i++) {
        Member m = t->members.data[i];
        Type *shape = m.parameter_array ? m.parameter_array : m.type;
        for (Type *part = shape; part->kind == TY_PTR || part->kind == TY_ARRAY; part = part->base)
            if (part->array_star)
                error(c, loc, "[*] is not permitted in a function definition");
        if (!c->failed) {
            Type *evaluated = save_array_sizes(c, shape, &s->parameter_bounds, loc);
            if (evaluated == shape || !m.parameter)
                continue;
            if (m.parameter_array) {
                Type *adjusted = pointer(c, evaluated->base);
                adjusted->qualifiers = m.type->qualifiers;
                m.parameter->type = adjusted;
            } else {
                m.parameter->type = evaluated;
            }
        }
    }
    c->function_body = true;
    return NULL;
}

void end_function(Context *c, Node *body)
{
    for (size_t i = 0; i < c->function->labels.len; i++) {
        Symbol *s = c->function->labels.data[i];
        if (s->label_referenced && !s->defined)
            error(c, s->loc, "undefined label '%s'", s->name);
    }
    c->function->body = body;
    c->function = NULL;
}

void finish_translation_unit(Context *c)
{
    for (size_t i = 0; i < c->globals.len; i++) {
        Symbol *s = c->globals.data[i];
        if (s->owner && !s->owner->body) {
            s->body = NULL;
            s->defined = false;
        } else if (s->inline_definition && !s->iso_external) {
            s->body = NULL;
        }
    }

}

Node *check_return(Context *c, Node *n, Loc loc)
{
    if (function_noreturn(c->function))
        warning(c, loc, "function declared 'noreturn' has a 'return' statement");
    Type *t = c->function->type->base;
    if (!n || t->kind == TY_VOID) {
        if (!!n != (t->kind != TY_VOID))
            error(c, loc, "return value does not match function return type");
        return n;
    }
    return implicitly(c, n, t, loc);
}
