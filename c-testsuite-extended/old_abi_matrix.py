"""Generate old-style function calls with independently computed results."""

from random import Random

PRELUDE = ("#include <complex.h>\n"
           "struct Pair { int x, y; }; struct F2 { float x, y; }; "
           "struct D3 { double x, y, z; }; struct Large { long x, y, z; };\n")


def old_abi_sources():
    rng = Random(92341)
    types = ("signed char", "unsigned char", "short", "unsigned short", "int",
             "unsigned int", "long", "unsigned long", "float", "double", "long double",
             "float _Complex", "double _Complex", "struct Pair", "struct F2", "struct D3",
             "struct Large")
    caller = [PRELUDE]
    definitions = [PRELUDE]
    cases = []
    for index in range(100):
        parameter_types = [rng.choice(types) for _ in range(rng.randrange(1, 20))]
        caller.append(f"long f{index}();")
        arguments, expressions, declarations = [], [], []
        expected = 0
        for position, kind in enumerate(parameter_types):
            value = rng.randrange(1, 30)
            factor = position % 5 + 1
            if kind == "struct Pair":
                arguments.append(f"(struct Pair){{{value}, {value + 1}}}")
                expressions.append(f"{factor} * (a{position}.x + a{position}.y)")
                expected += factor * (2 * value + 1)
            elif kind in ("struct F2", "struct D3", "struct Large"):
                fields = "xy" if kind == "struct F2" else "xyz"
                floating = kind != "struct Large"
                values = [f"{value + i}.25" if floating else str(value + i)
                          for i in range(len(fields))]
                arguments.append(f"({kind}){{{', '.join(values)}}}")
                parts = [f"(long)(a{position}.{field} * {4 if floating else 1})"
                         for field in fields]
                expressions.append(f"{factor} * ({' + '.join(parts)})")
                expected += factor * sum(4 * (value + i) + 1 if floating else value + i
                                         for i in range(len(fields)))
            elif "_Complex" in kind:
                literal = f"({kind})({value}.25 + {value + 1}.5 * I)"
                arguments.append(literal)
                expected_value = 4 * value + 1 + 2 * (value + 1) + 1
                expressions.append(f"{factor} * (a{position} == {literal} ? {expected_value} : -100000)")
                expected += factor * expected_value
            else:
                floating = kind in ("float", "double", "long double")
                literal = f"{value}.25" if floating else str(value)
                arguments.append(f"({kind}){literal}")
                if floating:
                    expressions.append(f"{factor} * (long)(a{position} * 4)")
                    expected += factor * (4 * value + 1)
                else:
                    expressions.append(f"{factor} * (long)a{position}")
                    expected += factor * value
            declarations.append(f"{kind} a{position};")
        cases.append((index, arguments, expressions, declarations, expected))
    caller.append("int main(void) {")
    for index, arguments, _, _, expected in cases:
        caller.append(f"if (f{index}({', '.join(arguments)}) != {expected}) return {index + 1};")
    caller.append("return 0; }")
    for index, arguments, expressions, declarations, _ in cases:
        parameters = ", ".join(f"a{position}" for position in range(len(arguments)))
        definitions.append(f"long f{index}({parameters}) {' '.join(declarations)} "
                           f"{{ return {' + '.join(expressions)}; }}")
    return "\n".join(caller), "\n".join(definitions)


def old_abi_matrix():
    caller, definitions = old_abi_sources()
    # Remove the duplicate declarations in the combined translation unit.
    return caller + "\n" + definitions[len(PRELUDE):]
