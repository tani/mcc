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
    const char *space_text;
    unsigned directive;
    int comment_state;
} Scanner;

static void matched(Scanner *, size_t);
static void record_token(Scanner *, TokenKind, const char *);
static void token(Scanner *, TokenKind, const char *, int);
#define YY_USER_ACTION matched(yyextra, (size_t)yyleng);
}

%option reentrant noyywrap nounput noinput nodefault prefix="pplex"
%option extra-type="Scanner *"
%x COMMENT HEADER

UCN     \\(u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8})
ID      ([a-zA-Z_\200-\377]|{UCN})([a-zA-Z0-9_\200-\377]|{UCN})*
NUM     ([0-9]|\.[0-9])([a-zA-Z0-9_.\200-\377]|[eEpP][+-]|{UCN})*

%%
<INITIAL,HEADER>[ \t\v\f]+     {
                                  yyextra->space = true;
                                  yyextra->space_text = yyleng == 1 && yytext[0] == ' ' ? NULL :
                                      copy(yyextra->context, yytext, (size_t)yyleng);
                               }
\n                             { token(yyextra, NEWLINE, yytext, yyleng); }
<INITIAL,HEADER>"//"[^\n]*      { yyextra->space = true; yyextra->space_text = NULL; }
<INITIAL,HEADER>"/*"            { yyextra->comment_state = YY_START; BEGIN(COMMENT); }
<COMMENT>"*/"                  { yyextra->space = true; yyextra->space_text = NULL; BEGIN(yyextra->comment_state); }
<COMMENT>\n                    { }
<COMMENT>[^*\n]+                { }
<COMMENT>"*"                   { }
<COMMENT><<EOF>>                { error(yyextra->context, yyextra->loc, "unterminated comment"); return 0; }
(u8|[LuU])?\"([^"\\\n]|\\.)*\"   { token(yyextra, STRING, yytext, yyleng); }
[LuU]?\'([^'\\\n]|\\.)*\'       { token(yyextra, CHARACTER, yytext, yyleng); }
{ID}                           { token(yyextra, WORD, yytext, yyleng); if (yyextra->directive == 3) BEGIN(HEADER); }
{NUM}                          { token(yyextra, NUMBER, yytext, yyleng); }
"%:%:"|"..."|"<<="|">>="|"##"|"++"|"--"|"->"|"&&"|"||"|"<<"|">>"|"=="|"!="|"<="|">="|"+="|"-="|"*="|"/="|"%="|"&="|"|="|"^="|"<:"|":>"|"<%"|"%>"|"%:" {
                                  token(yyextra, PUNCT, yytext, yyleng);
                               }
[][{}(),.;:~!?+*/%&|^<>=#-]      { token(yyextra, PUNCT, yytext, yyleng); }
.                              { token(yyextra, OTHER, yytext, yyleng); }
<HEADER>"<"[^>\n]*">"          { token(yyextra, HEADER_NAME, yytext, yyleng); BEGIN(INITIAL); }
<HEADER>\"[^"\n]*\"            { token(yyextra, HEADER_NAME, yytext, yyleng); BEGIN(INITIAL); }
<HEADER>(.|\n)                 { yyextra->offset -= (size_t)yyleng; yyless(0); BEGIN(INITIAL); }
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
    Token value = {.kind = kind, .text = text, .loc = s->loc, .space = s->space,
                   .space_text = s->space_text};
    if (kind == PUNCT) {
        static const char *const from[] = {"<:", ":>", "<%", "%>", "%:", "%:%:"};
        static const char *const to[] = {"[", "]", "{", "}", "#", "##"};
        for (size_t i = 0; i < sizeof from / sizeof *from; i++)
            if (equal(value.text, from[i])) {
                value.spelling = value.text;
                value.text = to[i];
            }
    }
    if (kind == NEWLINE)
        s->directive = 0;
    else if (s->directive == 0 && kind == PUNCT && equal(value.text, "#"))
        s->directive = 1;
    else if (s->directive == 1 && kind == WORD && equal(value.text, "include"))
        s->directive = 3;
    else
        s->directive = 2;
    PUSH(s->context, *s->tokens, value);
    s->space = kind == NEWLINE;
    s->space_text = NULL;
}

/* C11 Annex D: characters permitted in universal character names in identifiers. */
static bool identifier_character(unsigned value, bool first)
{
    static const unsigned ranges[][2] = {
        {0x00a8, 0x00a8}, {0x00aa, 0x00aa}, {0x00ad, 0x00ad}, {0x00af, 0x00af},
        {0x00b2, 0x00b5}, {0x00b7, 0x00ba}, {0x00bc, 0x00be}, {0x00c0, 0x00d6},
        {0x00d8, 0x00f6}, {0x00f8, 0x00ff}, {0x0100, 0x167f}, {0x1681, 0x180d},
        {0x180f, 0x1fff}, {0x200b, 0x200d}, {0x202a, 0x202e}, {0x203f, 0x2040},
        {0x2054, 0x2054}, {0x2060, 0x206f}, {0x2070, 0x218f}, {0x2460, 0x24ff},
        {0x2776, 0x2793}, {0x2c00, 0x2dff}, {0x2e80, 0x2fff}, {0x3004, 0x3007},
        {0x3021, 0x302f}, {0x3031, 0x303f}, {0x3040, 0xd7ff}, {0xf900, 0xfd3d},
        {0xfd40, 0xfdcf}, {0xfdf0, 0xfe44}, {0xfe47, 0xfffd},
    };
    if (first && ((value >= 0x0300 && value <= 0x036f) ||
                  (value >= 0x1dc0 && value <= 0x1dff) ||
                  (value >= 0x20d0 && value <= 0x20ff) ||
                  (value >= 0xfe20 && value <= 0xfe2f)))
        return false;
    for (size_t i = 0; i < sizeof ranges / sizeof *ranges; i++)
        if (value >= ranges[i][0] && value <= ranges[i][1])
            return true;
    return value >= 0x10000 && value <= 0xefffd && (value & 0xffff) <= 0xfffd;
}

static const char *identifier(Scanner *s, const char *text, size_t length, bool word)
{
    char *result = alloc(s->context, length + 1);
    size_t out = 0;
    for (size_t i = 0; i < length;) {
        if ((unsigned char)text[i] >= 0x80) {
            unsigned char first = (unsigned char)text[i];
            unsigned width = first >= 0xc2 && first <= 0xdf ? 2 :
                             first >= 0xe0 && first <= 0xef ? 3 :
                             first >= 0xf0 && first <= 0xf4 ? 4 : 0;
            unsigned value = width == 2 ? first & 0x1fu : width == 3 ? first & 0x0fu :
                             width == 4 ? first & 0x07u : 0;
            if (!width || width > length - i) {
                error(s->context, s->loc, "invalid UTF-8 in identifier");
                break;
            }
            bool valid = true;
            for (unsigned j = 1; j < width; j++) {
                unsigned char continuation = (unsigned char)text[i + j];
                if ((continuation & 0xc0u) != 0x80u) { valid = false; break; }
                value = (value << 6) | (continuation & 0x3fu);
            }
            if (!valid || (width == 3 && value < 0x800) ||
                (width == 4 && value < 0x10000) || value > 0x10ffff ||
                (value >= 0xd800 && value <= 0xdfff)) {
                error(s->context, s->loc, "invalid UTF-8 in identifier");
                break;
            }
            if (!identifier_character(value, word && out == 0)) {
                error(s->context, s->loc, "invalid universal character in identifier");
                break;
            }
            for (unsigned j = 0; j < width; j++) result[out++] = text[i++];
            continue;
        }
        if (text[i] != '\\') {
            result[out++] = text[i++];
            continue;
        }
        unsigned digits = text[i + 1] == 'u' ? 4 : 8;
        unsigned value = 0;
        i += 2;
        for (unsigned j = 0; j < digits; j++) {
            unsigned char ch = (unsigned char)text[i++];
            value = value * 16 + (ch <= '9' ? (unsigned)ch - '0' : (ch | 32u) - 'a' + 10u);
        }
        /* C11 Annex D applies to identifiers, not to pp-numbers containing
           a universal-character-name as an identifier-nondigit. */
        bool invalid_ucn = value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff) ||
                           (value < 0xa0 && value != 0x24 && value != 0x40 && value != 0x60);
        bool restrict_name = word;
        if (invalid_ucn || (restrict_name && !identifier_character(value, word && out == 0))) {
            error(s->context, s->loc, word ? "invalid universal character in identifier" :
                  "invalid universal character in preprocessing number");
            continue;
        }
        if (value < 0x80) {
            result[out++] = (char)value;
            continue;
        } else if (value < 0x800) {
            result[out++] = (char)(0xc0u | (value >> 6));
        } else if (value < 0x10000) {
            result[out++] = (char)(0xe0u | (value >> 12));
            result[out++] = (char)(0x80u | ((value >> 6) & 0x3f));
        } else {
            result[out++] = (char)(0xf0u | (value >> 18));
            result[out++] = (char)(0x80u | ((value >> 12) & 0x3f));
            result[out++] = (char)(0x80u | ((value >> 6) & 0x3f));
        }
        result[out++] = (char)(0x80u | (value & 0x3f));
    }
    result[out] = 0;
    return result;
}

static void token(Scanner *s, TokenKind kind, const char *text, int len)
{
    const char *value = kind == WORD || kind == NUMBER ?
                        identifier(s, text, (size_t)len, kind == WORD) :
                        copy(s->context, text, (size_t)len);
    record_token(s, kind, value);
    /* Identifier lookup uses the decoded UTF-8 value, but preprocessing
       operators must retain the spelling that appeared in the source. */
    if ((kind == WORD || kind == NUMBER) && memchr(text, '\\', (size_t)len))
        s->tokens->data[s->tokens->len - 1].spelling = copy(s->context, text, (size_t)len);
}

static bool scan_tokens(Context *c, const char *file, const char *input, size_t size,
                        Tokens *result, bool translate_source)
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
        if (translate_source && ch == '?' && size - i >= 3 && input[i + 1] == '?') {
            static const char keys[] = "=/\'()!<>-";
            static const char replacements[] = "#\\^[]|{}~";
            const char *key = input[i + 2] ? strchr(keys, input[i + 2]) : NULL;
            if (key) {
                ch = (unsigned char)replacements[key - keys];
                width = 3;
            }
        }
        if (translate_source && ch == '\\' && i + width < size) {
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
        if (translate_source && ch == '\r') {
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

bool scan(Context *c, const char *file, const char *input, size_t size, Tokens *result)
{
    return scan_tokens(c, file, input, size, result, true);
}

bool scan_phase3(Context *c, const char *file, const char *input, size_t size, Tokens *result)
{
    return scan_tokens(c, file, input, size, result, false);
}
