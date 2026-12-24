#include "compiler.h"
#include "parser.h"
#include "int128_math.h"
#include "int128_float.h"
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
    int64_t next;
    bool negative;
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
    unsigned sizes[] = {1, t->char_size, t->short_size, t->int_size, t->long_size, t->long_long_size};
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

static bool contains_flexible_array(Type *t)
{
    if (t->kind == TY_STRUCT && t->members.len) {
        Type *last = t->members.data[t->members.len - 1].type;
        return last->kind == TY_ARRAY && !last->complete;
    }
    if (t->kind == TY_UNION)
        for (size_t i = 0; i < t->members.len; i++)
            if (contains_flexible_array(t->members.data[i].type))
                return true;
    return false;
}

static Type *array(Context *c, Type *base, size_t length, bool complete, Loc loc)
{
    if (base->kind == TY_VOID || base->kind == TY_FUNC || !base->complete)
        error(c, loc, "invalid array element type");
    if (contains_flexible_array(base))
        error(c, loc, "array element type contains a flexible array member");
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
            if (((left->qualifiers ^ right->qualifiers) & S_ATOMIC) ||
                !compatible(left, right, false))
                return false;
        }
        return true;
    case TY_STRUCT: case TY_UNION: return a->base && a->base == b->base;
    default: return a->size == b->size && a->uns == b->uns && a->rank == b->rank &&
                    a->plain_char == b->plain_char &&
                    a->private_quad == b->private_quad;
    }
}

/* Typedef redeclarations require the same type, which is stricter than the
   compatibility used for objects and functions. */
static bool identical_type(Type *a, Type *b, bool check_qualifiers)
{
    if (a == b)
        return true;
    if (!a || !b || a->kind != b->kind || a->enumeration != b->enumeration ||
        (check_qualifiers && a->qualifiers != b->qualifiers))
        return false;
    if (a->enumeration)
        return a->base == b->base;
    switch (a->kind) {
    case TY_PTR: return identical_type(a->base, b->base, true);
    case TY_COMPLEX: return identical_type(a->base, b->base, false);
    case TY_ARRAY:
        return a->complete == b->complete && (!a->complete || a->length == b->length) &&
               identical_type(a->base, b->base, true);
    case TY_FUNC:
        if (!identical_type(a->base, b->base, true) || a->prototype != b->prototype)
            return false;
        if (!a->prototype)
            return true;
        if (a->variadic != b->variadic || a->members.len != b->members.len)
            return false;
        for (size_t i = 0; i < a->members.len; i++)
            if (((a->members.data[i].type->qualifiers ^ b->members.data[i].type->qualifiers) & S_ATOMIC) ||
                !identical_type(a->members.data[i].type, b->members.data[i].type, false))
                return false;
        return true;
    case TY_STRUCT: case TY_UNION: return a->base && a->base == b->base;
    default: return a->size == b->size && a->uns == b->uns && a->rank == b->rank &&
                    a->plain_char == b->plain_char && a->private_quad == b->private_quad;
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
    if (t->qualifiers || t->variable_size || t->kind == TY_ARRAY || t->kind == TY_FUNC) {
        error(c, loc, "_Atomic requires an unqualified non-array, non-function type");
        return t;
    }
    return qualified(c, t, S_ATOMIC);
}

static void check_restrict(Context *c, Type *t, unsigned qualifiers, Loc loc)
{
    while (t->kind == TY_ARRAY)
        t = t->base;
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
        Type *shape;
        /* Prefer a known constant size, then a constant outer bound so that
           recursive element composition can also yield a fixed-size array. */
        if (a->complete && !a->variable_size)
            shape = a;
        else if (b->complete && !b->variable_size)
            shape = b;
        else if (a->complete && !a->variable_bound && !a->array_star)
            shape = a;
        else if (b->complete && !b->variable_bound && !b->array_star)
            shape = b;
        else if (a->complete && !a->array_star)
            shape = a;
        else if (b->complete && !b->array_star)
            shape = b;
        else
            shape = a->complete ? a : b;
        Type *base = composite_type(c, a->base, b->base, expression);
        if (shape->base == base)
            return shape;
        Type *result = alloc(c, sizeof *result);
        *result = *shape;
        result->base = base;
        result->align = base->align;
        if (shape->length && base->size > UINT_MAX / shape->length) {
            error(c, (Loc){0}, "array size is too large");
            result->size = 0;
        } else {
            result->size = (unsigned)(base->size * shape->length);
        }
        result->variable_size = shape->variable_bound || shape->array_star || base->variable_size;
        if (!result->variable_size)
            result->runtime_size = NULL;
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
    if (((s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER)) &
         ((s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER)) - 1)) != 0)
        error(c, loc, "conflicting storage classes");
    if ((s.flags & S_THREAD) && (s.flags & (S_TYPEDEF | S_AUTO | S_REGISTER)))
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
    if ((qualifiers & S_ATOMIC) && (t->kind == TY_ARRAY || t->kind == TY_FUNC)) {
        error(c, loc, "_Atomic cannot qualify an array or function");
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

static Type *apply_decl(Context *c, Type *base, Decl *d, bool parameter)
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
        if ((d->array_static || d->qualifiers) &&
            (!parameter || (d->inner && d->inner->kind != D_NAME)))
            error(c, d->loc, "array parameter qualifiers and static require the outermost parameter array");
        uint64_t count = 0;
        bool constant_bound = d->bound && integer_constant_operands(c, d->bound);
        bool counted = constant_bound && constant_int(c, d->bound, &count);
        bool variable = d->bound && !counted;
        if (constant_bound && !counted) {
            error(c, d->loc, "array bound is not a valid integer constant expression");
            count = 0;
            variable = false;
        } else if (variable && !integer_type(d->bound->type))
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
            if (t->members.data[i].type->kind == TY_VOID &&
                (t->members.len != 1 || t->variadic))
                error(c, d->loc, "parameter cannot have void type");
        break;
    }
    return apply_decl(c, t, d->inner, parameter);
}

static Type *declarator_type(Context *c, Specs s, Decl *d, Loc loc, bool parameter, Decl *definition)
{
    if (s.record_tag && s.type->kind != (s.record_tag_union ? TY_UNION : TY_STRUCT))
        error(c, loc, "tag '%s' used with the wrong aggregate kind", s.record_tag);
    for (Decl *part = d; part; part = part->inner)
        if (part->kind == D_FUNCTION && part->old_style && part != definition)
            error(c, part->loc, "identifier list is only permitted in a function definition");
    return apply_decl(c, spec_type(c, s, loc), d, parameter);
}

Type *declaration_type(Context *c, Specs s, Decl *d, Loc loc)
{
    return declarator_type(c, s, d, loc, false, NULL);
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

void check_for_declaration(Context *c, Loc loc)
{
    if (c->scope->tags.len)
        error(c, loc, "for declaration may only declare automatic or register objects");
    for (size_t i = 0; i < c->scope->names.len; i++) {
        Symbol *s = c->scope->names.data[i];
        if (!s->local || s->is_typedef || s->enum_constant || s->type->kind == TY_FUNC)
            error(c, loc, "for declaration may only declare automatic or register objects");
    }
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

Type *enum_type(Context *c, const char *name, bool definition, Loc loc)
{
    Type *t = NULL;
    if (name) {
        for (Scope *s = c->scope; s && !t; s = definition ? NULL : s->parent)
            for (size_t i = 0; i < s->tags.len; i++)
                if (equal(s->tags.data[i].name, name)) {
                    t = s->tags.data[i].type;
                    break;
                }
    }
    if (t && (!t->enumeration || (definition && t->enum_defined))) {
        error(c, loc, "conflicting declaration of enum '%s'", name);
        return type_int(c, 3, false);
    }
    if (!t && !definition) {
        error(c, loc, "unknown enum tag '%s'", name);
        return type_int(c, 3, false);
    }
    if (t && !definition && !t->complete) {
        error(c, loc, "reference to incomplete enum '%s'", name);
        return t;
    }
    if (definition || (!t && name))
        c->tag_declarations++;
    if (!t) {
        t = type(c, TY_INT, c->target->int_size, c->target->int_size);
        t->rank = 3;
        t->uns = true;
        t->enumeration = true;
        t->base = t;
        t->complete = false;
        if (name) {
            Tag item = {name, t};
            PUSH(c, c->scope->tags, item);
        }
    }
    return t;
}

void begin_enum(Context *c, const char *name, Loc loc)
{
    EnumDefinition *enumeration = alloc(c, sizeof *enumeration);
    enumeration->previous = c->enumeration;
    enumeration->type = enum_type(c, name, true, loc);
    c->enumeration = enumeration;
}

Type *end_enum(Context *c)
{
    EnumDefinition *enumeration = c->enumeration;
    c->enumeration = enumeration->previous;
    Type *t = enumeration->type;
    if (!t->enumeration)
        return t;
    Type *base = type_int(c, 3, !enumeration->negative);
    t->rank = base->rank;
    t->uns = base->uns;
    t->size = base->size;
    t->align = base->align;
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

static bool has_named_members(Type *t)
{
    if (t->kind != TY_STRUCT && t->kind != TY_UNION)
        return false;
    for (size_t i = 0; i < t->members.len; i++) {
        Member member = t->members.data[i];
        if (member.name || (!member.bit_field && has_named_members(member.type)))
            return true;
    }
    return false;
}

static void collect_member_names(Context *c, Members *members, Strings *names, Loc loc)
{
    for (size_t i = 0; i < members->len; i++) {
        Member member = members->data[i];
        if (member.name) {
            for (size_t j = 0; j < names->len; j++)
                if (equal(member.name, names->data[j])) {
                    error(c, loc, "duplicate member '%s'", member.name);
                    break;
                }
            PUSH(c, *names, member.name);
        } else if (!member.bit_field &&
                   (member.type->kind == TY_STRUCT || member.type->kind == TY_UNION)) {
            collect_member_names(c, &member.type->members, names, loc);
        }
    }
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
            c->tag_declarations++;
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
    Strings visible_names = {0};
    collect_member_names(c, members, &visible_names, loc);
    bool has_prior_named_member = false;
    for (size_t i = 0; i < members->len; i++) {
        Member *m = &members->data[i];
        if (!m->name && !m->bit_field && m->type->kind != TY_STRUCT && m->type->kind != TY_UNION)
            error(c, loc, "unnamed member must be a structure or union");
        if (variably_modified(m->type)) {
            error(c, loc, "member '%s' has variably modified type", m->name);
            return t;
        }
        if (!is_union && contains_flexible_array(m->type))
            error(c, loc, "structure member contains a flexible array member");
        bool flexible = m->type->kind == TY_ARRAY && !m->type->complete && !is_union &&
                        has_prior_named_member && m->name && i + 1 == members->len;
        if (m->type->kind == TY_VOID || m->type->kind == TY_FUNC ||
            (!m->type->complete && !flexible)) {
            error(c, loc, "member '%s' has an incomplete or invalid type", m->name);
            return t;
        }
        if (m->name || (!m->bit_field && has_named_members(m->type)))
            has_prior_named_member = true;
    }
    t->members = *members;
    t->complete = true;
    layout_record(c, t, loc);
    return t;
}

Type *record_reference(Context *c, bool is_union, const char *tag, Loc loc)
{
    for (Scope *s = c->scope; s; s = s->parent)
        for (size_t i = 0; i < s->tags.len; i++)
            if (equal(s->tags.data[i].name, tag))
                return s->tags.data[i].type;
    return record_type(c, is_union, tag, NULL, loc);
}

void begin_record_definition(Context *c, bool is_union, const char *tag, Loc loc)
{
    if (!tag)
        return;
    c->tag_declarations++;
    TypeKind kind = is_union ? TY_UNION : TY_STRUCT;
    for (size_t i = 0; i < c->scope->tags.len; i++)
        if (equal(c->scope->tags.data[i].name, tag)) {
            if (c->scope->tags.data[i].type->kind != kind)
                error(c, loc, "tag '%s' used with the wrong aggregate kind", tag);
            return;
        }
    Type *t = type(c, kind, 0, 1);
    t->base = t;
    t->complete = false;
    PUSH(c, c->scope->tags, ((Tag){tag, t}));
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

static void check_main_specifiers(Context *c, const char *name, Type *t, Specs specs, Loc loc)
{
    if (!c->freestanding && t->kind == TY_FUNC && equal(name, "main") &&
        ((specs.flags & S_INLINE) || specs.noreturn_specifier))
        error(c, loc, "function specifier is not permitted on main in a hosted environment");
}

void add_member(Context *c, Members *list, Specs s, Decl *d, bool parameter, Loc loc)
{
    Decl *name = decl_name(d);
    Member m = {.name = name ? name->name : NULL};
    if (parameter && (s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_THREAD | S_INLINE)))
        error(c, loc, "invalid storage class or function specifier in parameter declaration");
    if (!parameter && (s.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER | S_THREAD | S_INLINE)))
        error(c, loc, "storage class or function specifier is not permitted in a member declaration");
    m.type = declarator_type(c, s, d, loc, parameter, NULL);
    if (parameter && m.type->kind == TY_VOID &&
        (m.type->qualifiers || (s.flags & S_REGISTER)))
        error(c, loc, "void parameter cannot be qualified or have a storage class");
    apply_noreturn(c, m.type, &s, parameter, loc);
    if (d && d->bit_width) {
        uint64_t width = 0;
        m.bit_field = true;
        if (!integer_type(m.type) || (m.type->qualifiers & S_ATOMIC) ||
            !integer_constant_operands(c, d->bit_width) || !constant_int(c, d->bit_width, &width) ||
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
        set_qualifiers(m->type, m->parameter_array->qualifiers);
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

void add_old_parameter(Context *c, Decl *function, Token token)
{
    for (size_t i = 0; i < function->params.len; i++)
        if (equal(function->params.data[i].name, token.text)) {
            error(c, token.loc, "duplicate parameter name '%s'", token.text);
            return;
        }
    Type *t = type_int(c, 3, false);
    Symbol *parameter = symbol(c, token.text, t, token.loc);
    Member member = {.name = token.text, .type = t, .parameter = parameter};
    PUSH(c, function->params, member);
}

static Symbol *global(Context *, const char *, Type *, unsigned, unsigned, Loc);

void begin_old_parameters(Context *c, Specs specs, Decl *declarator, Loc loc)
{
    Decl *function = NULL;
    for (Decl *d = declarator; d; d = d->inner)
        if (d->kind == D_FUNCTION)
            function = d;
    c->old_function = function && function->old_style ? function : NULL;
    if (c->old_function) {
        Type *t = declarator_type(c, specs, declarator, loc, false, function);
        Decl *name = decl_name(declarator);
        if (t->kind == TY_FUNC && name)
            global(c, name->name, t, specs.flags, 0, loc);
        c->scope = function->parameter_scope;
        c->scope->parameters = false;
    }
}

void declare_old_parameter(Context *c, Specs specs, Decl *d, Loc loc)
{
    if (!c->old_function) {
        error(c, loc, "parameter declarations require an identifier list");
        return;
    }
    Decl *name = decl_name(d);
    Member *member = NULL;
    for (size_t j = 0; name && j < c->old_function->params.len; j++)
        if (equal(c->old_function->params.data[j].name, name->name)) {
            member = &c->old_function->params.data[j];
            break;
        }
    if (!member || member->old_declared) {
        error(c, loc, "unknown or duplicate parameter declaration");
        return;
    }
    Members result = {0};
    add_member(c, &result, specs, d, true, loc);
    Type *t = result.data[0].type;
    if (t->kind == TY_ARRAY) {
        member->parameter_array = t;
        t = pointer(c, t->base);
        set_qualifiers(t, member->parameter_array->qualifiers);
    } else if (t->kind == TY_FUNC) {
        t = pointer(c, t);
    }
    member->type = member->parameter->type = t;
    member->parameter->register_storage = (specs.flags & S_REGISTER) != 0;
    member->old_declared = true;
    PUSH(c, c->scope->names, member->parameter);
}

void finish_old_parameters(Context *c)
{
    if (!c->old_function)
        return;
    for (size_t i = 0; i < c->old_function->params.len; i++)
        if (!c->old_function->params.data[i].old_declared)
            error(c, c->old_function->loc, "parameter '%s' has no declaration",
                  c->old_function->params.data[i].name);
    leave_scope(c);
    c->old_function = NULL;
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
    return n;
}

static unsigned escape(Context *c, const char **text, Loc loc, unsigned limit)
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
            if ((value < 0xa0 && value != 0x24 && value != 0x40 && value != 0x60) ||
                value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
                error(c, loc, "invalid universal character name");
            break;
        }
        case 'x': {
            value = 0;
            bool too_large = false;
            if (!isxdigit(*p))
                error(c, loc, "expected hexadecimal escape digits");
            while (isxdigit(*p)) {
                unsigned digit = isdigit(*p) ? *p - '0' : tolower(*p) - 'a' + 10;
                if (value > (limit - digit) / 16)
                    too_large = true;
                value = value * 16 + digit;
                p++;
            }
            if (too_large)
                error(c, loc, "escape sequence out of range");
            break;
        }
        default:
            if (value >= '0' && value <= '7') {
                value -= '0';
                for (int i = 0; i < 2 && *p >= '0' && *p <= '7'; i++)
                    value = value * 8 + *p++ - '0';
                if (value > limit)
                    error(c, loc, "escape sequence out of range");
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

static unsigned encode_utf8(unsigned cp, unsigned char bytes[4])
{
    if (cp <= 0x7f) {
        bytes[0] = (unsigned char)cp;
        return 1;
    }
    unsigned count = cp <= 0x7ff ? 2 : cp <= 0xffff ? 3 : 4;
    bytes[0] = (unsigned char)(((0xffu << (8 - count)) & 0xffu) | (cp >> (6 * (count - 1))));
    for (unsigned i = 1; i < count; i++)
        bytes[i] = (unsigned char)(0x80u | ((cp >> (6 * (count - i - 1))) & 0x3f));
    return count;
}

/* Round hexadecimal literals directly to the target format. Converting through
   another floating type can introduce double rounding or depend on host libc. */
static Integer128 hex_float_literal(const char *text, unsigned format)
{
    unsigned precision = wide_fp_precision(format), bias = wide_fp_bias(format);
    int min_normal = 1 - (int)bias;
    int min_subnormal = min_normal - (int)precision + 1;
    const char *end = strpbrk(text, "pP");
    if (!end)
        return (Integer128){0, 0};
    int64_t exponent = strtoll(end + 1, NULL, 10);
    /* Digits before or after the point can offset a very large exponent. */
    int64_t limit = (int64_t)(end - text) * 4 + 20000;
    if (exponent > limit) exponent = limit;
    if (exponent < -limit) exponent = -limit;
    const char *first = NULL;
    int64_t digits = 0, before = 0, first_index = 0;
    unsigned top = 0;
    bool point = false;
    for (const char *p = text + 2; p < end; p++) {
        if (*p == '.') {
            point = true;
            continue;
        }
        unsigned digit = isdigit((unsigned char)*p) ? (unsigned)(*p - '0') :
                         (unsigned)(tolower((unsigned char)*p) - 'a' + 10);
        if (!first && digit) {
            first = p;
            first_index = digits;
            while (digit >> (top + 1)) top++;
        }
        digits++;
        if (!point) before++;
    }
    if (!first)
        return (Integer128){0, 0};
    exponent += 4 * (before - first_index - 1) + top;
    if (exponent > (int64_t)bias) {
        if (format == 10)
            return (Integer128){UINT64_C(1) << 63, 2 * bias + 1};
        return wide_shift_left((Integer128){2 * bias + 1, 0}, precision - 1);
    }
    if (exponent < (int64_t)min_subnormal - 1)
        return (Integer128){0, 0};
    int keep = exponent < min_normal ? (int)(exponent - min_subnormal + 1) : (int)precision;
    unsigned biased = exponent < min_normal ? 0 : (unsigned)(exponent + bias);
    Integer128 significand = {0, 0};
    int64_t index = 0;
    bool guard = false, sticky = false;
    for (const char *p = first; p < end; p++) {
        if (*p == '.') continue;
        unsigned digit = isdigit((unsigned char)*p) ? (unsigned)(*p - '0') :
                         (unsigned)(tolower((unsigned char)*p) - 'a' + 10);
        for (int bit = p == first ? (int)top : 3; bit >= 0; bit--, index++) {
            bool value = (digit >> bit) & 1;
            if (index < keep) {
                significand = wide_shift_left(significand, 1);
                significand.lo |= value;
            }
            else if (index == keep)
                guard = value;
            else
                sticky |= value;
        }
    }
    if (index < keep)
        significand = wide_shift_left(significand, (unsigned)(keep - index));
    if (guard && (sticky || (significand.lo & 1))) {
        significand = wide_binary(significand, (Integer128){1, 0}, WIDE_ADD, true);
        if (wide_nonzero(wide_shift_right(significand, precision, true))) {
            significand = wide_shift_right(significand, 1, true);
            biased++;
        } else if (!biased && wide_nonzero(wide_shift_right(significand, precision - 1, true))) {
            biased = 1;
        }
    }
    if (format == 10)
        return (Integer128){significand.lo, biased};
    significand = wide_binary(significand, wide_mask(precision - 1), WIDE_AND, true);
    return wide_binary(significand, wide_shift_left((Integer128){biased, 0}, precision - 1),
                       WIDE_OR, true);
}

typedef struct {
    uint32_t *words;
    size_t length, capacity;
} DecimalBig;

static void decimal_big_reserve(Context *c, DecimalBig *b, size_t need)
{
    if (need <= b->capacity)
        return;
    size_t capacity = b->capacity ? b->capacity : 8;
    while (capacity < need) {
        if (capacity > SIZE_MAX / 2) {
            capacity = need;
            break;
        }
        capacity *= 2;
    }
    uint32_t *words = alloc(c, capacity * sizeof *words);
    if (b->length)
        memcpy(words, b->words, b->length * sizeof *words);
    memset(words + b->length, 0, (capacity - b->length) * sizeof *words);
    b->words = words;
    b->capacity = capacity;
}

static void decimal_big_trim(DecimalBig *b)
{
    while (b->length && b->words[b->length - 1] == 0)
        b->length--;
}

static void decimal_big_add_small(Context *c, DecimalBig *b, uint32_t value)
{
    uint64_t carry = value;
    size_t index = 0;
    while (carry) {
        if (index == b->length) {
            decimal_big_reserve(c, b, index + 1);
            b->words[index] = 0;
            b->length++;
        }
        uint64_t sum = (uint64_t)b->words[index] + carry;
        b->words[index] = (uint32_t)sum;
        carry = sum >> 32;
        index++;
    }
    decimal_big_trim(b);
}

static void decimal_big_mul_small(Context *c, DecimalBig *b, uint32_t multiplier)
{
    if (!multiplier) {
        b->length = 0;
        return;
    }
    if (!b->length)
        return;
    uint64_t carry = 0;
    for (size_t i = 0; i < b->length; i++) {
        uint64_t product = (uint64_t)b->words[i] * multiplier + carry;
        b->words[i] = (uint32_t)product;
        carry = product >> 32;
    }
    if (carry) {
        decimal_big_reserve(c, b, b->length + 1);
        b->words[b->length] = (uint32_t)carry;
        b->length++;
    }
    decimal_big_trim(b);
}

static void decimal_big_mul_pow10(Context *c, DecimalBig *b, uint64_t exponent)
{
    static const uint32_t powers[] = {
        1u, 10u, 100u, 1000u, 10000u, 100000u, 1000000u, 10000000u, 100000000u
    };
    while (exponent >= 9) {
        decimal_big_mul_small(c, b, 1000000000u);
        exponent -= 9;
    }
    if (exponent)
        decimal_big_mul_small(c, b, powers[exponent]);
}

static void decimal_big_copy(Context *c, DecimalBig *destination, const DecimalBig *source)
{
    if (!source->length) {
        destination->length = 0;
        return;
    }
    decimal_big_reserve(c, destination, source->length);
    memcpy(destination->words, source->words, source->length * sizeof *destination->words);
    destination->length = source->length;
}

static int64_t decimal_big_bits(const DecimalBig *b)
{
    if (!b->length)
        return 0;
    uint32_t top = b->words[b->length - 1];
    int64_t bits = (int64_t)(b->length - 1) * 32;
    while (top) {
        bits++;
        top >>= 1;
    }
    return bits;
}

static int decimal_big_compare(const DecimalBig *a, const DecimalBig *b)
{
    if (a->length != b->length)
        return a->length < b->length ? -1 : 1;
    for (size_t i = a->length; i > 0; i--) {
        if (a->words[i - 1] != b->words[i - 1])
            return a->words[i - 1] < b->words[i - 1] ? -1 : 1;
    }
    return 0;
}

static void decimal_big_shift_left(Context *c, DecimalBig *b, size_t bits)
{
    if (!bits || !b->length)
        return;
    size_t words = bits / 32;
    unsigned remainder = (unsigned)(bits % 32);
    size_t length = b->length + words + (remainder ? 1 : 0);
    uint32_t *destination = alloc(c, length * sizeof *destination);
    memset(destination, 0, length * sizeof *destination);
    if (remainder) {
        uint64_t carry = 0;
        for (size_t i = 0; i < b->length; i++) {
            uint64_t value = ((uint64_t)b->words[i] << remainder) | carry;
            destination[i + words] = (uint32_t)value;
            carry = value >> 32;
        }
        if (carry)
            destination[b->length + words] = (uint32_t)carry;
    } else {
        memcpy(destination + words, b->words, b->length * sizeof *destination);
    }
    b->words = destination;
    b->length = length;
    b->capacity = length;
    decimal_big_trim(b);
}

static void decimal_big_subtract(DecimalBig *a, const DecimalBig *b)
{
    uint64_t borrow = 0;
    for (size_t i = 0; i < a->length; i++) {
        uint64_t av = a->words[i];
        uint64_t bv = i < b->length ? b->words[i] : 0;
        uint64_t subtract = bv + borrow;
        if (av < subtract) {
            a->words[i] = (uint32_t)(av - subtract);
            borrow = 1;
        } else {
            a->words[i] = (uint32_t)(av - subtract);
            borrow = 0;
        }
    }
    decimal_big_trim(a);
}

static int decimal_big_compare_shifted(Context *c, const DecimalBig *a, const DecimalBig *b,
                                       int64_t shift)
{
    DecimalBig scaled = {0};
    if (shift >= 0) {
        decimal_big_copy(c, &scaled, b);
        decimal_big_shift_left(c, &scaled, (size_t)shift);
        return decimal_big_compare(a, &scaled);
    }
    decimal_big_copy(c, &scaled, a);
    decimal_big_shift_left(c, &scaled, (size_t)(-shift));
    return decimal_big_compare(&scaled, b);
}

static bool decimal_big_divmod(Context *c, const DecimalBig *numerator,
                               const DecimalBig *denominator, Integer128 *quotient,
                               DecimalBig *remainder)
{
    decimal_big_copy(c, remainder, numerator);
    *quotient = (Integer128){0, 0};
    if (decimal_big_compare(numerator, denominator) < 0)
        return true;
    int64_t bits = decimal_big_bits(numerator) - decimal_big_bits(denominator);
    if (bits > 127)
        return false;
    while (bits >= 0 && decimal_big_compare_shifted(c, numerator, denominator, bits) < 0)
        bits--;
    if (bits < 0)
        return true;
    for (int64_t i = bits; i >= 0; i--) {
        DecimalBig shifted = {0};
        decimal_big_copy(c, &shifted, denominator);
        decimal_big_shift_left(c, &shifted, (size_t)i);
        if (decimal_big_compare(remainder, &shifted) >= 0) {
            decimal_big_subtract(remainder, &shifted);
            if (i < 64)
                quotient->lo |= UINT64_C(1) << (unsigned)i;
            else
                quotient->hi |= UINT64_C(1) << (unsigned)(i - 64);
        }
    }
    return true;
}

static Integer128 float_zero_bits(bool negative, unsigned format)
{
    if (format == 10)
        return (Integer128){0, negative ? UINT64_C(0x8000) : UINT64_C(0)};
    if (!negative)
        return (Integer128){0, 0};
    return wide_shift_left((Integer128){1, 0}, format * 8u - 1u);
}

static Integer128 float_infinity_bits(bool negative, unsigned format)
{
    uint64_t bias = (uint64_t)wide_fp_bias(format);
    if (format == 10)
        return (Integer128){UINT64_C(1) << 63,
                            2 * bias + 1 + (negative ? UINT64_C(0x8000) : UINT64_C(0))};
    Integer128 bits = wide_shift_left((Integer128){2 * bias + 1, 0},
                                      wide_fp_precision(format) - 1);
    if (negative)
        bits = wide_binary(bits, wide_shift_left((Integer128){1, 0}, format * 8u - 1u),
                           WIDE_OR, true);
    return bits;
}

static Integer128 float_encoded_bits(Integer128 significand, uint64_t biased,
                                     bool negative, unsigned format)
{
    if (format == 10)
        return (Integer128){significand.lo,
                            biased | (negative ? UINT64_C(0x8000) : UINT64_C(0))};
    Integer128 fraction = wide_binary(significand,
                                      wide_mask(wide_fp_precision(format) - 1),
                                      WIDE_AND, true);
    Integer128 bits = wide_binary(fraction,
                                  wide_shift_left((Integer128){biased, 0},
                                                  wide_fp_precision(format) - 1),
                                  WIDE_OR, true);
    if (negative)
        bits = wide_binary(bits, wide_shift_left((Integer128){1, 0}, format * 8u - 1u),
                           WIDE_OR, true);
    return bits;
}

/* Convert decimal literals directly to the target format with exact integer
   arithmetic. This avoids host long-double precision differences and double
   rounding, including for arbitrarily long mantissas and exponents. */
static Integer128 decimal_float_literal(Context *c, const char *text,
                                        const char *number_end, unsigned format)
{
    const char *p = text;
    bool negative = false;
    if (*p == '+' || *p == '-') {
        negative = *p == '-';
        p++;
    }
    const char *mantissa_end = number_end;
    const char *exponent_at = NULL;
    for (const char *q = p; q < number_end; q++) {
        if (*q == 'e' || *q == 'E') {
            mantissa_end = q;
            exponent_at = q;
            break;
        }
    }
    DecimalBig digits = {0};
    bool point = false, significant = false;
    int64_t fraction_digits = 0, significant_digits = 0;
    for (const char *q = p; q < mantissa_end; q++) {
        if (*q == '.') {
            point = true;
            continue;
        }
        if (*q < '0' || *q > '9')
            continue;
        uint32_t digit = (uint32_t)(*q - '0');
        if (point)
            fraction_digits++;
        if (digit != 0)
            significant = true;
        if (significant)
            significant_digits++;
        decimal_big_mul_small(c, &digits, 10u);
        decimal_big_add_small(c, &digits, digit);
    }
    if (!significant)
        return float_zero_bits(negative, format);
    int64_t explicit_exponent = 0;
    bool exponent_negative = false;
    if (exponent_at) {
        const char *q = exponent_at + 1;
        if (q < number_end && (*q == '+' || *q == '-')) {
            exponent_negative = *q == '-';
            q++;
        }
        while (q < number_end) {
            if (*q >= '0' && *q <= '9' && explicit_exponent < 1000000000) {
                explicit_exponent = explicit_exponent * 10 + (int64_t)(*q - '0');
                if (explicit_exponent > 1000000000)
                    explicit_exponent = 1000000000;
            }
            q++;
        }
        if (exponent_negative)
            explicit_exponent = -explicit_exponent;
    }
    int64_t decimal_exponent = explicit_exponent - fraction_digits;
    int64_t decimal_magnitude = decimal_exponent + significant_digits - 1;
    int64_t bias = (int64_t)wide_fp_bias(format);
    int64_t precision = (int64_t)wide_fp_precision(format);
    int64_t maximum_decimal = ((bias + 2) * 302) / 1000 + 5;
    int64_t minimum_decimal = -(((bias + precision + 2) * 302) / 1000 + 5);
    if (decimal_magnitude > maximum_decimal)
        return float_infinity_bits(negative, format);
    if (decimal_magnitude < minimum_decimal)
        return float_zero_bits(negative, format);

    DecimalBig numerator = digits;
    DecimalBig denominator = {0};
    decimal_big_add_small(c, &denominator, 1);
    if (decimal_exponent >= 0)
        decimal_big_mul_pow10(c, &numerator, (uint64_t)decimal_exponent);
    else
        decimal_big_mul_pow10(c, &denominator, (uint64_t)(-decimal_exponent));
    int64_t exponent = decimal_big_bits(&numerator) - decimal_big_bits(&denominator);
    while (decimal_big_compare_shifted(c, &numerator, &denominator, exponent) < 0)
        exponent--;
    while (decimal_big_compare_shifted(c, &numerator, &denominator, exponent + 1) >= 0)
        exponent++;
    int64_t minimum_normal = 1 - bias;
    int64_t minimum_subnormal = minimum_normal - precision + 1;
    if (exponent > bias)
        return float_infinity_bits(negative, format);
    if (exponent < minimum_subnormal - 1)
        return float_zero_bits(negative, format);
    bool subnormal = exponent < minimum_normal;
    int64_t unit = subnormal ? minimum_subnormal : exponent - (precision - 1);
    DecimalBig left = {0}, right = {0};
    decimal_big_copy(c, &left, &numerator);
    decimal_big_copy(c, &right, &denominator);
    if (unit >= 0)
        decimal_big_shift_left(c, &right, (size_t)unit);
    else
        decimal_big_shift_left(c, &left, (size_t)(-unit));
    Integer128 significand = {0, 0};
    DecimalBig remainder = {0};
    if (!decimal_big_divmod(c, &left, &right, &significand, &remainder))
        return float_infinity_bits(negative, format);
    DecimalBig twice = {0};
    decimal_big_copy(c, &twice, &remainder);
    decimal_big_shift_left(c, &twice, 1);
    int rounding = decimal_big_compare(&twice, &right);
    if (rounding > 0 || (rounding == 0 && (significand.lo & UINT64_C(1)))) {
        significand.lo++;
        if (!significand.lo)
            significand.hi++;
    }
    int64_t final_exponent = exponent;
    Integer128 normal_limit = wide_shift_left((Integer128){1, 0}, (unsigned)(precision - 1));
    if (subnormal) {
        if (wide_compare(significand, normal_limit, true) < 0)
            return float_encoded_bits(significand, 0, negative, format);
        final_exponent = minimum_normal;
    }
    Integer128 overflow_limit = wide_shift_left((Integer128){1, 0}, (unsigned)precision);
    if (wide_compare(significand, overflow_limit, true) >= 0) {
        significand = wide_shift_right(significand, 1u, true);
        final_exponent++;
    }
    if (final_exponent > bias)
        return float_infinity_bits(negative, format);
    return float_encoded_bits(significand, (uint64_t)(final_exponent + bias), negative, format);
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
            while (*p && *p != '\'') {
                value = *p == '\\' ? escape(c, &p, token.loc, rank == 2 ? UINT16_MAX : UINT32_MAX) :
                                    utf8(c, &p, token.loc);
                /* The implementation-defined value is the last code unit. */
                if (rank == 2 && value > UINT16_MAX && value <= 0x10ffff)
                    value = 0xdc00 + ((value - 0x10000) & 0x3ff);
            }
        }
        else {
            const char *p = s + 1;
            unsigned characters = 0;
            while (*p && *p != '\'') {
                bool universal = p[0] == '\\' && (p[1] == 'u' || p[1] == 'U');
                unsigned cp = escape(c, &p, token.loc, UINT8_MAX);
                if (universal && cp > 0x7f) {
                    unsigned char bytes[4];
                    unsigned count = encode_utf8(cp, bytes);
                    for (unsigned i = 0; i < count; i++)
                        value = (value << 8) | bytes[i];
                    characters += count;
                } else {
                    value = (value << 8) | (cp & 255);
                    characters++;
                }
            }
            if (characters == 1 && !c->target->char_unsigned && value >= 128)
                value = (uint64_t)((int64_t)value - 256);
        }
        return integer(c, token.loc, value, type_int(c, rank, uns));
    }
    bool hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    if (strchr(s, '.') || strpbrk(s, hex ? "pP" : "eE")) {
        char *end;
        (void)strtold(s, &end);
        const char *number_end = end;
        unsigned width = 8;
        if (*end && (end[0] == 'f' || end[0] == 'F')) {
            width = 4;
            end++;
        }
        else if (*end && (end[0] == 'l' || end[0] == 'L')) {
            width = c->target->long_double_size;
            end++;
        }
        if (end == s || *end || (hex && !strpbrk(s, "pP")))
            error(c, token.loc, "invalid floating constant '%s'", s);
        Node *n = node(c, N_FLOAT, token.loc, NULL, NULL);
        n->type = type_float(c, width);
        n->real = 0.0L;
        Integer128 bits = hex ?
            hex_float_literal(s, floating_format(c->target, n->type)) :
            decimal_float_literal(c, s, number_end, floating_format(c->target, n->type));
        n->integer = bits.lo;
        n->integer_high = bits.hi;
        n->flags |= FLOAT_BITS_LITERAL;
        return n;
    }
    char *end;
    errno = 0;
    unsigned base = 0;
    const char *start = s;
    if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        error(c, token.loc, "binary integer constants are not part of ISO C11");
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
    bool valid_suffix = length < sizeof suffix &&
        (!*suffix || equal(suffix, "u") || equal(suffix, "l") || equal(suffix, "ll") ||
         equal(suffix, "ul") || equal(suffix, "lu") || equal(suffix, "ull") || equal(suffix, "llu"));
    for (size_t i = 1; i < length; i++)
        if ((end[i - 1] == 'l' && end[i] == 'L') || (end[i - 1] == 'L' && end[i] == 'l'))
            valid_suffix = false;
    if (!valid_suffix)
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

size_t decode_string_literal(Context *c, Token token, unsigned width, unsigned char *bytes)
{
    char prefix = string_prefix(token.text);
    const char *s = token.text + (prefix == '8' ? 2 : prefix ? 1 : 0);
    s++;
    size_t length = 0;
    while (*s && *s != '"') {
        bool universal = s[0] == '\\' && (s[1] == 'u' || s[1] == 'U');
        unsigned limit = width == 2 ? UINT16_MAX : width == 4 ? UINT32_MAX : UINT8_MAX;
        unsigned cp = width == 1 || *s == '\\' ? escape(c, &s, token.loc, limit) : utf8(c, &s, token.loc);
        if (width == 1 && universal && cp > 0x7f) {
            unsigned char encoded[4];
            unsigned count = encode_utf8(cp, encoded);
            for (unsigned i = 0; i < count; i++)
                bytes[length++] = encoded[i];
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
        length += decode_string_literal(c, tokens.data[i], width, bytes + length);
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
    if (s && !s->type) {
        Token token = {.kind = STRING, .text = format(c, "\"%s\"", c->function->name), .loc = loc};
        Symbol *literal = strings(c, (Tokens){.data = &token, .len = 1})->symbol;
        s->type = qualified(c, literal->type, S_CONST);
        s->assembly = literal->assembly;
        s->bytes = literal->bytes;
        s->byte_count = literal->byte_count;
        s->internal = s->defined = s->read_only = true;
    }
    return s;
}

Node *reference(Context *c, const char *name, Loc loc)
{
    Symbol *s = find(c, name);
    if (!s || (c->function && s == c->function->function_name))
        s = predefined_function_name(c, name, loc);
    if (!s || s->is_typedef) {
        error(c, loc, "use of undeclared identifier '%s'", name);
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    if (s->enum_constant)
        return integer(c, loc, (uint64_t)(int64_t)s->enum_value, s->type);
    if (c->function && c->function->inline_definition && s->internal && !s->owner &&
        s != c->function->function_name &&
        !c->function->inline_reference_name) {
        c->function->inline_reference_name = name;
        c->function->inline_reference_loc = loc;
    }
    Node *n = node(c, N_SYMBOL, loc, NULL, NULL);
    n->symbol = s;
    n->type = s->type;
    return n;
}

bool expression_lvalue(Node *n)
{
    if (n->type->kind == TY_VOID)
        return false;
    if (n->kind == N_MEMBER)
        return expression_lvalue(n->left);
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
    if (n->type->kind == TY_ARRAY) {
        Node *object = n;
        while (object->kind == N_MEMBER)
            object = object->left;
        if (object->kind == N_SYMBOL && object->symbol->register_storage)
            error(c, n->loc, "cannot compute address of register variable");
        return address(c, n, n->type->base, n->loc);
    }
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

static bool null_pointer_constant(Context *, Node *);

Node *cast_expression(Context *c, Node *n, Type *to, Loc loc)
{
    n = decay(c, n);
    if (to->kind != TY_VOID && (!scalar(to) || !scalar(n->type))) {
        error(c, loc, "cast requires scalar types");
        return n;
    }
    bool from_function_pointer = n->type->kind == TY_PTR && n->type->base->kind == TY_FUNC;
    bool to_function_pointer = to->kind == TY_PTR && to->base->kind == TY_FUNC;
    bool from_object_pointer = n->type->kind == TY_PTR && !from_function_pointer;
    bool to_object_pointer = to->kind == TY_PTR && !to_function_pointer;
    if ((from_function_pointer && to_object_pointer) ||
        (from_object_pointer && to_function_pointer)) {
        if (!null_pointer_constant(c, n)) {
            if (c->pedantic_errors)
                error(c, loc, "conversion between function and object pointers is not permitted");
            else if (c->pedantic)
                warning(c, loc, "conversion between function and object pointers is not permitted");
        }
    }
    to = qualified(c, to, 0);
    Nodes evaluations = {0};
    if (c->function || c->scope->parameters)
        to = save_array_sizes(c, to, &evaluations, loc);
    Node *value = convert(c, n, to, loc);
    if (value == n && (expression_lvalue(n) || (n->type != to && variably_modified(to)))) {
        value = node(c, N_CAST, loc, n, NULL);
        value->type = to;
    }
    return with_type_evaluations(c, evaluations, value, loc);
}

Node *integer_promote(Context *c, Node *n)
{
    return integer_type(n->type) && (n->type->rank < 3 ||
                                     (n->width && n->type->rank == 3 &&
                                      n->width < c->target->int_size * 8)) ?
        convert(c, n, type_int(c, 3, false), n->loc) : n;
}

Node *comma_expression(Context *c, Node *left, Node *right, Loc loc)
{
    Node *value = decay(c, right);
    Node *result = node(c, N_SEQUENCE, loc, left, value);
    result->type = unqualified_type(c, value->type);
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

static bool integer_constant_parts(Context *c, Node *n, bool evaluated)
{
    if (!integer_type(n->type))
        return false;
    switch (n->kind) {
    case N_INT:
        return true;
    case N_CAST:
        return n->left->kind == N_FLOAT || integer_constant_parts(c, n->left, evaluated);
    case N_UNARY:
        return integer_constant_parts(c, n->left, evaluated);
    case N_BINARY: {
        if (!integer_constant_parts(c, n->left, evaluated))
            return false;
        bool right_evaluated = evaluated;
        if (evaluated && (n->op == AND || n->op == OR)) {
            bool left;
            if (!constant_truth(c, n->left, &left))
                return false;
            right_evaluated = left != (n->op == OR);
        }
        return integer_constant_parts(c, n->right, right_evaluated);
    }
    case N_COND: {
        if (!integer_constant_parts(c, n->left, evaluated))
            return false;
        bool test = false;
        if (evaluated && !constant_truth(c, n->left, &test))
            return false;
        return integer_constant_parts(c, n->right, evaluated && test) &&
               integer_constant_parts(c, n->third, evaluated && !test);
    }
    case N_SEQUENCE:
        return !evaluated && integer_constant_parts(c, n->left, false) &&
               integer_constant_parts(c, n->right, false);
    default:
        return false;
    }
}

bool integer_constant_operands(Context *c, Node *n)
{
    return integer_constant_parts(c, n, true);
}

static bool constant_pointer(Context *, Node *, uint64_t *);

static bool null_pointer_constant(Context *c, Node *n)
{
    if (n->kind == N_CAST && n->type->kind == TY_PTR &&
        n->type->base->kind == TY_VOID && !n->type->base->qualifiers)
        n = n->left;
    uint64_t value;
    return integer_constant_operands(c, n) && constant_int(c, n, &value) && value == 0;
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
    if (a->kind == TY_ARRAY && b->kind == TY_ARRAY &&
        pointed_to_qualifiers(a) != pointed_to_qualifiers(b))
        error(c, loc, "pointer conversion between arrays with different qualifiers");
}

static Node *implicitly(Context *c, Node *n, Type *to, Loc loc)
{
    n = decay(c, n);
    if (to->kind == TY_PTR && !null_pointer_constant(c, n)) {
        if (n->type->kind == TY_PTR) {
            Type *dest = to->base, *source = n->type->base;
            bool void_pair = void_object_pair(dest, source);
            if (!compatible_pointer_targets(dest, source) && !void_pair)
                error(c, loc, "incompatible pointer conversion");
            else {
                diagnose_array_qualification(c, dest, source, loc);
                unsigned source_qualifiers = void_pair ? source->qualifiers :
                                             pointed_to_qualifiers(source);
                unsigned dest_qualifiers = void_pair ? dest->qualifiers :
                                           pointed_to_qualifiers(dest);
                if (source_qualifiers & ~dest_qualifiers)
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
        if (!allow_null_void && x->kind != TY_VOID && !object_type(x)) {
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
    bool void_pair = void_object_pair(x, y);
    unsigned qualifiers = void_pair ? x->qualifiers | y->qualifiers :
                          pointed_to_qualifiers(x) | pointed_to_qualifiers(y);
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
        else if (!expression_lvalue(n) && n->kind != N_DEREF)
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
    n = integer_promote(c, n);
    if (!scalar(n->type) || (op == '~' && !integer_type(n->type)) ||
        (op != '!' && n->type->kind == TY_PTR))
        error(c, loc, "invalid unary operand");
    if (op == '+') {
        Node *result = node(c, N_CAST, loc, n, NULL);
        result->type = unqualified_type(c, n->type);
        return result;
    }
    Node *result = node(c, N_UNARY, loc, n, NULL);
    result->op = op;
    result->type = op == '!' ? type_int(c, 3, false) : unqualified_type(c, result->left->type);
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

Node *complex_unit(Context *c, Loc loc)
{
    Node *real = node(c, N_FLOAT, loc, NULL, NULL);
    Node *imaginary = node(c, N_FLOAT, loc, NULL, NULL);
    real->type = imaginary->type = type_float(c, 4);
    imaginary->real = 1.0;
    Node *result = complex_builtin(c, real, imaginary, loc);
    result->type = qualified(c, result->type, S_CONST);
    return result;
}

static Node *fold_float_complex(Context *c, Node *n, bool imaginary)
{
    Node *ar = constant_component(c, n->left, false);
    Node *ai = constant_component(c, n->left, true);
    Node *br = constant_component(c, n->right, false);
    Node *bi = constant_component(c, n->right, true);
    Integer128 a[2], b[2], result[2];
    if (!ar || !ai || !br || !bi || !quad_constant(c, ar, &a[0]) ||
        !quad_constant(c, ai, &a[1]) || !quad_constant(c, br, &b[0]) ||
        !quad_constant(c, bi, &b[1]))
        return NULL;
    __mcc_quad_complex_binary(result, a, b, n->op == '/', !binary128(c->target, n->type->base));
    Node *part = node(c, N_FLOAT, n->loc, NULL, NULL);
    part->type = n->type->base;
    if (binary128(c->target, part->type)) {
        part->integer = result[imaginary].lo;
        part->integer_high = result[imaginary].hi;
        part->flags = FLOAT_BITS_LITERAL;
    } else {
        Float128 value;
        memcpy(&value, &result[imaginary], sizeof value);
        if (part->type->size == 4)
            part->real = (float)value;
        else if (part->type->size == 8)
            part->real = (double)value;
        else
            part->real = (long double)value;
    }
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
    while (t->kind == TY_PTR || t->kind == TY_ARRAY || t->kind == TY_FUNC) {
        if (t->variable_size)
            return true;
        t = t->base;
    }
    return false;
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
    if (t->kind == TY_PTR || t->kind == TY_ARRAY || t->kind == TY_FUNC)
        base = save_array_sizes(c, base, evaluations, loc);
    if (base != t->base) {
        Type *clean = alloc(c, sizeof *clean);
        *clean = *t;
        clean->base = base;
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
    a = integer_promote(c, a);
    b = integer_promote(c, b);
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
    Type *semantic = op == SHL || op == SHR ? unqualified_type(c, a->type) :
                          unqualified_type(c, common_type(c, a->type, b->type));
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

Node *increment(Context *c, int op, Node *lhs, bool postfix, Loc loc)
{
    if (lhs->type->kind == TY_COMPLEX)
        error(c, loc, "increment and decrement require a real or pointer operand");
    return assign(c, op, lhs, integer(c, loc, 1, type_int(c, 3, false)), postfix, loc);
}

Node *assign(Context *c, int op, Node *lhs, Node *rhs, bool postfix, Loc loc)
{
    if (!expression_lvalue(lhs) || !lhs->type->complete || const_subobject(lhs->type) ||
        lhs->type->kind == TY_ARRAY || lhs->type->kind == TY_FUNC || lhs->type->kind == TY_VOID)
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
        t = qualified(c, common_type(c, integer_promote(c, a)->type, integer_promote(c, no)->type), 0);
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
    } else if (expression_lvalue(n) && same_type(n->type, list_type)) {
        return n;
    }
    return NULL;
}

static void atomic_pointer_argument(Context *c, Nodes args, size_t index, Type *value,
                                    bool writable, Loc loc)
{
    Node *arg = args.data[index] = decay(c, args.data[index]);
    if (arg->type->kind != TY_PTR || !same_type(arg->type->base, value) ||
        (writable && (arg->type->base->qualifiers & (S_CONST | S_VOLATILE | S_ATOMIC))))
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
    if (rmw && value->kind == TY_BOOL)
        error(c, loc, "atomic fetch-and-modify operation is not applicable to atomic_bool");
    else if (rmw && !integer_type(value) && value->kind != TY_PTR)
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
            Type *difference = type_int(c, 4, false);
            Type *wide = type_int(c, 4, true);
            /* C11 permits an undefined address here without making the
               operation undefined; scale in unsigned arithmetic. */
            Node *amount = convert(c, implicitly(c, args.data[1], difference, loc), wide, loc);
            if ((operation != AT_ADD && operation != AT_SUB) || !object_type(value->base) ||
                !value->base->complete)
                error(c, loc, "invalid C11 atomic pointer arithmetic");
            Node *stride = value->base->variable_size ?
                convert(c, size_expression(c, value->base, loc), wide, loc) :
                integer(c, loc, value->base->size, wide);
            args.data[1] = binary(c, '*', amount, stride, loc);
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
    if (fn->base->kind != TY_VOID &&
        (!object_type(fn->base) || fn->base->kind == TY_ARRAY || !fn->base->complete))
        error(c, loc, "function call requires a complete object return type");
    if (fn->prototype && (args.len < fn->members.len || (!fn->variadic && args.len != fn->members.len)))
        error(c, loc, "incorrect number of function arguments");
    for (size_t i = 0; i < args.len; i++) {
        Node *arg = decay(c, args.data[i]);
        if (arg->type->kind == TY_VOID) {
            error(c, arg->loc, "function argument cannot have void type");
            continue;
        }
        if (!arg->type->complete) {
            error(c, arg->loc, "function argument requires a complete object type");
            continue;
        }
        if (fn->prototype && i < fn->members.len) {
            Type *parameter = fn->members.data[i].type;
            arg = implicitly(c, arg, parameter, loc);
        } else if (default_float_promotion(arg->type))
            arg = convert(c, arg, type(c, TY_FLOAT, 8, 8), loc);
        else
            arg = integer_promote(c, arg);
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
    if (!scalar(t) && !(t->complete && (t->kind == TY_STRUCT || t->kind == TY_UNION)))
        error(c, loc, "va_arg requires a supported object type");
    Nodes evaluations = {0};
    if (c->function || c->scope->parameters)
        t = save_array_sizes(c, t, &evaluations, loc);
    Node *result = node(c, N_VA_ARG, loc, object ? object : list, NULL);
    result->type = t;
    Node *evaluated = with_type_evaluations(c, evaluations, result, loc);
    /* These comma nodes implement type-name evaluation internally; the
       va_arg expression retains its specified type. */
    evaluated->type = t;
    return evaluated;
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
            unsigned qualifiers = m.type->qualifiers & (S_CONST | S_VOLATILE);
            match->type = qualified(c, match->type, match->type->qualifiers | qualifiers);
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
            uint64_t subscript = 0;
            if (!integer_constant_operands(c, path->left) ||
                !constant_int(c, path->left, &subscript)) {
                error(c, path->loc, "offsetof array subscript must be an integer constant expression");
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
    if (!integer_constant_operands(c, n) || !constant_int(c, n, &value) ||
        value > 65536 || (value & (value - 1))) {
        error(c, loc, "alignment must be zero or a supported power of two");
        return 0;
    }
    return (unsigned)value;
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

static bool signed_constant_arithmetic(Type *type, int op, uint64_t a, uint64_t b, uint64_t *result)
{
    uint64_t raw;
    if (op == '+') {
        raw = a + b;
        if (((a ^ raw) & (b ^ raw)) >> 63)
            return false;
    } else if (op == '-') {
        raw = a - b;
        if (((a ^ b) & (a ^ raw)) >> 63)
            return false;
    } else {
        bool na = (int64_t)a < 0, nb = (int64_t)b < 0;
        uint64_t ua = na ? 0 - a : a, ub = nb ? 0 - b : b;
        if (ub && ua > UINT64_MAX / ub)
            return false;
        uint64_t magnitude = ua * ub;
        if (na != nb) {
            if (magnitude > (UINT64_C(1) << 63))
                return false;
            raw = 0 - magnitude;
        } else {
            if (magnitude > INT64_MAX)
                return false;
            raw = magnitude;
        }
    }
    uint64_t narrowed = normalize(type, raw);
    if (narrowed != raw)
        return false;
    *result = narrowed;
    return true;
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
    bool negative = !n->type->uns && (result->hi >> 63);
    unsigned width = n->type->size * CHAR_BIT;
    Integer128 magnitude = negative ? wide_negate(*result) : *result;
    return wide_compare(magnitude, wide_limit(width, !n->type->uns, negative), true) <= 0;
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
        Node *real = constant_component(c, n, false);
        Node *imaginary = constant_component(c, n, true);
        bool real_truth, imaginary_truth;
        if (!real || !imaginary || !constant_truth(c, real, &real_truth) ||
            !constant_truth(c, imaginary, &imaginary_truth))
            return false;
        *truth = real_truth || imaginary_truth;
        return true;
    }
    uint64_t value;
    if (!constant_int(c, n, &value))
        return false;
    *truth = value != 0;
    return true;
}

bool constant_int(Context *c, Node *n, uint64_t *value)
{
    if (!n || !integer_type(n->type))
        return false;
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
        } else if (n->left->type->kind == TY_PTR) {
            if (!constant_pointer(c, n->left, &result)) {
                Symbol *symbol = NULL;
                uint64_t addend = 0;
                if (n->type->kind != TY_BOOL ||
                    !address_constant(c, n->left, &symbol, &addend))
                    return false;
                result = symbol != NULL || addend != 0;
            }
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
        if (n->op == '-' && !n->type->uns &&
            a == normalize(n->type, UINT64_C(1) << (n->type->size * CHAR_BIT - 1)))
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
        if (n->operand_type && n->operand_type->kind == TY_COMPLEX &&
            (n->op == EQ || n->op == NE)) {
            Node *ar = constant_component(c, n->left, false);
            Node *ai = constant_component(c, n->left, true);
            Node *br = constant_component(c, n->right, false);
            Node *bi = constant_component(c, n->right, true);
            if (!ar || !ai || !br || !bi)
                return false;
            Node *real = operation(c, EQ, ar, br, n->type, n->loc);
            Node *imaginary = operation(c, EQ, ai, bi, n->type, n->loc);
            uint64_t real_equal, imaginary_equal;
            if (!constant_int(c, real, &real_equal) ||
                !constant_int(c, imaginary, &imaginary_equal))
                return false;
            bool equal = real_equal && imaginary_equal;
            result = n->op == EQ ? equal : !equal;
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
        if (n->left->type->kind == TY_FLOAT) {
            long double left, right;
            if (!real_constant(c, n->left, &left) || !real_constant(c, n->right, &right))
                return false;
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
        case '+': case '-': case '*':
            if (uns)
                result = n->op == '+' ? a + b : n->op == '-' ? a - b : a * b;
            else if (!signed_constant_arithmetic(n->type, n->op, a, b, &result))
                return false;
            break;
        case '&': result = a&b; break;
        case '|': result = a|b; break; case '^': result = a^b; break;
        case EQ: result = a==b; break; case NE: result = a!=b; break;
        case '<': result = uns ? a<b : sa<sb; break;
        case '>': result = uns ? a>b : sa>sb; break;
        case LE: result = uns ? a<=b : sa<=sb; break;
        case GE: result = uns ? a>=b : sa>=sb; break;
        case SHL: case SHR:
            if (b >= n->left->type->size * CHAR_BIT)
                return false;
            if (n->op == SHL && !uns) {
                unsigned bits = n->left->type->size * CHAR_BIT;
                uint64_t maximum = (UINT64_C(1) << (bits - 1)) - 1;
                if (sa < 0 || a > (maximum >> b))
                    return false;
            }
            result = n->op == SHL ? a << b : uns ? a >> b : (uint64_t)(sa >> b);
            break;
        case '/': case '%': {
            unsigned bits = n->left->type->size * CHAR_BIT;
            int64_t minimum = (int64_t)normalize(n->left->type, UINT64_C(1) << (bits - 1));
            if (!b || (!uns && sa == minimum && sb == -1))
                return false;
            result = n->op == '/' ? (uns ? a/b : (uint64_t)(sa/sb))
                                   : (uns ? a%b : (uint64_t)(sa%sb));
            break;
        }
        default: return false;
        }
        break;
    }
    default: return false;
    }
    *value = normalize(n->type, result);
    return true;
}

void define_enumerator(Context *c, const char *name, Node *expr, Loc loc)
{
    EnumDefinition *enumeration = c->enumeration;
    int64_t value = enumeration->next;
    if (expr) {
        uint64_t raw = 0;
        if (!integer_constant_operands(c, expr) || !constant_int(c, expr, &raw))
            error(c, loc, "enumerator requires an integer constant expression");
        else if (expr->type->uns ? raw > (uint64_t)INT_MAX :
                 (int64_t)raw < INT_MIN || (int64_t)raw > INT_MAX)
            error(c, loc, "enumerator value is not representable as an int");
        else
            value = (int64_t)raw;
    } else if (value > INT_MAX || value < INT_MIN) {
        error(c, loc, "enumerator value is not representable as an int");
        value = INT_MAX;
    }
    if (value < 0)
        enumeration->negative = true;
    if (find_in(c->scope, name))
        error(c, loc, "redeclaration of '%s'", name);
    Type *constant_type = type_int(c, 3, false);
    Symbol *s = symbol(c, name, constant_type, loc);
    s->enum_constant = true;
    s->enum_value = (int)value;
    PUSH(c, c->scope->names, s);
    enumeration->next = value + 1;
}

static Type *old_parameter_type(Context *c, Type *t)
{
    if (default_float_promotion(t))
        return type_float(c, 8);
    if (integer_type(t) && t->rank < 3)
        return type_int(c, 3, false);
    return unqualified_type(c, t);
}


static void check_old_prototype(Context *c, const char *name, Type *definition, Type *prototype, Loc loc)
{
    if (prototype->members.len != definition->members.len || prototype->variadic) {
        error(c, loc, "conflicting declaration of '%s'", name);
        return;
    }
    for (size_t i = 0; i < definition->members.len; i++) {
        Type *declared = definition->members.data[i].type;
        Type *parameter = prototype->members.data[i].type;
        /* Promotions change the arithmetic type, not the atomic distinction
           between the parameter types used for compatibility. */
        if (((declared->qualifiers ^ parameter->qualifiers) & S_ATOMIC) ||
            !compatible(old_parameter_type(c, declared), unqualified_type(c, parameter), false))
            error(c, loc, "conflicting parameter type for '%s'", name);
    }
}

static Symbol *global(Context *c, const char *name, Type *t, unsigned flags,
                      unsigned alignment, Loc loc)
{
    Scope *outer = c->scope;
    while (outer->parent)
        outer = outer->parent;
    Symbol *visible = find(c, name);
    Symbol *prior_in_scope = find_in(c->scope, name);
    Symbol *visible_at_file_scope = find_in(outer, name);
    Symbol *s = c->scope == outer ? visible_at_file_scope : NULL;
    if (!s) {
        for (size_t i = 0; i < c->globals.len; i++) {
            Symbol *candidate = c->globals.data[i];
            if (!candidate->owner && equal(candidate->name, name)) {
                s = candidate;
                break;
            }
        }
    }
    if (!s) {
        s = symbol(c, name, t, loc);
        s->alignment = alignment;
        s->internal = flags & S_STATIC;
        s->thread_local_storage = (flags & S_THREAD) != 0;
        PUSH(c, c->globals, s);
    } else if (s->is_typedef || s->enum_constant || !compatible(s->type, t, true) ||
               s->thread_local_storage != ((flags & S_THREAD) != 0)) {
        error(c, loc, "conflicting declaration of '%s'", name);
    } else {
        if (s->old_definition && t->kind == TY_FUNC && t->prototype)
            check_old_prototype(c, name, s->old_definition, t, loc);
        unsigned prior = symbol_alignment(s);
        unsigned current = alignment ? alignment : t->align;
        bool explicit_alignment = alignment || s->alignment;
        if (c->scope == outer) {
            if (visible_at_file_scope && (t->complete || s->type->complete))
                s->type = composite_type(c, t->complete ? t : s->type, t->complete ? s->type : t, false);
            else if (!visible_at_file_scope)
                s->type = t;
        }
        if (explicit_alignment) {
            unsigned strongest = prior > current ? prior : current;
            s->alignment = strongest == s->type->align ? 0 : strongest;
        }
    }
    if (c->scope == outer && !visible_at_file_scope) {
        PUSH(c, outer->names, s);
    } else if (c->scope != outer) {
        if (prior_in_scope && prior_in_scope != s && prior_in_scope->linkage != s) {
            error(c, loc, "conflicting declaration of '%s' in the same scope", name);
            return s;
        }
        Type *scope_type = t;
        if (visible && (visible == s || visible->linkage == s) &&
            compatible(visible->type, t, true) && (visible->type->complete || t->complete))
            scope_type = composite_type(c, t->complete ? t : visible->type,
                                        t->complete ? visible->type : t, false);
        if (prior_in_scope) {
            prior_in_scope->type = scope_type;
            return prior_in_scope;
        }
        Symbol *binding = alloc(c, sizeof *binding);
        *binding = *s;
        binding->type = scope_type;
        binding->linkage = s;
        PUSH(c, c->scope->names, binding);
        return binding;
    }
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
    if (file_scope && (flags & S_INLINE))
        s->inline_declared = true;
    if (file_scope && (!(flags & S_INLINE) || (flags & S_EXTERN)))
        s->iso_external = true;
}

static void declare_noreturn(Symbol *s, bool noreturn)
{
    if (!s->is_typedef)
        s->noreturn |= noreturn;
}

static bool const_object(Type *t)
{
    while (t->kind == TY_ARRAY)
        t = t->base;
    return (t->qualifiers & S_CONST) != 0;
}

Node *type_declaration(Context *c, Specs specs, Loc loc)
{
    if (specs.noreturn_specifier)
        error(c, loc, "_Noreturn is not permitted in an empty declaration");
    if (specs.flags & S_INLINE)
        error(c, loc, "inline is not permitted in an empty declaration");
    bool empty_atomic = specs.atomic_type_specifier && !specs.atomic_declares_tag;
    bool empty_record = specs.anonymous_record_specifier && !specs.anonymous_record_declares_tag;
    if ((!specs.type || specs.typedef_name_specifier || specs.enum_reference || empty_atomic || empty_record) &&
        !specs.alignment_declares_tag)
        error(c, loc, "declaration must declare an identifier, tag, or enumerator");
    if (specs.record_tag) {
        bool found = false;
        for (size_t i = 0; i < c->scope->tags.len; i++)
            if (equal(c->scope->tags.data[i].name, specs.record_tag)) {
                found = true;
                specs.type = c->scope->tags.data[i].type;
                break;
            }
        if (!found) {
            Type *t = type(c, specs.record_tag_union ? TY_UNION : TY_STRUCT, 0, 1);
            t->base = t;
            t->complete = false;
            PUSH(c, c->scope->tags, ((Tag){specs.record_tag, t}));
            specs.type = t;
        }
    }
    declaration_type(c, specs, NULL, loc);
    return NULL;
}

Node *declare(Context *c, Specs specs, Decl *d, Node *init, Loc loc)
{
    Decl *name = decl_name(d);
    const char *id = name->name;
    Type *t = declaration_type(c, specs, d, loc);
    apply_noreturn(c, t, &specs, false, loc);
    check_main_specifiers(c, id, t, specs, loc);
    bool is_typedef = specs.flags & S_TYPEDEF;
    bool file_scope = c->scope->parent == NULL;
    if (file_scope && (specs.flags & (S_AUTO | S_REGISTER)))
        error(c, loc, "auto or register storage is not permitted at file scope");
    if (!file_scope && !is_typedef && t->kind == TY_FUNC &&
        (specs.flags & (S_AUTO | S_REGISTER | S_STATIC)))
        error(c, loc, "invalid storage class for function '%s'", id);
    bool local = !file_scope && t->kind != TY_FUNC && !(specs.flags & S_EXTERN);
    bool tls = (specs.flags & S_THREAD) != 0;
    if (c->function && c->function->inline_definition && local && !is_typedef &&
        (specs.flags & (S_STATIC | S_THREAD)) && !const_object(t) &&
        !c->function->inline_static_name) {
        c->function->inline_static_name = id;
        c->function->inline_static_loc = loc;
    }
    Symbol *s = NULL;
    if (specs.has_alignas && (is_typedef || t->kind == TY_FUNC || (specs.flags & S_REGISTER)))
        error(c, loc, "_Alignas cannot be used with a typedef, function, or register declaration");
    unsigned alignment = requested_alignment(c, specs, t, loc);
    if ((specs.flags & S_INLINE) && (is_typedef || t->kind != TY_FUNC))
        error(c, loc, "inline applies to a function declaration");
    if (t->kind == TY_VOID && !is_typedef && !(specs.flags & S_EXTERN))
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
        if (prior && !(is_typedef && prior->is_typedef && !modified &&
                       !variably_modified(prior->type) && identical_type(prior->type, t, true)))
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
    if (!file_scope && !is_typedef && !local)
        n->flags |= DECL_BLOCK_LINKAGE;
    if (file_scope && !is_typedef && t->kind != TY_FUNC &&
        !(specs.flags & S_EXTERN) && s->internal && !s->type->complete)
        n->flags |= DECL_INCOMPLETE_INTERNAL;
    n->list = evaluations;
    if (init)
        set_initializer(c, n, init);
    return n;
}

static bool string_initializer(Type *t, Node *n)
{
    if (t->kind != TY_ARRAY || n->kind != N_SYMBOL || !n->symbol->bytes ||
        t->base->kind != TY_INT)
        return false;
    Type *element = n->type->base;
    if (element->plain_char)
        return t->base->rank == 1 && !t->base->enumeration;
    return compatible(t->base, element, false);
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
    if (t->kind == TY_STRUCT && t->members.len) {
        Type *last = t->members.data[t->members.len - 1].type;
        if (last->kind == TY_ARRAY && !last->complete)
            return t->members.len - 1;
    }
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
    } else if (t->kind == TY_STRUCT || t->kind == TY_UNION) {
        init->left = previous;
    } else {
        error(c, loc, "nested designator cannot override this initializer");
    }
    return init;
}

static void designate_element(Context *c, Type *t, Node *list, size_t index, Node *next,
                              Node *value, Loc loc, InitPositions *continuation)
{
    if (t->kind == TY_UNION && list->list.len && list->list.data[0]->integer != index) {
        Node *old = list->list.data[0];
        if (c->checking_static_initializer && old->left)
            validate_static_initializer(c, subobject(t, old->integer), old->left);
        list->list.len = 0;
    }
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
        if (c->checking_static_initializer && slot->left)
            validate_static_initializer(c, child, slot->left);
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
        if (t->kind == TY_STRUCT && index >= elements(t)) {
            error(c, selector->loc, "flexible array member cannot be initialized");
            return 0;
        }
        if (anonymous)
            next = selector;
    } else {
        uint64_t n;
        if (t->kind != TY_ARRAY || !integer_constant_operands(c, selector->left) ||
            !constant_int(c, selector->left, &n) ||
            (int64_t)n < 0 || n >= elements(t) || n >= UINT_MAX) {
            error(c, selector->loc, "invalid array designator");
            return 0;
        }
        index = (size_t)n;
    }
    designate_element(c, t, list, index, next, value, selector->loc, continuation);
    return index;
}

static Node *aggregate_init(Context *, Type **, Nodes, size_t *, bool, Node *, Loc);

static bool positional_initializer(Context *c, Type *t, Node *result, size_t *index,
                                   size_t limit, Nodes entries, size_t *cursor)
{
    *index = next_initializable(t, *index, limit);
    if (*index >= limit)
        return false;
    Node *item = entries.data[*cursor];
    Type *child = subobject(t, *index);
    if (t->kind == TY_UNION && result->list.len && result->list.data[0]->integer != *index) {
        Node *old = result->list.data[0];
        if (c->checking_static_initializer && old->left)
            validate_static_initializer(c, subobject(t, old->integer), old->left);
        result->list.len = 0;
    }
    Node *slot = init_slot(c, result, (*index)++, item->loc);
    if (c->checking_static_initializer && slot->left)
        validate_static_initializer(c, child, slot->left);
    Node *value;
    if (elides_initializer_braces(child, item)) {
        size_t previous = *cursor;
        Node *existing = nested_initializer(c, child, slot->left, item->loc);
        value = aggregate_init(c, &child, entries, cursor, false, existing, item->loc);
        if (*cursor == previous) {
            error(c, item->loc, "cannot initialize an empty aggregate without braces");
            return false;
        }
    } else {
        (*cursor)++;
        value = initializer(c, &child, item);
    }
    slot->left = value;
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
                            bool explicit_braces, Node *existing, Loc loc)
{
    Type *t = *destination;
    Node *result = existing ? existing : node(c, N_INIT, loc, NULL, NULL);
    if (explicit_braces)
        result->flags |= INIT_EXPLICIT;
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
            error(c, init->loc, "scalar initializer requires one element");
            return init;
        }
        if (init->list.data[0]->kind == N_INIT) {
            error(c, init->loc, "scalar initializer has too many braces");
            return init;
        }
        return initializer(c, destination, init->list.data[0]);
    }
    size_t start = 0;
    return aggregate_init(c, destination, init->list, &start, true, NULL, init->loc);
}

void set_initializer(Context *c, Node *declaration, Node *init)
{
    Symbol *s = declaration->symbol;
    if (declaration->flags & DECL_BLOCK_LINKAGE) {
        error(c, init->loc, "block-scope declaration with linkage cannot have an initializer");
        return;
    }
    if (s->type->kind == TY_VOID && !s->is_typedef) {
        error(c, init->loc, "object '%s' cannot have void type", s->name);
        return;
    }
    if (s->is_typedef || s->type->kind == TY_FUNC || (!s->local && s->init)) {
        error(c, init->loc, "invalid or duplicate initializer for '%s'", s->name);
        return;
    }
    if (s->type->variable_size) {
        error(c, init->loc, "variable-sized object may not be initialized");
        return;
    }
    bool prior_check = c->checking_static_initializer;
    c->checking_static_initializer = !s->local;
    s->init = initializer(c, &s->type, init);
    c->checking_static_initializer = prior_check;
    if (!s->type->complete)
        error(c, init->loc, "cannot determine initializer size");
    s->defined = true;
}

void finish_declaration(Context *c, Node *declaration)
{
    if (declaration->flags & DECL_INCOMPLETE_INTERNAL)
        error(c, declaration->loc, "internal tentative definition has incomplete type");
    Symbol *s = declaration->symbol;
    if (s && s->owner && !s->is_typedef && !s->type->complete)
        error(c, declaration->loc, "object '%s' has incomplete type", s->name);
}

Node *compound_literal(Context *c, Type *t, unsigned alignment, Nodes entries, Loc loc)
{
    if (t->kind == TY_VOID || t->kind == TY_FUNC ||
        (!t->complete && t->kind != TY_ARRAY)) {
        error(c, loc, "compound literal requires an object type or array of unknown size");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    if (t->variable_size) {
        error(c, loc, "compound literal cannot have variable length type");
        return integer(c, loc, 0, type_int(c, 3, false));
    }
    Nodes evaluations = {0};
    if (c->function)
        t = save_array_sizes(c, t, &evaluations, loc);
    Node *raw = node(c, N_INIT, loc, NULL, NULL);
    raw->list = entries;
    bool prior_check = c->checking_static_initializer;
    c->checking_static_initializer = c->function == NULL;
    Node *init = initializer(c, &t, raw);
    c->checking_static_initializer = prior_check;
    if (alignment && alignment < t->align)
        error(c, loc, "_Alignas cannot reduce the natural alignment of a compound literal");
    Symbol *s = symbol(c, format(c, ".Lliteral%u", c->unique++), t, loc);
    s->alignment = alignment;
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
    n->list = evaluations;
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
        if (!object_type(entry->type) || !entry->type->complete || variably_modified(entry->type))
            error(c, entry->loc, "generic association requires a complete non-variably-modified object type");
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


static void check_main_signature(Context *c, const char *name, Type *t, Loc loc)
{
    if (c->freestanding || !equal(name, "main") || t->kind != TY_FUNC)
        return;
    Type *result = unqualified_type(c, t->base);
    bool valid_result = result->kind == TY_INT && result->rank == 3 && !result->uns;
    bool valid_params = t->members.len == 0;
    if (!valid_params && !t->variadic && t->members.len == 2) {
        Type *first = unqualified_type(c, t->members.data[0].type);
        Type *second = unqualified_type(c, t->members.data[1].type);
        valid_params = first->kind == TY_INT && first->rank == 3 && !first->uns &&
                       second->kind == TY_PTR && second->base->kind == TY_PTR;
        if (valid_params) {
            Type *character = unqualified_type(c, second->base->base);
            valid_params = character->kind == TY_INT && character->rank == 1 &&
                           character->plain_char;
        }
    }
    if (!valid_result || !valid_params)
        error(c, loc, "main in a hosted environment must be defined as "
                      "int main(void) or int main(int, char **)");
}

Node *begin_function(Context *c, Specs specs, Decl *d, Loc loc)
{
    Decl *function = NULL;
    for (Decl *part = d; part; part = part->inner)
        if (part->kind == D_FUNCTION)
            function = part;
    Type *t = declarator_type(c, specs, d, loc, false, function);
    apply_noreturn(c, t, &specs, false, loc);
    const char *name = decl_name(d)->name;
    check_main_specifiers(c, name, t, specs, loc);
    check_main_signature(c, name, t, loc);
    bool old_style = function && function->old_style;
    bool identifier_definition = function && t->kind == TY_FUNC && !t->prototype;
    Symbol *prior = find_in(c->scope, name);
    if (identifier_definition && prior && prior->type->kind == TY_FUNC && prior->type->prototype)
        check_old_prototype(c, name, t, prior->type, loc);
    if (specs.has_alignas)
        error(c, loc, "_Alignas cannot be used with a function definition");
    if (t->kind == TY_FUNC && t->base->kind != TY_VOID && !t->base->complete)
        error(c, loc, "function definition requires a complete return type");
    if (!function || t->kind != TY_FUNC || (specs.flags & (S_TYPEDEF | S_THREAD | S_AUTO | S_REGISTER))) {
        error(c, loc, "invalid function definition");
        t = type(c, TY_FUNC, 0, 1);
        t->base = type_int(c, 3, false);
    }
    Symbol *s = global(c, name, t, specs.flags, 0, loc);
    declare_inline(s, specs.flags, true);
    if (identifier_definition)
        s->old_definition = t;
    if (s->defined)
        error(c, loc, "redefinition of function '%s'", name);
    s->inline_definition = !s->internal && (specs.flags & S_INLINE);
    s->discardable_inline = s->internal && (specs.flags & S_INLINE);
    if (!identifier_definition || !s->type->prototype)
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
    if (find_in(c->scope, "__func__"))
        error(c, loc, "redeclaration of '__func__'");
    s->function_name = symbol(c, "__func__", NULL, loc);
    PUSH(c, c->scope->names, s->function_name);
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
        if (!m.type->complete || m.type->kind == TY_VOID)
            error(c, param->loc, "parameter '%s' has incomplete type", param->name);
        param->local = true;
        param->owner = s;
        PUSH(c, s->locals, param);
        Type *incoming_type = old_style ? old_parameter_type(c, m.type) : m.type;
        if (old_style && !compatible(incoming_type, unqualified_type(c, m.type), false)) {
            Symbol *incoming = frame_local(c, s, format(c, ".Lparameter%u", c->unique++), incoming_type, loc);
            PUSH(c, s->params, incoming);
            Node *left = node(c, N_SYMBOL, loc, NULL, NULL);
            left->symbol = param; left->type = param->type;
            Node *right = node(c, N_SYMBOL, loc, NULL, NULL);
            right->symbol = incoming; right->type = incoming_type;
            Node *initialization = node(c, N_ASSIGN, loc, left, convert(c, right, m.type, loc));
            initialization->type = unqualified_type(c, m.type);
            PUSH(c, s->parameter_bounds, initialization);
        } else {
            PUSH(c, s->params, param);
        }
    }
    for (size_t i = 0; i < t->members.len; i++) {
        Member m = t->members.data[i];
        Type *shape = m.parameter_array ? m.parameter_array : m.type;
        for (Type *part = shape; part->kind == TY_PTR || part->kind == TY_ARRAY ||
                                  part->kind == TY_FUNC; part = part->base)
            if (part->array_star)
                error(c, loc, "[*] is not permitted in a function definition");
        if (!c->failed) {
            Type *evaluated = save_array_sizes(c, shape, &s->parameter_bounds, loc);
            if (evaluated == shape || !m.parameter)
                continue;
            if (m.parameter_array) {
                Type *adjusted = pointer(c, evaluated->base);
                set_qualifiers(adjusted, m.type->qualifiers);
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

static void mark_reachable_expression(Node *n);

static void mark_reachable_function(Symbol *s)
{
    if (s->linkage)
        s = s->linkage;
    if (s->reachable)
        return;
    s->reachable = true;
    for (size_t i = 0; i < s->parameter_bounds.len; i++)
        mark_reachable_expression(s->parameter_bounds.data[i]);
    mark_reachable_expression(s->body);
}

static void mark_reachable_expression(Node *n)
{
    if (!n)
        return;
    if (n->kind == N_SYMBOL && n->symbol->type->kind == TY_FUNC)
        mark_reachable_function(n->symbol);
    if ((n->kind == N_DECL || n->kind == N_COMPOUND) && n->symbol)
        mark_reachable_expression(n->symbol->init);
    mark_reachable_expression(n->left);
    mark_reachable_expression(n->right);
    mark_reachable_expression(n->third);
    mark_reachable_expression(n->fourth);
    for (size_t i = 0; i < n->list.len; i++)
        mark_reachable_expression(n->list.data[i]);
}

static void discard_function_body(Context *c, Symbol *s)
{
    /* Diagnostics such as jumps into VLA scope are checked during lowering,
       even when no out-of-line definition will be emitted. */
    if (s->body && !c->failed) {
        FunctionIR unused;
        lower(c, s, &unused);
    }
    s->body = NULL;
}

void finish_translation_unit(Context *c)
{
    for (size_t i = 0; i < c->globals.len; i++) {
        Symbol *s = c->globals.data[i];
        if (s->type->kind == TY_FUNC && s->inline_declared && !s->defined &&
            !s->internal)
            error(c, s->loc, "inline function '%s' declared but never defined", s->name);
        if (s->owner && !s->owner->body) {
            s->body = NULL;
            s->defined = false;
        } else if (s->inline_definition && !s->iso_external) {
            if (s->inline_static_name)
                error(c, s->inline_static_loc,
                      "inline definition contains modifiable static or thread-local object '%s'",
                      s->inline_static_name);
            if (s->inline_reference_name)
                error(c, s->inline_reference_loc,
                      "inline definition references internal linkage identifier '%s'",
                      s->inline_reference_name);
            discard_function_body(c, s);
        }
    }
    for (size_t i = 0; i < c->globals.len; i++) {
        Symbol *s = c->globals.data[i];
        if (s->type->kind != TY_FUNC)
            mark_reachable_expression(s->init);
        else if (!s->discardable_inline)
            mark_reachable_function(s);
    }
    for (size_t i = 0; i < c->globals.len; i++) {
        Symbol *s = c->globals.data[i];
        if (s->discardable_inline && !s->reachable)
            discard_function_body(c, s);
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
