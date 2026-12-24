"""Generate floating-point operations checked against exact rational arithmetic."""

from fractions import Fraction
from random import Random


def x87_product_midpoint_matrix():
    """Check static x87 products immediately around exact rounding ties."""
    rng = Random(831901)
    modulus = 1 << 63
    lines = ["#include <float.h>", "#include <stdio.h>",
             "#if LDBL_MANT_DIG == 64 && LDBL_MAX_EXP == 16384",
             "struct sample { long double left, right, result, expected; };",
             "static const struct sample samples[] = {"]
    count = 0
    for offset in (-1, 0, 1):
        for _ in range(24):
            while True:
                left = modulus + (rng.randrange(modulus) | 1)
                residue = (modulus // 2 + offset) * pow(left, -1, modulus) % modulus
                right = modulus + residue
                product = left * right
                if product < 2 * modulus * modulus:
                    break
            rounded, remainder = divmod(product, modulus)
            if 2 * remainder > modulus or (2 * remainder == modulus and rounded & 1):
                rounded += 1
            a, b = f"0x{left:x}p-63L", f"0x{right:x}p-63L"
            expected = f"0x{rounded:x}p-63L"
            for sign in ("", "-"):
                lines.append(f"{{ {sign}{a}, {b}, {sign}{a} * {b}, {sign}{expected} }},")
                count += 1
    lines.extend(["};", "int main(void) {",
                  "for (unsigned i = 0; i < sizeof samples / sizeof *samples; ++i) {",
                  "volatile long double a = samples[i].left, b = samples[i].right;",
                  "if (samples[i].result != samples[i].expected || a * b != samples[i].expected) {",
                  'printf("x87 product case %u\\n", i); return 1; }',
                  "} return 0; }", "#else", "int main(void) { return 0; }", "#endif"])
    assert count == 144
    return "\n".join(lines)


def floating_constant_environment_matrix():
    """Compare evaluated constant operands with equivalent volatile operands."""
    rng = Random(194129)
    lines = ["#include <fenv.h>", "#include <math.h>", "#include <stdio.h>",
             "#pragma STDC FENV_ACCESS ON", "int main(void) {",
             "int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};",
             "for (int mode = 0; mode < 4; ++mode) {",
             "if (fesetround(modes[mode])) return 1;"]
    for index in range(500):
        typ, precision, suffix, limit = rng.choice((("float", 24, "f", 100),
                                                     ("double", 53, "", 900),
                                                     ("long double", 53, "L", 16000)))

        def operand():
            significand = rng.randrange(1 << (precision - 1), 1 << precision)
            exponent = rng.randrange(-limit, limit + 1) - (precision - 1)
            return f"{'-' if rng.randrange(2) else ''}0x{significand:x}p{exponent}{suffix}"

        left, right, operator = operand(), operand(), rng.choice("+-*/")
        lines.append(
            f"{{ volatile {typ} a = {left}, b = {right}; "
            "if (feclearexcept(FE_ALL_EXCEPT)) return 2; "
            f"volatile {typ} x = a {operator} b; int xf = fetestexcept(FE_ALL_EXCEPT); "
            "if (feclearexcept(FE_ALL_EXCEPT)) return 3; "
            f"volatile {typ} y = ({left}) {operator} ({right}); "
            "int yf = fetestexcept(FE_ALL_EXCEPT); "
            "if ((!(isnan(x) && isnan(y)) && "
            "(x != y || !!signbit(x) != !!signbit(y))) || xf != yf) { "
            f'printf("case {index} mode %d flags %x %x\\n", mode, xf, yf); return 4; }} }}')
    lines.append("} return 0; }")
    return "\n".join(lines)


def hexadecimal_literal_matrix():
    """Compare translation-time hex literals with target libc conversion."""
    rng = Random(21203)
    zeros_rng = Random(53201)
    lines = ["#include <stdlib.h>", "#include <stdio.h>", "#include <math.h>",
             "struct f {const char *text; float value;};",
             "struct d {const char *text; double value;};",
             "struct l {const char *text; long double value;};"]
    for name, suffix, exponent_limit in (("f", "f", 160), ("d", "", 1100),
                                         ("l", "L", 16500)):
        lines.append(f"static const struct {name} {name}s[] = {{")
        for i in range(350):
            digits = "".join(rng.choice("0123456789abcdef")
                             for _ in range(rng.randint(1, 40)))
            sign = "-" if i % 2 else ""
            value = f"{sign}0x1.{digits}p{rng.randint(-exponent_limit, exponent_limit)}"
            lines.append(f'{{"{value}", {value}{suffix}}},')
        # Long runs on either side of the point can cancel a large exponent.
        for i in range(350):
            count = zeros_rng.randrange(250)
            fraction = "".join(zeros_rng.choice("0123456789abcdef") for _ in range(24))
            offset = zeros_rng.choice((-16000, -1074, -150, -20, 0, 20, 100, 1023, 16000))
            sign = "-" if i % 2 else ""
            if i % 4 < 2:
                value = f"{sign}0x0.{'0' * count}1{fraction}p{4 * (count + 1) + offset}"
            else:
                value = f"{sign}0x1{'0' * count}.{fraction}p{-4 * count + offset}"
            lines.append(f'{{"{value}", {value}{suffix}}},')
        # Cover ties and the immediately adjacent hexadecimal source values.
        # Both long-double precisions are included so the same source works on
        # x87 and binary128 targets.
        for precision in {"f": (24,), "d": (53,), "l": (64, 113)}[name]:
            digits = (precision + 7) // 4
            half = 1 << (4 * digits - precision)
            step = 2 * half
            for base in (0, step):
                for delta in (-1, 0, 1):
                    fraction = f"{base + half + delta:0{digits}x}"
                    for sign in ("", "-"):
                        value = f"{sign}0x1.{fraction}p0"
                        lines.append(f'{{"{value}", {value}{suffix}}},')
        lines.append("};")
    lines.append("int main(void) { char *end;")
    for name, parse in (("f", "strtof"), ("d", "strtod"), ("l", "strtold")):
        lines.append(f"for (unsigned i = 0; i < sizeof {name}s / sizeof *{name}s; ++i) {{ "
                     f"long double value = {parse}({name}s[i].text, &end); "
                     f"if (*end || value != {name}s[i].value || "
                     f"(value == 0 && !!signbit(value) != !!signbit({name}s[i].value))) {{ "
                     f'printf("{name} %u %s\\n", i, {name}s[i].text); return 1; }} }}')
    lines.append("return 0; }")
    return "\n".join(lines)


def power_of_two(exponent):
    return Fraction(1 << exponent, 1) if exponent >= 0 else Fraction(1, 1 << -exponent)


def round_binary(value, precision, mode):
    if not value:
        return 0, 0, False
    negative = value < 0
    value = abs(value)
    exponent = value.numerator.bit_length() - value.denominator.bit_length()
    if value < power_of_two(exponent):
        exponent -= 1
    unit_exponent = exponent - precision + 1
    scaled = value / power_of_two(unit_exponent)
    significand, remainder = divmod(scaled.numerator, scaled.denominator)
    if remainder:
        if mode == 0 and (2 * remainder > scaled.denominator or
                          (2 * remainder == scaled.denominator and significand & 1)):
            significand += 1
        elif (mode == 1 and not negative) or (mode == 2 and negative):
            significand += 1
    return -significand if negative else significand, unit_exponent, bool(remainder)


def literal(significand, exponent, suffix):
    sign = "-" if significand < 0 else ""
    return f"{sign}0x{abs(significand):x}p{exponent}{suffix}"


def round_subnormal(value, precision, minimum, mode):
    negative = value < 0
    unit_exponent = minimum - precision + 1
    scaled = abs(value) / power_of_two(unit_exponent)
    significand, remainder = divmod(scaled.numerator, scaled.denominator)
    if remainder:
        if mode == 0 and (2 * remainder > scaled.denominator or
                          (2 * remainder == scaled.denominator and significand & 1)):
            significand += 1
        elif (mode == 1 and not negative) or (mode == 2 and negative):
            significand += 1
    return -significand if negative else significand, unit_exponent, bool(remainder)


def floating_operation_matrix():
    rng = Random(92314)

    def generate(name, typ, precision, suffix):
        lines = [f"static int check_{name}(void) {{",
                 "for (int mode = 0; mode < 4; ++mode) { if (fesetround(modes[mode])) return 1;"]
        for i in range(100):
            first = rng.randrange(1 << (precision - 1), 1 << precision)
            second = rng.randrange(1 << (precision - 1), 1 << precision)
            first_exp = rng.randrange(-20, 21) - (precision - 1)
            second_exp = rng.randrange(-20, 21) - (precision - 1)
            if rng.randrange(2):
                first = -first
            if rng.randrange(2):
                second = -second
            a = Fraction(first) * power_of_two(first_exp)
            b = Fraction(second) * power_of_two(second_exp)
            operation = rng.choice("+-*/")
            exact = {"+": lambda: a + b, "-": lambda: a - b,
                     "*": lambda: a * b, "/": lambda: a / b}[operation]()
            answers = [round_binary(exact, precision, mode) for mode in range(4)]
            expected = ",".join(literal(sig, exponent, suffix) for sig, exponent, _ in answers)
            inexact = int(answers[0][2])
            lines.append(f"{{ volatile {typ} a = {literal(first, first_exp, suffix)}, "
                         f"b = {literal(second, second_exp, suffix)}; "
                         f"const {typ} expected[4] = {{{expected}}}; "
                         "if (feclearexcept(FE_ALL_EXCEPT)) return 2; "
                         f"volatile {typ} result = a {operation} b; "
                         "int flags = fetestexcept(FE_INEXACT); "
                         f"if (result != expected[mode] || (!!flags) != {inexact}) return {i + 3}; }}")
        return "\n".join((*lines, "} return 0; }"))

    return "\n".join(("#include <fenv.h>", "#include <float.h>",
                      "#pragma STDC FENV_ACCESS ON",
                      "static const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};",
                      generate("f", "float", 24, "F"),
                      generate("d", "double", 53, ""),
                      "#if LDBL_MANT_DIG == 64", generate("l", "long double", 64, "L"),
                      "#else", generate("l", "long double", 113, "L"), "#endif",
                      "int main(void) { int old = fegetround(); int a = check_f(), b = check_d(), c = check_l(); "
                      "return fesetround(old) || a || b || c; }"))


def floating_static_matrix():
    rng = Random(197443)

    def generate(name, typ, precision, suffix):
        values, expected = [], []
        for _ in range(100):
            first = rng.randrange(1 << (precision - 1), 1 << precision)
            second = rng.randrange(1 << (precision - 1), 1 << precision)
            first_exp = rng.randrange(-20, 21) - (precision - 1)
            second_exp = rng.randrange(-20, 21) - (precision - 1)
            if rng.randrange(2):
                first = -first
            if rng.randrange(2):
                second = -second
            a = Fraction(first) * power_of_two(first_exp)
            b = Fraction(second) * power_of_two(second_exp)
            operation = rng.choice("+-*/")
            exact = {"+": lambda: a + b, "-": lambda: a - b,
                     "*": lambda: a * b, "/": lambda: a / b}[operation]()
            significand, exponent, _ = round_binary(exact, precision, 0)
            values.append(f"({literal(first, first_exp, suffix)} {operation} "
                          f"{literal(second, second_exp, suffix)})")
            expected.append(literal(significand, exponent, suffix))
        return (f"static const {typ} actual_{name}[] = {{{','.join(values)}}};\n"
                f"static const {typ} expected_{name}[] = {{{','.join(expected)}}};\n"
                f"static int check_{name}(void) {{ for (unsigned i = 0; i < 100; ++i) "
                f"if (actual_{name}[i] != expected_{name}[i]) return 1; return 0; }}")

    return "\n".join(("#include <float.h>",
                      generate("f", "float", 24, "F"),
                      generate("d", "double", 53, ""),
                      "#if LDBL_MANT_DIG == 64", generate("l", "long double", 64, "L"),
                      "#else", generate("l", "long double", 113, "L"), "#endif",
                      "int main(void) { return check_f() || check_d() || check_l(); }"))


def floating_static_subnormal_matrix():
    rng = Random(125117)

    def generate(name, typ, precision, minimum, suffix):
        values, expected = [], []
        unit_exponent = minimum - precision + 1
        boundary = 1 << (precision - 1)
        for _ in range(80):
            significand = rng.choice((3, 7, boundary - 1, boundary - 2,
                                      rng.randrange(3, boundary)))
            if rng.randrange(2):
                significand = -significand
            numerator, denominator = rng.choice(((1, 2), (3, 4)))
            multiply = bool(rng.randrange(2))
            a = Fraction(significand) * power_of_two(unit_exponent)
            b = Fraction(numerator, denominator)
            exact = a * b if multiply else a / b
            rounded, exponent, _ = round_subnormal(exact, precision, minimum, 0)
            assert rounded
            factor = literal(numerator, -1 if denominator == 2 else -2, suffix)
            values.append(f"({literal(significand, unit_exponent, suffix)} "
                          f"{'*' if multiply else '/'} {factor})")
            expected.append(literal(rounded, exponent, suffix))
        return (f"static const {typ} actual_{name}[] = {{{','.join(values)}}};\n"
                f"static const {typ} expected_{name}[] = {{{','.join(expected)}}};\n"
                f"static int check_{name}(void) {{ for (unsigned i = 0; i < 80; ++i) "
                f"if (actual_{name}[i] != expected_{name}[i]) return 1; return 0; }}")

    return "\n".join(("#include <float.h>",
                      generate("f", "float", 24, -126, "F"),
                      generate("d", "double", 53, -1022, ""),
                      "#if LDBL_MANT_DIG == 64", generate("l", "long double", 64, -16382, "L"),
                      "#else", generate("l", "long double", 113, -16382, "L"), "#endif",
                      "int main(void) { return check_f() || check_d() || check_l(); }"))


def floating_subnormal_matrix():
    rng = Random(104155)

    def generate(name, typ, precision, minimum, suffix):
        lines = [f"static int check_{name}(void) {{",
                 "for (int mode = 0; mode < 4; ++mode) { if (fesetround(modes[mode])) return 1;"]
        for i in range(80):
            significand = rng.choice((1, 2, 3, 7, (1 << (precision - 5)) - 1,
                                      rng.randrange(1, 1 << (precision - 5))))
            if rng.randrange(2):
                significand = -significand
            numerator, denominator = rng.choice(((1, 2), (3, 2), (2, 1), (3, 1)))
            multiply = bool(rng.randrange(2))
            unit_exponent = minimum - precision + 1
            a = Fraction(significand) * power_of_two(unit_exponent)
            b = Fraction(numerator, denominator)
            exact = a * b if multiply else a / b
            answers = [round_subnormal(exact, precision, minimum, mode) for mode in range(4)]
            expected = ",".join(literal(sig, exponent, suffix) for sig, exponent, _ in answers)
            inexact, negative = int(answers[0][2]), int(exact < 0)
            multiplier = literal(numerator, -1 if denominator == 2 else 0, suffix)
            lines.append(f"{{ volatile {typ} a = {literal(significand, unit_exponent, suffix)}, "
                         f"b = {multiplier}; const {typ} expected[4] = {{{expected}}}; "
                         "if (feclearexcept(FE_ALL_EXCEPT)) return 2; "
                         f"volatile {typ} result = a {'*' if multiply else '/'} b; "
                         "int flags = fetestexcept(FE_UNDERFLOW | FE_INEXACT); "
                         f"if (result != expected[mode] || (result == 0 && (!!signbit(result)) != {negative}) || "
                         f"(!!(flags & FE_INEXACT)) != {inexact} || "
                         f"(!!(flags & FE_UNDERFLOW)) != {inexact}) return {i + 3}; }}")
        return "\n".join((*lines, "} return 0; }"))

    return "\n".join(("#include <fenv.h>", "#include <float.h>", "#include <math.h>",
                      "#pragma STDC FENV_ACCESS ON",
                      "static const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};",
                      generate("f", "float", 24, -126, "F"),
                      generate("d", "double", 53, -1022, ""),
                      "#if LDBL_MANT_DIG == 64", generate("l", "long double", 64, -16382, "L"),
                      "#else", generate("l", "long double", 113, -16382, "L"), "#endif",
                      "int main(void) { int old = fegetround(); int a = check_f(), b = check_d(), c = check_l(); "
                      "return fesetround(old) || a || b || c; }"))


def integer_to_floating_matrix():
    """Check 64-bit integer conversions against exact binary rounding."""
    rng = Random(412891)
    unsigned = {0, 1, (1 << 64) - 1}
    signed = {0, 1, -1, -(1 << 63), (1 << 63) - 1}
    for exponent in (24, 25, 53, 54, 62, 63):
        for offset in (-3, -1, 0, 1, 3):
            n = (1 << exponent) + offset
            if 0 <= n < 1 << 64:
                unsigned.add(n)
            if 0 <= n < 1 << 63:
                signed.add(n)
                signed.add(-n)
    for _ in range(16):
        unsigned.add(rng.randrange(1 << 64))
        signed.add(rng.randrange(-(1 << 63), 1 << 63))

    def integer_literal(value, is_unsigned):
        if is_unsigned:
            return f"{value}ULL"
        if value == -(1 << 63):
            return "(-9223372036854775807LL - 1LL)"
        return f"{value}LL"

    declarations, checks = [], ["static int check(void) {",
        "for (int mode = 0; mode < 4; ++mode) { if (fesetround(modes[mode])) return 1;"]
    index = 0
    for values, unsigned_type in ((sorted(signed), False), (sorted(unsigned), True)):
        source_type = "unsigned long long" if unsigned_type else "long long"
        for value in values:
            src = integer_literal(value, unsigned_type)
            # Both supported long-double formats represent every 64-bit integer
            # exactly, even though their significand widths differ.
            for typ, precision, suffix in (("float", 24, "f"), ("double", 53, ""),
                                           ("long double", 64, "L")):
                rounded = [round_binary(Fraction(value), precision, mode) for mode in range(4)]
                expected = [literal(significand, exponent, suffix)
                            for significand, exponent, _ in rounded]
                inexact = int(rounded[0][2])
                declarations.append(f"static const {typ} s{index} = ({typ})({src});")
                checks.append(f"{{ volatile {source_type} input = {src}; "
                              f"const {typ} answers[4] = {{{','.join(expected)}}}; "
                              "if (feclearexcept(FE_ALL_EXCEPT)) return 2; "
                              f"volatile {typ} converted = ({typ})input; "
                              "int flags = fetestexcept(FE_ALL_EXCEPT); "
                              f"if (converted != answers[mode] || s{index} != answers[0] || "
                              f"!!(flags & FE_INEXACT) != {inexact} || "
                              "(flags & (FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW))) return 3; }")
                index += 1
    checks.append("} return 0; }")
    return "\n".join(("#include <fenv.h>", "#pragma STDC FENV_ACCESS ON",
                      "static const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};",
                      *declarations, *checks,
                      "int main(void) { int old = fegetround(), result = check(); "
                      "return fesetround(old) || result; }"))
