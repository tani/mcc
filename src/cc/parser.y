%code top {
/* Keep the initial parser stack bounded; Bison grows it for deep input. */
#define YYINITDEPTH 128
}
%code requires {
#include "compiler.h"
typedef struct { Type *type; unsigned alignment; bool has_alignas; } ParsedTypeName;
#define YYLLOC_DEFAULT(Current, Rhs, N) do { \
    (Current) = YYRHSLOC(Rhs, (N) ? 1 : 0); \
    if (N) { \
        (Current).end_line = YYRHSLOC(Rhs, N).end_line; \
        (Current).end_column = YYRHSLOC(Rhs, N).end_column; \
    } \
} while (0)
}
%code {
#include <string.h>

static int yylex(YYSTYPE *, Loc *, Context *);
static int identifier_token(Context *, Token);
static Type *ordinary_type_name(Context *c, ParsedTypeName name, Loc loc)
{
    if (name.has_alignas)
        error(c, loc, "_Alignas is not permitted in a type name");
    return name.type;
}
#define LEAVE_SCOPE() do { \
    leave_scope(c); \
    if (yychar == IDENT || yychar == TYPE_NAME || yychar == TYPE_LABEL) { \
        yychar = identifier_token(c, yylval.token); \
        YY_LAC_DISCARD("scope changed"); \
    } \
} while (0)
static void yyerror(Loc *loc, Context *c, const char *message)
{
    error(c, *loc, "%s", message);
}

static const char *assertion_text(Context *c, Node *message)
{
    if (!message || message->kind != N_SYMBOL || !message->symbol || !message->symbol->bytes)
        return "";
    Symbol *string = message->symbol;
    unsigned width = message->type->base->size;
    char *text = alloc(c, string->byte_count * 4 + 1);
    size_t out = 0;
    for (size_t i = 0; i + width < string->byte_count; i += width) {
        unsigned value = 0;
        for (unsigned j = 0; j < width; j++)
            value |= (unsigned)string->bytes[i + j] << (8 * j);
        if (value < 32 || value == 127) {
            text[out++] = '\\';
            text[out++] = (char)('0' + (value >> 6));
            text[out++] = (char)('0' + ((value >> 3) & 7));
            text[out++] = (char)('0' + (value & 7));
        } else if (value < 128 || width == 1) {
            text[out++] = (char)value;
        }
    }
    text[out] = 0;
    return text;
}

static Specs combine_specs(Context *c, Specs a, Specs b, Loc loc)
{
    unsigned storage = S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER | S_THREAD;
    if (a.flags & b.flags & storage)
        error(c, loc, "duplicate storage-class specifier");
    return (Specs){
        .flags = a.flags | b.flags,
        .type = a.type ? a.type : b.type,
        .record_tag = a.record_tag ? a.record_tag : b.record_tag,
        .record_tag_union = a.record_tag ? a.record_tag_union : b.record_tag_union,
        .enum_reference = a.enum_reference || b.enum_reference,
        .iso_alignment = a.iso_alignment > b.iso_alignment ? a.iso_alignment : b.iso_alignment,
        .has_alignas = a.has_alignas || b.has_alignas,
        .noreturn_specifier = a.noreturn_specifier || b.noreturn_specifier,
        .anonymous_record_specifier = a.anonymous_record_specifier || b.anonymous_record_specifier,
        .anonymous_record_declares_tag = a.anonymous_record_declares_tag || b.anonymous_record_declares_tag,
        .typedef_name_specifier = a.typedef_name_specifier || b.typedef_name_specifier,
        .atomic_type_specifier = a.atomic_type_specifier || b.atomic_type_specifier,
        .atomic_declares_tag = a.atomic_declares_tag || b.atomic_declares_tag,
        .alignment_declares_tag = a.alignment_declares_tag || b.alignment_declares_tag
    };
}

}
%define api.pure full
%define api.location.type {Loc}
%define parse.error detailed
%define parse.lac full
%locations
%param { Context *c }
%initial-action { @$ = (Loc){.file = c->input, .line = 1, .column = 1,
                             .end_line = 1, .end_column = 1}; }

%union {
    Token token;
    const char *name;
    unsigned flags;
    int op;
    Node *node;
    Nodes nodes;
    Tokens tokens;
    Type *type;
    ParsedTypeName type_name;
    Decl *decl;
    Specs specs;
    Members members;
    Decls decls;
    bool flag;
}

%token <token> IDENT TYPE_NAME TYPE_LABEL NUMBER_TOKEN STRING_TOKEN CHAR_TOKEN
%token VOID BOOL CHAR SHORT INT LONG FLOAT DOUBLE SIGNED UNSIGNED COMPLEX
%token <token> INTERNAL_FLOAT128
%token COMPLEX_BUILTIN COMPLEX_UNIT NAN_LITERAL
%token TYPEDEF EXTERN STATIC AUTO REGISTER CONST VOLATILE RESTRICT INLINE NORETURN THREAD_LOCAL
%token ATOMIC_TYPE ATOMIC_QUALIFIER
%token STRUCT UNION ENUM
%token IF ELSE WHILE DO FOR RETURN BREAK CONTINUE SWITCH CASE DEFAULT GOTO
%token SIZEOF ALIGNAS ALIGNOF STATIC_ASSERT GENERIC VA_ARG OFFSETOF
%token INC DEC ARROW AND OR SHL SHR EQ NE LE GE ELLIPSIS
%token ADD_ASSIGN SUB_ASSIGN MUL_ASSIGN DIV_ASSIGN MOD_ASSIGN
%token SHL_ASSIGN SHR_ASSIGN AND_ASSIGN XOR_ASSIGN OR_ASSIGN
%precedence TYPE_NAME
%precedence PREFER_TYPE
%precedence IF_WITHOUT_ELSE
%precedence ELSE

%type <name> name label_name tag_opt
%type <flags> mod_flags builtin alignment_intro atomic_intro
%type <specs> specs declaration_head enum_spec mods mod builtin_list internal_float alignas_spec atomic_spec
%type <specs> record_intro record
%type <decl> declarator direct_declarator pointers abstract_opt abstract_declarator direct_abstract
%type <decl> brackets parameters parameter_list old_identifier_list function_parameters member_declarator
%type <decls> member_declarators
%type <type_name> type_name
%type <flags> record_kind
%type <flags> quals qualifier
%type <members> member_list member_declaration
%type <node> compound block_item declaration init_declarators initialized declared initializer function_definition
%type <node> statement statement_body scoped_statement if_head while_head switch_head expression expression_opt assignment_opt assignment conditional logical_or logical_and
%type <node> bit_or bit_xor bit_and equality relation shift additive multiplicative cast unary
%type <node> postfix primary string_list for_init
%type <tokens> string_tokens
%type <node> initializer_item designator designators array_designator
%type <node> generic_association generic_control offset_path offset_tail
%type <nodes> block_items arguments arguments_opt initializer_list braced_list generic_associations
%type <op> assignment_op unary_op

%%

translation_unit:
    %empty
  | translation_unit external
  ;

external:
    declaration
  | function_definition
  | static_assertion
  ;

function_definition:
    declaration_head declarator { begin_old_parameters(c, $1, $2, @2); }
    old_declarations { finish_old_parameters(c); $<node>$ = begin_function(c, $1, $2, @2); }
    compound { end_function(c, $6); $$ = $<node>5; }
  ;

old_declarations:
    %empty
  | old_declarations old_declaration
  ;

old_declaration:
    specs { c->declaration = $1; } old_declarators ';'
  ;

old_declarators:
    declarator { declare_old_parameter(c, c->declaration, $1, @1); }
  | old_declarators ',' declarator { declare_old_parameter(c, c->declaration, $3, @3); }
  ;

static_assertion:
    STATIC_ASSERT '(' conditional ',' string_list ')' ';' {
      bool value;
      if (!integer_constant_operands(c, $3) || !constant_truth(c, $3, &value))
        error(c, @3, "static assertion requires an integer constant expression");
      else if (!value)
        error(c, @3, "static assertion failed: %s", assertion_text(c, $5));
    }
  ;

declaration_head:
    specs { c->declaration = $1; $$ = $1; }
  ;

declaration:
    declaration_head init_declarators ';' { $$ = $2; }
  | declaration_head ';' {
      Specs specs = $1;
      if (specs.has_alignas)
        warning(c, @1, "_Alignas has no effect in an empty declaration");
      $$ = type_declaration(c, specs, @1);
    }

  ;

init_declarators:
    initialized { $$ = node(c, N_SEQUENCE, @1, NULL, NULL); PUSH(c, $$->list, $1); }
  | init_declarators ',' initialized { $$ = $1; PUSH(c, $$->list, $3); }
  ;

declared:
    declarator { $$ = declare(c, c->declaration, $1, NULL, @1); }
  ;

initialized:
    declared { $$ = $1; finish_declaration(c, $$); }
  | declared '=' initializer { $$ = $1; set_initializer(c, $$, $3); }
  ;

initializer:
    assignment
  | braced_list { $$ = node(c, N_INIT, @1, NULL, NULL); $$->list = $1; }
  ;

braced_list:
    '{' initializer_list '}' { $$ = $2; }
  | '{' initializer_list ',' '}' { $$ = $2; }
  ;

initializer_list:
    initializer_item { $$ = (Nodes){0}; PUSH(c, $$, $1); }
  | initializer_list ',' initializer_item { $$ = $1; PUSH(c, $$, $3); }
  ;

initializer_item:
    initializer
  | designators '=' initializer { $$ = node(c, N_DESIGNATE, @1, $1, $3); }

  ;

designators:
    designator
  | designator designators { $$ = $1; $$->right = $2; }
  ;

designator:
    '.' name { $$ = node(c, N_DESIGNATE, @1, NULL, NULL); $$->name = $2; }
  | array_designator
  ;

array_designator:
    '[' conditional ']' { $$ = node(c, N_DESIGNATE, @1, $2, NULL); }

  ;

specs:
    mods builtin_list { $$ = combine_specs(c, $1, $2, @2); }
  | mods TYPE_NAME mods {
      $$ = combine_specs(c, $1, $3, @3);
      $$.type = reference_typedef(c, $2);
      $$.typedef_name_specifier = true;
    }
  | mods record mods { $$ = combine_specs(c, combine_specs(c, $1, $2, @2), $3, @3); }
  | mods enum_spec mods { $$ = combine_specs(c, combine_specs(c, $1, $2, @2), $3, @3); }
  | mods atomic_spec mods {
      $$ = combine_specs(c, combine_specs(c, $1, $2, @2), $3, @3);
    }
  ;

atomic_intro:
    ATOMIC_TYPE '(' { $$ = c->tag_declarations; }
  ;

atomic_spec:
    atomic_intro type_name ')' {
      $$ = (Specs){.type = atomic_type(c, ordinary_type_name(c, $2, @2), @1), .atomic_type_specifier = true,
                   .atomic_declares_tag = c->tag_declarations != $1};
    }
  ;

unevaluated_operand:
    %empty
  ;

mods:
    %empty %prec PREFER_TYPE { $$ = (Specs){0}; }
  | mods mod { $$ = combine_specs(c, $1, $2, @2); }
  ;

mod:
    mod_flags { $$ = (Specs){.flags = $1}; }
  | alignas_spec
  | NORETURN { $$ = (Specs){.noreturn_specifier = true}; }
  ;

alignment_intro:
    ALIGNAS '(' { $$ = c->tag_declarations; }
  ;

alignas_spec:
    alignment_intro type_name ')' {
      $$ = (Specs){.has_alignas = true, .alignment_declares_tag = c->tag_declarations != $1,
                   .iso_alignment = alignment_value(c, measure(c, ordinary_type_name(c, $2, @2), true, @2), @2)};
    }
  | alignment_intro conditional ')' {
      $$ = (Specs){.has_alignas = true, .alignment_declares_tag = c->tag_declarations != $1,
                   .iso_alignment = alignment_value(c, $2, @2)};
    }
  ;

mod_flags:
    CONST { $$ = S_CONST; }
  | ATOMIC_QUALIFIER { $$ = S_ATOMIC; }
  | VOLATILE { $$ = S_VOLATILE; }
  | RESTRICT { $$ = S_RESTRICT; }
  | INLINE { $$ = S_INLINE; }
  | TYPEDEF { $$ = S_TYPEDEF; }
  | STATIC { $$ = S_STATIC; }
  | EXTERN { $$ = S_EXTERN; }
  | AUTO { $$ = S_AUTO; }
  | REGISTER { $$ = S_REGISTER; }
  | THREAD_LOCAL { $$ = S_THREAD; }
  ;

builtin_list:
    builtin { $$ = (Specs){.flags = $1}; }
  | internal_float
  | builtin_list builtin { $$ = merge_specs(c, $1, (Specs){.flags = $2}, @2); }
  | builtin_list internal_float { $$ = merge_specs(c, $1, $2, @2); }
  | builtin_list mod { $$ = combine_specs(c, $1, $2, @2); }
  ;

internal_float:
    INTERNAL_FLOAT128 {
      $$ = (Specs){.type = type_binary128(c)};
    }
  ;

builtin:
    VOID { $$ = S_VOID; }
  | BOOL { $$ = S_BOOL; }
  | CHAR { $$ = S_CHAR; }
  | SHORT { $$ = S_SHORT; }
  | INT { $$ = S_INT; }
  | LONG { $$ = S_LONG; }
  | FLOAT { $$ = S_FLOAT; }
  | DOUBLE { $$ = S_DOUBLE; }
  | COMPLEX { $$ = S_COMPLEX; }
  | SIGNED { $$ = S_SIGNED; }
  | UNSIGNED { $$ = S_UNSIGNED; }
  ;

name:
    IDENT { $$ = $1.text; }
  | TYPE_NAME { $$ = $1.text; }
  | TYPE_LABEL { $$ = $1.text; }
  ;

label_name:
    IDENT { $$ = $1.text; }
  | TYPE_LABEL { $$ = $1.text; }
  ;

record_kind:
    STRUCT { $$ = 0; }
  | UNION { $$ = 1; }
  ;

record_intro:
    record_kind { $$ = (Specs){.flags = $1}; }
  ;

tag_opt:
    %empty { $$ = NULL; }
  | name
  ;

record:
    record_intro name {
      $$ = (Specs){.type = record_reference(c, $1.flags & 1, $2, @2),
                   .record_tag = $2, .record_tag_union = $1.flags & 1};
    }
  | record_intro tag_opt '{' {
      begin_record_definition(c, $1.flags & 1, $2, @2);
      $<flags>$ = c->tag_declarations;
    }
    member_list '}' {
      Loc loc = @1;
      $$ = (Specs){.type = record_type(c, $1.flags & 1, $2, &$5, loc),
                   .anonymous_record_specifier = !$2,
                   .anonymous_record_declares_tag = c->tag_declarations != $<flags>4};
    }
  ;

member_list:
    member_declaration { $$ = $1; }
  | member_list member_declaration {
      $$ = $1;
      for (size_t i = 0; i < $2.len; i++)
        PUSH(c, $$, $2.data[i]);
    }
  ;

member_declaration:
    specs member_declarators ';' {
      $$ = (Members){0};
      for (size_t i = 0; i < $2.len; i++)
        add_member(c, &$$, $1, $2.data[i], false, @2);
    }
  | TYPE_LABEL member_declarators ';' {
      $$ = (Members){0};
      Specs spec = {.type = reference_typedef(c, $1)};
      for (size_t i = 0; i < $2.len; i++)
        add_member(c, &$$, spec, $2.data[i], false, @2);
    }
  | specs ';' {
      $$ = (Members){0};
      if (!$1.anonymous_record_specifier)
        error(c, @1, "member without a declarator requires an anonymous struct or union specifier");
      else
        add_member(c, &$$, $1, NULL, false, @1);
    }
  | static_assertion { $$ = (Members){0}; }
  ;

member_declarators:
    member_declarator { $$ = (Decls){0}; PUSH(c, $$, $1); }
  | member_declarators ',' member_declarator { $$ = $1; PUSH(c, $$, $3); }
  ;

member_declarator:
    declarator
  | declarator ':' conditional { $$ = $1; $$->bit_width = $3; }
  | ':' conditional {
      $$ = decl(c, D_NAME, NULL, @1);
      $$->bit_width = $2;
    }
  ;

enum_spec:
    ENUM name {
      $$ = (Specs){.type = enum_type(c, $2, false, @2), .enum_reference = true};
    }
  | enum_definition_head enumerators optional_comma '}' {
      $$ = (Specs){.type = end_enum(c)};
    }
  ;

enum_definition_head:
    ENUM '{' { begin_enum(c, NULL, @1); }
  | ENUM name '{' { begin_enum(c, $2, @1); }
  ;

optional_comma:
    %empty
  | ','
  ;

enumerators:
    enumerator
  | enumerators ',' enumerator
  ;

enumerator:
    name { define_enumerator(c, $1, NULL, @1); }
  | name '=' conditional { define_enumerator(c, $1, $3, @1); }
  ;

pointers:
    '*' quals {
      $$ = decl(c, D_POINTER, NULL, @1);
      $$->qualifiers = $2;
    }
  | '*' quals pointers {
      $$ = decl(c, D_POINTER, $3, @1);
      $$->qualifiers = $2;
    }
  ;

quals:
    %empty { $$ = 0; }
  | quals qualifier { $$ = $1 | $2; }
  ;

qualifier:
    CONST { $$ = S_CONST; }
  | VOLATILE { $$ = S_VOLATILE; }
  | RESTRICT { $$ = S_RESTRICT; }
  | ATOMIC_QUALIFIER { $$ = S_ATOMIC; }
  ;

declarator:
    direct_declarator
  | pointers direct_declarator {
      $$ = $1;
      Decl *end = $$;
      while (end->inner) end = end->inner;
      end->inner = $2;
    }
  ;

direct_declarator:
    name { $$ = decl(c, D_NAME, NULL, @1); $$->name = $1; }
  | '(' declarator ')' { $$ = $2; }
  | direct_declarator brackets { $$ = $2; $$->inner = $1; }
  | direct_declarator function_parameters { $$ = $2; $$->inner = $1; }
  | direct_declarator '(' parameter_scope old_identifier_list ')' {
      $$ = finish_parameters(c, $4); $$->inner = $1;
    }
  ;

function_parameters:
    '(' parameter_scope parameters ')' { $$ = finish_parameters(c, $3); }
  ;

parameter_scope:
    %empty %prec PREFER_TYPE { enter_parameter_scope(c); }
  ;

parameters:
    %empty { $$ = decl(c, D_FUNCTION, NULL, @$); }
  | parameter_list
  | parameter_list ',' ELLIPSIS { $$ = $1; $$->variadic = true; }
  ;

old_identifier_list:
    IDENT {
      $$ = decl(c, D_FUNCTION, NULL, @1); $$->old_style = true;
      add_old_parameter(c, $$, $1);
    }
  | old_identifier_list ',' IDENT { $$ = $1; add_old_parameter(c, $$, $3); }
  ;

parameter_list:
    specs declarator {
      $$ = decl(c, D_FUNCTION, NULL, @1); $$->prototype = true;
      add_parameter(c, $$,  $1, $2, @2);
    }
  | specs abstract_opt {
      $$ = decl(c, D_FUNCTION, NULL, @1); $$->prototype = true;
      add_parameter(c, $$, $1, $2, @2);
    }
  | parameter_list ',' specs declarator {
      $$ = $1;
      add_parameter(c, $$, $3, $4, @4);
    }
  | parameter_list ',' specs abstract_opt { $$ = $1; add_parameter(c, $$, $3, $4, @4); }
  ;

abstract_opt:
    %empty { $$ = NULL; }
  | abstract_declarator
  ;

abstract_declarator:
    direct_abstract
  | pointers
  | pointers direct_abstract {
      $$ = $1;
      Decl *end = $$;
      while (end->inner) end = end->inner;
      end->inner = $2;
    }
  ;

direct_abstract:
    '(' abstract_declarator ')' { $$ = $2; }
  | brackets
  | direct_abstract brackets { $$ = $2; $$->inner = $1; }
  | function_parameters
  | direct_abstract function_parameters { $$ = $2; $$->inner = $1; }
  ;

brackets:
    '[' quals assignment_opt ']' {
      $$ = decl(c, D_ARRAY, NULL, @1);
      $$->bound = $3; $$->qualifiers = $2;
    }
  | '[' quals STATIC quals assignment ']' {
      if ($2 && $4)
        error(c, @3, "array parameter qualifiers must be on one side of static");
      $$ = decl(c, D_ARRAY, NULL, @1);
      $$->bound = $5; $$->qualifiers = $2 | $4; $$->array_static = true;
    }
  | '[' quals '*' ']' {
      $$ = decl(c, D_ARRAY, NULL, @1); $$->array_star = true;
      $$->qualifiers = $2;
    }
  ;

type_name:
    specs abstract_opt {
      if ($1.noreturn_specifier)
        error(c, @1, "_Noreturn is not permitted in a type name");
      if ($1.flags & (S_TYPEDEF | S_EXTERN | S_STATIC | S_AUTO | S_REGISTER | S_THREAD | S_INLINE))
        error(c, @1, "storage class or function specifier is not permitted in a type name");
      $$ = (ParsedTypeName){declaration_type(c, $1, $2, @1), $1.iso_alignment, $1.has_alignas};
    }
  ;

compound:
    '{' { if (c->function_body) c->function_body = false; else enter_scope(c); }
    block_items '}' {
      $$ = node(c, N_BLOCK, @1, NULL, NULL); $$->list = $3; LEAVE_SCOPE();
    }
  ;

block_items:
    %empty { $$ = (Nodes){0}; }
  | block_items block_item { $$ = $1; if ($2) PUSH(c, $$, $2); }
  ;

block_item:
    declaration
  | statement_body
  | static_assertion { $$ = NULL; }
  ;

for_init:
    expression_opt ';' { $$ = node(c, N_EXPR, @1, $1, NULL); }
  | declaration { check_for_declaration(c, @1); $$ = $1; }
  | static_assertion { check_for_declaration(c, @1); $$ = NULL; }
  ;

statement:
    statement_body
  ;

scoped_statement:
    { enter_scope(c); } statement {
      LEAVE_SCOPE();
      $$ = node(c, N_BLOCK, @2, NULL, NULL); PUSH(c, $$->list, $2);
    }
  ;

if_head:
    IF { enter_scope(c); } '(' expression ')' { $$ = $4; }
  ;

while_head:
    WHILE { enter_scope(c); } '(' expression ')' { $$ = $4; }
  ;

switch_head:
    SWITCH { enter_scope(c); } '(' expression ')' { $$ = $4; }
  ;

statement_body:
    compound
  | expression_opt ';' { $$ = node(c, N_EXPR, @1, $1, NULL); }
  | RETURN expression_opt ';' { $$ = node(c, N_RETURN, @1, check_return(c, $2, @1), NULL); }
  | if_head scoped_statement %prec IF_WITHOUT_ELSE {
      $$ = node(c, N_IF, @1, $1, $2); LEAVE_SCOPE();
    }
  | if_head scoped_statement ELSE scoped_statement {
      $$ = node(c, N_IF, @1, $1, $2); $$->third = $4; LEAVE_SCOPE();
    }
  | while_head scoped_statement { $$ = node(c, N_LOOP, @1, $1, $2); LEAVE_SCOPE(); }
  | DO { enter_scope(c); } scoped_statement WHILE '(' expression ')' ';' {
      $$ = node(c, N_DO, @1, $6, $3); LEAVE_SCOPE();
    }
  | FOR '(' { enter_scope(c); } for_init expression_opt ';' expression_opt ')' scoped_statement {
      $$ = node(c, N_LOOP, @1, $5, $9); $$->third = $7; $$->fourth = $4;
      LEAVE_SCOPE();
    }
  | switch_head scoped_statement {
      $$ = node(c, N_SWITCH, @1, $1, $2); LEAVE_SCOPE();
    }
  | CASE conditional ':' statement { $$ = node(c, N_CASE, @1, $2, $4); }
  | DEFAULT ':' statement { $$ = node(c, N_DEFAULT, @1, NULL, $3); }
  | BREAK ';' { $$ = node(c, N_BREAK, @1, NULL, NULL); }
  | CONTINUE ';' { $$ = node(c, N_CONTINUE, @1, NULL, NULL); }
  | GOTO name ';' { $$ = labeled_statement(c, $2, NULL, false, @2); }
  | label_name ':' statement { $$ = labeled_statement(c, $1, $3, true, @1); }
  ;

expression_opt:
    %empty { $$ = NULL; }
  | expression
  ;

assignment_opt:
    %empty { $$ = NULL; }
  | assignment
  ;

expression:
    assignment
  | expression ',' assignment { $$ = comma_expression(c, $1, $3, @2); }
  ;

assignment:
    conditional
  | unary assignment_op assignment { $$ = assign(c, $2, $1, $3, false, @2); }
  ;

assignment_op:
    '=' { $$ = '='; } | ADD_ASSIGN { $$ = '+'; } | SUB_ASSIGN { $$ = '-'; }
  | MUL_ASSIGN { $$ = '*'; } | DIV_ASSIGN { $$ = '/'; } | MOD_ASSIGN { $$ = '%'; }
  | SHL_ASSIGN { $$ = SHL; } | SHR_ASSIGN { $$ = SHR; } | AND_ASSIGN { $$ = '&'; }
  | XOR_ASSIGN { $$ = '^'; } | OR_ASSIGN { $$ = '|'; }
  ;

conditional:
    logical_or
  | logical_or '?' expression ':' conditional { $$ = conditional(c, $1, $3, $5, @2); }
  ;

logical_or:
    logical_and
  | logical_or OR logical_and { $$ = binary(c, OR, $1, $3, @2); }
  ;

logical_and:
    bit_or
  | logical_and AND bit_or { $$ = binary(c, AND, $1, $3, @2); }
  ;

bit_or:
    bit_xor
  | bit_or '|' bit_xor { $$ = binary(c, '|', $1, $3, @2); }
  ;

bit_xor:
    bit_and
  | bit_xor '^' bit_and { $$ = binary(c, '^', $1, $3, @2); }
  ;

bit_and:
    equality
  | bit_and '&' equality { $$ = binary(c, '&', $1, $3, @2); }
  ;

equality:
    relation
  | equality EQ relation { $$ = binary(c, EQ, $1, $3, @2); }
  | equality NE relation { $$ = binary(c, NE, $1, $3, @2); }
  ;

relation:
    shift
  | relation '<' shift { $$ = binary(c, '<', $1, $3, @2); }
  | relation '>' shift { $$ = binary(c, '>', $1, $3, @2); }
  | relation LE shift { $$ = binary(c, LE, $1, $3, @2); }
  | relation GE shift { $$ = binary(c, GE, $1, $3, @2); }
  ;

shift:
    additive
  | shift SHL additive { $$ = binary(c, SHL, $1, $3, @2); }
  | shift SHR additive { $$ = binary(c, SHR, $1, $3, @2); }
  ;

additive:
    multiplicative
  | additive '+' multiplicative { $$ = binary(c, '+', $1, $3, @2); }
  | additive '-' multiplicative { $$ = binary(c, '-', $1, $3, @2); }
  ;

multiplicative:
    cast
  | multiplicative '*' cast { $$ = binary(c, '*', $1, $3, @2); }
  | multiplicative '/' cast { $$ = binary(c, '/', $1, $3, @2); }
  | multiplicative '%' cast { $$ = binary(c, '%', $1, $3, @2); }
  ;

cast:
    unary
  | '(' type_name ')' cast { $$ = cast_expression(c, $4, ordinary_type_name(c, $2, @2), @1); }
  ;

unary:
    postfix
  | INC unary { $$ = assign(c, '+', $2, integer(c, @1, 1, type_int(c, 3, false)), false, @1); }
  | DEC unary { $$ = assign(c, '-', $2, integer(c, @1, 1, type_int(c, 3, false)), false, @1); }
  | unary_op cast { $$ = unary(c, $1, $2, @1); }
  | SIZEOF unevaluated_operand unary {
      if ($3->width) error(c, @1, "sizeof cannot be applied to a bit-field");
      $$ = measure_expression(c, $3, @1);
    }
  | SIZEOF unevaluated_operand '(' type_name ')' {
      $$ = measure_type(c, ordinary_type_name(c, $4, @4), @1);
    }
  | ALIGNOF unevaluated_operand '(' type_name ')' {
      $$ = measure(c, ordinary_type_name(c, $4, @4), true, @1);

    }
  ;

unary_op:
    '&' { $$ = '&'; } | '*' { $$ = '*'; } | '+' { $$ = '+'; }
  | '-' { $$ = '-'; } | '~' { $$ = '~'; } | '!' { $$ = '!'; }
  ;

postfix:
    primary
  | '(' type_name ')' braced_list { $$ = compound_literal(c, $2.type, $2.alignment, $4, @1); }
  | postfix '[' expression ']' { $$ = subscript(c, $1, $3, @2); }
  | postfix '(' arguments_opt ')' { $$ = call(c, $1, $3, @2); }
  | postfix '.' name { $$ = field(c, $1, $3, false, @3); }
  | postfix ARROW name { $$ = field(c, $1, $3, true, @3); }
  | postfix INC { $$ = assign(c, '+', $1, integer(c, @2, 1, type_int(c, 3, false)), true, @2); }
  | postfix DEC { $$ = assign(c, '-', $1, integer(c, @2, 1, type_int(c, 3, false)), true, @2); }
  ;

arguments_opt:
    %empty { $$ = (Nodes){0}; }
  | arguments
  ;

arguments:
    assignment { $$ = (Nodes){0}; PUSH(c, $$, $1); }
  | arguments ',' assignment { $$ = $1; PUSH(c, $$, $3); }
  ;

primary:
    IDENT { $$ = reference(c, $1.text, @1); }
  | NUMBER_TOKEN { $$ = literal(c, $1); }
  | NAN_LITERAL {
      $$ = node(c, N_FLOAT, @1, NULL, NULL);
      $$->type = type_float(c, 4);
      $$->integer = 0x7fc00000u;
      $$->flags = FLOAT_BITS_LITERAL;
    }
  | COMPLEX_UNIT { $$ = complex_unit(c, @1); }
  | CHAR_TOKEN { $$ = literal(c, $1); }
  | string_list
  | '(' expression ')' { $$ = $2; }
  | GENERIC '(' generic_control ',' generic_associations ')' { $$ = generic_selection(c, $3, $5, @1); }
  | VA_ARG '(' assignment ',' type_name ')' { $$ = va_argument(c, $3, ordinary_type_name(c, $5, @5), @1); }
  | OFFSETOF '(' type_name ',' offset_path ')' { $$ = member_offset(c, ordinary_type_name(c, $3, @3), $5, @1); }
  | COMPLEX_BUILTIN '(' assignment ',' assignment ')' { $$ = complex_builtin(c, $3, $5, @1); }
  ;

offset_path:
    name offset_tail {
      $$ = node(c, N_DESIGNATE, @1, NULL, $2);
      $$->name = $1;
    }
  ;

offset_tail:
    %empty { $$ = NULL; }
  | '.' offset_path { $$ = $2; }
  | '[' conditional ']' offset_tail { $$ = node(c, N_DESIGNATE, @1, $2, $4); }
  ;

generic_control:
    unevaluated_operand assignment { $$ = $2; }
  ;

generic_associations:
    generic_association { $$ = (Nodes){0}; PUSH(c, $$, $1); }
  | generic_associations ',' generic_association { $$ = $1; PUSH(c, $$, $3); }
  ;

generic_association:
    type_name ':' assignment { $$ = node(c, N_EXPR, @1, $3, NULL); $$->type = ordinary_type_name(c, $1, @1); }
  | DEFAULT ':' assignment { $$ = node(c, N_EXPR, @1, $3, NULL); }
  ;

string_list:
    STRING_TOKEN { $$ = strings(c, (Tokens){.data = &$1, .len = 1}); }
  | string_tokens { $$ = strings(c, $1); }
  ;

string_tokens:
    STRING_TOKEN STRING_TOKEN { $$ = (Tokens){0}; PUSH(c, $$, $1); PUSH(c, $$, $2); }
  | string_tokens STRING_TOKEN { $$ = $1; PUSH(c, $$, $2); }
  ;

%%
static int identifier_token(Context *c, Token t)
{
    if (!find_typedef(c, t.text))
        return IDENT;
    if (c->current < c->tokens.len && equal(c->tokens.data[c->current].text, ":")) {
        const char *previous = c->current >= 2 ? c->tokens.data[c->current - 2].text : "";
        if (equal(previous, ";") || equal(previous, "{") || equal(previous, "}") ||
            equal(previous, ":") || equal(previous, ")") || equal(previous, "else") ||
            equal(previous, "do"))
            return TYPE_LABEL;
    }
    return TYPE_NAME;
}

static int read_token(YYSTYPE *value, Loc *loc, Context *c)
{
    Token t;
    for (;;) {
        if (c->current >= c->tokens.len)
            return 0;
        t = c->tokens.data[c->current++];
        if (t.kind != PRAGMA_UNKNOWN)
            break;
    }
    *loc = t.loc;
    if (t.macro_origin && t.macro_system_header)
        loc->system_header = true;
    value->token = t;
    if (t.kind == NUMBER) return NUMBER_TOKEN;
    if (t.kind == STRING) return STRING_TOKEN;
    if (t.kind == CHARACTER) return CHAR_TOKEN;
    if (t.kind == WORD) {
        if (equal(t.text, "__mcc_nan"))
            return NAN_LITERAL;
        if (equal(t.text, "__mcc_complex_i"))
            return COMPLEX_UNIT;
        if (equal(t.text, "__mcc_float128"))
            return INTERNAL_FLOAT128;
        if (equal(t.text, "_Atomic"))
            return c->current < c->tokens.len && equal(c->tokens.data[c->current].text, "(") ?
                   ATOMIC_TYPE : ATOMIC_QUALIFIER;
        switch (builtin_kind(t.text)) {
        case BUILTIN_VA_ARG: return VA_ARG;
        case BUILTIN_OFFSETOF: return OFFSETOF;
        case BUILTIN_COMPLEX: return COMPLEX_BUILTIN;
        default: break;
        }
    }
    static const struct { const char *name; int code; } words[] = {
        {"void", VOID}, {"_Bool", BOOL}, {"char", CHAR}, {"short", SHORT},
        {"int", INT}, {"long", LONG}, {"float", FLOAT}, {"double", DOUBLE},
        {"_Complex", COMPLEX},
        {"signed", SIGNED}, {"unsigned", UNSIGNED}, {"typedef", TYPEDEF},
        {"extern", EXTERN}, {"static", STATIC}, {"auto", AUTO}, {"register", REGISTER},
        {"const", CONST}, {"volatile", VOLATILE}, {"restrict", RESTRICT},
        {"inline", INLINE},
        {"_Noreturn", NORETURN}, {"_Thread_local", THREAD_LOCAL},
        {"struct", STRUCT}, {"union", UNION}, {"enum", ENUM},
        {"if", IF}, {"else", ELSE}, {"while", WHILE}, {"do", DO}, {"for", FOR},
        {"return", RETURN}, {"break", BREAK}, {"continue", CONTINUE},
        {"switch", SWITCH}, {"case", CASE}, {"default", DEFAULT}, {"goto", GOTO},
        {"sizeof", SIZEOF}, {"_Alignas", ALIGNAS}, {"_Alignof", ALIGNOF}, {"_Static_assert", STATIC_ASSERT},
        {"_Generic", GENERIC},
        {"++", INC}, {"--", DEC}, {"->", ARROW}, {"&&", AND}, {"||", OR},
        {"<<", SHL}, {">>", SHR}, {"==", EQ}, {"!=", NE}, {"<=", LE}, {">=", GE},
        {"...", ELLIPSIS}, {"+=", ADD_ASSIGN}, {"-=", SUB_ASSIGN}, {"*=", MUL_ASSIGN},
        {"/=", DIV_ASSIGN}, {"%=", MOD_ASSIGN}, {"<<=", SHL_ASSIGN}, {">>=", SHR_ASSIGN},
        {"&=", AND_ASSIGN}, {"^=", XOR_ASSIGN}, {"|=", OR_ASSIGN},
    };
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        if (equal(t.text, words[i].name))
            return words[i].code;
    if (t.kind == WORD)
        return identifier_token(c, t);
    if (t.kind == PUNCT && !t.text[1])
        return (unsigned char)t.text[0];
    error(c, t.loc, "unexpected token '%s'", t.text);
    return YYerror;
}

static int yylex(YYSTYPE *value, Loc *loc, Context *c)
{
    return read_token(value, loc, c);
}

bool parse(Context *c, Tokens tokens)
{
    c->tokens = tokens;
    setup_types(c);
    if (yyparse(c) != 0 || c->failed)
        return false;
    finish_translation_unit(c);
    return !c->failed;
}
