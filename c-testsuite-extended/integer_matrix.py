"""Check integer constants and runtime operations against exact Python integers."""

from random import Random


def nested_mixed_expression_matrix():
    """Sample nested runtime conversions and compare with another compiler."""
    rng = Random(77149)
    leaves = tuple("abcdefghij")

    def expression(depth):
        if not depth:
            return rng.choice(leaves)
        kind = rng.randrange(7)
        if kind == 0:
            return f"({expression(depth-1)} ? {expression(depth-1)} : {expression(depth-1)})"
        if kind == 1:
            return f"({rng.choice(('!', '~', '+'))}({expression(depth-1)}))"
        if kind == 2:
            return f"((unsigned long long)({expression(depth-1)}) {rng.choice(('<<', '>>'))} {rng.randrange(64)})"
        if kind == 3:
            op = rng.choice(("+", "-", "*", "/", "%"))
            mask = "1ULL" if op in ("/", "%") else "0ULL"
            return (f"((unsigned long long)({expression(depth-1)}) {op} "
                    f"((unsigned long long)({expression(depth-1)}) | {mask}))")
        if kind == 4:
            typ = rng.choice(("unsigned char", "signed char", "short", "unsigned int",
                              "long long", "unsigned long long"))
            return f"(({typ})({expression(depth-1)}))"
        op = rng.choice(("&", "|", "^", "==", "!=", "<", ">", "<=", ">=", "&&", "||"))
        return f"(({expression(depth-1)}) {op} ({expression(depth-1)}))"

    lines = ["#include <stdio.h>", "int main(void) {",
             "volatile int a=-1,b=0,c=1;", "volatile unsigned int d=0xffffffffU,e=7U;",
             "volatile long long f=-9223372036854775807LL,g=9223372036854775807LL;",
             "volatile unsigned long long h=0xffffffffffffffffULL,i=0x8000000000000000ULL;",
             "volatile unsigned short j=65535;"]
    for _ in range(1500):
        lines.append(f'printf("%llu\\n",(unsigned long long)({expression(3)}));')
    return "\n".join(lines + ["return 0;}"])


def nested_unsigned_matrix():
    """Check nested unsigned expressions against Python's exact integers."""
    rng = Random(981501)
    types = (("unsigned char", 8), ("unsigned short", 16), ("unsigned int", 32),
             ("unsigned long", 64), ("unsigned long long", 64))
    values = (0, 1, 0xffff, 0xffffffff, 0x80000000, 0x8000000000000000,
              0xffffffffffffffff, 0xabcdef0123456789)
    mask = (1 << 64) - 1

    def expression(depth):
        if not depth:
            index = rng.randrange(len(values))
            return chr(ord("a") + index), values[index]
        kind = rng.randrange(4)
        if kind == 0:
            source, value = expression(depth - 1)
            name, width = rng.choice(types)
            return f"({name})({source})", value & ((1 << width) - 1)
        if kind == 1:
            source, value = expression(depth - 1)
            operator, shift = rng.choice(("<<", ">>")), rng.randrange(64)
            result = value << shift if operator == "<<" else value >> shift
            return f"((unsigned long long)({source}) {operator} {shift})", result & mask
        left, x = expression(depth - 1)
        right, y = expression(depth - 1)
        operator = rng.choice(("+", "-", "*", "^", "|", "&"))
        result = {"+": lambda: x + y, "-": lambda: x - y, "*": lambda: x * y,
                  "^": lambda: x ^ y, "|": lambda: x | y, "&": lambda: x & y}[operator]()
        return (f"((unsigned long long)({left}) {operator} (unsigned long long)({right}))",
                result & mask)

    lines = ["#include <limits.h>", "#include <stdio.h>",
             '_Static_assert(CHAR_BIT == 8 && sizeof(unsigned short) == 2 && '
             'sizeof(unsigned int) == 4 && sizeof(unsigned long) == 8 && '
             'sizeof(unsigned long long) == 8, "target widths");',
             "int main(void) {"]
    lines.extend(f"volatile unsigned long long {chr(ord('a') + i)} = 0x{value:x}ULL;"
                 for i, value in enumerate(values))
    for index in range(1200):
        source, expected = expression(3)
        lines.append(f'if ((unsigned long long)({source}) != 0x{expected:x}ULL) '
                     f'{{ printf("nested unsigned case {index}\\n"); return 1; }}')
    return "\n".join(lines + ["return 0; }"])


def compound_conversion_matrix():
    """Check compound assignments with mixed promoted integer types."""
    rng = Random(50028)
    # name, width, signed, rank. Both supported targets use LP64.
    types = (("_Bool", 1, False, 0), ("signed char", 8, True, 1),
             ("unsigned char", 8, False, 1), ("short", 16, True, 2),
             ("unsigned short", 16, False, 2), ("int", 32, True, 3),
             ("unsigned int", 32, False, 3), ("long", 64, True, 4),
             ("unsigned long", 64, False, 4), ("long long", 64, True, 5),
             ("unsigned long long", 64, False, 5))
    operations = ("+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=")

    def convert(value, typ):
        if typ[0] == "_Bool":
            return int(value != 0)
        width, signed = typ[1:3]
        value %= 1 << width
        return value - (1 << width) if signed and value >= 1 << (width - 1) else value

    def promote(typ):
        return types[5] if typ[3] < 3 else typ

    def common(a, b):
        a, b = promote(a), promote(b)
        if a[2] == b[2]:
            return a if a[3] >= b[3] else b
        unsigned, signed = (b, a) if a[2] else (a, b)
        if unsigned[3] >= signed[3]:
            return unsigned
        if signed[1] > unsigned[1]:
            return signed
        return next(t for t in types if not t[2] and t[1] == signed[1] and t[3] == signed[3])

    lines = ["int main(void) {"]
    for i in range(600):
        left, right = rng.choice(types), rng.choice(types)
        op = rng.choice(operations)
        initial = rng.randrange(0, 8) if op == "<<=" else rng.randrange(-7, 8)
        operand = rng.randrange(0, 4) if op in ("<<=", ">>=") else rng.randrange(1, 8)
        a, b = convert(initial, left), convert(operand, right)
        computation = promote(left) if op in ("<<=", ">>=") else common(left, right)
        x, y = convert(a, computation), (b if op in ("<<=", ">>=") else convert(b, computation))
        if op in ("/=", "%="):
            quotient = (abs(x) // abs(y)) * (-1 if (x < 0) != (y < 0) else 1)
            value = quotient if op == "/=" else x - quotient * y
        else:
            value = {"+=": lambda: x + y, "-=": lambda: x - y, "*=": lambda: x * y,
                     "&=": lambda: x & y, "|=": lambda: x | y, "^=": lambda: x ^ y,
                     "<<=": lambda: x << y, ">>=": lambda: x >> y}[op]()
        stored = convert(convert(value, computation), left)
        expected = stored % (1 << 64)
        lines.append(f"{{ volatile {left[0]} a = {initial}; volatile {right[0]} b = {operand}; "
                     f"{left[0]} result = (a {op} b); "
                     f"if ((unsigned long long)a != {expected}ULL || "
                     f"(unsigned long long)result != {expected}ULL) return 1; }}")
    lines.append("return 0; }")
    return "\n".join(lines)


def bitfield_update_matrix():
    """Check bit-field updates, result values, neighbors and left-side evaluation."""
    rng = Random(17721)
    functions = []
    calls = []
    for index in range(700):
        signed = bool(rng.randrange(2))
        width = rng.randrange(1, 32 if signed else 33)
        mask = (1 << width) - 1
        raw = rng.choice((0, 1, mask, mask >> 1, rng.randrange(mask + 1)))
        value = raw - (1 << width) if signed and raw & (1 << (width - 1)) else raw
        amount = rng.randrange(16)
        operation = rng.choice(("+=", "-=", "|=", "^=", "&=", "post++", "pre--"))
        if operation == "post++":
            calculated, expression = value + 1, "field++"
        elif operation == "pre--":
            calculated, expression = value - 1, "--field"
        else:
            calculated = {"+=": lambda: value + amount, "-=": lambda: value - amount,
                          "|=": lambda: value | amount, "^=": lambda: value ^ amount,
                          "&=": lambda: value & amount}[operation]()
            expression = f"field {operation} {amount}"
        bits = calculated & mask
        stored = bits - (1 << width) if signed and bits & (1 << (width - 1)) else bits
        result = value if operation == "post++" else stored
        field = "((&s + (calls++, 0))->value)"
        expression = expression.replace("field", field)
        qualifier = "volatile " if index % 2 else ""
        typename = "signed" if signed else "unsigned"
        initial = f"{value}" if signed else f"{value}U"
        functions.append(
            f"static int f{index}(void) {{ "
            f"struct S {{ unsigned before:3; {typename} int value:{width}; unsigned after:3; }}; "
            f"{qualifier}struct S s = {{5, {initial}, 3}}; int calls = 0; "
            f"long long result = ({expression}); "
            f"return calls != 1 || result != {result}LL || s.value != {stored}LL || "
            "s.before != 5 || s.after != 3; }")
        calls.append(f"if (f{index}()) return 1;")
    return "\n".join(functions + ["int main(void) {"] + calls + ["return 0; }"])


def signed_bitfield_matrix():
    """Check mcc's signed bit-field conversion against an integer oracle."""
    widths = (1, 2, 3, 7, 8, 15, 16, 31, 32)
    declarations, checks = [], []

    def literal(value):
        return "(-2147483647 - 1)" if value == -(1 << 31) else str(value)

    for width in widths:
        declarations.append(f"struct bits_{width} {{ unsigned before:29; "
                            f"signed int value:{width}; unsigned after:3; }};")
        limit = 1 << (width - 1)
        values = {-(1 << 31), (1 << 31) - 1, -limit, limit - 1, -1, 0, 1}
        values.update(v for v in (-limit - 1, limit, limit + 1)
                      if -(1 << 31) <= v < (1 << 31))
        for index, value in enumerate(sorted(values)):
            bits = value & ((1 << width) - 1)
            expected = bits - (1 << width) if bits >= limit else bits
            name = f"initial_{width}_{index}"
            declarations.append(f"static struct bits_{width} {name} = "
                                f"{{ 0x1234567, {literal(value)}, 5 }};")
            checks.append(f"{{ volatile int input = {literal(value)}; "
                          f"volatile struct bits_{width} item = {{ 0x1234567, 0, 5 }}; "
                          f"int result = (item.value = input); "
                          f"if ({name}.value != {literal(expected)} || "
                          f"{name}.before != 0x1234567 || {name}.after != 5 || "
                          f"result != {literal(expected)} || item.value != {literal(expected)} || "
                          "item.before != 0x1234567 || item.after != 5) return 1; }")
    return "\n".join(declarations + ["int main(void) {"] + checks + ["return 0; }"])


def integer_constant_matrix():
    # The supported Linux targets use 32-bit int and 64-bit long long.
    rng = Random(66112)
    types = (("int", 32, False, "", "i"),
             ("unsigned int", 32, True, "U", "u"),
             ("long long", 64, False, "LL", "l"),
             ("unsigned long long", 64, True, "ULL", "ul"))
    source = []
    for typ, bits, unsigned, suffix, name in types:
        mask = (1 << bits) - 1
        minimum = 0 if unsigned else -(1 << (bits - 1))
        maximum = mask if unsigned else (1 << (bits - 1)) - 1
        values = [minimum, minimum + 1, 0, 1, 2, 7, 255,
                  maximum // 2, maximum - 1, maximum]
        if not unsigned:
            values += [-1, -2, -7, -255]

        def literal(n):
            if n == -(1 << (bits - 1)):
                return f"(-{maximum}{suffix} - 1{suffix})"
            return f"({n}{suffix})"

        checks = []
        while len(checks) < 240:
            a, b = rng.choice(values), rng.choice(values)
            op = rng.choice(("+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>"))
            if op in ("<<", ">>"):
                b = rng.choice((0, 1, 2, 7, bits - 2, bits - 1))
            if op in ("/", "%"):
                if not b or (not unsigned and a == minimum and b == -1):
                    continue
                quotient = (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1)
                value = quotient if op == "/" else a - quotient * b
            elif op == "+":
                value = a + b
            elif op == "-":
                value = a - b
            elif op == "*":
                value = a * b
            elif op == "&":
                value = a & b
            elif op == "|":
                value = a | b
            elif op == "^":
                value = a ^ b
            elif op == "<<":
                if not unsigned and a < 0:
                    continue
                value = a << b
            else:
                # Both targets document arithmetic right shift for negative integers.
                value = a >> b
            if unsigned:
                value &= mask
            if minimum <= value <= maximum:
                checks.append((a, b, op, value))

        for n, (a, b, op, value) in enumerate(checks):
            source.append(f'_Static_assert(({literal(a)} {op} {literal(b)}) == '
                          f'{literal(value)}, "{name}-{n}");')
        source.append(f"int check_{name}(void) {{")
        for n, (a, b, op, value) in enumerate(checks):
            source.append(f"{{ volatile {typ} a = {literal(a)}, b = {literal(b)}; "
                          f"if ((a {op} b) != {literal(value)}) return {n + 1}; }}")
        source.append("return 0; }")
    source.append("int main(void) { return !!(check_i() || check_u() || check_l() || check_ul()); }")
    return "\n".join(source)


def floating_to_integer_matrix():
    """Test representable conversions against exact half-integer arithmetic."""
    sources = (("float", "f", 24), ("double", "", 53), ("long double", "L", 64))
    destinations = (("signed char", 8, False), ("unsigned char", 8, True),
                    ("short", 16, False), ("unsigned short", 16, True),
                    ("int", 32, False), ("unsigned int", 32, True),
                    ("long", 64, False), ("unsigned long", 64, True),
                    ("long long", 64, False), ("unsigned long long", 64, True))
    declarations, checks = [], []
    index = 0
    for source_type, suffix, precision in sources:
        for destination, width, unsigned in destinations:
            low = 0 if unsigned else -(1 << (width - 1))
            high = (1 << (width if unsigned else width - 1)) - 1
            # Numerators in units of one half, including values near the
            # conversion limits and both sides of zero.
            samples = {0, -3, -2, -1, 1, 2, 3}
            for value in (low, low + 1, high - 1, high, 1 << (width - 1)):
                samples.update(2 * value + delta for delta in (-1, 0, 1))
            for bit in (7, 15, 23, 31, 52, 62, 63):
                samples.update((2 * ((1 << bit) - 1), 2 * (1 << bit),
                                -2 * ((1 << bit) - 1), -2 * (1 << bit)))
            for numerator in sorted(samples):
                magnitude = abs(numerator)
                significant = (magnitude >> ((magnitude & -magnitude).bit_length() - 1)).bit_length() if magnitude else 0
                integer = magnitude // 2 * (-1 if numerator < 0 else 1)
                if significant > precision or not low <= integer <= high:
                    continue
                literal = f"{'-' if numerator < 0 else ''}0x{magnitude:x}p-1{suffix}"
                if integer == -(1 << 63):
                    expected = "(-9223372036854775807LL - 1LL)"
                else:
                    expected = f"{integer}{'ULL' if unsigned else 'LL'}"
                declarations.append(f'static {destination} constant_{index} = ({destination})({literal});')
                if numerator >= 0:
                    declarations.append(f'_Static_assert(({destination})({literal}) == {expected}, "cast {index}");')
                checks.append(f'{{ volatile {source_type} value = {literal}; '
                              f'if (({destination})value != {expected} || constant_{index} != {expected}) return 1; }}')
                index += 1
    return "\n".join([
        "#include <fenv.h>",
        "#pragma STDC FENV_ACCESS ON",
    ] + declarations + ["static int check_conversions(void) {"] + checks + [
        "return 0; }",
        "int main(void) {",
        "int original = fegetround();",
        "const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};",
        "if (original < 0) return 2;",
        "for (unsigned i = 0; i < sizeof modes / sizeof *modes; ++i)",
        "    if (fesetround(modes[i]) || check_conversions()) return 3;",
        "return fesetround(original) != 0; }",
    ])


def binary128_to_integer_boundaries():
    """Check sixteenth-integer values at both conversion boundaries."""
    destinations = (("signed char", 8, False), ("unsigned char", 8, True),
                    ("short", 16, False), ("unsigned short", 16, True),
                    ("int", 32, False), ("unsigned int", 32, True),
                    ("long", 64, False), ("unsigned long", 64, True),
                    ("long long", 64, False), ("unsigned long long", 64, True))
    declarations, checks = [], []
    for destination, width, unsigned in destinations:
        low = 0 if unsigned else -(1 << (width - 1))
        high = (1 << (width if unsigned else width - 1)) - 1
        numerators = {16 * boundary + delta for boundary in (low, high)
                      for delta in (-15, -8, -1, 0, 1, 8, 15)}
        for numerator in sorted(numerators):
            integer = (abs(numerator) // 16) * (-1 if numerator < 0 else 1)
            if not low <= integer <= high:
                continue
            literal = f"{'-' if numerator < 0 else ''}0x{abs(numerator):x}p-4L"
            if integer == -(1 << 63):
                expected = "(-9223372036854775807LL - 1LL)"
            else:
                expected = f"{integer}{'ULL' if unsigned else 'LL'}"
            index = len(declarations)
            declarations.append(f"static {destination} constant_{index} = ({destination})({literal});")
            checks.append(f"{{ volatile long double value = {literal}; "
                          f"if (constant_{index} != {expected} || "
                          f"({destination})value != {expected}) return 1; }}")
    return "\n".join([
        "#include <float.h>", "#include <fenv.h>", "#if LDBL_MANT_DIG > 64",
        "#pragma STDC FENV_ACCESS ON",
    ] + declarations + ["static int check_conversions(void) {"] + checks + [
        "return 0; }",
        "int main(void) {",
        "int original = fegetround();",
        "const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};",
        "if (original < 0) return 2;",
        "for (unsigned i = 0; i < sizeof modes / sizeof *modes; ++i)",
        "    if (fesetround(modes[i]) || check_conversions()) return 3;",
        "return fesetround(original) != 0; }",
        "#else", "int main(void) { return 0; }", "#endif",
    ])


def binary_conversion_matrix():
    """Check usual arithmetic conversions with an exact integer oracle (LP64)."""
    # name, width, signed, rank, _Generic type code after integer promotions
    types = (("signed char", 8, True, 1, 1), ("unsigned char", 8, False, 1, 1),
             ("short", 16, True, 2, 1), ("unsigned short", 16, False, 2, 1),
             ("int", 32, True, 3, 1), ("unsigned int", 32, False, 3, 2),
             ("long", 64, True, 4, 3), ("unsigned long", 64, False, 4, 4),
             ("long long", 64, True, 5, 5), ("unsigned long long", 64, False, 5, 6))
    operators = ("+", "-", "*", "/", "%", "&", "|", "^", "==", "!=", "<", "<=", ">", ">=")
    mask = (1 << 64) - 1

    def convert(value, typ):
        value %= 1 << typ[1]
        if typ[2] and value >= 1 << (typ[1] - 1):
            value -= 1 << typ[1]
        return value

    def promoted(typ):
        return types[4] if typ[3] < 3 else typ

    def common(a, b):
        a, b = promoted(a), promoted(b)
        if a[2] == b[2]:
            return a if a[3] >= b[3] else b
        unsigned, signed = (a, b) if not a[2] else (b, a)
        if unsigned[3] >= signed[3]:
            return unsigned
        if signed[1] > unsigned[1]:
            return signed
        return next(t for t in types if not t[2] and t[3] == signed[3])

    lines = ['#include <stdio.h>',
             '_Static_assert(sizeof(short) == 2 && sizeof(int) == 4 && '
             'sizeof(long) == 8 && sizeof(long long) == 8, "LP64 target");',
             '#define TYPE(x) _Generic((x), int:1, unsigned int:2, long:3, '
             'unsigned long:4, long long:5, unsigned long long:6)',
             'int main(void) {']
    index = 0
    for left in types:
        for right in types:
            typ = common(left, right)
            for av, bv in ((-3, 7), (126, -33)):
                a = convert(convert(av, left), typ)
                b = convert(convert(bv, right), typ)
                for op in operators:
                    if op in ('/', '%'):
                        quotient = (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1)
                        result = quotient if op == '/' else a - quotient * b
                    else:
                        result = {'+': lambda: a + b, '-': lambda: a - b,
                                  '*': lambda: a * b, '&': lambda: a & b,
                                  '|': lambda: a | b, '^': lambda: a ^ b,
                                  '==': lambda: a == b, '!=': lambda: a != b,
                                  '<': lambda: a < b, '<=': lambda: a <= b,
                                  '>': lambda: a > b, '>=': lambda: a >= b}[op]()
                    comparison = op in ('==', '!=', '<', '<=', '>', '>=')
                    result_type = types[4] if comparison else typ
                    result = convert(int(result), result_type) & mask
                    lines.append(f'{{ _Static_assert((unsigned long long)'
                                 f'(({left[0]})({av}) {op} ({right[0]})({bv})) == {result}ULL, '
                                 f'"constant conversion case {index}"); '
                                 f'volatile {left[0]} a = {av}; volatile {right[0]} b = {bv}; '
                                 f'if (TYPE(a {op} b) != {result_type[4]} || '
                                 f'(unsigned long long)(a {op} b) != {result}ULL) '
                                 f'{{ printf("binary conversion case {index}\\n"); return 1; }} }}')
                    index += 1
    return '\n'.join(lines + ['return 0; }'])
