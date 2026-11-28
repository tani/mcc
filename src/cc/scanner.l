%top{
#define _POSIX_C_SOURCE 200809L
#include "compiler.h"
#include <limits.h>
#include <string.h>

typedef struct { unsigned line, column; } Position;
typedef struct {
    Context *context;
    Tokens *tokens;
    const char *file;
    Position *positions;
    size_t offset;
    Loc loc;
    bool space;
} Scanner;

static void matched(Scanner *, size_t);
static void record_token(Scanner *, TokenKind, const char *);
static void token(Scanner *, TokenKind, const char *, int);
#define YY_USER_ACTION matched(yyextra, (size_t)yyleng);
}

%option reentrant noyywrap nounput noinput nodefault prefix="pplex"
%option extra-type="Scanner *"
%x COMMENT

ID      [a-zA-Z_\200-\377][a-zA-Z0-9_\200-\377]*
NUM     ([0-9]|\.[0-9])([a-zA-Z0-9_.]|[eEpP][+-])*

%%
[ \t\v\f]+                     { yyextra->space = true; }
\n                             { token(yyextra, NEWLINE, yytext, yyleng); }
"//"[^\n]*                     { yyextra->space = true; }
"/*"                           { BEGIN(COMMENT); }
<COMMENT>"*/"                  { yyextra->space = true; BEGIN(INITIAL); }
<COMMENT>\n                    { token(yyextra, NEWLINE, yytext, yyleng); }
<COMMENT>[^*\n]+                { }
<COMMENT>"*"                   { }
<COMMENT><<EOF>>                { error(yyextra->context, yyextra->loc, "unterminated comment"); return 0; }
(u8|[LuU])?\"([^"\\\n]|\\.)*\"   { token(yyextra, STRING, yytext, yyleng); }
[LuU]?\'([^'\\\n]|\\.)*\'       { token(yyextra, CHARACTER, yytext, yyleng); }
{ID}                           { token(yyextra, WORD, yytext, yyleng); }
{NUM}                          { token(yyextra, NUMBER, yytext, yyleng); }
"%:%:"|"..."|"<<="|">>="|"##"|"++"|"--"|"->"|"&&"|"||"|"<<"|">>"|"=="|"!="|"<="|">="|"+="|"-="|"*="|"/="|"%="|"&="|"|="|"^="|"<:"|":>"|"<%"|"%>"|"%:" {
                                  token(yyextra, PUNCT, yytext, yyleng);
                               }
[][{}(),.;:~!?+*/%&|^<>=#-]      { token(yyextra, PUNCT, yytext, yyleng); }
.                              { error(yyextra->context, yyextra->loc, "invalid preprocessing character '%.*s'", yyleng, yytext); }
%%

static void matched(Scanner *s, size_t len)
{
    Position start = s->positions[s->offset];
    Position end = s->positions[s->offset + len - 1];
    s->loc = (Loc){.file = s->file, .line = start.line, .column = start.column,
                   .end_line = end.line, .end_column = end.column,
                   .system_header = s->context->in_system_header};
    s->offset += len;
}

static void record_token(Scanner *s, TokenKind kind, const char *text)
{
    Token value = {.kind = kind, .text = text, .loc = s->loc, .space = s->space};
    if (kind == PUNCT) {
        static const char *const from[] = {"<:", ":>", "<%", "%>", "%:", "%:%:"};
        static const char *const to[] = {"[", "]", "{", "}", "#", "##"};
        for (size_t i = 0; i < sizeof from / sizeof *from; i++)
            if (equal(value.text, from[i]))
                value.text = to[i];
    }
    PUSH(s->context, *s->tokens, value);
    s->space = kind == NEWLINE;
}

static void token(Scanner *s, TokenKind kind, const char *text, int len)
{
    record_token(s, kind, copy(s->context, text, (size_t)len));
}

bool scan(Context *c, const char *file, const char *input, size_t size, Tokens *result)
{
    if (size > INT_MAX - 3) {
        error(c, (Loc){.file = file}, "source is too large");
        return false;
    }
    char *source = alloc(c, size + 3);
    Position *positions = alloc(c, (size + 2) * sizeof *positions);
    unsigned line = 1, column = 1;
    size_t used = 0;
    for (size_t i = 0; i < size;) {
        unsigned char ch = (unsigned char)input[i];
        size_t width = 1;
        if (c->dialect.standard < C23 &&
            ch == '?' && size - i >= 3 && input[i + 1] == '?') {
            static const char keys[] = "=/\'()!<>-";
            static const char replacements[] = "#\\^[]|{}~";
            const char *key = input[i + 2] ? strchr(keys, input[i + 2]) : NULL;
            if (key) {
                ch = (unsigned char)replacements[key - keys];
                width = 3;
            }
        }
        if (ch == '\\' && i + width < size) {
            size_t next = i + width;
            if (next < size && (input[next] == '\r' || input[next] == '\n')) {
                i = next + 1;
                if (input[next] == '\r' && i < size && input[i] == '\n')
                    i++;
                line++;
                column = 1;
                continue;
            }
        }
        if (ch == '\r') {
            ch = '\n';
            if (i + 1 < size && input[i + 1] == '\n')
                width++;
        }
        if (!ch) {
            error(c, (Loc){.file = file, .line = line, .column = column},
                  "NUL in source");
            return false;
        }
        positions[used] = (Position){line, column};
        source[used++] = (char)ch;
        i += width;
        if (ch == '\n') {
            line++;
            column = 1;
        } else {
            column += (unsigned)width;
        }
    }
    if (!used || source[used - 1] != '\n' || positions[used - 1].line + 1 < line) {
        positions[used] = (Position){line, column};
        source[used++] = '\n';
    }
    Scanner state = {.context = c, .tokens = result, .file = file,
                     .positions = positions};
    yyscan_t scanner;
    if (yylex_init_extra(&state, &scanner)) {
        error(c, (Loc){.file = file}, "cannot initialize lexer");
        return false;
    }
    source[used] = source[used + 1] = 0;
    YY_BUFFER_STATE buffer = yy_scan_buffer(source, used + 2, scanner);
    if (!buffer) {
        error(c, (Loc){.file = file}, "cannot initialize lexer buffer");
        yylex_destroy(scanner);
        return false;
    }
    yylex(scanner);
    yy_delete_buffer(buffer, scanner);
    yylex_destroy(scanner);
    return !c->failed;
}
