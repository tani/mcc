#ifndef MCC_COMPILER_H
#define MCC_COMPILER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "atomic.h"
#include "int128.h"

typedef struct {
    const char *file;
    unsigned line, column, end_line, end_column;
    bool system_header;
} Loc;

typedef struct Arena Arena;
typedef struct Context Context;
typedef struct Type Type;
typedef struct Node Node;
typedef struct Symbol Symbol;
typedef struct Decl Decl;
typedef struct Scope Scope;
typedef struct Macro Macro;
typedef struct Hide Hide;
typedef struct EnumDefinition EnumDefinition;

typedef enum { C90, C99, C11, C17, C23, C2Y } CStandard;
typedef enum { PEDANTIC_OFF, PEDANTIC_WARN, PEDANTIC_ERROR } Pedantic;
typedef enum {
    WARNING_NONE, WARNING_PEDANTIC
} WarningKind;
typedef enum { DIAG_IGNORED, DIAG_WARNING, DIAG_ERROR } DiagnosticLevel;

typedef struct {
    CStandard standard;
    Pedantic pedantic;
} Dialect;

typedef enum {
    BUILTIN_NONE, BUILTIN_VA_ARG, BUILTIN_VA_START, BUILTIN_VA_END, BUILTIN_VA_COPY,
    BUILTIN_OFFSETOF, BUILTIN_COMPLEX,
    BUILTIN_ATOMIC
} Builtin;
typedef enum {
    WORD, NUMBER, STRING, CHARACTER, PUNCT, NEWLINE, SKIPPED,
    PRAGMA_UNKNOWN
} TokenKind;
typedef struct {
    TokenKind kind;
    const char *text;
    Loc loc;
    bool space, macro_origin, macro_system_header;
    const Hide *hide;
} Token;

#define VECTOR(T) struct { T *data; size_t len, cap; }
#define PUSH(c, v, value) do { \
    if ((v).len == (v).cap) \
        (v).data = grow((c), (v).data, &(v).cap, sizeof *(v).data); \
    (v).data[(v).len++] = (value); \
} while (0)

typedef VECTOR(Token) Tokens;
typedef VECTOR(const char *) Strings;
typedef VECTOR(Node *) Nodes;
typedef VECTOR(Symbol *) Symbols;
typedef VECTOR(Decl *) Decls;
typedef enum {
    TY_VOID, TY_BOOL, TY_INT, TY_FLOAT, TY_COMPLEX,
    TY_PTR, TY_ARRAY, TY_FUNC, TY_STRUCT, TY_UNION
} TypeKind;

typedef struct {
    const char *name;
    Type *type, *parameter_array;
    Symbol *parameter;
    size_t offset;
    unsigned bit, width, requested_alignment;
    bool bit_field;
} Member;

typedef VECTOR(Member) Members;
struct Type {
    TypeKind kind;
    unsigned size, align, rank, qualifiers, nonatomic_align;
    bool uns, variadic, prototype, complete;
    bool plain_char, variable_size, array_star, private_quad;
    bool enumeration, fixed_enum, enum_defined;
    Type *base;
    Type *qualified_next;
    Node *variable_bound, *typeof_operand;
    Symbol *runtime_size;
    Scope *parameter_scope;
    size_t length;
    Members members;
};

static inline bool integer_type(const Type *t)
{
    return t && (t->kind == TY_INT || t->kind == TY_BOOL);
}

static inline bool integer128(Type *t)
{
    return t->kind == TY_INT && t->size == 16;
}

typedef struct {
    const char *arch, *display_name;
    bool (*emit)(Context *, FILE *);
    unsigned char_size, short_size, int_size, long_size, long_long_size, pointer_size;
    unsigned long_double_size;
    bool char_unsigned, wchar_unsigned;
} Target;

extern const Target aarch64_linux;
extern const Target x86_64_linux;

unsigned floating_format(const Target *, Type *);
bool binary128(const Target *, Type *);

typedef enum { D_NAME, D_POINTER, D_ARRAY, D_FUNCTION } DeclKind;
struct Decl {
    DeclKind kind;
    Decl *inner;
    const char *name;
    Loc loc;
    Node *bound;
    Node *bit_width;
    Members params;
    Scope *parameter_scope;
    bool variadic, prototype, array_star;
    unsigned qualifiers;
};

enum {
    S_VOID = 1u << 0, S_BOOL = 1u << 1, S_CHAR = 1u << 2, S_SHORT = 1u << 3,
    S_INT = 1u << 4, S_LONG = 1u << 5, S_LLONG = 1u << 6, S_FLOAT = 1u << 7,
    S_DOUBLE = 1u << 8, S_SIGNED = 1u << 9, S_UNSIGNED = 1u << 10,
    S_CONST = 1u << 11, S_TYPEDEF = 1u << 12, S_EXTERN = 1u << 13,
    S_STATIC = 1u << 14, S_AUTO = 1u << 15, S_REGISTER = 1u << 16, S_THREAD = 1u << 17,
    S_VOLATILE = 1u << 19, S_RESTRICT = 1u << 20,
    S_ATOMIC = 1u << 21, S_INLINE = 1u << 22,
    S_ENUM_FORWARD = 1u << 24, S_COMPLEX = 1u << 26,
    S_QUALIFIERS = S_CONST | S_VOLATILE | S_RESTRICT | S_ATOMIC
};

typedef struct {
    unsigned flags;
    Type *type;
    unsigned iso_alignment;
    bool has_alignas, noreturn_specifier;
} Specs;

typedef enum {
    N_INT, N_FLOAT, N_COMPLEX, N_SYMBOL, N_ADDR, N_DEREF, N_MEMBER, N_CAST,
    N_UNARY, N_BINARY, N_ASSIGN, N_UPDATE, N_COND, N_CALL, N_SEQUENCE, N_INIT,
    N_DESIGNATE, N_COMPOUND, N_VA_START, N_VA_ARG, N_VA_END,
    N_BLOCK, N_EXPR, N_DECL, N_IF, N_LOOP, N_DO, N_RETURN, N_BREAK, N_CONTINUE,
    N_SWITCH, N_CASE, N_DEFAULT, N_GOTO, N_LABEL,
    N_ATOMIC
} NodeKind;

enum { DECL_VARIABLY_MODIFIED = 1 };
enum { SUBSCRIPT_ARRAY = 1 };
enum { FLOAT_BITS_LITERAL = 1 };

struct Node {
    NodeKind kind;
    Loc loc;
    Type *type, *operand_type;
    Node *left, *right, *third, *fourth;
    Nodes list;
    Symbol *symbol;
    const Member *member;
    const char *name;
    uint64_t integer, integer_high;
    long double real;
    int op;
    bool postfix;
    unsigned bit, width, flags;
};

struct Symbol {
    const char *name;
    const char *assembly;
    Loc loc;
    Type *type;
    bool local, internal, defined, tentative, is_typedef, enum_constant, read_only, register_storage;
    bool thread_local_storage;
    bool label_referenced;
    bool has_variable_temporary;
    bool iso_external, inline_definition, noreturn;
    unsigned alignment;
    Integer128 enum_value;
    size_t slot;
    const unsigned char *bytes;
    size_t byte_count;
    Node *init, *body;
    Symbol *owner;
    Symbols locals, params, labels;
    Nodes parameter_bounds;
    Symbol *function_name;
};

static inline unsigned symbol_alignment(const Symbol *s)
{
    return s->alignment ? s->alignment : s->type->align;
}

struct Context {
    Arena *arena;
    const Target *target;
    const char *program;
    Scope *scope;
    Macro *macros;
    bool warnings_as_errors, suppress_warnings, syntax_only;
    Dialect dialect;
    bool failed;
    unsigned errors, unique;
    Strings includes, system_includes, macro_options;
    const char *include_path;
    bool in_system_header;
    bool pp_condition;
    bool freestanding;
    Tokens tokens;
    size_t current;
    unsigned enum_tag_context;
    Symbols globals;
    Symbol *function;
    EnumDefinition *enumeration;
    Type *va_list_type;
    const char *date_macro, *time_macro;
    bool function_body;
    Specs declaration;
    const char *input;
};

static inline bool suppress_system_diagnostic(Loc loc)
{
    return loc.system_header;
}

void *alloc(Context *, size_t);
void *grow(Context *, const void *, size_t *, size_t);
char *copy(Context *, const char *, size_t);
#if defined(__GNUC__)
__attribute__((__format__(__printf__, 2, 3)))
#endif
char *format(Context *, const char *, ...);
void release(Context *);
#if defined(__GNUC__)
__attribute__((__format__(__printf__, 3, 4)))
#endif
void error(Context *, Loc, const char *, ...);
void extension(Context *, Loc, const char *);
#if defined(__GNUC__)
__attribute__((__format__(__printf__, 3, 4)))
#endif
void warning(Context *, Loc, const char *, ...);
#if defined(__GNUC__)
__attribute__((__format__(__printf__, 4, 5)))
#endif
void warning_at(Context *, WarningKind, Loc, const char *, ...);
size_t align_to(size_t, size_t);
bool equal(const char *, const char *);

bool scan(Context *, const char *, const char *, size_t, Tokens *);
bool preprocess(Context *, const char *, FILE *, Tokens *);
void write_tokens(Context *, FILE *, Tokens, bool);
bool parse(Context *, Tokens);
void finish_translation_unit(Context *);
void setup_types(Context *);
Builtin builtin_kind(const char *);
Type *type_int(Context *, unsigned rank, bool uns);
Type *type_float(Context *, unsigned);
Type *type_binary128(Context *);
Type *pointer(Context *, Type *);
Type *spec_type(Context *, Specs, Loc);
Type *declaration_type(Context *, Specs, Decl *, Loc);
Type *atomic_type(Context *, Type *, Loc);
Type *apply_decl(Context *, Type *, Decl *);
Specs merge_specs(Context *, Specs, Specs, Loc);
Decl *decl(Context *, DeclKind, Decl *, Loc);
Decl *decl_name(Decl *);
void enter_scope(Context *);
void leave_scope(Context *);
void enter_parameter_scope(Context *);
Decl *finish_parameters(Context *, Decl *);
void add_parameter(Context *, Decl *, Specs, Decl *, Loc);
Type *find_typedef(Context *, const char *);
Type *reference_typedef(Context *, Token);
Node *node(Context *, NodeKind, Loc, Node *, Node *);
Node *integer(Context *, Loc, uint64_t, Type *);
Node *literal(Context *, Token);
Node *strings(Context *, Tokens);
Node *reference(Context *, const char *, Loc);
Node *unary(Context *, int, Node *, Loc);
Node *complex_builtin(Context *, Node *, Node *, Loc);
Node *constant_component(Context *, Node *, bool);
Node *subscript(Context *, Node *, Node *, Loc);
Node *binary(Context *, int, Node *, Node *, Loc);
Node *assign(Context *, int, Node *, Node *, bool, Loc);
Node *convert(Context *, Node *, Type *, Loc);
Node *cast_expression(Context *, Node *, Type *, Loc);
Node *conditional(Context *, Node *, Node *, Node *, Loc);
Node *comma_expression(Context *, Node *, Node *, Loc);
Node *call(Context *, Node *, Nodes, Loc);
Node *field(Context *, Node *, const char *, bool, Loc);
Node *measure(Context *, Type *, bool, Loc);
Node *measure_expression(Context *, Node *, Loc);
Node *measure_type(Context *, Type *, Loc);
Type *typeof_expression(Context *, Node *, bool);
Node *decay(Context *, Node *);
Node *check_return(Context *, Node *, Loc);
bool constant_int(Context *, Node *, uint64_t *);
bool constant_integer(Context *, Node *, Integer128 *);
bool constant_truth(Context *, Node *, bool *);
bool wide_operation(int, WideOperation *);
Type *record_type(Context *, bool, const char *, Members *, Loc);
Node *type_declaration(Context *, Specs, Loc);
void add_member(Context *, Members *, Specs, Decl *, bool parameter, Loc);
unsigned alignment_value(Context *, Node *, Loc);
Node *declare(Context *, Specs, Decl *, Node *, Loc);
void set_initializer(Context *, Node *, Node *);
Node *compound_literal(Context *, Type *, Nodes, Loc);
Node *generic_selection(Context *, Node *, Nodes, Loc);
Node *va_argument(Context *, Node *, Type *, Loc);
Node *member_offset(Context *, Type *, Node *, Loc);
Type *unqualified_type(Context *, Type *);
Node *labeled_statement(Context *, const char *, Node *, bool, Loc);
bool address_constant(Context *, Node *, Symbol **, uint64_t *);
Node *begin_function(Context *, Specs, Decl *, Loc);
void end_function(Context *, Node *);
void define_enumerator(Context *, const char *, Node *, Loc);
Type *enum_type(Context *, const char *, Type *, bool, Loc);
void begin_enum(Context *, const char *, Type *, Loc);
Type *end_enum(Context *);
bool scalar(Type *);
bool aggregate(Type *);
static inline bool indexed_elements(Type *t)
{
    return t->kind == TY_ARRAY;
}

static inline bool address_value(Type *t)
{
    return t->kind == TY_COMPLEX || aggregate(t);
}
bool same_type(Type *, Type *);
bool function_noreturn(const Symbol *);

typedef enum {
    I_IMMEDIATE, I_REAL, I_ADDRESS, I_LOAD, I_STORE, I_COPY, I_CAST, I_UNARY, I_BINARY,
    I_LABEL, I_JUMP, I_ZERO, I_CALL, I_RETURN, I_MEMCOPY, I_MEMZERO, I_VA_START, I_VA_ARG,
    I_BITLOAD, I_BITSTORE, I_STACK_SAVE, I_STACK_ALLOC, I_STACK_RESTORE, I_TRAP
} Opcode;
typedef VECTOR(size_t) Values;
typedef VECTOR(Type *) Types;
typedef struct {
    Opcode code;
    Loc loc;
    size_t dest, a, b, label;
    int op;
    uint64_t immediate, immediate_high;
    long double real;
    unsigned bit, width;
    Type *type, *source_type;
    Symbol *symbol;
    Values args;
    Types arg_types;
} Inst;
typedef VECTOR(Inst) Instructions;
typedef struct { Type *type; unsigned alignment; } FrameSlot;
typedef struct {
    Symbol *function;
    VECTOR(FrameSlot) slots;
    Instructions instructions;
} FunctionIR;

bool lower(Context *, Symbol *, FunctionIR *);
size_t layout_frame_slot(size_t *, FrameSlot);
bool emit_aarch64(Context *, FILE *);
bool emit_x86_64(Context *, FILE *);
uint64_t float_bits(long double, unsigned format);
bool real_constant(Context *, Node *, long double *);
bool quad_constant(Context *, Node *, Integer128 *);
bool extended_float_bits(Context *, long double, uint64_t bits[2], Loc);
void emit_static_data(Context *, FILE *, Symbol *);
bool symbol_may_be_preempted(const Symbol *);
void emit_function_entry(Context *, FILE *, Symbol *);

#endif
