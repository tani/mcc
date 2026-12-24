#define _XOPEN_SOURCE 700
#include "compiler.h"
#include "int128_math.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct Macro {
    Macro *next;
    const char *name;
    Tokens params, body;
    bool function, variadic, undefined;
};

struct Hide {
    const Hide *next;
    const Macro *macro;
};

typedef struct Work Work;
struct Work { Work *next; Token token; };
typedef struct {
    Tokens *data, *expanded;
    size_t len, cap;
    bool *ready;
} Arguments;

typedef struct {
    bool parent, taken, active, otherwise;
    Loc loc;
} Branch;
typedef VECTOR(Branch) Branches;

static bool is(Token token, const char *text)
{
    return equal(token.text, text);
}

static const char *spelling(Token token)
{
    return token.spelling ? token.spelling : token.text;
}

static Macro *lookup(Context *c, const char *name)
{
    for (Macro *m = c->macros; m; m = m->next)
        if (equal(m->name, name))
            return m->undefined ? NULL : m;
    return NULL;
}

static bool predefined(const char *name)
{
    return equal(name, "__LINE__") || equal(name, "__FILE__") ||
           equal(name, "__DATE__") || equal(name, "__TIME__");
}

static bool protected_macro(const char *name)
{
    return predefined(name) || equal(name, "defined") || equal(name, "__STDC__") ||
           equal(name, "__STDC_HOSTED__") || equal(name, "__STDC_VERSION__") ||
           equal(name, "__STDC_ISO_10646__") || equal(name, "__STDC_UTF_16__") ||
           equal(name, "__STDC_UTF_32__");
}

static bool defined(Context *c, const char *name)
{
    return lookup(c, name) || predefined(name);
}

static Macro *new_macro(Context *c, const char *name)
{
    Macro *m = alloc(c, sizeof *m);
    m->name = name;
    m->next = c->macros;
    c->macros = m;
    return m;
}

static Work *work(Context *c, Tokens input, Work *next)
{
    for (size_t i = input.len; i; i--) {
        Work *item = alloc(c, sizeof *item);
        *item = (Work){next, input.data[i - 1]};
        next = item;
    }
    return next;
}

static bool hidden(const Hide *h, const Macro *m)
{
    for (; h; h = h->next)
        if (h->macro == m)
            return true;
    return false;
}

static const Hide *hide(Context *c, const Hide *prior, const Macro *m)
{
    if (hidden(prior, m))
        return prior;
    Hide *h = alloc(c, sizeof *h);
    *h = (Hide){prior, m};
    return h;
}

static const Hide *intersection(Context *c, const Hide *a, const Hide *b)
{
    const Hide *result = NULL;
    for (; a; a = a->next)
        if (hidden(b, a->macro))
            result = hide(c, result, a->macro);
    return result;
}

static const char *quoted(Context *c, const char *str)
{
    char *buffer = alloc(c, 4 * strlen(str) + 3);
    char *out = buffer;
    *out++ = '"';
    for (; *str; str++) {
        unsigned char ch = (unsigned char)*str;
        if (ch < 32 || ch == 127) {
            *out++ = '\\';
            *out++ = '0' + (ch >> 6);
            *out++ = '0' + ((ch >> 3) & 7);
            *out++ = '0' + (ch & 7);
        } else {
            if (*str == '"' || *str == '\\')
                *out++ = '\\';
            *out++ = *str;
        }
    }
    *out++ = '"';
    *out = 0;
    return buffer;
}

static const char *joined(Context *c, Tokens input, bool preserve_space)
{
    size_t length = 1;
    for (size_t i = 0; i < input.len; i++)
        length += strlen(spelling(input.data[i])) + 1;
    char *result = alloc(c, length);
    char *out = result;
    for (size_t i = 0; i < input.len; i++) {
        Token t = input.data[i];
        if (i && (!preserve_space || t.space))
            *out++ = ' ';
        const char *text = spelling(t);
        size_t width = strlen(text);
        memcpy(out, text, width);
        out += width;
    }
    return result;
}

static const char *stringified(Context *c, Tokens input)
{
    size_t length = 3;
    for (size_t i = 0; i < input.len; i++)
        length += 4 * strlen(spelling(input.data[i])) + 1;
    char *result = alloc(c, length), *out = result;
    *out++ = '"';
    for (size_t i = 0; i < input.len; i++) {
        Token t = input.data[i];
        if (i && t.space)
            *out++ = ' ';
        bool literal = t.kind == STRING || t.kind == CHARACTER;
        for (const char *p = spelling(t); *p; p++) {
            unsigned char ch = (unsigned char)*p;
            if (ch < 32 || ch == 127) {
                *out++ = '\\';
                *out++ = '0' + (ch >> 6);
                *out++ = '0' + ((ch >> 3) & 7);
                *out++ = '0' + (ch & 7);
            } else {
                if (literal && (ch == '"' || ch == '\\'))
                    *out++ = '\\';
                *out++ = (char)ch;
            }
        }
    }
    *out++ = '"';
    *out = 0;
    return result;
}

static size_t parameter(Macro *m, Token token)
{
    for (size_t i = 0; i < m->params.len; i++)
        if (is(token, m->params.data[i].text))
            return i;
    return SIZE_MAX;
}

static bool arguments(Context *c, Macro *m, Work **rest, Arguments *args, Token *invocation)
{
    Work *p = (*rest)->next;
    Tokens current = {0};
    unsigned depth = 0;
    while (p) {
        Token t = p->token;
        if (is(t, ")") && !depth) {
            if (current.len || args->len || m->params.len)
                PUSH(c, *args, current);
            *rest = p->next;
            invocation->hide = intersection(c, invocation->hide, t.hide);
            if (args->len == m->params.len)
                return true;
            error(c, invocation->loc, "macro '%s' expects %zu argument(s), got %zu",
                  m->name, m->params.len, args->len);
            return false;
        }
        if (is(t, ",") && !depth &&
            (!m->variadic || args->len + 1 < m->params.len)) {
            PUSH(c, *args, current);
            current = (Tokens){0};
        } else {
            if (is(t, "("))
                depth++;
            if (is(t, ")"))
                depth--;
            PUSH(c, current, t);
        }
        p = p->next;
    }
    error(c, invocation->loc, "unterminated invocation of '%s'", m->name);
    return false;
}

static Tokens expand(Context *, Tokens, unsigned);
static bool at(Tokens, size_t, const char *);
static FILE *find_header(Context *, Tokens, Loc, const char **, size_t *);
static void pragma(Context *, Tokens, Loc, Tokens *);

static Token pasted(Context *c, Token a, Token b, Loc loc)
{
    const char *text = format(c, "%s%s", spelling(a), spelling(b));
    Tokens tokens = {0};
    scan_phase3(c, loc.file, text, strlen(text), &tokens);
    if (tokens.len != 2 || tokens.data[0].kind == NEWLINE) {
        error(c, loc, "'%s' and '%s' do not form one preprocessing token", a.text, b.text);
        return a;
    }
    Token t = tokens.data[0];
    t.loc = loc;
    t.space = a.space;
    t.space_text = a.space_text;
    t.macro_origin = true;
    t.macro_system_header = a.macro_origin ? a.macro_system_header : a.loc.system_header;
    t.hide = intersection(c, a.hide, b.hide);
    return t;
}

static Tokens expand_argument(Context *c, Arguments args, size_t param, unsigned depth)
{
    if (!args.ready[param]) {
        args.expanded[param] = expand(c, args.data[param], depth + 1);
        args.ready[param] = true;
    }
    return args.expanded[param];
}

static Tokens substitute_span(Context *c, Macro *m, Tokens body, Arguments args,
                              Token invocation, unsigned depth)
{
    Tokens result = {0};
    bool paste = false, has_left = false;
    for (size_t i = 0; i < body.len; i++) {
        Token t = body.data[i];
        if (is(t, "##")) {
            paste = true;
            continue;
        }
        size_t param = parameter(m, t);
        Tokens part = {0};
        bool quote = m->function && is(t, "#");
        size_t operand = i + quote;
        if (quote && operand < body.len &&
            (param = parameter(m, body.data[operand])) != SIZE_MAX) {
            t.kind = STRING;
            t.text = stringified(c, args.data[param]);
            t.spelling = NULL;
            i++;
            PUSH(c, part, t);
        } else if (param != SIZE_MAX) {
            bool raw = paste || at(body, i + 1, "##");
            part = raw ? args.data[param] : expand_argument(c, args, param, depth);
        } else {
            PUSH(c, part, t);
        }
        size_t first = 0;
        if (paste && has_left && part.len) {
            result.data[result.len - 1] = pasted(c, result.data[result.len - 1], part.data[0],
                                                 invocation.loc);
            first = 1;
        }
        for (size_t j = first; j < part.len; j++) {
            Token item = part.data[j];
            if (j == 0) {
                item.space = t.space;
                item.space_text = t.space_text;
            }
            PUSH(c, result, item);
        }
        has_left = part.len || (paste && has_left);
        paste = false;
    }
    return result;
}

static Tokens substitute(Context *c, Macro *m, Arguments args, Token invocation, unsigned depth)
{
    if (args.len) {
        args.expanded = alloc(c, args.len * sizeof *args.expanded);
        args.ready = alloc(c, args.len * sizeof *args.ready);
    }
    Tokens result = substitute_span(c, m, m->body, args, invocation, depth);
    for (size_t i = 0; i < result.len; i++) {
        Token *t = &result.data[i];
        t->hide = hide(c, t->hide, m);
        for (const Hide *h = invocation.hide; h; h = h->next)
            t->hide = hide(c, t->hide, h->macro);
        bool system_origin = t->macro_origin ? t->macro_system_header : t->loc.system_header;
        t->loc = invocation.loc;
        t->macro_origin = true;
        t->macro_system_header = system_origin;
    }
    if (result.len) {
        result.data[0].space = invocation.space;
        result.data[0].space_text = invocation.space_text;
    }
    return result;
}

static bool parenthesized(Context *c, Token t, Work **rest, Tokens *operand)
{
    if (!*rest || !is((*rest)->token, "(")) {
        error(c, t.loc, "%s requires a parenthesized operand", t.text);
        return false;
    }
    Work *p = (*rest)->next;
    size_t nested = 0;
    for (; p; p = p->next) {
        Token item = p->token;
        if (is(item, "("))
            nested++;
        else if (is(item, ")")) {
            if (!nested)
                break;
            nested--;
        }
        PUSH(c, *operand, item);
    }
    if (!p) {
        error(c, t.loc, "unterminated %s operand", t.text);
        return false;
    }
    *rest = p->next;
    return true;
}

static void pragma_operator(Context *c, Token op, Work **rest, unsigned depth, Tokens *result)
{
    Tokens operand = {0};
    if (!parenthesized(c, op, rest, &operand))
        return;
    operand = expand(c, operand, depth + 1);
    const char *start = operand.len == 1 && operand.data[0].kind == STRING ?
                        strchr(operand.data[0].text, '"') : NULL;
    if (!start) {
        error(c, op.loc, "_Pragma requires a string literal");
        return;
    }
    start++;
    char *buffer = alloc(c, strlen(start));
    size_t length = 0;
    for (const char *p = start; *p && p[1]; p++) {
        if (*p == '\\' && (p[1] == '\\' || p[1] == '"'))
            p++;
        buffer[length++] = *p;
    }
    Tokens directive = {0};
    if (scan_phase3(c, op.loc.file, buffer, length, &directive) && directive.len) {
        directive.len--;
        for (size_t i = 0; i < directive.len; i++)
            directive.data[i].loc = op.loc;
        pragma(c, directive, op.loc, result);
    }
}

/* The operand of defined is read from the unexpanded token stream. */
static bool expand_defined(Context *c, Token *operator, Work **rest)
{
    Work *cursor = *rest;
    bool paren = cursor && is(cursor->token, "(");
    if (paren)
        cursor = cursor->next;
    if (!cursor || cursor->token.kind != WORD) {
        error(c, operator->loc, "expected identifier after 'defined'");
        return false;
    }
    bool present = defined(c, cursor->token.text);
    cursor = cursor->next;
    if (paren) {
        if (!cursor || !is(cursor->token, ")")) {
            error(c, operator->loc, "expected ')' after 'defined'");
            return false;
        }
        cursor = cursor->next;
    }
    operator->kind = NUMBER;
    operator->text = present ? "1" : "0";
    *rest = cursor;
    return true;
}

static Tokens expand(Context *c, Tokens input, unsigned depth)
{
    Tokens result = {0};
    if (depth > 128) {
        error(c, input.len ? input.data[0].loc : (Loc){0}, "macro nesting exceeds 128 levels");
        return result;
    }
    for (Work *p = work(c, input, NULL); p && !c->failed;) {
        Token t = p->token;
        p = p->next;
        if (c->in_system_header)
            t.loc.system_header = true;
        if (t.kind == WORD) {
            if (c->pp_condition && depth == 0 && is(t, "defined")) {
                if (!expand_defined(c, &t, &p))
                    break;
                PUSH(c, result, t);
                continue;
            }
            Macro *m = lookup(c, t.text);
            if (m && !hidden(t.hide, m) && (!m->function || (p && is(p->token, "(")))) {
                Arguments args = {0};
                if (m->function && !arguments(c, m, &p, &args, &t))
                    break;
                p = work(c, substitute(c, m, args, t, depth), p);
                continue;
            }
            if (is(t, "_Pragma")) {
                pragma_operator(c, t, &p, depth, &result);
                continue;
            }
            if (is(t, "__LINE__")) {
                t.kind = NUMBER;
                t.text = format(c, "%u", t.loc.line);
            } else if (is(t, "__FILE__")) {
                t.kind = STRING;
                t.text = quoted(c, t.loc.file);
            } else if (is(t, "__DATE__") || is(t, "__TIME__")) {
                t.kind = STRING;
                t.text = is(t, "__DATE__") ? c->date_macro : c->time_macro;
            }
        }
        PUSH(c, result, t);
    }
    return result;
}

static Tokens tail(Tokens line, size_t start)
{
    if (start > line.len)
        start = line.len;
    return (Tokens){.data = line.data + start, .len = line.len - start};
}

static bool at(Tokens line, size_t i, const char *value)
{
    return i < line.len && is(line.data[i], value);
}

static bool same_macro(const Macro *a, const Macro *b)
{
    if (a->function != b->function || a->variadic != b->variadic ||
        a->params.len != b->params.len || a->body.len != b->body.len)
        return false;
    for (size_t i = 0; i < a->params.len; i++)
        if (!equal(spelling(a->params.data[i]), spelling(b->params.data[i])))
            return false;
    for (size_t i = 0; i < a->body.len; i++) {
        Token x = a->body.data[i], y = b->body.data[i];
        if (x.kind != y.kind || !equal(spelling(x), spelling(y)) || (i && x.space != y.space))
            return false;
    }
    return true;
}

static void define(Context *c, Tokens line, Loc loc)
{
    if (!line.len || line.data[0].kind != WORD) {
        error(c, loc, "expected a macro name");
        return;
    }
    if (is(line.data[0], "__VA_ARGS__")) {
        error(c, line.data[0].loc, "__VA_ARGS__ is only permitted in a variadic macro replacement list");
        return;
    }
    if (predefined(line.data[0].text) || is(line.data[0], "defined")) {
        error(c, loc, "cannot redefine '%s'", line.data[0].text);
        return;
    }
    Macro *prior = lookup(c, line.data[0].text);
    Macro *m = new_macro(c, line.data[0].text);
    size_t i = 1;
    if (at(line, i, "(") && !line.data[i].space) {
        m->function = true;
        i++;
        if (!at(line, i, ")")) {
            for (;;) {
                if (at(line, i, "...")) {
                    m->variadic = true;
                    PUSH(c, m->params, ((Token){.kind = WORD, .text = "__VA_ARGS__"}));
                    i++;
                    break;
                }
                if (i == line.len || line.data[i].kind != WORD) {
                    error(c, loc, "expected a macro parameter");
                    return;
                }
                Token param = line.data[i++];
                if (is(param, "__VA_ARGS__"))
                    error(c, param.loc, "__VA_ARGS__ is only permitted in a variadic macro replacement list");
                if (parameter(m, param) != SIZE_MAX)
                    error(c, param.loc, "duplicate macro parameter");
                PUSH(c, m->params, param);
                if (!at(line, i, ","))
                    break;
                i++;
            }
        }
        if (!at(line, i++, ")")) {
            error(c, loc, "expected ')' in macro parameter list");
            return;
        }
    } else if (i < line.len && !line.data[i].space) {
        error(c, line.data[i].loc, "object-like macro replacement requires whitespace after its name");
    }
    m->body = tail(line, i);
    if (prior && !same_macro(prior, m))
        error(c, loc, "incompatible redefinition of macro '%s'", m->name);
    if (at(m->body, 0, "##") || (m->body.len && at(m->body, m->body.len - 1, "##")))
        error(c, loc, "'##' cannot appear at either end of a macro replacement");
    for (size_t j = 0; j < m->body.len; j++) {
        if (!m->variadic && at(m->body, j, "__VA_ARGS__"))
            error(c, m->body.data[j].loc, "__VA_ARGS__ is only permitted in a variadic macro replacement list");
        if (m->function && at(m->body, j, "#") && (j + 1 == m->body.len ||
            parameter(m, m->body.data[j + 1]) == SIZE_MAX))
            error(c, m->body.data[j].loc, "'#' must precede a macro parameter");
    }
}

typedef struct { Context *context; Tokens tokens; size_t index; Loc loc; } IfParser;

typedef struct { uint64_t value; bool uns; } PPValue;

static PPValue if_expr(IfParser *p, unsigned min, bool evaluate);
static PPValue if_comma_expr(IfParser *p, bool evaluate);

static bool eat(IfParser *p, const char *str)
{
    if (!at(p->tokens, p->index, str))
        return false;
    p->index++;
    return true;
}

static PPValue if_primary(IfParser *p, bool evaluate)
{
    if (eat(p, "(")) {
        PPValue value = if_comma_expr(p, evaluate);
        if (!eat(p, ")"))
            error(p->context, p->loc, "expected ')' in preprocessing expression");
        return value;
    }
    if (eat(p, "!")) {
        PPValue value = if_primary(p, evaluate);
        return (PPValue){!value.value, false};
    }
    if (eat(p, "~")) {
        PPValue value = if_primary(p, evaluate);
        value.value = ~value.value;
        return value;
    }
    if (eat(p, "+")) return if_primary(p, evaluate);
    if (eat(p, "-")) {
        PPValue value = if_primary(p, evaluate);
        if (evaluate && !value.uns && value.value == (UINT64_C(1) << 63))
            error(p->context, p->loc, "integer overflow in preprocessing expression");
        value.value = 0 - value.value;
        return value;
    }
    if (p->index == p->tokens.len) {
        error(p->context, p->loc, "incomplete preprocessing expression");
        return (PPValue){0};
    }
    Token t = p->tokens.data[p->index++];
    if (t.kind == WORD)
        return (PPValue){0, false};
    if (t.kind == CHARACTER) {
        Node *n = literal(p->context, t);
        uint64_t value = 0;
        if (n)
            constant_int(p->context, n, &value);
        return (PPValue){value, n && n->type->uns};
    }
    if (t.kind == NUMBER) {
        /* In preprocessing conditions all signed integer types have the range
           of intmax_t, and all unsigned integer types that of uintmax_t. */
        char *end;
        errno = 0;
        if (t.text[0] == '0' && (t.text[1] == 'b' || t.text[1] == 'B')) {
            error(p->context, t.loc, "binary integer constants are not part of ISO C11");
            return (PPValue){0, false};
        }
        const char *start = t.text;
        uint64_t value = strtoull(start, &end, 0);
        char suffix[4] = {0};
        size_t length = strlen(end);
        if (length < sizeof suffix)
            for (size_t i = 0; i < length; i++)
                suffix[i] = (char)tolower((unsigned char)end[i]);
        bool valid_suffix = !*suffix || equal(suffix, "u") || equal(suffix, "l") ||
            equal(suffix, "ll") || equal(suffix, "ul") || equal(suffix, "lu") ||
            equal(suffix, "ull") || equal(suffix, "llu");
        for (size_t i = 1; i < length; i++)
            if ((end[i - 1] == 'l' && end[i] == 'L') ||
                (end[i - 1] == 'L' && end[i] == 'l'))
                valid_suffix = false;
        if (end != start && !errno && length < sizeof suffix && valid_suffix) {
            bool uns = strchr(suffix, 'u') != NULL;
            if (!uns && value > INT64_MAX) {
                if (t.text[0] != '0')
                    error(p->context, t.loc, "decimal constant is too large for a signed integer");
                uns = true;
            }
            return (PPValue){value, uns};
        }
    }
    error(p->context, t.loc, "invalid token '%s' in preprocessing expression", t.text);
    return (PPValue){0};
}

static const char *const operators[][4] = {
    {"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!="},
    {"<", ">", "<=", ">="}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}
};

static PPValue pp_binary(IfParser *p, const char *op, PPValue x, PPValue y, bool evaluate)
{
    uint64_t a = x.value, b = y.value;
    int64_t sa = (int64_t)a, sb = (int64_t)b;
    bool uns = x.uns || y.uns;
    if (equal(op, "||")) return (PPValue){a || b, false};
    if (equal(op, "&&")) return (PPValue){a && b, false};
    if (equal(op, "==")) return (PPValue){a == b, false};
    if (equal(op, "!=")) return (PPValue){a != b, false};
    if (equal(op, "<")) return (PPValue){uns ? a < b : sa < sb, false};
    if (equal(op, ">")) return (PPValue){uns ? a > b : sa > sb, false};
    if (equal(op, "<=")) return (PPValue){uns ? a <= b : sa <= sb, false};
    if (equal(op, ">=")) return (PPValue){uns ? a >= b : sa >= sb, false};
    if (equal(op, "<<") || equal(op, ">>")) {
        if (evaluate && (b >= 64 || (equal(op, "<<") && !x.uns &&
            (sa < 0 || a > ((uint64_t)INT64_MAX >> b)))))
            error(p->context, p->loc, "invalid shift in preprocessing expression");
        if (equal(op, "<<")) return (PPValue){b < 64 ? a << b : 0, x.uns};
        return (PPValue){b < 64 ? (x.uns ? a >> b : (uint64_t)(sa >> b)) : 0, x.uns};
    }
    if (equal(op, "|")) return (PPValue){a | b, uns};
    if (equal(op, "^")) return (PPValue){a ^ b, uns};
    if (equal(op, "&")) return (PPValue){a & b, uns};
    if (equal(op, "+") || equal(op, "-") || equal(op, "*")) {
        WideOperation operation = equal(op, "+") ? WIDE_ADD : equal(op, "-") ? WIDE_SUB : WIDE_MUL;
        Integer128 left = {a, sa < 0 ? UINT64_MAX : 0};
        Integer128 right = {b, sb < 0 ? UINT64_MAX : 0};
        Integer128 result = wide_binary(left, right, operation, false);
        uint64_t sign = result.lo >> 63 ? UINT64_MAX : 0;
        if (evaluate && !uns && result.hi != sign)
            error(p->context, p->loc, "integer overflow in preprocessing expression");
        return (PPValue){result.lo, uns};
    }
    if (!evaluate) return (PPValue){0, uns};
    if (!b || (!uns && sa == INT64_MIN && sb == -1)) {
        error(p->context, p->loc, "invalid division in preprocessing expression");
        return (PPValue){0, uns};
    }
    if (uns)
        return (PPValue){equal(op, "/") ? a / b : a % b, true};
    return (PPValue){(uint64_t)(equal(op, "/") ? sa / sb : sa % sb), false};
}

static PPValue if_expr(IfParser *p, unsigned min, bool evaluate)
{
    PPValue left = if_primary(p, evaluate);
    while (p->index < p->tokens.len) {
        const char *op = p->tokens.data[p->index].text;
        unsigned precedence = 0;
        for (unsigned i = 0; i < sizeof operators / sizeof *operators; i++)
            for (unsigned j = 0; j < 4 && operators[i][j]; j++)
                if (equal(op, operators[i][j]))
                    precedence = i + 2;
        if (precedence < min)
            break;
        p->index++;
        bool use_right = evaluate && !(equal(op, "&&") && !left.value) &&
                         !(equal(op, "||") && left.value);
        PPValue right = if_expr(p, precedence + 1, use_right);
        left = pp_binary(p, op, left, right, evaluate);
    }
    if (min == 1 && eat(p, "?")) {
        PPValue yes = if_comma_expr(p, evaluate && left.value);
        if (!eat(p, ":"))
            error(p->context, p->loc, "expected ':' in preprocessing expression");
        PPValue no = if_expr(p, 1, evaluate && !left.value);
        bool uns = yes.uns || no.uns;
        left = left.value ? yes : no;
        left.uns = uns;
    }
    return left;
}

static PPValue if_comma_expr(IfParser *p, bool evaluate)
{
    PPValue value = if_expr(p, 1, evaluate);
    while (eat(p, ",")) {
        if (evaluate)
            error(p->context, p->loc, "evaluated comma in preprocessing expression");
        value = if_expr(p, 1, evaluate);
    }
    return value;
}

static bool test_condition(Context *c, Tokens args, Loc loc)
{
    c->pp_condition = true;
    Tokens expanded = expand(c, args, 0);
    c->pp_condition = false;
    if (c->failed)
        return false;
    IfParser p = {c, expanded, 0, loc};
    PPValue output = if_expr(&p, 1, true);
    if (p.index != p.tokens.len)
        error(c, p.tokens.data[p.index].loc, "unexpected token in preprocessing expression");
    return output.value != 0;
}

static bool read_source(Context *c, const char *path, FILE *file, Tokens *result, unsigned depth);

static const char *header_name(Context *c, Tokens args, bool *local)
{
    if (args.len == 1 && args.data[0].kind == HEADER_NAME) {
        const char *text = args.data[0].text;
        *local = text[0] == '"';
        return copy(c, text + 1, strlen(text) - 2);
    }
    *local = args.len == 1 && args.data[0].kind == STRING && args.data[0].text[0] == '"';
    if (*local) {
        const char *text = args.data[0].text;
        return copy(c, text + 1, strlen(text) - 2);
    }
    if (args.len >= 2 && at(args, 0, "<") && at(args, args.len - 1, ">")) {
        size_t length = 1;
        for (size_t i = 1; i < args.len; i++) {
            Token t = args.data[i];
            if (t.space)
                length += strlen(t.space_text ? t.space_text : " ");
            if (i + 1 < args.len)
                length += strlen(spelling(t));
        }
        char *name = alloc(c, length), *out = name;
        for (size_t i = 1; i < args.len; i++) {
            Token t = args.data[i];
            if (t.space) {
                const char *space = t.space_text ? t.space_text : " ";
                size_t width = strlen(space);
                memcpy(out, space, width);
                out += width;
            }
            if (i + 1 < args.len) {
                const char *part = spelling(t);
                size_t width = strlen(part);
                memcpy(out, part, width);
                out += width;
            }
        }
        *out = 0;
        return name;
    }
    return NULL;
}

static FILE *open_header(Context *c, const char *name, bool local,
                         const char **resolved, size_t *index)
{
    *resolved = name;
    const char *path = c->include_path;
    const char *slash = strrchr(path, '/');
    const char *directory = slash ? copy(c, path, (size_t)(slash - path)) : ".";
    size_t start = !local;
    for (size_t i = start; i <= c->includes.len + c->system_includes.len; i++) {
        const char *dir = i == 0 ? directory : i <= c->includes.len ? c->includes.data[i - 1]
            : c->system_includes.data[i - c->includes.len - 1];
        const char *candidate = name[0] == '/' ? name : format(c, "%s/%s", dir, name);
        FILE *file = fopen(candidate, "rb");
        if (file) {
            *resolved = candidate;
            *index = i;
            return file;
        }
    }
    return NULL;
}

static FILE *find_header(Context *c, Tokens args, Loc loc, const char **resolved,
                         size_t *index)
{
    bool local;
    const char *name = header_name(c, args, &local);
    if (!name || !*name) {
        error(c, loc, "expected a quoted or bracketed header name");
        return NULL;
    }
    return open_header(c, name, local, resolved, index);
}

static bool include_file(Context *c, Tokens args, Loc loc, Tokens *result, unsigned depth)
{
    /* Only a complete, unadorned header-name is exempt from expansion.
       Otherwise the whole directive is the pp-tokens form of #include. */
    if (!(args.len == 1 && args.data[0].kind == HEADER_NAME))
        args = expand(c, args, 0);
    const char *path = NULL;
    size_t index;
    FILE *file = find_header(c, args, loc, &path, &index);
    if (!file) {
        if (!c->failed)
            error(c, loc, "header '%s' not found", path);
        return false;
    }
    char *canonical = realpath(path, NULL);
    if (canonical) {
        path = copy(c, canonical, strlen(canonical));
        free(canonical);
    }
    const char *saved_path = c->include_path;
    bool saved_system_header = c->in_system_header;
    c->include_path = path;
    c->in_system_header = index ? index > c->includes.len : saved_system_header;
    bool ok = read_source(c, path, file, result, depth + 1);
    c->include_path = saved_path;
    c->in_system_header = saved_system_header;
    fclose(file);
    return ok;
}

static void flush(Context *c, Tokens *pending, Tokens *out)
{
    Tokens result = expand(c, *pending, 0);
    for (size_t i = 0; i < result.len; i++)
        PUSH(c, *out, result.data[i]);
    pending->len = 0;
}

static void pragma(Context *c, Tokens args, Loc loc, Tokens *result)
{
    if (args.len) {
        PUSH(c, *result, ((Token){.kind = PRAGMA_UNKNOWN, .loc = loc, .text = joined(c, args, true)}));
    }
}

static bool read_source(Context *c, const char *path, FILE *file, Tokens *result, unsigned depth)
{
    if (depth > 128) {
        error(c, (Loc){.file = path}, "include nesting exceeds 128 levels");
        return false;
    }
    size_t length = 0, capacity = 8192;
    char *bytes = malloc(capacity);
    if (!bytes) {
        error(c, (Loc){.file = path}, "out of memory reading source");
        return false;
    }
    for (;;) {
        length += fread(bytes + length, 1, capacity - length, file);
        if (length < capacity)
            break;
        char *larger = capacity <= SIZE_MAX / 2 ? realloc(bytes, capacity * 2) : NULL;
        if (!larger) {
            error(c, (Loc){.file = path}, "out of memory reading source");
            free(bytes);
            return false;
        }
        bytes = larger;
        capacity *= 2;
    }
    Tokens raw = {0}, pending = {0};
    if (ferror(file))
        error(c, (Loc){.file = path}, "error reading source");
    else
        scan(c, path, bytes, length, &raw);
    free(bytes);
    Branches branches = {0};
    const char *logical_file = path;
    int64_t line_delta = 0;
    for (size_t start = 0; start < raw.len && !c->failed;) {
        size_t end = start;
        while (end < raw.len && raw.data[end].kind != NEWLINE)
            end++;
        Tokens line = {.data = raw.data + start, .len = end - start};
        start = end + 1;
        unsigned physical_line = raw.data[end].loc.line;
        if (!line.len)
            continue;
        bool directive_line = at(line, 0, "#");
        if (directive_line)
            flush(c, &pending, result);
        for (size_t i = 0; i < line.len; i++) {
            Loc *loc = &line.data[i].loc;
            loc->file = logical_file;
            loc->line = (unsigned)(loc->line + line_delta);
            loc->end_line = (unsigned)(loc->end_line + line_delta);
            loc->system_header = c->in_system_header;
        }
        Branch *branch = branches.len ? &branches.data[branches.len - 1] : NULL;
        bool active = !branch || branch->active;
        bool definition = directive_line && at(line, 1, "define");
        if (active && !definition)
            for (size_t i = 0; i < line.len; i++)
                if (line.data[i].kind == WORD && is(line.data[i], "__VA_ARGS__"))
                    error(c, line.data[i].loc, "__VA_ARGS__ is only permitted in a variadic macro replacement list");
        if (!directive_line) {
            if (active) {
                line.data[0].space = true;
                for (size_t i = 0; i < line.len; i++)
                    PUSH(c, pending, line.data[i]);
            }
            continue;
        }
        if (line.len == 1)
            continue;
        Token directive = line.data[1];
        Loc loc = directive.loc;
        Tokens args = tail(line, 2);
        if (is(directive, "if") || is(directive, "ifdef") || is(directive, "ifndef")) {
            bool value = false;
            if (active) {
                if (is(directive, "if"))
                    value = test_condition(c, args, loc);
                else if (args.len == 1 && args.data[0].kind == WORD)
                    value = defined(c, args.data[0].text) == is(directive, "ifdef");
                else
                    error(c, loc, "expected an identifier after #%s", directive.text);
            }
            Branch item = {active, value, active && value, false, loc};
            PUSH(c, branches, item);
        } else if (is(directive, "elif") || is(directive, "else") || is(directive, "endif")) {
            if (!branch) {
                error(c, loc, "unexpected #%s", directive.text);
            } else if (branch->parent && args.len &&
                       (is(directive, "else") || is(directive, "endif"))) {
                error(c, loc, "unexpected tokens after #%s", directive.text);
            } else if (is(directive, "endif")) {
                branches.len--;
            } else if (branch->otherwise) {
                error(c, loc, "#%s after #else", directive.text);
            } else {
                branch->otherwise = is(directive, "else");
                bool eligible = branch->parent && !branch->taken;
                if (!eligible || branch->otherwise)
                    branch->active = eligible;
                else
                    branch->active = test_condition(c, args, loc);
                branch->taken |= branch->active;
            }
        } else if (!active) {
            continue;
        } else if (is(directive, "define")) {
            if (args.len && args.data[0].kind == WORD && protected_macro(args.data[0].text) &&
                !equal(args.data[0].text, "__STDC_ISO_10646__"))
                error(c, loc, "cannot redefine '%s'", args.data[0].text);
            else
                define(c, args, loc);
        } else if (is(directive, "undef")) {
            if (args.len != 1 || args.data[0].kind != WORD)
                error(c, loc, "expected an identifier after #undef");
            else if (protected_macro(args.data[0].text))
                error(c, loc, "cannot undefine '%s'", args.data[0].text);
            else
                new_macro(c, args.data[0].text)->undefined = true;
        } else if (is(directive, "include")) {
            include_file(c, args, loc, result, depth);
        } else if (is(directive, "error")) {
            error(c, loc, "#error %s", joined(c, args, false));
        } else if (is(directive, "pragma")) {
            pragma(c, args, loc, result);
        } else if (is(directive, "line")) {
            args = expand(c, args, 0);
            char *finish = NULL;
            unsigned long n = args.len ? strtoul(args.data[0].text, &finish, 10) : 0;
            if (!n || n > INT32_MAX || !finish || *finish || args.len > 2 ||
                (args.len == 2 && (args.data[1].kind != STRING || args.data[1].text[0] != '"'))) {
                error(c, loc, "invalid #line directive");
            } else {
                line_delta = (int64_t)n - physical_line - 1;
                if (args.len > 1 && args.data[1].kind == STRING) {
                    Token filename = args.data[1];
                    unsigned char *name = alloc(c, strlen(filename.text) + 1);
                    size_t name_length = decode_string_literal(c, filename, 1, name);
                    name[name_length] = 0;
                    logical_file = (const char *)name;
                }
            }
        } else {
            error(c, loc, "unsupported preprocessing directive #%s", directive.text);
        }
    }
    if (branches.len && !c->failed)
        error(c, branches.data[branches.len - 1].loc, "unterminated conditional directive");
    flush(c, &pending, result);
    return !c->failed;
}

static void command_define(Context *c, const char *spec)
{
    const char *sep = strchr(spec, '=');
    const char *line = sep ? format(c, "%.*s %s", (int)(sep - spec), spec, sep + 1)
                           : format(c, "%s 1", spec);
    Tokens tokens = {0};
    if (scan(c, "<command-line>", line, strlen(line), &tokens)) {
        tokens.len--;
        define(c, tokens, (Loc){.file = "<command-line>", .line = 1, .column = 1});
    }
}

bool preprocess(Context *c, const char *path, FILE *input, Tokens *result)
{
    time_t now = time(NULL);
    struct tm date;
    char date_buffer[32] = "Jan  1 1970", time_buffer[16] = "00:00:00";
    if (now != (time_t)-1 && localtime_r(&now, &date)) {
        static const char *const months[] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
        };
        long year = (long)date.tm_year + 1900;
        if (date.tm_mon >= 0 && date.tm_mon < 12 && date.tm_mday >= 1 && date.tm_mday <= 31 &&
            year >= 1 && year <= 9999)
            snprintf(date_buffer, sizeof date_buffer, "%s %2d %04ld", months[date.tm_mon],
                     date.tm_mday, year);
        char formatted[16];
        if (strftime(formatted, sizeof formatted, "%H:%M:%S", &date) == 8)
            memcpy(time_buffer, formatted, 9);
    }
    c->date_macro = quoted(c, date_buffer);
    c->time_macro = quoted(c, time_buffer);
    static const char *const builtins[] = {
        "__STDC__=1", "__STDC_ISO_10646__=201706L", "__STDC_UTF_16__=1",
        "__STDC_UTF_32__=1", "__GCC_IEC_559=0", "__GCC_IEC_559_COMPLEX=0", "__MCC__=1",
        "__linux__=1", "__unix__=1", "__LP64__=1", "__SIZEOF_POINTER__=8", "__BIGGEST_ALIGNMENT__=16"
    };
    for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++)
        command_define(c, builtins[i]);
    command_define(c, c->freestanding ? "__STDC_HOSTED__=0" : "__STDC_HOSTED__=1");
    command_define(c, "__STDC_VERSION__=201112L");
    if (c->target == &aarch64_linux) {
        command_define(c, "__aarch64__=1");
        command_define(c, "__AARCH64EL__=1");
        command_define(c, "__LDBL_MANT_DIG__=113");
    } else {
        command_define(c, "__x86_64__=1");
        command_define(c, "__amd64__=1");
        command_define(c, "__LDBL_MANT_DIG__=64");
    }
    if (c->target->char_unsigned)
        command_define(c, "__CHAR_UNSIGNED__=1");
    command_define(c, c->target->wchar_unsigned ? "__WCHAR_TYPE__=unsigned int" : "__WCHAR_TYPE__=int");
    command_define(c, "__STRICT_ANSI__=1");
    for (size_t i = 0; i < c->macro_options.len; i++) {
        const char *option = c->macro_options.data[i];
        if (option[0] == 'D')
            command_define(c, option + 1);
        else if (protected_macro(option + 1))
            error(c, (Loc){.file = "<command-line>"}, "cannot undefine '%s'", option + 1);
        else
            new_macro(c, option + 1)->undefined = true;
    }
    c->include_path = path;
    return !c->failed && read_source(c, path, input, result, 0);
}

static void write_preprocessed_text(FILE *out, const char *text)
{
    static const char keys[] = "=/\'()!<>-";
    for (const char *p = text; *p; p++) {
        fputc(*p, out);
        if (p[0] == '?' && p[1] == '?' && p[2] && strchr(keys, p[2]))
            fputs("\\\n", out);
    }
}

void write_tokens(Context *c, FILE *out, Tokens tokens, bool markers)
{
    const char *file = NULL;
    unsigned line = 0;
    bool system = false, after_pragma = false, line_start = true;
    for (size_t i = 0; i < tokens.len; i++) {
        Token t = tokens.data[i];
        bool pragma = t.kind == PRAGMA_UNKNOWN;
        bool same_file = i && equal(file, t.loc.file);
        bool marker = markers && (pragma || after_pragma ||
                                   ((system || t.loc.system_header) &&
                                    (!same_file || system != t.loc.system_header ||
                                     (t.loc.line != line && t.loc.line != line + 1))));
        if (marker) {
            if (!line_start)
                fputc('\n', out);
            fprintf(out, "#line %u ", t.loc.line);
            write_preprocessed_text(out, quoted(c, t.loc.file));
            fputc('\n', out);
        } else if (!line_start) {
            fputc(pragma || t.loc.line != line || !same_file ? '\n' : ' ', out);
        }
        if (pragma) {
            fputs("#pragma ", out);
            write_preprocessed_text(out, t.text);
            fputc('\n', out);
            line_start = true;
        } else {
            write_preprocessed_text(out, spelling(t));
            line_start = false;
        }
        file = t.loc.file;
        line = t.loc.line;
        system = t.loc.system_header;
        after_pragma = pragma;
    }
    if (!line_start)
        fputc('\n', out);
}
