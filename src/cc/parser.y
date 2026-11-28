%code top {
/* Keep the initial parser stack bounded; Bison grows it for deep input. */
#define YYINITDEPTH 128
}
%code requires {
#include "compiler.h"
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
static void yyerror(Loc *loc, Context *c, const char *message)
{
    error(c, *loc, "%s", message);
}

static Specs combine_specs(Specs a, Specs b)
{
    return (Specs){
        .flags = a.flags | b.flags,
        .type = a.type ? a.type : b.type,
        .iso_alignment = a.iso_alignment > b.iso_alignment ? a.iso_alignment : b.iso_alignment,
        .has_alignas = a.has_alignas || b.has_alignas,
        .noreturn_specifier = a.noreturn_specifier || b.noreturn_specifier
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
    Decl *decl;
    Specs specs;
    Members members;
    Decls decls;
    bool flag;
}

%token <token> IDENT TYPE_NAME TYPE_LABEL NUMBER_TOKEN STRING_TOKEN CHAR_TOKEN
%token VOID BOOL CHAR SHORT INT LONG FLOAT DOUBLE SIGNED UNSIGNED COMPLEX
%token <token> INTERNAL_FLOAT128
%token COMPLEX_BUILTIN NAN_LITERAL
%token TYPEDEF EXTERN STATIC AUTO REGISTER CONST VOLATILE RESTRICT INLINE NORETURN THREAD_LOCAL
%token ATOMIC_TYPE ATOMIC_QUALIFIER
%token STRUCT UNION ENUM ENUM_BASE_COLON
%token IF ELSE WHILE DO FOR RETURN BREAK CONTINUE SWITCH CASE DEFAULT GOTO
%token SIZEOF ALIGNAS ALIGNOF STATIC_ASSERT GENERIC VA_ARG TYPEOF OFFSETOF
%token TYPEOF_UNQUAL
%token TRUE_LITERAL FALSE_LITERAL
%token INC DEC ARROW AND OR SHL SHR EQ NE LE GE ELLIPSIS
%token ADD_ASSIGN SUB_ASSIGN MUL_ASSIGN DIV_ASSIGN MOD_ASSIGN
%token SHL_ASSIGN SHR_ASSIGN AND_ASSIGN XOR_ASSIGN OR_ASSIGN
%precedence TYPE_NAME
%precedence PREFER_TYPE
%precedence ENUM_BASE_COMPLETE
%precedence CONST VOLATILE RESTRICT ATOMIC_QUALIFIER
%precedence IF_WITHOUT_ELSE
%precedence ELSE

%type <name> name label_name tag_opt
%type <flags> mod_flags builtin enum_scalar
%type <specs> specs declaration_head enum_spec mods mod builtin_list internal_float alignas_spec
%type <specs> record_intro
%type <decl> declarator direct_declarator pointers abstract_opt abstract_declarator direct_abstract
%type <decl> brackets parameters parameter_list function_parameters member_declarator
%type <decls> member_declarators
%type <type> record enum_base enum_storage_type type_name typeof_spec atomic_spec
%type <flags> record_kind
%type <flags> quals qualifier
%type <members> member_list member_declaration
%type <node> compound block_item declaration init_declarators initialized declared initializer function_definition
%type <node> statement statement_body expression expression_opt assignment conditional logical_or logical_and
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
    declaration_head declarator { $<node>$ = begin_function(c, $1, $2, @2); }
    compound { end_function(c, $4); $$ = $<node>3; }
  ;

static_assertion:
    STATIC_ASSERT '(' conditional assertion_message ')' ';' {
      bool value;
      if (!constant_truth(c, $3, &value))
        error(c, @3, "static assertion requires an integer constant expression");
      else if (!value)
        error(c, @3, "static assertion failed");
    }
  ;

assertion_message:
    %empty {
      if (c->dialect.standard < C23)
        extension(c, @$, "static assertion without a message");
    }
  | ',' string_list
  ;

declaration_head:
    specs { c->declaration = $1; $$ = $1; }
  ;

declaration:
    declaration_head init_declarators ';' { $$ = $2; }
  | declaration_head ';' {
      Specs specs = $1;
      specs.flags &= ~(unsigned)S_ENUM_FORWARD;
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
    declared
  | declared '=' initializer { $$ = $1; set_initializer(c, $$, $3); }
  ;

initializer:
    assignment
  | braced_list { $$ = node(c, N_INIT, @1, NULL, NULL); $$->list = $1; }
  ;

braced_list:
    '{' initializer_list '}' { $$ = $2; }
  | '{' initializer_list ',' '}' { $$ = $2; }
  | '{' '}' {
      if (c->dialect.standard < C23)
        error(c, @1, "empty initializer requires C23");
      $$ = (Nodes){0};
    }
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
    mods builtin_list { $$ = combine_specs($1, $2); }
  | mods TYPE_NAME mods {
      $$ = combine_specs($1, $3);
      $$.type = reference_typedef(c, $2);
    }
  | mods record mods { $$ = combine_specs($1, $3); $$.type = $2; }
  | mods enum_spec mods { $$ = combine_specs(combine_specs($1, $2), $3); }
  | mods typeof_spec mods { $$ = combine_specs($1, $3); $$.type = $2; }
  | mods atomic_spec mods { $$ = combine_specs($1, $3); $$.type = $2; }
  ;

atomic_spec:
    ATOMIC_TYPE '(' type_name ')' { $$ = atomic_type(c, $3, @1); }
  ;

typeof_spec:
    TYPEOF unevaluated_operand '(' type_name ')' {
      $$ = $4;
    }
  | TYPEOF unevaluated_operand '(' expression ')' {
      $$ = typeof_expression(c, $4, false);
    }
  | TYPEOF_UNQUAL unevaluated_operand '(' type_name ')' {
      $$ = unqualified_type(c, $4);
    }
  | TYPEOF_UNQUAL unevaluated_operand '(' expression ')' {
      $$ = typeof_expression(c, $4, true);
    }
  ;

unevaluated_operand:
    %empty
  ;

mods:
    %empty %prec PREFER_TYPE { $$ = (Specs){0}; }
  | mods mod { $$ = combine_specs($1, $2); }
  ;

mod:
    mod_flags { $$ = (Specs){.flags = $1}; }
  | alignas_spec
  | NORETURN {
      if (c->dialect.standard < C11)
        extension(c, @1, "_Noreturn");
      $$ = (Specs){.noreturn_specifier = true};
    }
  ;

alignas_spec:
    ALIGNAS '(' type_name ')' {
      if (c->dialect.standard < C11)
        extension(c, @1, "_Alignas");
      $$ = (Specs){.has_alignas = true, .iso_alignment =
                    alignment_value(c, measure(c, $3, true, @3), @3)};
    }
  | ALIGNAS '(' conditional ')' {
      if (c->dialect.standard < C11)
        extension(c, @1, "_Alignas");
      $$ = (Specs){.has_alignas = true, .iso_alignment = alignment_value(c, $3, @3)};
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
  | builtin_list mod { $$ = combine_specs($1, $2); }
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
      $$ = record_type(c, $1.flags & 1, $2, NULL, @2);
    }
  | record_intro tag_opt '{' { record_type(c, $1.flags & 1, $2, NULL, @2); }
    member_list '}' %prec ENUM_BASE_COMPLETE {
      Loc loc = @1;
      $$ = record_type(c, $1.flags & 1, $2, &$5, loc);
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
      if ($1.type && $1.type->enumeration) {
        error(c, @1, "enum declaration does not declare a member");
      } else {
        add_member(c, &$$, $1, NULL, false, @1);
      }
    }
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
      $$ = (Specs){.type = enum_type(c, $2, NULL, false, @2)};
    }
  | ENUM name enum_base {
      $$ = (Specs){.flags = S_ENUM_FORWARD, .type = enum_type(c, $2, $3, false, @2)};
    }
  | enum_definition_head enumerators optional_comma '}' %prec ENUM_BASE_COMPLETE {
      $$ = (Specs){.type = end_enum(c)};
    }
  ;

enum_definition_head:
    ENUM '{' { begin_enum(c, NULL, NULL, @1); }
  | ENUM name '{' { begin_enum(c, $2, NULL, @1); }
  | ENUM enum_base '{' { begin_enum(c, NULL, $2, @1); }
  | ENUM name enum_base '{' { begin_enum(c, $2, $3, @1); }
  ;

enum_base:
    ENUM_BASE_COLON quals enum_storage_type quals %prec ENUM_BASE_COMPLETE {
      if (c->dialect.standard < C23)
        extension(c, @1, "fixed enum underlying type");
      $$ = spec_type(c, (Specs){.flags = $2 | $4, .type = $3}, @3);
    }
  ;

enum_storage_type:
    enum_scalar %prec ENUM_BASE_COMPLETE { $$ = spec_type(c, (Specs){.flags = $1}, @1); }
  | internal_float { $$ = $1.type; }
  | TYPE_NAME { $$ = reference_typedef(c, $1); }
  | typeof_spec
  | atomic_spec
  | ENUM name { $$ = enum_type(c, $2, NULL, false, @2); }
  ;

enum_scalar:
    builtin { $$ = $1; }
  | enum_scalar builtin { $$ = merge_specs(c, (Specs){.flags = $1}, (Specs){.flags = $2}, @2).flags; }
  | enum_scalar qualifier { $$ = $1 | $2; }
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
    '[' quals expression_opt ']' {
      $$ = decl(c, D_ARRAY, NULL, @1);
      $$->bound = $3; $$->qualifiers = $2;
    }
  | '[' quals STATIC quals assignment ']' {
      if ($2 && $4)
        error(c, @3, "array parameter qualifiers must be on one side of static");
      $$ = decl(c, D_ARRAY, NULL, @1);
      $$->bound = $5; $$->qualifiers = $2 | $4;
    }
  | '[' quals '*' ']' {
      $$ = decl(c, D_ARRAY, NULL, @1); $$->array_star = true;
      $$->qualifiers = $2;
    }
  ;

type_name:
    specs abstract_opt {
      if ($1.has_alignas)
        error(c, @1, "_Alignas is not permitted in a type name");
      if ($1.noreturn_specifier)
        error(c, @1, "_Noreturn is not permitted in a type name");
      $$ = declaration_type(c, $1, $2, @1);
    }
  ;

compound:
    '{' { if (c->function_body) c->function_body = false; else enter_scope(c); }
    block_items '}' {
      $$ = node(c, N_BLOCK, @1, NULL, NULL); $$->list = $3; leave_scope(c);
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
  | declaration
  ;

statement:
    statement_body
  ;

statement_body:
    compound
  | expression_opt ';' { $$ = node(c, N_EXPR, @1, $1, NULL); }
  | RETURN expression_opt ';' { $$ = node(c, N_RETURN, @1, check_return(c, $2, @1), NULL); }
  | IF '(' expression ')' statement %prec IF_WITHOUT_ELSE {
      $$ = node(c, N_IF, @1, $3, $5);
    }
  | IF '(' expression ')' statement ELSE statement {
      $$ = node(c, N_IF, @1, $3, $5); $$->third = $7;
    }
  | WHILE '(' expression ')' statement { $$ = node(c, N_LOOP, @1, $3, $5); }
  | DO statement WHILE '(' expression ')' ';' { $$ = node(c, N_DO, @1, $5, $2); }
  | FOR '(' { enter_scope(c); } for_init expression_opt ';' expression_opt ')' statement {
      $$ = node(c, N_LOOP, @1, $5, $9); $$->third = $7; $$->fourth = $4;
      leave_scope(c);
    }
  | SWITCH '(' expression ')' statement {
      $$ = node(c, N_SWITCH, @1, $3, $5);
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
  | '(' type_name ')' cast { $$ = cast_expression(c, $4, $2, @1); }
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
      $$ = measure_type(c, $4, @1);
    }
  | ALIGNOF unevaluated_operand '(' type_name ')' {
      $$ = measure(c, $4, true, @1);

    }
  ;

unary_op:
    '&' { $$ = '&'; } | '*' { $$ = '*'; } | '+' { $$ = '+'; }
  | '-' { $$ = '-'; } | '~' { $$ = '~'; } | '!' { $$ = '!'; }
  ;

postfix:
    primary
  | '(' type_name ')' braced_list { $$ = compound_literal(c, $2, $4, @1); }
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
  | TRUE_LITERAL { $$ = integer(c, @1, 1, spec_type(c, (Specs){.flags = S_BOOL}, @1)); }
  | FALSE_LITERAL { $$ = integer(c, @1, 0, spec_type(c, (Specs){.flags = S_BOOL}, @1)); }
  | NUMBER_TOKEN { $$ = literal(c, $1); }
  | NAN_LITERAL {
      $$ = node(c, N_FLOAT, @1, NULL, NULL);
      $$->type = type_float(c, 4);
      $$->integer = 0x7fc00000u;
      $$->flags = FLOAT_BITS_LITERAL;
    }
  | CHAR_TOKEN { $$ = literal(c, $1); }
  | string_list
  | '(' expression ')' { $$ = $2; }
  | GENERIC '(' generic_control ',' generic_associations ')' { $$ = generic_selection(c, $3, $5, @1); }
  | VA_ARG '(' assignment ',' type_name ')' { $$ = va_argument(c, $3, $5, @1); }
  | OFFSETOF '(' type_name ',' offset_path ')' { $$ = member_offset(c, $3, $5, @1); }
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
    type_name ':' assignment { $$ = node(c, N_EXPR, @1, $3, NULL); $$->type = $1; }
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
static bool next_token(Context *c, const char *text)
{
    if (c->current < c->tokens.len && equal(c->tokens.data[c->current].text, text)) {
        c->current++;
        return true;
    }
    return false;
}

static bool enum_base_colon(Context *c)
{
    size_t i = c->current;
    if (!c->enum_tag_context || i >= c->tokens.len || c->tokens.data[i].kind != WORD)
        return false;
    const char *word = c->tokens.data[i].text;
    if (find_typedef(c, word) || equal(word, "__mcc_float128"))
        return true;
    static const char *const type_words[] = {
        "void", "_Bool", "char", "short", "int", "long", "signed", "unsigned", "float", "double",
        "const", "volatile", "restrict", "_Atomic", "enum", "struct", "union",
        "typeof", "typeof_unqual"
    };
    for (size_t j = 0; j < sizeof type_words / sizeof *type_words; j++)
        if (equal(word, type_words[j]))
            return true;
    return false;
}

static bool attribute_arguments(Context *c)
{
    unsigned depth = 1;
    while (depth && c->current < c->tokens.len) {
        const char *text = c->tokens.data[c->current++].text;
        if (equal(text, "("))
            depth++;
        else if (equal(text, ")"))
            depth--;
    }
    return !depth;
}

static bool attributes(Context *c, Loc loc)
{
    size_t start = c->current - 2;
    while (c->current < c->tokens.len && !next_token(c, "]")) {
        if (next_token(c, ","))
            continue;
        Token attr = c->tokens.data[c->current++];
        const char *namespace = NULL;
        if (next_token(c, ":")) {
            if (!next_token(c, ":") || c->current >= c->tokens.len ||
                c->tokens.data[c->current].kind != WORD) {
                error(c, attr.loc, "expected a scoped attribute name");
                return false;
            }
            namespace = attr.text;
            attr = c->tokens.data[c->current++];
        }
        if (attr.kind != WORD) {
            error(c, attr.loc, "expected an attribute name");
            return false;
        }
        const char *name = namespace ? format(c, "%s::%s", namespace, attr.text) : attr.text;
        warning(c, attr.loc, "unknown attribute '%s' ignored", name);
        if (next_token(c, "(") && !attribute_arguments(c)) {
            error(c, attr.loc, "unterminated attribute '%s'", name);
            return false;
        }
    }
    if (!next_token(c, "]")) {
        error(c, loc, "expected ']' after attribute list");
        return false;
    }
    for (size_t i = start; i < c->current; i++)
        c->tokens.data[i].kind = SKIPPED;
    c->current = start;
    return true;
}

static int read_token(YYSTYPE *value, Loc *loc, Context *c)
{
    Token t;
    for (;;) {
        if (c->current >= c->tokens.len)
            return 0;
        t = c->tokens.data[c->current++];
        if (t.kind == SKIPPED)
            continue;
        if (t.kind == PRAGMA_UNKNOWN) {
            continue;
        }
        bool bracketed = equal(t.text, "[") && next_token(c, "[");
        if (!bracketed)
            break;
        if (c->dialect.standard < C23)
            extension(c, t.loc, "bracketed attribute");
        if (!attributes(c, t.loc)) {
            *loc = t.loc;
            return YYerror;
        }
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
    if (c->dialect.standard >= C23) {
        if (equal(t.text, "bool")) return BOOL;
        if (equal(t.text, "alignof")) return ALIGNOF;
        if (equal(t.text, "static_assert")) return STATIC_ASSERT;
        if (equal(t.text, "thread_local")) return THREAD_LOCAL;
        if (equal(t.text, "typeof_unqual")) return TYPEOF_UNQUAL;
        if (equal(t.text, "true")) return TRUE_LITERAL;
        if (equal(t.text, "false")) return FALSE_LITERAL;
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
        {"typeof", TYPEOF},
        {"++", INC}, {"--", DEC}, {"->", ARROW}, {"&&", AND}, {"||", OR},
        {"<<", SHL}, {">>", SHR}, {"==", EQ}, {"!=", NE}, {"<=", LE}, {">=", GE},
        {"...", ELLIPSIS}, {"+=", ADD_ASSIGN}, {"-=", SUB_ASSIGN}, {"*=", MUL_ASSIGN},
        {"/=", DIV_ASSIGN}, {"%=", MOD_ASSIGN}, {"<<=", SHL_ASSIGN}, {">>=", SHR_ASSIGN},
        {"&=", AND_ASSIGN}, {"^=", XOR_ASSIGN}, {"|=", OR_ASSIGN},
    };
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        if (equal(t.text, words[i].name)) {
            if (equal(t.text, "inline") && c->dialect.standard == C90)
                break;
            if (equal(t.text, "typeof") && c->dialect.standard < C23)
                return find_typedef(c, t.text) ? TYPE_NAME : IDENT;
            return words[i].code;
        }
    if (t.kind == WORD) {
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
    if (equal(t.text, ":") && enum_base_colon(c))
        return ENUM_BASE_COLON;
    if (t.kind == PUNCT && !t.text[1])
        return (unsigned char)t.text[0];
    error(c, t.loc, "unexpected token '%s'", t.text);
    return YYerror;
}

static int yylex(YYSTYPE *value, Loc *loc, Context *c)
{
    int code = read_token(value, loc, c);
    if (code == ENUM)
        c->enum_tag_context = 1;
    else if (c->enum_tag_context == 1 && (code == IDENT || code == TYPE_NAME || code == TYPE_LABEL))
        c->enum_tag_context = 2;
    else
        c->enum_tag_context = 0;
    return code;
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
