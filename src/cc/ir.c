#include "compiler.h"
#include "parser.h"

#include <stdlib.h>
#include <string.h>

typedef struct Lifetime Lifetime;
struct Lifetime {
    Lifetime *previous;
    size_t stack, depth;
    bool variable_type;
};
typedef struct { size_t index, target; Lifetime *source; Loc loc; } Goto;
typedef struct Substitution Substitution;
struct Substitution { Substitution *previous; Node *node; size_t value; };

typedef struct {
    Symbol *symbol;
    size_t number;
    Lifetime *lifetime;
} Label;

typedef struct {
    size_t label;
    uint64_t value;
    bool otherwise;
    Node *node;
} Case;

typedef VECTOR(Case) Cases;
typedef struct {
    Context *context;
    FunctionIR *function;
    VECTOR(Label) labels;
    VECTOR(Goto) gotos;
    size_t next_label, break_label, continue_label;
    Cases *cases;
    Lifetime *lifetime, *break_lifetime, *continue_lifetime, *switch_lifetime;
    Substitution *substitution;
} Lower;

static size_t frame_slot(Lower *l, Type *type, unsigned alignment)
{
    PUSH(l->context, l->function->slots, ((FrameSlot){type, alignment}));
    return l->function->slots.len;
}

static size_t slot(Lower *l, Type *type)
{
    return frame_slot(l, type, type->align > 16 ? 16 : type->align);
}

size_t layout_frame_slot(size_t *frame, FrameSlot slot)
{
    size_t size = slot.type->size < 8 ? 8 : slot.type->size;
    unsigned alignment = slot.alignment < 8 ? 8 : slot.alignment;
    size_t offset = align_to(*frame + size, alignment > 16 ? 16 : alignment);
    /* Leave room to round down the address from the 16-byte aligned frame pointer. */
    *frame = offset + (alignment > 16 ? alignment - 16 : 0);
    return offset;
}

static void put(Lower *l, Inst inst)
{
    PUSH(l->context, l->function->instructions, inst);
}

static size_t new_label(Lower *l)
{
    return ++l->next_label;
}

static void mark(Lower *l, size_t label)
{
    put(l, (Inst){.code = I_LABEL, .label = label});
}

static void jump(Lower *l, size_t label)
{
    put(l, (Inst){.code = I_JUMP, .label = label});
}

static size_t immediate_integer(Lower *l, Type *type, Integer128 n)
{
    size_t id = slot(l, type);
    put(l, (Inst){.code = I_IMMEDIATE, .dest = id, .immediate = n.lo,
                  .immediate_high = n.hi, .type = type});
    return id;
}

static size_t imm(Lower *l, Type *type, uint64_t n)
{
    return immediate_integer(l, type, (Integer128){n, 0});
}

static size_t scalar_cast(Lower *, size_t, Type *, Type *);
static size_t quad_operation(Lower *, int, size_t, size_t, Type *);

static bool x86_quad(Lower *l, Type *type)
{
    return l->context->target == &x86_64_linux && binary128(l->context->target, type);
}

static size_t operation(Lower *l, int op, size_t a, size_t b, Type *type)
{
    Type *operand = l->function->slots.data[a - 1].type;
    if (x86_quad(l, operand))
        return quad_operation(l, op, a, b, type);
    size_t id = slot(l, type);
    put(l, (Inst){.code = I_BINARY, .dest = id, .a = a, .b = b, .op = op,
                  .type = type, .source_type = l->function->slots.data[a - 1].type});
    return id;
}

static size_t truth(Lower *l, size_t id, Loc loc)
{
    Type *from = id ? l->function->slots.data[id - 1].type : NULL;
    if (!scalar(from)) {
        error(l->context, loc, "condition requires a scalar operand");
        return imm(l, type_int(l->context, 0, true), 0);
    }
    if (from->kind != TY_FLOAT)
        return id;
    Type *to = type_int(l->context, 0, true);
    return scalar_cast(l, id, from, to);
}

static void branch(Lower *l, size_t value, size_t label, bool nonzero, Loc loc)
{
    value = truth(l, value, loc);
    put(l, (Inst){.code = I_ZERO, .a = value, .label = label, .op = nonzero});
}

enum { CONDITION_UNKNOWN, CONDITION_FALSE, CONDITION_TRUE };

static bool constant_control_truth(Context *, Node *, bool *);

static bool fixed_control_value(Context *c, Node *n)
{
    if (n->kind == N_INT || n->kind == N_FLOAT)
        return true;
    if (n->kind == N_COND) {
        bool test;
        return constant_control_truth(c, n->left, &test) &&
               fixed_control_value(c, test ? n->right : n->third);
    }
    if (n->kind == N_BINARY && (n->op == AND || n->op == OR)) {
        bool test;
        return constant_control_truth(c, n->left, &test) &&
               (test == (n->op == OR) || fixed_control_value(c, n->right));
    }
    if (n->kind == N_UNARY && n->op == '-')
        return fixed_control_value(c, n->left);
    if (n->kind == N_CAST && n->type->kind == TY_PTR)
        return fixed_control_value(c, n->left);
    /* Runtime floating-point arithmetic can observe the current rounding mode. */
    if (n->type->kind != TY_INT && n->type->kind != TY_BOOL)
        return false;
    switch (n->kind) {
    case N_CAST: case N_UNARY:
        return fixed_control_value(c, n->left);
    case N_BINARY:
        return fixed_control_value(c, n->left) && fixed_control_value(c, n->right);
    default:
        return false;
    }
}

static bool constant_control_truth(Context *c, Node *n, bool *truth_value)
{
    return fixed_control_value(c, n) && constant_truth(c, n, truth_value);
}

static void branch_expression(Lower *l, Node *expr, size_t value, size_t label, bool nonzero, Loc loc)
{
    bool truth_value;
    branch(l, value, label, nonzero, loc);
    if (!l->context->syntax_only) {
        Instructions *instructions = &l->function->instructions;
        Inst *test = &instructions->data[instructions->len - 1];
        if (constant_control_truth(l->context, expr, &truth_value))
            test->immediate = truth_value ? CONDITION_TRUE : CONDITION_FALSE;
    }
}

typedef enum { FULL_VALUE, FULL_CONDITION } FullExpression;

static size_t value(Lower *, Node *);

static void statement(Lower *, Node *);
static void block_statement(Lower *, Node *);
static void init_object(Lower *, size_t, Type *, Node *, bool);

static size_t storage_address(Lower *l, Symbol *s)
{
    Type *t = pointer(l->context, s->type);
    size_t dest = slot(l, t);
    put(l, (Inst){.code = I_ADDRESS, .dest = dest, .symbol = s, .type = t});
    return dest;
}

static size_t address_symbol(Lower *l, Symbol *s)
{
    size_t address = storage_address(l, s);
    if (!s->type->variable_size)
        return address;
    Type *t = pointer(l->context, s->type);
    size_t dest = slot(l, t);
    put(l, (Inst){.code = I_LOAD, .dest = dest, .a = address, .type = t});
    return dest;
}

static size_t frame_slot_address(Lower *l, size_t object, Type *type)
{
    size_t address = slot(l, pointer(l->context, type));
    put(l, (Inst){.code = I_ADDRESS, .dest = address, .a = object});
    return address;
}

static size_t object_slot(Lower *l, Type *t)
{
    return frame_slot_address(l, frame_slot(l, t, t->align), t);
}

static size_t value_address(Lower *l, size_t value, Type *type)
{
    if (address_value(type))
        return value;
    return frame_slot_address(l, value, type);
}

static size_t offset(Lower *l, size_t id, size_t amount)
{
    if (!amount)
        return id;
    return operation(l, '+', id, imm(l, type_int(l->context, 4, true), amount),
                     l->function->slots.data[id - 1].type);
}

static size_t address(Lower *l, Node *n)
{
    switch (n->kind) {
    case N_SYMBOL: return address_symbol(l, n->symbol);
    case N_COMPOUND: {
        for (size_t i = 0; i < n->list.len; i++)
            value(l, n->list.data[i]);
        size_t at = address_symbol(l, n->symbol);
        if (n->symbol->local) {
            if (aggregate(n->type))
                put(l, (Inst){.code = I_MEMZERO, .a = at, .immediate = n->type->size});
            init_object(l, at, n->type, n->symbol->init, false);
        }
        return at;
    }
    case N_DEREF: return value(l, n->left);
    case N_MEMBER: {
        bool lvalue = expression_lvalue(n->left);
        size_t base = lvalue ? address(l, n->left) : value(l, n->left);
        if (!lvalue) {
            size_t temporary = object_slot(l, n->left->type);
            put(l, (Inst){.code = I_MEMCOPY, .a = temporary, .b = base,
                          .immediate = n->left->type->size});
            base = temporary;
        }
        return offset(l, base, n->integer);
    }
    default:
        error(l->context, n->loc, "cannot take the address of this expression");
        return imm(l, pointer(l->context, n->type), 0);
    }
}

static size_t plain_load(Lower *l, size_t at, Type *type)
{
    if ((type->qualifiers & S_VOLATILE) &&
        (type->kind == TY_COMPLEX || type->kind == TY_STRUCT || type->kind == TY_UNION)) {
        size_t copy = object_slot(l, type);
        if (type->kind == TY_COMPLEX) {
            Type *part = type->base;
            for (unsigned i = 0; i < 2; i++) {
                size_t source = offset(l, at, i * part->size);
                size_t target = offset(l, copy, i * part->size);
                size_t value = slot(l, part);
                put(l, (Inst){.code = I_LOAD, .dest = value, .a = source, .type = part});
                put(l, (Inst){.code = I_STORE, .a = target, .b = value, .type = part});
            }
        } else {
            put(l, (Inst){.code = I_MEMCOPY, .a = copy, .b = at, .immediate = type->size});
        }
        return copy;
    }
    if (address_value(type) || type->kind == TY_FUNC)
        return at;
    if (type->kind == TY_VOID)
        return 0;
    size_t dest = slot(l, type);
    put(l, (Inst){.code = I_LOAD, .dest = dest, .a = at, .type = type});
    return dest;
}

static size_t runtime_call(Lower *l, const char *name, Type *result,
                           const size_t *args, size_t count)
{
    Symbol *target = alloc(l->context, sizeof *target);
    target->assembly = name;
    Inst call = {.code = I_CALL, .type = result, .symbol = target};
    for (size_t i = 0; i < count; i++) {
        PUSH(l->context, call.args, args[i]);
        PUSH(l->context, call.arg_types, l->function->slots.data[args[i] - 1].type);
    }
    if (result->kind != TY_VOID)
        call.dest = slot(l, result);
    put(l, call);
    return call.dest;
}

static size_t quad_operation(Lower *l, int op, size_t a, size_t b, Type *type)
{
    const char *helper;
    switch (op) {
    case '+': helper = "__addtf3"; break;
    case '-': helper = "__subtf3"; break;
    case '*': helper = "__multf3"; break;
    case '/': helper = "__divtf3"; break;
    case '<': case LE: helper = "__letf2"; break;
    case '>': case GE: helper = "__getf2"; break;
    default: helper = "__eqtf2"; break;
    }
    size_t args[] = {a, b};
    if (type->kind == TY_FLOAT)
        return runtime_call(l, helper, type, args, 2);
    Type *integer = type_int(l->context, 3, false);
    size_t cmp = runtime_call(l, helper, integer, args, 2);
    return operation(l, op, cmp, imm(l, integer, 0), type);
}

static size_t atomic_size(Lower *l, Type *type)
{
    return imm(l, type_int(l->context, 4, true), type->size);
}

static void atomic_access(Lower *l, Type *type, size_t at, size_t input, size_t output,
                          unsigned operation)
{
    Type *void_type = alloc(l->context, sizeof *void_type);
    *void_type = (Type){.kind = TY_VOID, .align = 1, .complete = true};
    Type *ptr = pointer(l->context, void_type);
    Type *integer = type_int(l->context, 3, true);
    size_t args[] = {atomic_size(l, type), at, input ? input : imm(l, ptr, 0),
                     output ? output : imm(l, ptr, 0), imm(l, integer, operation)};
    runtime_call(l, "__mcc_atomic_access", void_type, args, sizeof args / sizeof *args);
}

static size_t atomic_compare(Lower *l, Type *type, size_t at, size_t expected, size_t desired)
{
    size_t args[] = {atomic_size(l, type), at, expected, desired};
    return runtime_call(l, "__mcc_atomic_compare", type_int(l->context, 0, true),
                        args, sizeof args / sizeof *args);
}

static size_t load(Lower *l, size_t at, Type *type)
{
    if (type->qualifiers & S_ATOMIC) {
        type = unqualified_type(l->context, type);
        size_t object = object_slot(l, type);
        atomic_access(l, type, at, 0, object, AT_LOAD);
        at = object;
    }
    return plain_load(l, at, type);
}

static size_t dynamic_size(Lower *l, Type *type)
{
    Symbol *size = type->runtime_size;
    return plain_load(l, address_symbol(l, size), size->type);
}

static size_t allocate_variable_temporary(Lower *l, Type *type, unsigned alignment)
{
    size_t size = dynamic_size(l, type);
    size_t result = slot(l, pointer(l->context, type));
    put(l, (Inst){.code = I_STACK_ALLOC, .dest = result, .a = size, .immediate = alignment});
    return result;
}

static void zero_variable_object(Lower *l, size_t address, Type *type)
{
    size_t zero = imm(l, type_int(l->context, 3, false), 0);
    size_t args[] = {address, zero, dynamic_size(l, type)};
    runtime_call(l, "memset", pointer(l->context, type), args, 3);
}

static void store(Lower *l, size_t at, size_t v, Type *type)
{
    if (type->qualifiers & S_ATOMIC) {
        Type *value_type = unqualified_type(l->context, type);
        atomic_access(l, value_type, at, value_address(l, v, value_type), 0, AT_STORE);
    } else if (type->variable_size) {
        size_t args[] = {at, v, dynamic_size(l, type)};
        runtime_call(l, "memmove", pointer(l->context, type), args, 3);
    } else {
        put(l, (Inst){.code = I_STORE, .a = at, .b = v, .type = type});
    }
}

static size_t quad_cast(Lower *l, size_t in, Type *from, Type *to)
{
    if (x86_quad(l, from)) {
        if (x86_quad(l, to))
            return in;
        if (to->kind == TY_FLOAT) {
            const char *helper = to->size == 4 ? "__trunctfsf2" :
                                 to->size == 8 ? "__trunctfdf2" : "__trunctfxf2";
            return runtime_call(l, helper, to, &in, 1);
        }
        if (to->kind == TY_BOOL) {
            size_t zero = slot(l, from);
            put(l, (Inst){.code = I_REAL, .dest = zero, .type = from});
            return operation(l, NE, in, zero, to);
        }
        Type *wide = type_int(l->context, 4, to->uns);
        size_t integer = runtime_call(l, to->uns ? "__fixunstfdi" : "__fixtfdi", wide, &in, 1);
        return same_type(wide, to) ? integer : scalar_cast(l, integer, wide, to);
    }
    if (from->kind == TY_FLOAT) {
        const char *helper = from->size == 4 ? "__extendsftf2" :
                             from->size == 8 ? "__extenddftf2" : "__extendxftf2";
        return runtime_call(l, helper, to, &in, 1);
    }
    Type *wide = type_int(l->context, 4, from->uns);
    if (!same_type(from, wide))
        in = scalar_cast(l, in, from, wide);
    return runtime_call(l, from->uns ? "__floatunditf" : "__floatditf", to, &in, 1);
}

static size_t scalar_cast(Lower *l, size_t in, Type *from, Type *to)
{
    if (from->kind == TY_FLOAT && to->kind == TY_FLOAT &&
        floating_format(l->context->target, from) == floating_format(l->context->target, to))
        return in;
    if (x86_quad(l, from) || x86_quad(l, to))
        return quad_cast(l, in, from, to);
    size_t dest = slot(l, to);
    put(l, (Inst){.code = I_CAST, .dest = dest, .a = in, .type = to, .source_type = from});
    return dest;
}

static size_t scalar_zero(Lower *l, Type *t)
{
    if (t->kind != TY_FLOAT)
        return imm(l, t, 0);
    size_t dest = slot(l, t);
    put(l, (Inst){.code = I_REAL, .dest = dest, .type = t});
    return dest;
}

typedef struct { size_t real, imaginary; } ComplexParts;

static ComplexParts split_complex(Lower *l, size_t at, Type *t)
{
    Type *base = t->base;
    ComplexParts value = {.real = load(l, at, base)};
    value.imaginary = load(l, offset(l, at, base->size), base);
    return value;
}

static size_t make_complex(Lower *l, Type *t, ComplexParts parts)
{
    size_t dest = object_slot(l, t);
    store(l, dest, parts.real, t->base);
    store(l, offset(l, dest, t->base->size), parts.imaginary, t->base);
    return dest;
}

static size_t complex_truth(Lower *l, size_t in, Type *t)
{
    ComplexParts parts = split_complex(l, in, t);
    Type *boolean = type_int(l->context, 0, true);
    size_t first = truth(l, parts.real, (Loc){0});
    size_t second = truth(l, parts.imaginary, (Loc){0});
    return operation(l, '|', first, second, boolean);
}

static size_t condition_value(Lower *l, Node *n)
{
    size_t in = value(l, n);
    return n->type->kind == TY_COMPLEX ? complex_truth(l, in, n->type) : in;
}

static size_t negate_scalar(Lower *l, size_t id, Type *base)
{
    if (x86_quad(l, base))
        return runtime_call(l, "__negtf2", base, &id, 1);
    size_t dest = slot(l, base);
    put(l, (Inst){.code = I_UNARY, .dest = dest, .a = id, .op = '-',
                  .type = base, .source_type = base});
    return dest;
}

static ComplexParts complex_operand(Lower *l, Node *n)
{
    size_t in = value(l, n);
    return n->type->kind == TY_COMPLEX ? split_complex(l, in, n->type) : (ComplexParts){in, 0};
}

static size_t complex_binary(Lower *l, Node *n)
{
    Type *t = n->operand_type, *base = t->base;
    bool right_complex = n->right->type->kind == TY_COMPLEX;
    if (right_complex &&
        (n->op == '/' || (n->op == '*' && n->left->type->kind == TY_COMPLEX))) {
        size_t a = value(l, n->left);
        if (n->left->type->kind != TY_COMPLEX)
            a = make_complex(l, t, (ComplexParts){a, scalar_zero(l, base)});
        size_t b = value(l, n->right);
        size_t dest = object_slot(l, t);
        Type *void_type = alloc(l->context, sizeof *void_type);
        *void_type = (Type){.kind = TY_VOID, .align = 1, .complete = true};
        size_t divide = imm(l, type_int(l->context, 0, true), n->op == '/');
        if (binary128(l->context->target, base)) {
            size_t args[] = {dest, a, b, divide, imm(l, type_int(l->context, 0, true), 0)};
            runtime_call(l, "__mcc_quad_complex_binary", void_type, args, 5);
        } else {
            size_t args[] = {dest, a, b, imm(l, type_int(l->context, 3, true), base->size), divide};
            runtime_call(l, "__mcc_complex_binary", void_type, args, 5);
        }
        return dest;
    }
    ComplexParts a = complex_operand(l, n->left);
    ComplexParts b = complex_operand(l, n->right);
    if (n->op == EQ || n->op == NE) {
        size_t real = operation(l, n->op, a.real, b.real, n->type);
        size_t ai = a.imaginary ? a.imaginary : scalar_zero(l, base);
        size_t bi = b.imaginary ? b.imaginary : scalar_zero(l, base);
        size_t imag = operation(l, n->op, ai, bi, n->type);
        return operation(l, n->op == EQ ? '&' : '|', real, imag, n->type);
    }
    ComplexParts result = {0};
    result.real = operation(l, n->op, a.real, b.real, base);
    if (n->op == '*' || n->op == '/') {
        result.imaginary = a.imaginary ? operation(l, n->op, a.imaginary, b.real, base) :
                                        operation(l, '*', a.real, b.imaginary, base);
    } else if (a.imaginary && b.imaginary) {
        result.imaginary = operation(l, n->op, a.imaginary, b.imaginary, base);
    } else if (a.imaginary) {
        result.imaginary = a.imaginary;
    } else {
        result.imaginary = n->op == '-' ? negate_scalar(l, b.imaginary, base) : b.imaginary;
    }
    return make_complex(l, t, result);
}

static size_t atomic_update(Lower *l, Node *n, size_t at)
{
    Type *type = n->type;
    size_t operand = value(l, n->third);
    size_t expected = object_slot(l, type);
    bool floating = type->kind == TY_FLOAT || type->kind == TY_COMPLEX ||
                    n->third->type->kind == TY_FLOAT || n->third->type->kind == TY_COMPLEX;
    Type *nothing = NULL;
    size_t environment = 0;
    if (floating) {
        Type *storage = alloc(l->context, sizeof *storage);
        *storage = (Type){.kind = TY_ARRAY, .size = 32, .align = 8, .complete = true,
                          .base = type_int(l->context, 0, true), .length = 32};
        environment = object_slot(l, storage);
        nothing = alloc(l->context, sizeof *nothing);
        *nothing = (Type){.kind = TY_VOID, .align = 1, .complete = true};
    }
    atomic_access(l, type, at, 0, expected, AT_LOAD);
    size_t retry = new_label(l);
    mark(l, retry);
    size_t before = plain_load(l, expected, type);
    if (floating)
        runtime_call(l, "__mcc_fenv_hold", nothing, &environment, 1);
    Substitution rhs = {l->substitution, n->third, operand};
    Substitution lhs = {&rhs, n->left, before};
    l->substitution = &lhs;
    size_t desired = value(l, n->right);
    l->substitution = rhs.previous;
    size_t success = atomic_compare(l, type, at, expected, value_address(l, desired, type));
    if (floating) {
        size_t args[] = {environment, success};
        runtime_call(l, "__mcc_fenv_finish", nothing, args, 2);
    }
    branch(l, success, retry, false, n->loc);
    return n->postfix ? before : desired;
}

static size_t atomic_value(Lower *l, Node *n)
{
    Context *c = l->context;
    unsigned op = (unsigned)n->op;
    size_t args[6];
    for (size_t i = 0; i < n->list.len; i++)
        args[i] = value(l, n->list.data[i]);
    if (op == AT_THREAD_FENCE || op == AT_SIGNAL_FENCE) {
        uint64_t order = 0;
        if (op == AT_THREAD_FENCE &&
            (!constant_int(c, n->list.data[0], &order) || order))
            runtime_call(l, "__mcc_atomic_fence", n->type, NULL, 0);
        return 0;
    }
    Type *type = n->operand_type;
    size_t at = args[0];
    if (op == AT_LOCK_FREE) {
        size_t query[] = {atomic_size(l, type), at};
        return runtime_call(l, "__mcc_atomic_lock_free", n->type, query, 2);
    }
    if (op == AT_COMPARE)
        return atomic_compare(l, type, at, args[1], value_address(l, args[2], type));
    if (op >= AT_ADD && op <= AT_XOR) {
        Type *wide = type_int(c, 4, true), *small = type_int(c, 3, true);
        size_t rmw[] = {at, args[1], imm(l, small, type->size), imm(l, small, op)};
        size_t result = runtime_call(l, "__mcc_atomic_rmw", wide, rmw, sizeof rmw / sizeof *rmw);
        return plain_load(l, value_address(l, result, wide), type);
    }
    size_t input = op == AT_LOAD ? 0 : value_address(l, args[1], type);
    size_t output = op == AT_STORE ? 0 : object_slot(l, type);
    atomic_access(l, type, at, input, output, op);
    return output ? plain_load(l, output, type) : 0;
}

static void return_value(Lower *l, size_t result, Loc loc)
{
    Type *type = l->function->function->type->base;
    size_t size = result && type->variable_size ? dynamic_size(l, type) : 0;
    put(l, (Inst){.code = I_RETURN, .a = result, .b = size, .loc = loc});
}

static size_t bit_load(Lower *l, size_t at, Type *type, unsigned bit, unsigned width)
{
    size_t dest = slot(l, type);
    put(l, (Inst){.code = I_BITLOAD, .a = at, .dest = dest, .type = type, .bit = bit, .width = width});
    return dest;
}

static void bit_store(Lower *l, size_t at, size_t val, Type *type, unsigned bit, unsigned width)
{
    put(l, (Inst){.code = I_BITSTORE, .a = at, .b = val, .type = type, .bit = bit, .width = width});
}

static size_t read_lvalue(Lower *l, Node *n, size_t at)
{
    return n->width ? bit_load(l, at, n->type, n->bit, n->width) : load(l, at, n->type);
}

static void write_lvalue(Lower *l, Node *n, size_t at, size_t val)
{
    if (n->width)
        bit_store(l, at, val, n->type, n->bit, n->width);
    else
        store(l, at, val, n->type);
}

static void copy_value(Lower *l, size_t dest, size_t src)
{
    if (dest)
        put(l, (Inst){.code = I_COPY, .dest = dest, .a = src,
                      .type = l->function->slots.data[dest - 1].type});
}

static void begin_stack_scope(Lower *l, Lifetime *scope)
{
    put(l, (Inst){.code = I_STACK_SAVE, .dest = scope->stack});
}

static Lifetime *push_lifetime(Lower *l, size_t stack)
{
    Lifetime *scope = alloc(l->context, sizeof *scope);
    size_t depth = l->lifetime ? l->lifetime->depth + 1 : 1;
    *scope = (Lifetime){.previous = l->lifetime, .stack = stack, .depth = depth};
    l->lifetime = scope;
    return scope;
}

static bool move_lifetimes(Lower *l, Lifetime *source, Lifetime *target, Loc loc)
{
    Lifetime *from = source, *to = target;
    while (from != to) {
        if (from && (!to || from->depth >= to->depth))
            from = from->previous;
        else
            to = to->previous;
    }
    for (Lifetime *p = target; p != to; p = p->previous) {
        if (p->variable_type) {
            error(l->context, loc, "jump enters the scope of a variably modified declaration");
            return false;
        }
    }
    size_t saved = 0;
    for (Lifetime *p = source; p != from; p = p->previous)
        if (p->stack)
            saved = p->stack;
    if (saved)
        put(l, (Inst){.code = I_STACK_RESTORE, .a = saved});
    for (Lifetime *p = target; p != to; p = p->previous)
        if (p->stack)
            begin_stack_scope(l, p);
    return true;
}

static void restore(Lower *l, Lifetime *prior, Loc loc)
{
    move_lifetimes(l, l->lifetime, prior, loc);
    l->lifetime = prior;
}

static Lifetime *begin_full_expression(Lower *l)
{
    Lifetime *prior = l->lifetime;
    if (l->function->function->has_variable_temporary) {
        size_t saved = slot(l, type_int(l->context, 4, true));
        begin_stack_scope(l, push_lifetime(l, saved));
    }
    return prior;
}

static size_t scalar_full_expression(Lower *l, Node *expr, FullExpression context)
{
    if (!expr)
        return 0;
    Lifetime *prior = begin_full_expression(l);
    size_t result = context == FULL_CONDITION ? condition_value(l, expr) :
        value(l, expr);
    restore(l, prior, expr->loc);
    return result;
}

static void branch_full_expression(Lower *l, Node *expr, size_t label, bool nonzero, Loc loc)
{
    expr = decay(l->context, expr);
    if (!scalar(expr->type)) {
        error(l->context, loc, "condition must have scalar type");
        return;
    }
    size_t result = scalar_full_expression(l, expr, FULL_CONDITION);
    branch_expression(l, expr, result, label, nonzero, loc);
}

static size_t flow_value(Lower *l, Node *n)
{
    size_t other = new_label(l), done = new_label(l);
    Type *type = n->type;
    if (address_value(type))
        type = pointer(l->context, type);
    size_t dest = type->kind == TY_VOID ? 0 : slot(l, type);
    Node *test_node = n->left;
    size_t test = value(l, test_node);
    size_t condition = test_node->type->kind == TY_COMPLEX ? complex_truth(l, test, test_node->type) : test;
    if (n->kind == N_COND) {
        branch_expression(l, test_node, condition, other, false, n->loc);
        copy_value(l, dest, value(l, n->right));
        jump(l, done);
        mark(l, other);
        copy_value(l, dest, value(l, n->third));
    } else {
        bool is_or = n->op == OR;
        branch_expression(l, test_node, condition, other, is_or, n->loc);
        size_t right = condition_value(l, n->right);
        right = truth(l, right, n->loc);
        size_t zero = imm(l, l->function->slots.data[right - 1].type, 0);
        copy_value(l, dest, operation(l, NE, right, zero, type));
        jump(l, done);
        mark(l, other);
        copy_value(l, dest, imm(l, type, is_or));
    }
    mark(l, done);
    return dest;
}

static size_t value(Lower *l, Node *n)
{
    if (!n)
        return 0;
    for (Substitution *sub = l->substitution; sub; sub = sub->previous)
        if (n == sub->node)
            return sub->value;
    Type *t = n->type;
    switch (n->kind) {
    case N_INT: return immediate_integer(l, t, (Integer128){n->integer, 0});
    case N_FLOAT: {
        if (n->flags & FLOAT_BITS_LITERAL)
            return immediate_integer(l, t, (Integer128){n->integer, n->integer_high});
        size_t dest = slot(l, t);
        Integer128 bits = {0};
        if (binary128(l->context->target, t) && !quad_constant(l->context, n, &bits))
            error(l->context, n->loc, "invalid binary128 constant");
        put(l, (Inst){.code = I_REAL, .dest = dest, .real = n->real, .type = t,
                      .immediate = bits.lo, .immediate_high = bits.hi});
        return dest;
    }
    case N_COMPLEX: {
        ComplexParts parts = {.real = value(l, n->left)};
        parts.imaginary = value(l, n->right);
        return make_complex(l, t, parts);
    }
    case N_MEMBER: case N_SYMBOL: case N_DEREF: case N_COMPOUND:
        return read_lvalue(l, n, address(l, n));
    case N_ADDR: return address(l, n->left);
    case N_COND: return flow_value(l, n);
    case N_SEQUENCE:
        value(l, n->left);
        return value(l, n->right);
    case N_ATOMIC: return atomic_value(l, n);
    case N_VA_END:
        address(l, n->left);
        return 0;
    case N_VA_START: {
        size_t at = address(l, n->left);
        put(l, (Inst){.code = I_VA_START, .a = at, .loc = n->loc});
        return 0;
    }
    case N_VA_ARG: {
        size_t at = address(l, n->left);
        if (t->variable_size)
            t = pointer(l->context, t);
        size_t destination = address_value(t) ? object_slot(l, t) : slot(l, t);
        put(l, (Inst){.code = I_VA_ARG, .a = at, .dest = destination, .type = t, .loc = n->loc});
        return destination;
    }
    case N_CAST: {
        size_t in = value(l, n->left);
        Type *from = n->left->type;
        if (aggregate(t))
            return in;
        if (t->kind == TY_VOID)
            return 0;
        if (from->kind == TY_COMPLEX) {
            if (t->kind == TY_BOOL)
                return complex_truth(l, in, from);
            ComplexParts parts = split_complex(l, in, from);
            if (t->kind != TY_COMPLEX)
                return scalar_cast(l, parts.real, from->base, t);
            parts.real = scalar_cast(l, parts.real, from->base, t->base);
            parts.imaginary = scalar_cast(l, parts.imaginary, from->base, t->base);
            return make_complex(l, t, parts);
        }
        if (t->kind == TY_COMPLEX) {
            ComplexParts parts = {.real = scalar_cast(l, in, from, t->base)};
            parts.imaginary = scalar_zero(l, t->base);
            return make_complex(l, t, parts);
        }
        return scalar_cast(l, in, from, t);
    }
    case N_UNARY: {
        size_t in = value(l, n->left);
        Type *from = n->left->type;
        if (from->kind == TY_COMPLEX) {
            if (n->op == '!') {
                size_t nonzero = complex_truth(l, in, from);
                Type *boolean = type_int(l->context, 0, true);
                return operation(l, EQ, nonzero, imm(l, boolean, 0), t);
            }
            ComplexParts parts = split_complex(l, in, from);
            parts.real = negate_scalar(l, parts.real, from->base);
            parts.imaginary = negate_scalar(l, parts.imaginary, from->base);
            return make_complex(l, t, parts);
        }
        if (x86_quad(l, from)) {
            if (n->op == '-')
                return negate_scalar(l, in, from);
            Type *boolean = type_int(l->context, 0, true);
            return operation(l, EQ, truth(l, in, n->loc), imm(l, boolean, 0), t);
        }
        size_t dest = slot(l, t);
        put(l, (Inst){.code = I_UNARY, .dest = dest, .a = in, .op = n->op,
                      .type = t, .source_type = n->left->type});
        return dest;
    }
    case N_BINARY: {
        if (n->op == AND || n->op == OR)
            return flow_value(l, n);
        if (n->operand_type && n->operand_type->kind == TY_COMPLEX)
            return complex_binary(l, n);
        size_t a = value(l, n->left);
        size_t b = value(l, n->right);
        size_t result = operation(l, n->op, a, b, t);
        return result;
    }
    case N_ASSIGN: case N_UPDATE: {
        Node *lhs = n->left;
        size_t at = address(l, lhs);
        bool atomic = (lhs->type->qualifiers & S_ATOMIC) != 0;
        if (atomic && n->kind == N_UPDATE)
            return atomic_update(l, n, at);
        size_t before = 0;
        Substitution substitute = {.previous = l->substitution, .node = lhs};
        if (n->kind == N_UPDATE) {
            before = read_lvalue(l, lhs, at);
            if (t->kind == TY_COMPLEX) {
                size_t snapshot = object_slot(l, t);
                put(l, (Inst){.code = I_MEMCOPY, .a = snapshot, .b = before, .immediate = t->size});
                before = snapshot;
            }
            substitute.value = before;
            l->substitution = &substitute;
        }
        size_t val = value(l, n->right);
        l->substitution = substitute.previous;
        write_lvalue(l, lhs, at, val);
        if (!n->postfix && lhs->width)
            val = read_lvalue(l, lhs, at);
        return n->postfix ? before : address_value(t) && !atomic ? at : val;
    }
    case N_CALL: {
        Inst call = {.code = I_CALL, .type = t, .source_type = n->left->type->base, .loc = n->loc};
        Node *callee = n->left;
        if (callee->kind == N_ADDR && callee->left->kind == N_SYMBOL && callee->left->type->kind == TY_FUNC) {
            call.symbol = callee->left->symbol;
        } else {
            call.a = value(l, callee);
        }
        for (size_t i = 0; i < n->list.len; i++) {
            Node *arg = n->list.data[i];
            size_t id = value(l, arg);
            Type *type = arg->type;
            if (type->variable_size) {
                size_t copy = allocate_variable_temporary(l, type, type->align);
                store(l, copy, id, type);
                id = copy;
                type = pointer(l->context, type);
            } else if (address_value(type)) {
                size_t object = object_slot(l, type);
                put(l, (Inst){.code = I_MEMCOPY, .a = object, .b = id, .immediate = type->size});
                id = object;
            }
            PUSH(l->context, call.args, id);
            PUSH(l->context, call.arg_types, type);
        }
        if (t->variable_size)
            call.dest = allocate_variable_temporary(l, t, t->align);
        else if (t->kind != TY_VOID)
            call.dest = address_value(t) ? object_slot(l, t) : slot(l, t);
        put(l, call);
        if (function_noreturn(call.symbol))
            put(l, (Inst){.code = I_TRAP});
        return call.dest;
    }
    default:
        error(l->context, n->loc, "cannot lower this expression");
        return imm(l, type_int(l->context, 3, false), 0);
    }
}

static void init_object(Lower *l, size_t at, Type *t, Node *init, bool has_value)
{
    if (init->kind == N_INIT) {
        if ((init->flags & INIT_EXPLICIT) && has_value) {
            put(l, (Inst){.code = I_MEMZERO, .a = at, .immediate = t->size});
            has_value = false;
        }
        if (init->left) {
            init_object(l, at, t, init->left, false);
            has_value = true;
        }
        for (size_t i = 0; i < init->list.len; i++) {
            Node *item = init->list.data[i];
            size_t index = item->integer;
            Member m = indexed_elements(t) ? (Member){.type=t->base, .offset=index * t->base->size}
                                          : t->members.data[index];
            size_t place = offset(l, at, m.offset);
            if (m.bit_field)
                bit_store(l, place, value(l, item->left), m.type, m.bit, m.width);
            else
                init_object(l, place, m.type, item->left, has_value);
        }
    } else if (t->kind == TY_ARRAY && init->kind == N_SYMBOL && init->symbol->bytes) {
        size_t from = value(l, init);
        size_t length = init->symbol->byte_count;
        if (length > t->size)
            length = t->size;
        if (has_value && length < t->size)
            put(l, (Inst){.code = I_MEMZERO, .a = at, .immediate = t->size});
        put(l, (Inst){.code = I_MEMCOPY, .a = at, .b = from, .immediate = length});
    } else {
        store(l, at, value(l, init), t);
    }
}

static Label *named_label(Lower *l, Node *n)
{
    for (size_t i = 0; i < l->labels.len; i++)
        if (l->labels.data[i].symbol == n->symbol)
            return &l->labels.data[i];
    Label label = {.symbol = n->symbol, .number = new_label(l)};
    PUSH(l->context, l->labels, label);
    return &l->labels.data[l->labels.len - 1];
}

static void goto_label(Lower *l, Node *n)
{
    size_t target = named_label(l, n)->number;
    Goto source = {l->function->instructions.len, target, l->lifetime, n->loc};
    PUSH(l->context, l->gotos, source);
    put(l, (Inst){.code = I_JUMP, .label = target, .op = 1});
}

static void gather_cases(Lower *l, Cases *cases, Node *n, Type *t)
{
    if (!n || n->kind == N_SWITCH)
        return;
    if (n->kind == N_CASE || n->kind == N_DEFAULT) {
        Case item = {.node = n, .label = new_label(l), .otherwise = n->kind == N_DEFAULT};
        if (!item.otherwise) {
            uint64_t unconverted;
            if (!integer_constant_operands(l->context, n->left) ||
                !constant_int(l->context, n->left, &unconverted)) {
                error(l->context, n->loc, "case value must be an integer constant");
            } else {
                Node *low = convert(l->context, n->left, t, n->loc);
                if (!constant_int(l->context, low, &item.value))
                    error(l->context, n->loc, "case value must be an integer constant");
            }
        }
        for (size_t i = 0; i < cases->len; i++) {
            Case prior = cases->data[i];
            if (prior.otherwise == item.otherwise &&
                (item.otherwise || item.value == prior.value))
                error(l->context, n->loc, "duplicate switch case");
        }
        PUSH(l->context, *cases, item);
        gather_cases(l, cases, n->right, t);
        return;
    }
    switch (n->kind) {
    case N_BLOCK:
        for (size_t i = 0; i < n->list.len; i++)
            gather_cases(l, cases, n->list.data[i], t);
        break;
    case N_IF: gather_cases(l, cases, n->third, t); /* fall through */
    case N_LOOP: case N_DO: gather_cases(l, cases, n->right, t); break;
    case N_LABEL: gather_cases(l, cases, n->left, t); break;
    default: break;
    }
}

static void switch_statement(Lower *l, Node *n)
{
    Context *c = l->context;
    Type *t = n->left->type;
    if (t->kind != TY_INT && t->kind != TY_BOOL) {
        error(c, n->loc, "switch requires integer type");
        return;
    }
    Node *expression = integer_promote(c, n->left);
    t = expression->type;
    size_t control = scalar_full_expression(l, expression, FULL_VALUE);
    size_t done = new_label(l), fallback = done;
    Type *i = type_int(c, 3, false);
    Cases cases = {0};
    gather_cases(l, &cases, n->right, t);
    uint64_t selected_value;
    bool constant = !c->syntax_only && fixed_control_value(c, expression) &&
                    constant_int(c, expression, &selected_value);
    size_t selected = 0;
    for (size_t j = 0; j < cases.len; j++) {
        Case item = cases.data[j];
        if (item.otherwise) {
            fallback = item.label;
        } else if (constant) {
            if (item.value == selected_value)
                selected = item.label;
        } else {
            size_t match = operation(l, EQ, control, imm(l, t, item.value), i);
            branch(l, match, item.label, true, n->loc);
        }
    }
    jump(l, selected ? selected : fallback);
    Cases *prior_cases = l->cases;
    size_t prior_break = l->break_label;
    Lifetime *prior_break_lifetime = l->break_lifetime, *prior_switch = l->switch_lifetime;
    l->cases = &cases;
    l->break_label = done;
    l->break_lifetime = l->switch_lifetime = l->lifetime;
    statement(l, n->right);
    mark(l, done);
    l->cases = prior_cases;
    l->break_label = prior_break;
    l->break_lifetime = prior_break_lifetime;
    l->switch_lifetime = prior_switch;
}

static void loop(Lower *l, Node *n)
{
    size_t start = new_label(l), step = new_label(l), done = new_label(l);
    size_t prior_break = l->break_label, prior_continue = l->continue_label;
    Lifetime *prior = l->lifetime, *prior_break_lifetime = l->break_lifetime;
    Lifetime *prior_continue_lifetime = l->continue_lifetime;
    l->break_label = done;
    l->continue_label = step;
    if (n->fourth)
        statement(l, n->fourth);
    l->break_lifetime = l->continue_lifetime = l->lifetime;
    mark(l, start);
    if (n->kind == N_LOOP && n->left) {
        branch_full_expression(l, n->left, done, false, n->loc);
    }
    statement(l, n->right);
    mark(l, step);
    if (n->kind == N_DO) {
        branch_full_expression(l, n->left, start, true, n->loc);
    } else {
        scalar_full_expression(l, n->third, FULL_VALUE);
        jump(l, start);
    }
    mark(l, done);
    restore(l, prior, n->loc);
    l->break_label = prior_break;
    l->continue_label = prior_continue;
    l->break_lifetime = prior_break_lifetime;
    l->continue_lifetime = prior_continue_lifetime;
}

static void allocate_variable_object(Lower *l, Symbol *s)
{
    Type *pointer_type = pointer(l->context, s->type);
    size_t stack_slot = slot(l, pointer_type);
    put(l, (Inst){.code = I_STACK_SAVE, .dest = stack_slot});
    size_t object = allocate_variable_temporary(l, s->type, symbol_alignment(s));
    store(l, storage_address(l, s), object, pointer_type);
    if (s->init)
        zero_variable_object(l, object, s->type);
    push_lifetime(l, stack_slot)->variable_type = true;
}

static void block_statement(Lower *l, Node *block)
{
    Lifetime *prior = l->lifetime;
    for (size_t i = 0; i < block->list.len; i++)
        statement(l, block->list.data[i]);
    restore(l, prior, block->loc);
}

static void statement(Lower *l, Node *n)
{
    if (!n)
        return;
    switch (n->kind) {
    case N_BLOCK: block_statement(l, n); break;
    case N_SEQUENCE:
        for (size_t i = 0; i < n->list.len; i++)
            statement(l, n->list.data[i]);
        break;
    case N_DECL: {
        Symbol *s = n->symbol;
        for (size_t i = 0; i < n->list.len; i++)
            scalar_full_expression(l, n->list.data[i], FULL_VALUE);
        if ((n->flags & DECL_VARIABLY_MODIFIED) && !(s->local && s->type->variable_size)) {
            push_lifetime(l, 0)->variable_type = true;
        }
        if (!s->local)
            break;
        if (s->type->variable_size) {
            allocate_variable_object(l, s);
        } else {
            if (s->init) {
                Lifetime *prior = begin_full_expression(l);
                size_t place = address_symbol(l, s);
                if (aggregate(s->type))
                    put(l, (Inst){.code = I_MEMZERO, .a = place, .immediate = s->type->size});
                init_object(l, place, s->type, s->init, false);
                restore(l, prior, s->loc);
            }
        }
        break;
    }
    case N_EXPR:
        scalar_full_expression(l, n->left, FULL_VALUE);
        break;
    case N_RETURN: {
        Lifetime *prior = begin_full_expression(l);
        size_t result = value(l, n->left);
        return_value(l, result, n->loc);
        l->lifetime = prior;
        break;
    }
    case N_IF: {
        size_t otherwise = new_label(l), done = new_label(l);
        branch_full_expression(l, n->left, otherwise, false, n->loc);
        statement(l, n->right);
        if (n->third)
            jump(l, done);
        mark(l, otherwise);
        if (n->third) {
            statement(l, n->third);
            mark(l, done);
        }
        break;
    }
    case N_LOOP: case N_DO: loop(l, n); break;
    case N_SWITCH:
        switch_statement(l, n);
        break;
    case N_CASE: case N_DEFAULT:
        if (!l->cases) {
            error(l->context, n->loc, "case/default outside of switch");
            break;
        }
        for (size_t i = 0; i < l->cases->len; i++) {
            if (l->cases->data[i].node != n)
                continue;
            size_t entry = l->cases->data[i].label;
            if (l->lifetime == l->switch_lifetime) {
                mark(l, entry);
            } else {
                size_t body = new_label(l);
                jump(l, body);
                mark(l, entry);
                move_lifetimes(l, l->switch_lifetime, l->lifetime, n->loc);
                mark(l, body);
            }
            break;
        }
        statement(l, n->right);
        break;
    case N_BREAK: case N_CONTINUE: {
        size_t dest = n->kind == N_BREAK ? l->break_label : l->continue_label;
        if (dest) {
            Lifetime *target = n->kind == N_BREAK ? l->break_lifetime : l->continue_lifetime;
            move_lifetimes(l, l->lifetime, target, n->loc);
            jump(l, dest);
        } else {
            error(l->context, n->loc, "%s outside of a valid context",
                  n->kind == N_BREAK ? "break" : "continue");
        }
        break;
    }
    case N_GOTO: goto_label(l, n); break;
    case N_LABEL: {
        Label *label = named_label(l, n);
        label->lifetime = l->lifetime;
        put(l, (Inst){.code = I_LABEL, .label = label->number, .symbol = n->symbol});
        statement(l, n->left);
        break;
    }
    default: error(l->context, n->loc, "cannot lower this statement"); break;
    }
}

static void check_function_flow(Lower *l, bool noreturn)
{
    if (!noreturn)
        return;
    Instructions instructions = l->function->instructions;
    for (size_t i = 0; i < instructions.len; i++)
        if (instructions.data[i].code == I_RETURN)
            instructions.data[i].code = I_TRAP;
}

static bool same_representation(Type *a, Type *b)
{
    if (a == b)
        return true;
    if (!a || !b || a->kind != b->kind)
        return false;
    if (a->kind == TY_PTR)
        return a->size == b->size;
    if (a->kind == TY_INT || a->kind == TY_BOOL || a->kind == TY_FLOAT || a->kind == TY_COMPLEX)
        return a->size == b->size && a->uns == b->uns;
    return false;
}

static size_t resolve_slot(size_t *alias, size_t id)
{
    while (id && alias[id]) {
        size_t next = alias[id];
        if (alias[next])
            alias[id] = alias[next];
        id = next;
    }
    return id;
}

static bool integer_slot_type(const Type *t)
{
    return t && (t->kind == TY_INT || t->kind == TY_BOOL) && t->size && t->size <= 8;
}

static bool widening_preserves(const Type *from, const Type *to)
{
    if (!integer_slot_type(from) || !integer_slot_type(to))
        return false;
    if (from->kind == TY_BOOL)
        return true;
    if (to->kind == TY_BOOL)
        return false;
    if (from->size == to->size)
        return from->uns == to->uns;
    if (from->size < to->size)
        return from->uns || !to->uns;
    return false;
}

static uint64_t integer_value(uint64_t value, Type *t)
{
    if (!t || !integer_slot_type(t))
        return value;
    if (t->kind == TY_BOOL)
        return value != 0;
    unsigned bits = t->size * 8;
    if (bits >= 64)
        return value;
    uint64_t mask = (UINT64_C(1) << bits) - 1;
    value &= mask;
    if (!t->uns && (value & (UINT64_C(1) << (bits - 1))))
        value |= ~mask;
    return value;
}

static bool fold_unary_constant(const Inst *in, uint64_t value, uint64_t *result)
{
    if (!integer_slot_type(in->source_type) || !integer_slot_type(in->type))
        return false;
    uint64_t r;
    switch (in->op) {
    case '!': r = !value; break;
    case '-': r = UINT64_C(0) - value; break;
    case '~': r = ~value; break;
    default: return false;
    }
    *result = integer_value(r, in->type);
    return true;
}

static bool fold_binary_constant(const Inst *in, uint64_t a, uint64_t b, uint64_t *result)
{
    if (!integer_slot_type(in->source_type) || !integer_slot_type(in->type))
        return false;
    bool uns = in->source_type->uns;
    uint64_t r;
    switch (in->op) {
    case '+': r = a + b; break;
    case '-': r = a - b; break;
    case '*': r = a * b; break;
    case '&': r = a & b; break;
    case '|': r = a | b; break;
    case '^': r = a ^ b; break;
    case SHL: r = a << (b & 63); break;
    case SHR: r = uns ? a >> (b & 63) : (uint64_t)((int64_t)a >> (b & 63)); break;
    case '/':
    case '%':
        if (!b)
            return false;
        if (uns)
            r = in->op == '/' ? a / b : a % b;
        else {
            if ((int64_t)a == INT64_MIN && (int64_t)b == -1)
                return false;
            r = in->op == '/' ? (uint64_t)((int64_t)a / (int64_t)b) :
                                (uint64_t)((int64_t)a % (int64_t)b);
        }
        break;
    case EQ: r = a == b; break;
    case NE: r = a != b; break;
    case '<': r = uns ? a < b : (int64_t)a < (int64_t)b; break;
    case '>': r = uns ? a > b : (int64_t)a > (int64_t)b; break;
    case LE: r = uns ? a <= b : (int64_t)a <= (int64_t)b; break;
    case GE: r = uns ? a >= b : (int64_t)a >= (int64_t)b; break;
    default: return false;
    }
    *result = integer_value(r, in->type);
    return true;
}

static bool const_slot(const bool *known, const uint64_t *value, size_t slot,
                       size_t count, uint64_t expected)
{
    return slot && slot <= count && known[slot] && value[slot] == expected;
}

/*
 * Every IR value is single-assignment.  Copies and representation-preserving
 * casts are pure aliases, so later reads can use the original value directly.
 * Constants and algebraic identities are folded in the same pass.
 */
static void fold_slots(Context *c, FunctionIR *f)
{
    size_t count = f->slots.len;
    if (!count)
        return;
    bool *addressed = alloc(c, (count + 1) * sizeof *addressed);
    size_t *defs = alloc(c, (count + 1) * sizeof *defs);
    for (size_t i = 0; i < f->instructions.len; i++) {
        Inst *in = &f->instructions.data[i];
        if (in->code == I_ADDRESS && in->a && in->a <= count)
            addressed[in->a] = true;
        if (in->dest && in->dest <= count)
            defs[in->dest]++;
    }
    size_t *alias = alloc(c, (count + 1) * sizeof *alias);
    bool *known = alloc(c, (count + 1) * sizeof *known);
    uint64_t *constant = alloc(c, (count + 1) * sizeof *constant);
    size_t *cast_source = alloc(c, (count + 1) * sizeof *cast_source);
    Type **cast_source_type = alloc(c, (count + 1) * sizeof *cast_source_type);
    Type **cast_target_type = alloc(c, (count + 1) * sizeof *cast_target_type);
    size_t out = 0;
    for (size_t i = 0; i < f->instructions.len; i++) {
        Inst in = f->instructions.data[i];
        if (in.a)
            in.a = resolve_slot(alias, in.a);
        if (in.b)
            in.b = resolve_slot(alias, in.b);
        for (size_t j = 0; j < in.args.len; j++)
            in.args.data[j] = resolve_slot(alias, in.args.data[j]);
        bool single_dest = in.dest && in.dest <= count && defs[in.dest] == 1 &&
                           !addressed[in.dest];
        if (in.code == I_IMMEDIATE && single_dest && integer_slot_type(in.type)) {
            known[in.dest] = true;
            constant[in.dest] = integer_value(in.immediate, in.type);
        }
        bool drop = false;
        if (single_dest && in.a && in.a <= count && defs[in.a] == 1 && !addressed[in.a]) {
            if (in.code == I_COPY) {
                Type *to = in.type ? in.type : f->slots.data[in.dest - 1].type;
                Type *from = f->slots.data[in.a - 1].type;
                if (same_representation(to, from)) {
                    alias[in.dest] = in.a;
                    drop = true;
                }
            } else if (in.code == I_CAST) {
                if (same_representation(in.source_type, in.type) ||
                    widening_preserves(in.source_type, in.type)) {
                    alias[in.dest] = in.a;
                    drop = true;
                } else if (known[in.a] && integer_slot_type(in.source_type) &&
                           integer_slot_type(in.type)) {
                    uint64_t value = integer_value(constant[in.a], in.type);
                    in = (Inst){.code = I_IMMEDIATE, .loc = in.loc, .dest = in.dest,
                                .immediate = value, .type = in.type};
                    known[in.dest] = true;
                    constant[in.dest] = value;
                } else {
                    size_t origin = in.a;
                    Type *origin_type = in.source_type;
                    if (cast_source[in.a] && cast_source_type[in.a] &&
                        cast_target_type[in.a] && defs[in.a] == 1 &&
                        !addressed[in.a] && defs[cast_source[in.a]] == 1 &&
                        !addressed[cast_source[in.a]] &&
                        same_representation(cast_target_type[in.a], in.source_type) &&
                        widening_preserves(cast_source_type[in.a], cast_target_type[in.a]) &&
                        widening_preserves(cast_target_type[in.a], in.type) &&
                        widening_preserves(cast_source_type[in.a], in.type)) {
                        origin = cast_source[in.a];
                        origin_type = cast_source_type[in.a];
                        in.a = origin;
                        in.source_type = origin_type;
                    }
                    cast_source[in.dest] = origin;
                    cast_source_type[in.dest] = origin_type;
                    cast_target_type[in.dest] = in.type;
                }
            }
        }
        if (!drop && single_dest && integer_slot_type(in.type)) {
            if (in.code == I_UNARY && in.a && in.a <= count && known[in.a] && defs[in.a] == 1) {
                uint64_t value;
                if (fold_unary_constant(&in, constant[in.a], &value)) {
                    in = (Inst){.code = I_IMMEDIATE, .loc = in.loc, .dest = in.dest,
                                .immediate = value, .type = in.type};
                    known[in.dest] = true;
                    constant[in.dest] = value;
                }
            } else if (in.code == I_BINARY && in.a && in.a <= count && in.b && in.b <= count) {
                bool aknown = known[in.a] && defs[in.a] == 1;
                bool bknown = known[in.b] && defs[in.b] == 1;
                uint64_t value;
                if (aknown && bknown &&
                    fold_binary_constant(&in, constant[in.a], constant[in.b], &value)) {
                    in = (Inst){.code = I_IMMEDIATE, .loc = in.loc, .dest = in.dest,
                                .immediate = value, .type = in.type};
                    known[in.dest] = true;
                    constant[in.dest] = value;
                } else if (in.op == '+' && const_slot(known, constant, in.b, count, 0) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.a - 1].type) &&
                           !addressed[in.a]) {
                    alias[in.dest] = in.a;
                    drop = true;
                } else if (in.op == '+' && const_slot(known, constant, in.a, count, 0) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.b - 1].type) &&
                           !addressed[in.b]) {
                    alias[in.dest] = in.b;
                    drop = true;
                } else if (in.op == '-' && const_slot(known, constant, in.b, count, 0) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.a - 1].type) &&
                           !addressed[in.a]) {
                    alias[in.dest] = in.a;
                    drop = true;
                } else if (in.op == '*' && const_slot(known, constant, in.b, count, 1) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.a - 1].type) &&
                           !addressed[in.a]) {
                    alias[in.dest] = in.a;
                    drop = true;
                } else if (in.op == '*' && const_slot(known, constant, in.a, count, 1) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.b - 1].type) &&
                           !addressed[in.b]) {
                    alias[in.dest] = in.b;
                    drop = true;
                } else if ((in.op == '|' || in.op == '^' ||
                            in.op == SHL || in.op == SHR) &&
                           const_slot(known, constant, in.b, count, 0) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.a - 1].type) &&
                           !addressed[in.a]) {
                    alias[in.dest] = in.a;
                    drop = true;
                } else if ((in.op == '|' || in.op == '^') &&
                           const_slot(known, constant, in.a, count, 0) &&
                           defs[in.a] == 1 && defs[in.b] == 1 &&
                           same_representation(in.type, f->slots.data[in.b - 1].type) &&
                           !addressed[in.b]) {
                    alias[in.dest] = in.b;
                    drop = true;
                } else if ((in.op == '*' || in.op == '&' || in.op == '%') &&
                           ((const_slot(known, constant, in.a, count, 0) && defs[in.a] == 1) ||
                            (const_slot(known, constant, in.b, count, 0) && defs[in.b] == 1)) &&
                           in.op != '%') {
                    in = (Inst){.code = I_IMMEDIATE, .loc = in.loc, .dest = in.dest,
                                .immediate = 0, .type = in.type};
                    known[in.dest] = true;
                    constant[in.dest] = 0;
                } else if (in.op == '%' && const_slot(known, constant, in.b, count, 1) &&
                           defs[in.b] == 1) {
                    in = (Inst){.code = I_IMMEDIATE, .loc = in.loc, .dest = in.dest,
                                .immediate = 0, .type = in.type};
                    known[in.dest] = true;
                    constant[in.dest] = 0;
                }
            }
        }
        if (!drop)
            f->instructions.data[out++] = in;
    }
    f->instructions.len = out;
    for (unsigned round = 0; round < 8; round++) {
        size_t *uses = alloc(c, (count + 1) * sizeof *uses);
        for (size_t i = 0; i < f->instructions.len; i++) {
            Inst *in = &f->instructions.data[i];
            if (in->a && in->a <= count)
                uses[in->a]++;
            if (in->b && in->b <= count)
                uses[in->b]++;
            for (size_t j = 0; j < in->args.len; j++)
                if (in->args.data[j] <= count)
                    uses[in->args.data[j]]++;
        }
        size_t kept = 0;
        bool changed = false;
        for (size_t i = 0; i < f->instructions.len; i++) {
            Inst in = f->instructions.data[i];
            bool pure = in.code == I_IMMEDIATE || in.code == I_REAL || in.code == I_COPY ||
                        (in.code == I_CAST && integer_slot_type(in.source_type) &&
                         integer_slot_type(in.type));
            if (pure && in.dest && in.dest <= count && !addressed[in.dest] &&
                uses[in.dest] == 0) {
                changed = true;
                continue;
            }
            f->instructions.data[kept++] = in;
        }
        f->instructions.len = kept;
        if (!changed)
            break;
    }
}

bool lower(Context *c, Symbol *function, FunctionIR *output)
{
    *output = (FunctionIR){.function = function};
    Lower l = {.context = c, .function = output};
    for (size_t i = 0; i < function->locals.len; i++) {
        Symbol *local = function->locals.data[i];
        if (!local->type->complete)
            error(c, local->loc, "object '%s' has incomplete type", local->name);
        local->slot = local->type->variable_size ? slot(&l, pointer(c, local->type))
                                                 : frame_slot(&l, local->type, symbol_alignment(local));
    }
    for (size_t i = 0; i < function->params.len; i++) {
        Symbol *param = function->params.data[i];
        if (!param->type->complete)
            error(c, param->loc, "parameter '%s' has incomplete type", param->name);
    }
    if (c->failed)
        return false;
    for (size_t i = 0; i < function->parameter_bounds.len; i++)
        scalar_full_expression(&l, function->parameter_bounds.data[i], FULL_VALUE);
    statement(&l, function->body);
    size_t result = equal(function->name, "main") ?
        imm(&l, type_int(c, 3, false), 0) : 0;
    return_value(&l, result, function->body->loc);
    for (size_t i = 0; i < l.gotos.len; i++) {
        Goto from = l.gotos.data[i];
        for (size_t j = 0; j < l.labels.len; j++) {
            Label label = l.labels.data[j];
            if (label.number == from.target && label.lifetime != from.source) {
                size_t entry = new_label(&l);
                output->instructions.data[from.index].label = entry;
                mark(&l, entry);
                if (move_lifetimes(&l, from.source, label.lifetime, from.loc))
                    jump(&l, label.number);
            }
        }
    }
    bool noreturn = function_noreturn(function);
    if (!c->failed && noreturn)
        check_function_flow(&l, noreturn);
    if (!c->failed)
        fold_slots(c, output);
    return !c->failed;
}
