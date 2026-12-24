"""Generate one hosted C11 program exercising the 5.2.4.1 minimum limits."""


def translation_limits(freestanding=False):
    headers = []
    for i in range(15):
        text = f'#include "mcc_limit_{i + 1}.h"\n' if i < 14 else "#define LIMIT_HEADER 1\n"
        headers.append((f"mcc_limit_{i}.h", text))

    hosted_value = 0 if freestanding else 1
    source = [f"#if __STDC_HOSTED__ != {hosted_value}", '#error wrong hosted mode', "#endif",
              '#include "mcc_limit_0.h"', '#include <stddef.h>']
    source += ["#if 1"] * 63
    source += [f"#define LIMIT_MACRO_{i} {i}" for i in range(4095)]
    params = ", ".join(f"p{i}" for i in range(127))
    args = ", ".join(str(i) for i in range(127))
    terms = " + ".join(f"p{i}" for i in range(127))
    source += [f"#define LIMIT_SUM({params}) ({terms})"]
    variadic_params = ", ".join(f"p{i}" for i in range(126))
    source += [f"#define LIMIT_VARARGS({variadic_params}, ...) (p0 + p125 + __VA_ARGS__)",
               "#define LIMIT_ID(value) value"]
    source += [f"int limit_external_{i};" for i in range(4095)]

    external = "external_" + "x" * 40
    internal = "internal_" + "y" * 70
    macro = "MACRO_" + "z" * 70
    # UCNs count as one character for internal names and macros, but each
    # six-character spelling counts as six for external-name significance.
    unicode_external = "e" + "\\u03b1" * 4 + "x" * 5
    unicode_internal = "i" + "\\u03b1" * 61
    unicode_macro = "m" + "\\u03b1" * 61
    source += [f"int {external}a = 3, {external}b = 5;",
               f"int {unicode_external}a = 41, {unicode_external}b = 43;",
               f"#define {macro}a 7", f"#define {macro}b 11",
               f"#define {unicode_macro}a 47", f"#define {unicode_macro}b 53"]
    source += ["enum LimitEnum { " + ", ".join(f"LIMIT_ENUM_{i}" for i in range(1023)) + " };"]
    source += ["struct LimitMembers { " + " ".join(f"int member_{i};" for i in range(1023)) + " };"]
    source += ["union LimitUnion { " + " ".join(f"int member_{i};" for i in range(1023)) + " };"]
    source += ["struct LimitDeep { " + "struct { " * 62 + "int value; " + "} m; " * 62 + "};"]
    source += ['static const char long_string[] = "' + "x" * 4095 + '";',
               "static unsigned char large_object[65535];"]
    fragment = "x" * 65
    source += ['static const char joined_string[] =']
    source += [f'"{fragment}"'] * 63 + [';']
    source += ['static const wchar_t joined_wide[] =']
    source += [f'L"{fragment}"'] * 63 + [';']
    source += ["static int many_parameters(" + ", ".join(f"int p{i}" for i in range(127)) +
               ") { return p0 + p63 + p126; }"]
    source += ["static int many_cases(int value) { switch (value) {" +
               " ".join(f"case {i}: return {i};" for i in range(1023)) +
               " default: return -1; } }"]
    source += ["int main(void) {"]
    source += [f"int block_{i} = {i};" for i in range(511)]
    source += [f"int {internal}a = 13, {internal}b = 17;",
               f"int {unicode_internal}a = 59, {unicode_internal}b = 61;",
               "int " + "(" * 63 + "declared" + ")" * 63 + " = 19;",
               "int ************pointer = 0;",
               "struct LimitMembers members = {0}; members.member_1022 = 23;",
               "union LimitUnion union_member = {.member_1022 = 31};",
               "struct LimitDeep deep = {0};",
               "large_object[65534] = 29;"]
    source += ["{"] * 126
    expression = "(" * 63 + "1" + ")" * 63
    nested_macro = "LIMIT_ID(" * 63 + "37" + ")" * 63
    source += [f"int nested = {expression};",
               f"int nested_macro = {nested_macro};",
               "if (!LIMIT_HEADER || LIMIT_MACRO_4094 != 4094 || nested != 1 || declared != 19 || pointer) return 1;",
               f"if ({external}a != 3 || {external}b != 5 || {internal}a != 13 || {internal}b != 17) return 2;",
               f"if ({macro}a != 7 || {macro}b != 11 || block_0 != 0 || block_510 != 510) return 3;",
               f"if ({unicode_external}a != 41 || {unicode_external}b != 43 || "
               f"{unicode_internal}a != 59 || {unicode_internal}b != 61 || "
               f"{unicode_macro}a != 47 || {unicode_macro}b != 53) return 8;",
               f"if (LIMIT_SUM({args}) != 8001 || LIMIT_VARARGS({args}) != 251 || "
               "many_parameters(" + args + ") != 189 || nested_macro != 37) return 4;",
               "if (many_cases(1022) != 1022 || LIMIT_ENUM_1022 != 1022 || members.member_1022 != 23) return 5;",
               "if (sizeof long_string != 4096 || long_string[4094] != 'x' || sizeof large_object != 65535 || large_object[65534] != 29 || sizeof deep == 0) return 6;",
               "if (sizeof joined_string != 4096 || joined_string[4094] != 'x' || joined_string[4095] || "
               "sizeof joined_wide / sizeof *joined_wide != 4096 || joined_wide[4094] != L'x' || "
               "joined_wide[4095] || union_member.member_1022 != 31) return 7;",
               "return 0;"]
    source += ["}"] * 126
    source += ["}"]
    source += ["#endif"] * 63
    return "\n".join(source) + "\n", tuple(headers)
