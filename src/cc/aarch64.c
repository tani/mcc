#include "compiler.h"
#include "parser.h"

const Target aarch64_linux = {
    .arch = "aarch64", .display_name = "AArch64", .emit = emit_aarch64,
    .char_size = 1, .short_size = 2, .int_size = 4, .long_size = 8,
    .long_long_size = 8, .pointer_size = 8, .long_double_size = 16,
    .char_unsigned = true, .wchar_unsigned = true
};

typedef struct {
    Context *context;
    FILE *out;
    FunctionIR *ir;
    size_t *offsets;
    int *slot_reg;
    size_t varargs_gp, varargs_fp;
    size_t indirect_return;
    unsigned named_gp, named_fp;
    size_t named_stack;
    unsigned function_id, next_label;
} Emitter;

static int value_register(const Emitter *e, size_t slot)
{
    if (!e->slot_reg || !slot || slot > e->ir->slots.len)
        return 0;
    return e->slot_reg[slot];
}

static void number(FILE *out, unsigned reg, uint64_t n)
{
    fprintf(out, "\tmovz x%u, #%u\n", reg, (unsigned)(n & 0xffff));
    for (unsigned shift = 16; shift < 64; shift += 16) {
        unsigned part = (unsigned)((n >> shift) & 0xffff);
        if (part)
            fprintf(out, "\tmovk x%u, #%u, lsl #%u\n", reg, part, shift);
    }
}

static void frame_offset(Emitter *e, unsigned reg, unsigned base, size_t offset)
{
    if (offset <= 4095)
        fprintf(e->out, "\tsub x%u, x%u, #%zu\n", reg, base, offset);
    else {
        number(e->out, 15, offset);
        fprintf(e->out, "\tsub x%u, x%u, x15\n", reg, base);
    }
}

static void frame_address(Emitter *e, unsigned reg, size_t offset)
{
    frame_offset(e, reg, 29, offset);
}

static void align_address(Emitter *e, unsigned reg, unsigned alignment)
{
    if (alignment > 16)
        fprintf(e->out, "\tand x%u, x%u, #-%u\n", reg, reg, alignment);
}

static void slot_address(Emitter *e, unsigned reg, size_t slot)
{
    frame_address(e, reg, e->offsets[slot]);
    align_address(e, reg, e->ir->slots.data[slot - 1].alignment);
}

static void quad_call(Emitter *e, const char *name)
{
    fprintf(e->out, "\tbl %s\n", name);
}

static void slot_load(Emitter *e, unsigned reg, size_t slot)
{
    int mapped = value_register(e, slot);
    if (mapped) {
        if ((unsigned)mapped != reg)
            fprintf(e->out, "\tmov x%u, x%d\n", reg, mapped);
        return;
    }
    frame_address(e, 14, e->offsets[slot]);
    fprintf(e->out, "\tldr x%u, [x14]\n", reg);
}

static void slot_store(Emitter *e, unsigned reg, size_t slot)
{
    int mapped = value_register(e, slot);
    if (mapped) {
        if ((unsigned)mapped != reg)
            fprintf(e->out, "\tmov x%d, x%u\n", mapped, reg);
        return;
    }
    frame_address(e, 14, e->offsets[slot]);
    fprintf(e->out, "\tstr x%u, [x14]\n", reg);
}

static unsigned slot_read(Emitter *e, size_t slot, unsigned scratch)
{
    int mapped = value_register(e, slot);
    if (mapped)
        return (unsigned)mapped;
    slot_load(e, scratch, slot);
    return scratch;
}

static unsigned slot_write_register(Emitter *e, size_t slot, unsigned scratch)
{
    int mapped = value_register(e, slot);
    return mapped ? (unsigned)mapped : scratch;
}

static void slot_pair(Emitter *e, unsigned low, unsigned high, size_t slot, bool load)
{
    frame_address(e, 14, e->offsets[slot]);
    fprintf(e->out, "\t%s x%u, x%u, [x14]\n", load ? "ldp" : "stp", low, high);
}

static char fp_size(unsigned size)
{
    return size == 4 ? 's' : size == 8 ? 'd' : 'q';
}

static char fp_width(Type *t)
{
    return fp_size(t->size);
}

static bool quad(Type *t)
{
    return (t->kind == TY_FLOAT) && t->size == 16;
}

static void fp_load(Emitter *e, unsigned reg, size_t id)
{
    Type *t = e->ir->slots.data[id - 1].type;
    frame_address(e, 14, e->offsets[id]);
    fprintf(e->out, "\tldr %c%u, [x14]\n", fp_width(t), reg);
}

static void fp_store(Emitter *e, unsigned reg, size_t id)
{
    Type *t = e->ir->slots.data[id - 1].type;
    frame_address(e, 14, e->offsets[id]);
    fprintf(e->out, "\tstr %c%u, [x14]\n", fp_width(t), reg);
}

static void adjust_stack(FILE *out, size_t size, bool pop)
{
    if (!size)
        return;
    const char *op = pop ? "add" : "sub";
    if (size <= 4095)
        fprintf(out, "\t%s sp, sp, #%zu\n", op, size);
    else {
        number(out, 15, size);
        fprintf(out, "\t%s sp, sp, x15\n", op);
    }
}

static void normalize(FILE *out, Type *type, unsigned reg)
{
    if (type->kind == TY_BOOL)
        fprintf(out, "\tcmp x%u, #0\n\tcset w%u, ne\n", reg, reg);
    else if (type->kind == TY_INT && type->size < 8) {
        const char *width = type->size == 1 ? "b" : type->size == 2 ? "h" : "w";
        if (type->size == 4 && type->uns)
            fprintf(out, "\tmov w%u, w%u\n", reg, reg);
        else
            fprintf(out, "\t%sxt%s %c%u, w%u\n", type->uns ? "u" : "s", width,
                    type->uns ? 'w' : 'x', reg, reg);
    }
}

static void normalize_from(FILE *out, Type *type, unsigned dest, unsigned src)
{
    if (type->kind == TY_BOOL) {
        fprintf(out, "\tcmp x%u, #0\n\tcset w%u, ne\n", src, dest);
        return;
    }
    if (type->kind == TY_INT && type->size < 8) {
        const char *width = type->size == 1 ? "b" : type->size == 2 ? "h" : "w";
        if (type->size == 4 && type->uns)
            fprintf(out, "\tmov w%u, w%u\n", dest, src);
        else
            fprintf(out, "\t%sxt%s %c%u, w%u\n", type->uns ? "u" : "s", width,
                    type->uns ? 'w' : 'x', dest, src);
        return;
    }
    if (dest != src)
        fprintf(out, "\tmov x%u, x%u\n", dest, src);
}

static bool normalized_immediate(Type *type, uint64_t value)
{
    if (type->kind == TY_BOOL)
        return value <= 1;
    if (type->kind != TY_INT || type->size >= 8)
        return true;
    unsigned bits = type->size * 8;
    uint64_t mask = (UINT64_C(1) << bits) - 1;
    if (type->uns)
        return (value & ~mask) == 0;
    if (value & (UINT64_C(1) << (bits - 1)))
        return (value | mask) == UINT64_MAX;
    return (value & ~mask) == 0;
}

static void object_load(FILE *out, Type *t, unsigned dest, unsigned at)
{
    const char *op = "ldr";
    char width = 'x';
    if (t->size == 1) { op = t->uns ? "ldrb" : "ldrsb"; width = t->uns ? 'w' : 'x'; }
    if (t->size == 2) { op = t->uns ? "ldrh" : "ldrsh"; width = t->uns ? 'w' : 'x'; }
    if (t->size == 4 && t->kind == TY_INT && !t->uns) op = "ldrsw";
    else if (t->size == 4) width = 'w';
    fprintf(out, "\t%s %c%u, [x%u]\n", op, width, dest, at);
}

static void object_store(FILE *out, Type *t, unsigned src, unsigned at)
{
    const char *op = t->size == 1 ? "strb" : t->size == 2 ? "strh" : "str";
    fprintf(out, "\t%s %c%u, [x%u]\n", op, t->size < 8 ? 'w' : 'x', src, at);
}

static void object_address(Emitter *e, unsigned reg, Symbol *symbol)
{
    if (symbol->local) {
        slot_address(e, reg, symbol->slot);
    } else if (symbol->thread_local_storage) {
        const char *name = symbol->assembly;
        fprintf(e->out, "\tadrp x0, :tlsdesc:%s\n\tldr x1, [x0, #:tlsdesc_lo12:%s]\n"
                        "\tadd x0, x0, #:tlsdesc_lo12:%s\n\t.tlsdesccall %s\n\tblr x1\n",
                name, name, name, name);
        fprintf(e->out, "\tmrs x9, tpidr_el0\n\tadd x%u, x9, x0\n", reg);
    } else if (symbol->internal) {
        fprintf(e->out, "\tadrp x%u, %s\n\tadd x%u, x%u, :lo12:%s\n",
                reg, symbol->assembly, reg, reg, symbol->assembly);
    } else {
        fprintf(e->out, "\tadrp x%u, :got:%s\n\tldr x%u, [x%u, :got_lo12:%s]\n",
                reg, symbol->assembly, reg, reg, symbol->assembly);
    }
}

static const char *condition(int op, bool uns, bool fp)
{
    switch (op) {
    case EQ: return "eq";
    case NE: return "ne";
    case '<': return fp ? "mi" : uns ? "lo" : "lt";
    case '>': return uns ? "hi" : "gt";
    case LE: return fp ? "ls" : uns ? "ls" : "le";
    case GE: return uns ? "hs" : "ge";
    default: return NULL;
    }
}

static void binary_instruction(Emitter *e, Inst *in)
{
    FILE *out = e->out;
    Type *type = in->source_type;
    bool fp = type->kind == TY_FLOAT;
    const char *cond = condition(in->op, type->uns, fp);
    if (fp) {
        fp_load(e, 0, in->a);
        fp_load(e, 1, in->b);
        char r = fp_width(type);
        if (quad(type)) {
            const char *helper;
            switch (in->op) {
            case '+': helper = "__addtf3"; break;
            case '-': helper = "__subtf3"; break;
            case '*': helper = "__multf3"; break;
            case '/': helper = "__divtf3"; break;
            case '<': case LE: helper = "__letf2"; break;
            case '>': case GE: helper = "__getf2"; break;
            default: helper = "__eqtf2"; break;
            }
            quad_call(e, helper);
            if (!cond) {
                fp_store(e, 0, in->dest);
                return;
            }
            fprintf(out, "\tcmp w0, #0\n\tcset w9, %s\n", condition(in->op, false, false));
        } else if (cond) {
            fprintf(out, "\tfcmp %c0, %c1\n\tcset w9, %s\n", r, r, cond);
        } else {
            const char *op = in->op == '+' ? "fadd" : in->op == '-' ? "fsub" :
                             in->op == '*' ? "fmul" : "fdiv";
            fprintf(out, "\t%s %c0, %c0, %c1\n", op, r, r, r);
            fp_store(e, 0, in->dest);
            return;
        }
    } else {
        unsigned rd = slot_write_register(e, in->dest, 9);
        unsigned ra = slot_read(e, in->a, 9);
        unsigned rb = slot_read(e, in->b, 10);
        if (cond) {
            fprintf(out, "\tcmp x%u, x%u\n\tcset w%u, %s\n", ra, rb, rd, cond);
        } else {
            const char *op;
            switch (in->op) {
            case '+': op = "add"; break;
            case '-': op = "sub"; break;
            case '*': op = "mul"; break;
            case '&': op = "and"; break;
            case '|': op = "orr"; break;
            case '^': op = "eor"; break;
            case SHL: op = "lsl"; break;
            case SHR: op = type->uns ? "lsr" : "asr"; break;
            case '/': op = type->uns ? "udiv" : "sdiv"; break;
            case '%':
                fprintf(out, "\t%s x11, x%u, x%u\n\tmsub x%u, x11, x%u, x%u\n",
                        type->uns ? "udiv" : "sdiv", ra, rb, rd, rb, ra);
                op = NULL;
                break;
            default: op = NULL; break;
            }
            if (op)
                fprintf(out, "\t%s x%u, x%u, x%u\n", op, rd, ra, rb);
        }
        normalize(out, in->type, rd);
        slot_store(e, rd, in->dest);
        return;
    }
    normalize(out, in->type, 9);
    slot_store(e, 9, in->dest);
}

static void cast_instruction(Emitter *e, Inst *in)
{
    FILE *out = e->out;
    Type *a = in->source_type, *b = in->type;
    char from = fp_width(a), to = fp_width(b);
    if (a->kind == TY_FLOAT) {
        fp_load(e, 0, in->a);
        if (b->kind == TY_FLOAT) {
            if (quad(a) && !quad(b))
                quad_call(e, to == 's' ? "__trunctfsf2" : "__trunctfdf2");
            else if (!quad(a) && quad(b))
                quad_call(e, from == 's' ? "__extendsftf2" : "__extenddftf2");
            else if (from != to)
                fprintf(out, "\tfcvt %c0, %c0\n", to, from);
            fp_store(e, 0, in->dest);
            return;
        }
        if (quad(a) && b->kind == TY_BOOL) {
            fputs("\tmovi v1.16b, #0\n", out);
            quad_call(e, "__eqtf2");
            fputs("\tcmp w0, #0\n\tcset w9, ne\n", out);
        } else if (quad(a)) {
            quad_call(e, b->uns ? "__fixunstfdi" : "__fixtfdi");
            fputs("\tmov x9, x0\n", out);
        } else if (b->kind == TY_BOOL)
            fprintf(out, "\tfcmp %c0, #0.0\n\tcset w9, ne\n", from);
        else
            fprintf(out, "\tfcvtz%c x9, %c0\n", b->uns ? 'u' : 's', from);
    } else {
        if (b->kind == TY_FLOAT) {
            unsigned ra = slot_read(e, in->a, 9);
            if (quad(b)) {
                fprintf(out, "\tmov x0, x%u\n", ra);
                quad_call(e, a->uns ? "__floatunditf" : "__floatditf");
            } else {
                fprintf(out, "\t%ccvtf %c0, x%u\n", a->uns ? 'u' : 's', to, ra);
            }
            fp_store(e, 0, in->dest);
            return;
        }
        unsigned rd = slot_write_register(e, in->dest, 9);
        unsigned ra = slot_read(e, in->a, rd);
        normalize_from(out, b, rd, ra);
        slot_store(e, rd, in->dest);
        return;
    }
    normalize(out, b, 9);
    slot_store(e, 9, in->dest);
}

typedef enum { ARG_GP, ARG_FP, ARG_INDIRECT } ArgumentKind;
typedef struct {
    ArgumentKind kind;
    unsigned count, element;
    size_t offsets[4];
    bool stack;
    unsigned reg;
    size_t offset;
} Argument;
typedef struct { unsigned gp, fp; size_t stack; } ArgumentState;

static bool hfa(Type *t, size_t offset, Argument *a)
{
    if (t->kind == TY_COMPLEX)
        return hfa(t->base, offset, a) && hfa(t->base, offset + t->base->size, a);
    if (t->kind == TY_FLOAT) {
        if (a->count == 4 || (a->count && (a->element != t->size)))
            return false;
        a->element = t->size;
        a->offsets[a->count++] = offset;
        return true;
    }
    if (t->kind == TY_ARRAY) {
        if (!t->length || t->length > 4)
            return false;
        for (size_t j = 0; j < t->length; j++)
            if (!hfa(t->base, offset + j * t->base->size, a))
                return false;
        return true;
    }
    if (t->kind == TY_STRUCT && t->members.len) {
        unsigned first = a->count;
        for (size_t j = 0; j < t->members.len; j++) {
            Member m = t->members.data[j];
            if (m.bit_field && !m.width)
                continue;
            if (!hfa(m.type, offset + m.offset, a))
                return false;
        }
        return a->count > first && (a->count - first) * a->element == t->size;
    }
    if (t->kind == TY_UNION && t->members.len) {
        Argument largest = {0};
        for (size_t j = 0; j < t->members.len; j++) {
            Argument branch = {0};
            if (!hfa(t->members.data[j].type, offset, &branch) ||
                (largest.count && (largest.element != branch.element)))
                return false;
            if (branch.count > largest.count)
                largest = branch;
        }
        if (largest.count > 4 - a->count ||
            (a->count && (a->element != largest.element)))
            return false;
        a->element = largest.element;
        for (unsigned j = 0; j < largest.count; j++)
            a->offsets[a->count++] = largest.offsets[j];
        return true;
    }
    return false;
}

static Argument argument_model(Type *t)
{
    if (t->variable_size)
        return (Argument){.kind = ARG_INDIRECT, .count = 1};
    Argument a = {.kind = ARG_FP};
    if (hfa(t, 0, &a))
        return a;
    if (address_value(t) && t->size > 16)
        return (Argument){.kind = ARG_INDIRECT, .count = 1};
    return (Argument){.kind = ARG_GP, .count = address_value(t) ? (t->size + 7) / 8 : 1};
}

static Argument classify(ArgumentState *state, Type *t)
{
    Argument a = argument_model(t);
    unsigned *next = a.kind == ARG_FP ? &state->fp : &state->gp;
    unsigned type_alignment = t->align;
    size_t alignment = a.kind == ARG_INDIRECT ? 8 : type_alignment > 8 ? type_alignment : 8;
    if (a.kind == ARG_GP && alignment >= 16)
        *next = (*next + 1) & ~1u;
    if (a.count <= 8 - *next) {
        a.reg = *next;
        *next += a.count;
    } else {
        *next = 8;
        a.stack = true;
        a.offset = align_to(state->stack, alignment);
        state->stack = a.offset + (a.kind == ARG_INDIRECT ? 8 : align_to(t->size, 8));
    }
    return a;
}

static void stack_address(FILE *out, bool incoming, size_t offset)
{
    const char *base = incoming ? "x29" : "sp";
    offset += incoming ? 16 : 0;
    if (offset <= 4095) {
        fprintf(out, "\tadd x13, %s, #%zu\n", base, offset);
    } else {
        number(out, 13, offset);
        fprintf(out, "\tadd x13, %s, x13\n", base);
    }
}

static void memory_loop(Emitter *, size_t, bool);

static void aggregate_registers(FILE *out, Type *t, Argument a, unsigned address,
                                bool from_registers)
{
    if (a.kind == ARG_FP) {
        char width = fp_size(a.element);
        for (unsigned i = 0; i < a.count; i++)
            fprintf(out, "\t%s %c%u, [x%u, #%zu]\n", from_registers ? "ldr" : "str",
                    width, a.reg + i, address, a.offsets[i]);
        return;
    }
    for (unsigned i = 0; i < a.count; i++) {
        unsigned reg = a.reg + i;
        unsigned remaining = t->size - i * 8;
        if (remaining >= 8) {
            fprintf(out, "\t%s x%u, [x%u, #%u]\n", from_registers ? "ldr" : "str",
                    reg, address, i * 8);
        } else if (from_registers) {
            fprintf(out, "\tmov x%u, #0\n", reg);
            for (unsigned j = 0; j < remaining; j++)
                fprintf(out, "\tldrb w11, [x%u, #%u]\n\torr x%u, x%u, x11, lsl #%u\n",
                        address, i * 8 + j, reg, reg, j * 8);
        } else {
            for (unsigned j = 0; j < remaining; j++)
                fprintf(out, "\tlsr x11, x%u, #%u\n\tstrb w11, [x%u, #%u]\n",
                        reg, j * 8, address, i * 8 + j);
        }
    }
}

static void parameters(Emitter *e)
{
    Symbol *function = e->ir->function;
    ArgumentState state = {0};
    for (size_t i = 0; i < function->params.len; i++) {
        Symbol *param = function->params.data[i];
        Type *t = param->type;
        Argument place = classify(&state, t);
        slot_address(e, 14, param->slot);
        if (t->variable_size) {
            if (place.stack) {
                stack_address(e->out, true, place.offset);
                fputs("\tldr x10, [x13]\n\tstr x10, [x14]\n", e->out);
            } else {
                fprintf(e->out, "\tstr x%u, [x14]\n", place.reg);
            }
        } else if (address_value(t)) {
            if (place.kind == ARG_INDIRECT || place.stack) {
                if (place.stack) {
                    stack_address(e->out, true, place.offset);
                    if (place.kind == ARG_INDIRECT)
                        fputs("\tldr x10, [x13]\n", e->out);
                    else
                        fputs("\tmov x10, x13\n", e->out);
                } else {
                    fprintf(e->out, "\tmov x10, x%u\n", place.reg);
                }
                fputs("\tmov x9, x14\n", e->out);
                memory_loop(e, t->size, true);
            } else {
                aggregate_registers(e->out, t, place, 14, false);
            }
        } else if (place.stack) {
            stack_address(e->out, true, place.offset);
            if (quad(t))
                fputs("\tldr q16, [x13]\n\tstr q16, [x14]\n", e->out);
            else {
                object_load(e->out, t, 9, 13);
                object_store(e->out, t, 9, 14);
            }
        } else if (t->kind == TY_FLOAT) {
            fprintf(e->out, "\tstr %c%u, [x14]\n", fp_width(t), place.reg);
        } else {
            object_store(e->out, t, place.reg, 14);
        }
    }
    e->named_gp = state.gp;
    e->named_fp = state.fp;
    e->named_stack = state.stack;
}

static void va_start_instruction(Emitter *e, Inst *in)
{
    slot_load(e, 9, in->a);
    stack_address(e->out, true, e->named_stack);
    fputs("\tstr x13, [x9]\n", e->out);
    frame_address(e, 10, e->varargs_gp - 64);
    frame_address(e, 11, e->varargs_fp - 128);
    fputs("\tstp x10, x11, [x9, #8]\n", e->out);
    number(e->out, 10, (uint64_t)((int)e->named_gp * 8 - 64));
    number(e->out, 11, (uint64_t)((int)e->named_fp * 16 - 128));
    fputs("\tstp w10, w11, [x9, #24]\n", e->out);
}

static void va_arg_instruction(Emitter *e, Inst *in)
{
    Type *t = in->type;
    Argument model = argument_model(t);
    bool fp = model.kind == ARG_FP, indirect = model.kind == ARG_INDIRECT;
    unsigned idx = e->next_label++;
    FILE *out = e->out;
    unsigned reg_offset = fp ? 28 : 24;
    unsigned increment = model.count * (fp ? 16 : 8);
    size_t size = indirect ? 8 : align_to(t->size, 8);
    bool aligned = !indirect && t->align > 8;
    slot_load(e, 9, in->a);
    fprintf(out, "\tldrsw x10, [x9, #%u]\n\ttbz x10, #63, .Lvstack%u_%u\n",
            reg_offset, e->function_id, idx);
    if (!fp && aligned)
        fputs("\tadd x10, x10, #15\n\tand x10, x10, #-16\n", out);
    fprintf(out, "\tadds w11, w10, #%u\n\tstr w11, [x9, #%u]\n\tb.gt .Lvstack%u_%u\n"
                 "\tldr x11, [x9, #%u]\n\tadd x10, x11, x10\n",
            increment, reg_offset, e->function_id, idx, fp ? 16u : 8u);
    if (fp && address_value(t)) {
        slot_load(e, 9, in->dest);
        char width = fp_size(model.element);
        for (unsigned j = 0; j < model.count; j++)
            fprintf(out, "\tldr %c0, [x10, #%u]\n\tstr %c0, [x9, #%zu]\n",
                    width, j * 16, width, model.offsets[j]);
        fprintf(out, "\tb .Lvcomplete%u_%u\n", e->function_id, idx);
    } else {
        fprintf(out, "\tb .Lvarg%u_%u\n", e->function_id, idx);
    }
    fprintf(out, ".Lvstack%u_%u:\n\tldr x10, [x9]\n", e->function_id, idx);
    if (aligned)
        fputs("\tadd x10, x10, #15\n\tand x10, x10, #-16\n", out);
    number(out, 11, size);
    fprintf(out, "\tadd x11, x10, x11\n\tstr x11, [x9]\n.Lvarg%u_%u:\n", e->function_id, idx);
    if (address_value(t)) {
        if (indirect)
            fputs("\tldr x10, [x10]\n", out);
        slot_load(e, 9, in->dest);
        memory_loop(e, t->size, true);
    } else if (quad(t)) {
        fputs("\tldr q0, [x10]\n", out);
        fp_store(e, 0, in->dest);
    } else {
        object_load(out, t, 9, 10);
        slot_store(e, 9, in->dest);
    }
    fprintf(out, ".Lvcomplete%u_%u:\n", e->function_id, idx);
}

static void call_instruction(Emitter *e, Inst *in)
{
    ArgumentState state = {0};
    for (size_t i = 0; i < in->args.len; i++)
        classify(&state, in->arg_types.data[i]);
    size_t outgoing = align_to(state.stack, 16);
    adjust_stack(e->out, outgoing, false);
    state = (ArgumentState){0};
    for (size_t i = 0; i < in->args.len; i++) {
        size_t id = in->args.data[i];
        Type *t = in->arg_types.data[i];
        Argument place = classify(&state, t);
        if (place.stack) {
            stack_address(e->out, false, place.offset);
            if (place.kind == ARG_INDIRECT) {
                slot_load(e, 9, id);
                fputs("\tstr x9, [x13]\n", e->out);
            } else if (address_value(t)) {
                slot_load(e, 10, id);
                fputs("\tmov x9, x13\n", e->out);
                memory_loop(e, t->size, true);
            } else if (quad(t)) {
                fp_load(e, 16, id);
                fputs("\tstr q16, [x13]\n", e->out);
            } else {
                slot_load(e, 9, id);
                object_store(e->out, t, 9, 13);
            }
        } else if (place.kind == ARG_INDIRECT) {
            slot_load(e, place.reg, id);
        } else if (address_value(t)) {
            slot_load(e, 9, id);
            aggregate_registers(e->out, t, place, 9, true);
        } else if (t->kind == TY_FLOAT) {
            fp_load(e, place.reg, id);
        } else {
            slot_load(e, place.reg, id);
        }
    }
    Argument result = argument_model(in->type);
    if (result.kind == ARG_INDIRECT) {
        slot_load(e, 8, in->dest);
    }
    if (!in->symbol)
        slot_load(e, 16, in->a);
    if (in->symbol) {
        fprintf(e->out, "\tbl %s\n", in->symbol->assembly);
    } else {
        fputs("\tblr x16\n", e->out);
    }
    adjust_stack(e->out, outgoing, true);
    if (address_value(in->type)) {
        if (result.kind != ARG_INDIRECT) {
            slot_load(e, 9, in->dest);
            aggregate_registers(e->out, in->type, result, 9, false);
        }
    } else if (in->type->kind == TY_FLOAT) {
        fp_store(e, 0, in->dest);
    } else if (in->dest) {
        normalize(e->out, in->type, 0);
        slot_store(e, 0, in->dest);
    }
}

static void memory_loop_from_count(Emitter *e, bool copy, bool can_be_zero)
{
    unsigned id = e->next_label++;
    if (can_be_zero)
        fprintf(e->out, "\tcbz x12, .Lmdone%u_%u\n", e->function_id, id);
    fprintf(e->out, ".Lm%u_%u:\n", e->function_id, id);
    if (copy)
        fputs("\tldrb w11, [x10], #1\n\tstrb w11, [x9], #1\n", e->out);
    else
        fputs("\tstrb wzr, [x9], #1\n", e->out);
    fprintf(e->out, "\tsubs x12, x12, #1\n\tb.ne .Lm%u_%u\n", e->function_id, id);
    if (can_be_zero)
        fprintf(e->out, ".Lmdone%u_%u:\n", e->function_id, id);
}

static void memory_loop(Emitter *e, size_t size, bool copy)
{
    if (size) {
        number(e->out, 12, size);
        memory_loop_from_count(e, copy, false);
    }
}

static void instruction(Emitter *e, Inst *in)
{
    FILE *out = e->out;
    switch (in->code) {
    case I_IMMEDIATE:
        if (quad(in->type)) {
            number(out, 9, in->immediate);
            number(out, 10, in->immediate_high);
            slot_pair(e, 9, 10, in->dest, false);
        } else {
            unsigned rd = slot_write_register(e, in->dest, 9);
            number(out, rd, in->immediate);
            if (!normalized_immediate(in->type, in->immediate))
                normalize(out, in->type, rd);
            slot_store(e, rd, in->dest);
        }
        break;
    case I_REAL:
        if (quad(in->type)) {
            number(out, 9, in->immediate);
            number(out, 10, in->immediate_high);
            frame_address(e, 14, e->offsets[in->dest]);
            fputs("\tstp x9, x10, [x14]\n", out);
        } else {
            number(out, 9, float_bits(in->real, floating_format(e->context->target, in->type)));
            slot_store(e, 9, in->dest);
        }
        break;
    case I_ADDRESS: {
        unsigned rd = slot_write_register(e, in->dest, 9);
        if (in->symbol)
            object_address(e, rd, in->symbol);
        else
            slot_address(e, rd, in->a);
        slot_store(e, rd, in->dest);
        break;
    }
    case I_LOAD:
        if (quad(in->type)) {
            slot_load(e, 10, in->a);
            fputs("\tldr q0, [x10]\n", out);
            fp_store(e, 0, in->dest);
        } else {
            unsigned rd = slot_write_register(e, in->dest, 9);
            unsigned ra = slot_read(e, in->a, 10);
            object_load(out, in->type, rd, ra);
            slot_store(e, rd, in->dest);
        }
        break;
    case I_STORE:
        if (quad(in->type)) {
            slot_load(e, 9, in->a);
            fp_load(e, 0, in->b);
            fputs("\tstr q0, [x9]\n", out);
        } else if (address_value(in->type)) {
            slot_load(e, 9, in->a);
            slot_load(e, 10, in->b);
            memory_loop(e, in->type->size, true);
        } else {
            unsigned ra = slot_read(e, in->a, 9);
            unsigned rb = slot_read(e, in->b, 10);
            object_store(out, in->type, rb, ra);
        }
        break;
    case I_COPY:
        if (quad(in->type)) {
            fp_load(e, 0, in->a);
            fp_store(e, 0, in->dest);
        } else {
            slot_load(e, 9, in->a);
            slot_store(e, 9, in->dest);
        }
        break;
    case I_BITLOAD:
        slot_load(e, 10, in->a);
        object_load(out, in->type, 9, 10);
        fprintf(out, "\t%sbfx x9, x9, #%u, #%u\n",
                in->type->uns ? "u" : "s", in->bit, in->width);
        slot_store(e, 9, in->dest);
        break;
    case I_BITSTORE:
        slot_load(e, 10, in->a);
        slot_load(e, 11, in->b);
        object_load(out, in->type, 9, 10);
        fprintf(out, "\tbfi x9, x11, #%u, #%u\n", in->bit, in->width);
        object_store(out, in->type, 9, 10);
        break;
    case I_CAST: cast_instruction(e, in); break;
    case I_UNARY:
        if (in->source_type->kind == TY_FLOAT) {
            fp_load(e, 0, in->a);
            char r = fp_width(in->source_type);
            if (quad(in->source_type)) {
                if (in->op == '-') {
                    quad_call(e, "__negtf2");
                    fp_store(e, 0, in->dest);
                    break;
                }
                fputs("\tmovi v1.16b, #0\n", out);
                quad_call(e, "__eqtf2");
                fputs("\tcmp w0, #0\n\tcset w9, eq\n", out);
                slot_store(e, 9, in->dest);
                break;
            }
            if (in->op == '-') {
                fprintf(out, "\tfneg %c0, %c0\n", r, r);
                fp_store(e, 0, in->dest);
                break;
            }
            fprintf(out, "\tfcmp %c0, #0.0\n\tcset w9, eq\n", r);
        } else {
            unsigned rd = slot_write_register(e, in->dest, 9);
            unsigned ra = slot_read(e, in->a, rd);
            if (in->op == '!')
                fprintf(out, "\tcmp x%u, #0\n\tcset w%u, eq\n", ra, rd);
            else
                fprintf(out, "\t%s x%u, x%u\n", in->op == '-' ? "neg" : "mvn", rd, ra);
            normalize(out, in->type, rd);
            slot_store(e, rd, in->dest);
            break;
        }
        normalize(out, in->type, 9);
        slot_store(e, 9, in->dest);
        break;
    case I_BINARY: binary_instruction(e, in); break;
    case I_LABEL:
        fprintf(out, ".L%u_%zu:\n", e->function_id, in->label);
        break;
    case I_TRAP: fputs("\tbrk #0\n", out); break;
    case I_JUMP:
        fprintf(out, "\tb .L%u_%zu\n", e->function_id, in->label);
        break;
    case I_STACK_SAVE:
        fputs("\tmov x9, sp\n", out);
        slot_store(e, 9, in->dest);
        break;
    case I_STACK_ALLOC: {
        fputs("\tmov x9, sp\n", out);
        slot_load(e, 10, in->a);
        unsigned align = in->immediate > 16 ? (unsigned)in->immediate : 16;
        fprintf(out, "\tsub x9, x9, x10\n\tand x9, x9, #-%u\n\tmov sp, x9\n", align);
        slot_store(e, 9, in->dest);
        break;
    }
    case I_STACK_RESTORE:
        slot_load(e, 9, in->a);
        fputs("\tmov sp, x9\n", out);
        break;
    case I_ZERO: {
        unsigned id = e->next_label++;
        unsigned ra = slot_read(e, in->a, 9);
        /* CBZ/CBNZ reach only +/-1 MiB.  The actual target can be much
           farther away in a large function, so use the wider B range. */
        fprintf(out, "\t%s x%u, .Lbranch%u_%u\n\tb .L%u_%zu\n.Lbranch%u_%u:\n",
                in->op ? "cbz" : "cbnz", ra, e->function_id, id,
                e->function_id, in->label, e->function_id, id);
        break;
    }
    case I_CALL: call_instruction(e, in); break;
    case I_VA_START: va_start_instruction(e, in); break;
    case I_VA_ARG: va_arg_instruction(e, in); break;
    case I_MEMZERO: case I_MEMCOPY:
        slot_load(e, 9, in->a);
        if (in->code == I_MEMCOPY)
            slot_load(e, 10, in->b);
        memory_loop(e, in->immediate, in->code == I_MEMCOPY);
        break;
    case I_RETURN:
        if (in->a) {
            Type *result = e->ir->function->type->base;
            if (address_value(result)) {
                Argument model = argument_model(result);
                if (model.kind == ARG_INDIRECT) {
                    slot_load(e, 10, in->a);
                    frame_address(e, 14, e->indirect_return);
                    fputs("\tldr x9, [x14]\n", out);
                    if (in->b) {
                        slot_load(e, 12, in->b);
                        memory_loop_from_count(e, true, true);
                    } else {
                        memory_loop(e, result->size, true);
                    }
                } else {
                    slot_load(e, 9, in->a);
                    aggregate_registers(out, result, model, 9, true);
                }
            } else if (result->kind == TY_FLOAT)
                fp_load(e, 0, in->a);
            else
                slot_load(e, 0, in->a);
        }
        fprintf(out, "\tb .Lreturn%u\n", e->function_id);
        break;
    }
}

static bool gp_value_slot(const FunctionIR *ir, size_t slot)
{
    Type *t = ir->slots.data[slot - 1].type;
    return t && !t->variable_size && t->size <= 8 &&
           (t->kind == TY_INT || t->kind == TY_PTR || t->kind == TY_BOOL);
}

static bool ends_block(Opcode code)
{
    return code == I_JUMP || code == I_ZERO || code == I_RETURN || code == I_TRAP;
}

static void note_use(size_t slot, size_t index, size_t block, size_t count,
                     const size_t *defs, const size_t *def_block,
                     const size_t *def_index, const size_t *blocks,
                     size_t *uses, bool *bad)
{
    if (!slot || slot > count)
        return;
    uses[slot]++;
    if (defs[slot] != 1 || def_block[slot] != block || def_index[slot] >= index ||
        blocks[def_index[slot]] != block)
        bad[slot] = true;
}

static unsigned plan_value_registers(Context *c, FunctionIR *ir, int *slot_reg)
{
    size_t count = ir->slots.len, length = ir->instructions.len;
    unsigned used = 0;
    if (!count || !length)
        return used;
    size_t *blocks = alloc(c, length * sizeof *blocks);
    size_t block = 1;
    for (size_t i = 0; i < length; i++) {
        if (i && (ends_block(ir->instructions.data[i - 1].code) ||
                  ir->instructions.data[i].code == I_LABEL))
            block++;
        blocks[i] = block;
    }
    size_t *defs = alloc(c, (count + 1) * sizeof *defs);
    size_t *def_block = alloc(c, (count + 1) * sizeof *def_block);
    size_t *def_index = alloc(c, (count + 1) * sizeof *def_index);
    bool *addressed = alloc(c, (count + 1) * sizeof *addressed);
    size_t *uses = alloc(c, (count + 1) * sizeof *uses);
    bool *bad = alloc(c, (count + 1) * sizeof *bad);
    bool *candidate = alloc(c, (count + 1) * sizeof *candidate);
    for (size_t i = 0; i < length; i++) {
        Inst *in = &ir->instructions.data[i];
        if (in->dest && in->dest <= count) {
            if (!defs[in->dest]) {
                def_block[in->dest] = blocks[i];
                def_index[in->dest] = i;
            }
            defs[in->dest]++;
        }
        if (in->code == I_ADDRESS && in->a && in->a <= count)
            addressed[in->a] = true;
    }
    for (size_t i = 0; i < length; i++) {
        Inst *in = &ir->instructions.data[i];
        note_use(in->a, i, blocks[i], count, defs, def_block, def_index, blocks, uses, bad);
        note_use(in->b, i, blocks[i], count, defs, def_block, def_index, blocks, uses, bad);
        for (size_t j = 0; j < in->args.len; j++)
            note_use(in->args.data[j], i, blocks[i], count, defs, def_block, def_index, blocks, uses, bad);
    }
    for (size_t slot = 1; slot <= count; slot++) {
        if (defs[slot] == 1 && !bad[slot] && !addressed[slot] && gp_value_slot(ir, slot))
            candidate[slot] = true;
    }
    size_t *remaining = alloc(c, (count + 1) * sizeof *remaining);
    for (size_t slot = 1; slot <= count; slot++)
        remaining[slot] = uses[slot];
    unsigned free_mask = (1u << 10) - 1;
    size_t current_block = 0;
    for (size_t i = 0; i < length; i++) {
        if (blocks[i] != current_block) {
            current_block = blocks[i];
            free_mask = (1u << 10) - 1;
        }
        Inst *in = &ir->instructions.data[i];
        if (in->dest && in->dest <= count && candidate[in->dest]) {
            for (unsigned bit = 0; bit < 10; bit++) {
                if (!(free_mask & (1u << bit)))
                    continue;
                slot_reg[in->dest] = (int)(19 + bit);
                free_mask &= ~(1u << bit);
                used |= 1u << bit;
                break;
            }
        }
        size_t slots[3 + 64];
        size_t slots_count = 0;
        if (in->a)
            slots[slots_count++] = in->a;
        if (in->b)
            slots[slots_count++] = in->b;
        if (in->args.len <= sizeof slots / sizeof *slots - 2) {
            for (size_t j = 0; j < in->args.len; j++)
                slots[slots_count++] = in->args.data[j];
        } else {
            for (size_t j = 0; j < in->args.len; j++) {
                size_t slot = in->args.data[j];
                if (slot && slot <= count) {
                    if (remaining[slot] && --remaining[slot] == 0 && slot_reg[slot]) {
                        free_mask |= 1u << (unsigned)(slot_reg[slot] - 19);
                    }
                }
            }
        }
        for (size_t j = 0; j < slots_count; j++) {
            size_t slot = slots[j];
            if (slot && slot <= count && remaining[slot] &&
                --remaining[slot] == 0 && slot_reg[slot])
                free_mask |= 1u << (unsigned)(slot_reg[slot] - 19);
        }
        if (in->dest && in->dest <= count && candidate[in->dest] &&
            remaining[in->dest] == 0 && slot_reg[in->dest])
            free_mask |= 1u << (unsigned)(slot_reg[in->dest] - 19);
    }
    return used;
}

static void emit_function(Context *c, FILE *out, Symbol *s, unsigned id)
{
    FunctionIR ir;
    if (!lower(c, s, &ir))
        return;
    Emitter e = {.context = c, .out = out, .ir = &ir, .function_id = id};
    e.slot_reg = alloc(c, (ir.slots.len + 1) * sizeof *e.slot_reg);
    unsigned used_registers = plan_value_registers(c, &ir, e.slot_reg);
    e.offsets = alloc(c, (ir.slots.len + 1) * sizeof *e.offsets);
    size_t frame = 0;
    for (size_t i = 0; i < ir.slots.len; i++) {
        if (e.slot_reg[i + 1])
            continue;
        e.offsets[i + 1] = layout_frame_slot(&frame, ir.slots.data[i]);
    }
    if (argument_model(s->type->base).kind == ARG_INDIRECT) {
        frame = align_to(frame, 8) + 8;
        e.indirect_return = frame;
    }
    if (s->type->variadic) {
        e.varargs_gp = align_to(frame, 16) + 64;
        e.varargs_fp = e.varargs_gp + 128;
        frame = e.varargs_fp;
    }
    frame = align_to(frame, 16);
    unsigned save_count = 0;
    for (unsigned r = 19; r <= 28; r++)
        if (used_registers & (1u << (r - 19)))
            save_count++;
    frame = align_to(frame + (size_t)save_count * 8, 16);
    if (c->failed)
        return;
    emit_function_entry(c, out, s);
    fputs("\tstp x29, x30, [sp, #-16]!\n\tmov x29, sp\n", out);
    adjust_stack(out, frame, false);
    size_t save_index = 0;
    for (unsigned r = 19; r <= 28; r++) {
        if (!(used_registers & (1u << (r - 19))))
            continue;
        frame_address(&e, 14, frame - save_index * 8);
        fprintf(out, "\tstr x%u, [x14]\n", r);
        save_index++;
    }
    if (e.indirect_return) {
        frame_address(&e, 14, e.indirect_return);
        fputs("\tstr x8, [x14]\n", out);
    }
    if (s->type->variadic) {
        frame_address(&e, 14, e.varargs_gp);
        for (unsigned i = 0; i < 8; i += 2)
            fprintf(out, "\tstp x%u, x%u, [x14, #%u]\n", i, i + 1, i * 8);
        frame_address(&e, 14, e.varargs_fp);
        for (unsigned i = 0; i < 8; i += 2)
            fprintf(out, "\tstp q%u, q%u, [x14, #%u]\n", i, i + 1, i * 16);
    }
    parameters(&e);
    for (size_t i = 0; i < ir.instructions.len; i++)
        instruction(&e, &ir.instructions.data[i]);
    fprintf(out, ".Lreturn%u:\n", e.function_id);
    save_index = 0;
    for (unsigned r = 19; r <= 28; r++) {
        if (!(used_registers & (1u << (r - 19))))
            continue;
        frame_address(&e, 14, frame - save_index * 8);
        fprintf(out, "\tldr x%u, [x14]\n", r);
        save_index++;
    }
    fputs("\tmov sp, x29\n\tldp x29, x30, [sp], #16\n\tret\n", out);
    fprintf(out, "\t.size %s, .-%s\n", s->assembly, s->assembly);
}

bool emit_aarch64(Context *c, FILE *out)
{
    for (size_t i = 0; i < c->globals.len && !c->failed; i++) {
        Symbol *s = c->globals.data[i];
        if (s->type->kind == TY_FUNC && s->body)
            emit_function(c, out, s, (unsigned)i);
        else if (s->type->kind != TY_FUNC && (s->defined || s->tentative))
            emit_static_data(c, out, s);
    }
    fputs("\t.section .note.GNU-stack,\"\",%progbits\n", out);
    return !c->failed && !ferror(out);
}
