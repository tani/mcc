"""Generate exact complex constant-expression checks without a C oracle."""

from itertools import product
from fractions import Fraction
from random import Random

from floating_matrix import literal, power_of_two, round_binary


def complex_product_cancellation_matrix():
    """Check near cancellation and rounding using exact integer products."""
    rng = Random(882201)
    lines = ["#include <complex.h>", "#include <float.h>", "#include <fenv.h>",
             "#include <stdio.h>", "#pragma STDC FENV_ACCESS ON",
             "#pragma STDC CX_LIMITED_RANGE OFF",
             "struct sample { long double a, b, c, d, expected[4]; };"]
    for precision in (64, 113):
        base = 1 << (precision - 1)
        records, expressions = [], []
        for index in range(540):
            shift = index % 2
            if index < 240:
                if not shift:
                    a, b = base + rng.randrange(base), base + rng.randrange(base)
                    c = a + rng.randrange(-100000, 100001)
                    if c < base or c >= 2 * base:
                        c = a
                    d = a * b // c
                else:
                    while True:
                        a = base + rng.randrange(base // 4)
                        b = base + rng.randrange(base // 4)
                        c = base + base // 2 + rng.randrange(base // 8)
                        d = 2 * a * b // c
                        if base <= d < 2 * base:
                            break
                if (1 << shift) * a * b == c * d:
                    d -= 1
            else:
                a, b = base + rng.randrange(base), base + rng.randrange(base)
                c, d = base + rng.randrange(base), base + rng.randrange(base)
            scale = rng.choice((-8000, -4000, 0, 4000, 8000))
            exact = Fraction((1 << shift) * a * b - c * d, base * base) * power_of_two(2 * scale)
            values = [literal(a, -(precision - 1) + shift + scale, "L"),
                      literal(b, -(precision - 1) + scale, "L"),
                      literal(c, -(precision - 1) + scale, "L"),
                      literal(d, -(precision - 1) + scale, "L")]
            expected = [literal(significand, exponent, "L")
                        for significand, exponent, _ in
                        (round_binary(exact, precision, mode) for mode in range(4))]
            records.append("{" + ",".join(values) + ",{ " + ",".join(expected) + " }}")
            expressions.append(f"CMPLXL({values[0]},{values[2]}) * CMPLXL({values[1]},{values[3]})")
        lines.extend((f"#if LDBL_MANT_DIG == {precision}",
                      "static const struct sample samples[] = {" + ",".join(records) + "};",
                      "static const long double complex products[] = {" + ",".join(expressions) + "};",
                      "#endif"))
    # Construct x87 results immediately around a destination midpoint while
    # differing only in bits below the binary128 intermediate precision.
    base = 1 << 63
    midpoint_records, midpoint_products = [], []
    for index in range(96):
        delta = (-1, 0, 1)[index % 3]
        while True:
            a = base + (rng.randrange(base) | 1)
            b = base + (((1 << 62) + delta) * pow(a, -1, base) % base)
            difference = a * b - base * base
            if difference.bit_length() == 127:
                break
        a_literal, b_literal = literal(a, -63, "L"), literal(b, -63, "L")
        exact = Fraction(difference, base * base)
        expected = [literal(significand, exponent, "L")
                    for significand, exponent, _ in
                    (round_binary(exact, 64, mode) for mode in range(4))]
        midpoint_records.append("{" + a_literal + "," + b_literal + ",{ " +
                                ",".join(expected) + " }}")
        midpoint_products.append(f"CMPLXL({a_literal},1.0L) * CMPLXL({b_literal},1.0L)")
    lines.extend(("#if LDBL_MANT_DIG == 64",
                  "struct midpoint { long double a, b, expected[4]; };",
                  "static const struct midpoint midpoints[] = {" + ",".join(midpoint_records) + "};",
                  "static const long double complex midpoint_products[] = {" +
                  ",".join(midpoint_products) + "};", "#endif"))
    lines.extend((
        "int main(void) {",
        "int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};",
        "int opposite[] = {0, 2, 1, 3};",
        "for (int mode = 0; mode < 4; ++mode) { if (fesetround(modes[mode])) return 1;",
        "for (unsigned i = 0; i < sizeof samples / sizeof *samples; ++i) {",
        "volatile long double a = samples[i].a, b = samples[i].b;",
        "volatile long double c = samples[i].c, d = samples[i].d;",
        "long double complex left = CMPLXL(a, c), right = CMPLXL(b, d);",
        "long double actual = creall(left * right);",
        "if (actual != samples[i].expected[mode] || creall(products[i]) != samples[i].expected[0]) {",
        'printf("case %u mode %d: %La expected %La\\n", i, mode, actual, samples[i].expected[mode]);',
        "return 2; }",
        "long double negative = -samples[i].expected[opposite[mode]];",
        "if (creall(CMPLXL(-a, -c) * right) != negative ||",
        "    cimagl(left * CMPLXL(d, -b)) != negative) return 3;",
        "} }",
        "#if LDBL_MANT_DIG == 64",
        "for (int mode = 0; mode < 4; ++mode) { if (fesetround(modes[mode])) return 4;",
        "for (unsigned i = 0; i < sizeof midpoints / sizeof *midpoints; ++i) {",
        "volatile long double a = midpoints[i].a, b = midpoints[i].b;",
        "if (feclearexcept(FE_ALL_EXCEPT) || feraiseexcept(FE_DIVBYZERO)) return 6;",
        "long double actual = creall(CMPLXL(a, 1.0L) * CMPLXL(b, 1.0L));",
        "int flags = fetestexcept(FE_DIVBYZERO | FE_INEXACT);",
        "if (actual != midpoints[i].expected[mode] ||",
        "    creall(midpoint_products[i]) != midpoints[i].expected[0] ||",
        "    flags != (FE_DIVBYZERO | FE_INEXACT)) {",
        'printf("midpoint %u mode %d: %La expected %La\\n", i, mode, actual, midpoints[i].expected[mode]);',
        "return 5; }",
        "} }", "#endif", "return 0; }"))
    return "\n".join(lines)


def complex_static_runtime_matrix():
    """Compare static and runtime complex arithmetic at varied exponents."""
    rng = Random(20261129)
    inputs, results = [], []
    for i in range(200):
        def scalar():
            sign = "-" if rng.randrange(2) else ""
            return f"{sign}0x1.{rng.getrandbits(52):013x}p{rng.randint(-1000, 1000):+d}"

        a, b, c, d = (scalar() for _ in range(4))
        inputs.append(f"{{{a},{b},{c},{d}}}")
        results.append(f"CMPLX({a},{b}) {'*' if i % 2 == 0 else '/'} CMPLX({c},{d})")
    return "\n".join((
        "#include <complex.h>",
        "#include <math.h>",
        f"static const double operands[][4] = {{{','.join(inputs)}}};",
        f"static const double complex expected[] = {{{','.join(results)}}};",
        "static int same(double a, double b) { return a == b || (isnan(a) && isnan(b)); }",
        "int main(void) {",
        "for (unsigned i = 0; i < sizeof expected / sizeof *expected; ++i) {",
        "volatile double a = operands[i][0], b = operands[i][1];",
        "volatile double c = operands[i][2], d = operands[i][3];",
        "double complex x = CMPLX(a, b), y = CMPLX(c, d);",
        "double complex actual = i % 2 ? x / y : x * y;",
        "if (!same(creal(actual), creal(expected[i])) || "
        "!same(cimag(actual), cimag(expected[i]))) return 1;",
        "} return 0; }",
    ))


def complex_constant_matrix():
    source = ["#include <complex.h>"]
    checks = ["int main(void) {"]
    for name, kind, suffix, real, imaginary in (
        ("f", "float", "f", "crealf", "cimagf"),
        ("d", "double", "", "creal", "cimag"),
        ("l", "long double", "L", "creall", "cimagl"),
    ):
        products, quotients, converted, truths, inputs, expected = [], [], [], [], [], []
        for ar, ai, br, bi in product(range(-2, 3), range(-2, 3), (-1, 1), (-1, 1)):
            def literal(value):
                return f"({value}.0{suffix})"

            a = f"({literal(ar)} + {literal(ai)} * I)"
            b = f"({literal(br)} + {literal(bi)} * I)"
            multiply, divide = f"({a} * {b})", f"({a} / {b})"
            product_real, product_imag = ar * br - ai * bi, ar * bi + ai * br
            quotient_real2, quotient_imag2 = ar * br + ai * bi, ai * br - ar * bi
            products.append(multiply)
            quotients.append(divide)
            converted.append(f"(int){divide}")
            truths.append(f"(_Bool){multiply}")
            inputs.append("{%d,%d,%d,%d}" % (ar, ai, br, bi))
            expected.append("{%d,%d,%d,%d,%d,%d}" % (
                product_real, product_imag, quotient_real2, quotient_imag2,
                abs(quotient_real2) // 2 * (-1 if quotient_real2 < 0 else 1),
                int(product_real != 0 or product_imag != 0)))
        source.extend((
            f"static {kind} _Complex products_{name}[] = {{{','.join(products)}}};",
            f"static {kind} _Complex quotients_{name}[] = {{{','.join(quotients)}}};",
            f"static int converted_{name}[] = {{{','.join(converted)}}};",
            f"static _Bool truths_{name}[] = {{{','.join(truths)}}};",
            f"static const int inputs_{name}[][4] = {{{','.join(inputs)}}};",
            f"static const int expected_{name}[][6] = {{{','.join(expected)}}};",
        ))
        checks.append(f"""for (unsigned i = 0; i < sizeof products_{name} / sizeof *products_{name}; ++i) {{
            if ({real}(products_{name}[i]) != expected_{name}[i][0] ||
                {imaginary}(products_{name}[i]) != expected_{name}[i][1] ||
                2 * {real}(quotients_{name}[i]) != expected_{name}[i][2] ||
                2 * {imaginary}(quotients_{name}[i]) != expected_{name}[i][3] ||
                converted_{name}[i] != expected_{name}[i][4] ||
                truths_{name}[i] != expected_{name}[i][5]) return 1;
            volatile {kind} ar = inputs_{name}[i][0], ai = inputs_{name}[i][1];
            volatile {kind} br = inputs_{name}[i][2], bi = inputs_{name}[i][3];
            {kind} _Complex a = ar + ai * I, b = br + bi * I;
            if (a * b != products_{name}[i] || a / b != quotients_{name}[i] ||
                (int)(a / b) != converted_{name}[i] || (_Bool)(a * b) != truths_{name}[i]) return 2;
        }}""")
    checks.append("return 0; }")
    return "\n".join(source + checks)
