"""Nested finite complex constant expressions with mixed operand types."""

from random import Random


def nested_complex_constant_matrix():
    rng = Random(167)
    values = ("0.0f", "1.0f", "-1.0f", "0x1.fffffep20f", "0x1.000002p-9f",
              "0x1.fffffep-1f", "16777217.0", "1.0000000000000002", "3.0", "-17.0")

    def expression(depth):
        if not depth or rng.randrange(5) == 0:
            return rng.choice(values)
        left, right = expression(depth - 1), expression(depth - 1)
        kind = rng.randrange(5)
        if kind == 0:
            return f"((float _Complex)({left}) + (float _Complex)({right}) * I)"
        if kind == 1:
            return f"((double _Complex)({left}) + (double _Complex)({right}) * I)"
        if kind == 2:
            return f"(1 ? ({left}) : ({right}))"
        return f"(({left}) {'+' if kind == 3 else '*'} ({right}))"

    lines = ["#include <stdio.h>", "#include <complex.h>"]
    lines.append("static double _Complex rounded = 1 ? 16777217 : (float _Complex)0;")
    lines.extend(f"static double _Complex z{i} = {expression(3)};" for i in range(200))
    lines.append("int main(void) {")
    lines.append("if (creal(rounded) != 16777216.0 || cimag(rounded) != 0) return 1;")
    lines.extend(f'printf("{i} %a %a\\n", creal(z{i}), cimag(z{i}));' for i in range(200))
    lines.append("return 0; }")
    return "\n".join(lines)
