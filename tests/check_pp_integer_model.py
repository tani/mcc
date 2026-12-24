#!/usr/bin/env python3
"""Compare C11 preprocessing integer expressions with a 64-bit model."""
import argparse
from pathlib import Path
import re
import subprocess


MASK = (1 << 64) - 1
MINIMUM = -(1 << 63)
MAXIMUM = (1 << 63) - 1
# In #if, signed and unsigned types have intmax_t and uintmax_t ranges.
VALUES = (
    ("-9223372036854775807LL-1LL", MINIMUM, False),
    ("-9223372036854775807LL", -MAXIMUM, False),
    ("-1000", -1000, False), ("-2", -2, False), ("-1", -1, False),
    ("0", 0, False), ("1", 1, False), ("2", 2, False),
    ("127", 127, False), ("0xffffffff", 0xffffffff, False),
    ("9223372036854775807LL", MAXIMUM, False),
    ("0U", 0, True), ("1U", 1, True), ("2U", 2, True),
    ("0xffffffffU", 0xffffffff, True), ("0x8000000000000000U", 1 << 63, True),
    ("0xffffffffffffffffU", MASK, True),
)
OPERATORS = ("+", "-", "*", "/", "%", "&", "|", "^", "<", "<=", ">", ">=", "==", "!=")
COMPARISONS = frozenset(("<", "<=", ">", ">=", "==", "!="))
SUFFIXES = ("", "u", "U", "l", "L", "ll", "LL", "ul", "uL", "Ul", "UL",
            "lu", "lU", "Lu", "LU", "ull", "uLL", "Ull", "ULL",
            "llu", "llU", "LLu", "LLU")
INVALID_LITERALS = ("1uU", "1lL", "1Ll", "0x", "09", "1.0", "18446744073709551616ULL")


def literal(value, unsigned):
    if unsigned:
        return f"{value}ULL"
    if value == MINIMUM:
        return "(-9223372036854775807LL-1LL)"
    return f"({value}LL)"


def signed(value):
    return value if value <= MAXIMUM else value - (1 << 64)


def quotient(left, right):
    magnitude = abs(left) // abs(right)
    return -magnitude if (left < 0) != (right < 0) else magnitude


def binary(left, right, op, unsigned):
    if op in ("/", "%") and (right == 0 or (not unsigned and left == MINIMUM and right == -1)):
        return None
    if op == "+": value = left + right
    elif op == "-": value = left - right
    elif op == "*": value = left * right
    elif op == "/": value = left // right if unsigned else quotient(left, right)
    elif op == "%": value = left % right if unsigned else left - quotient(left, right) * right
    elif op == "&": value = left & right
    elif op == "|": value = left | right
    elif op == "^": value = left ^ right
    elif op == "<": value = int(left < right)
    elif op == "<=": value = int(left <= right)
    elif op == ">": value = int(left > right)
    elif op == ">=": value = int(left >= right)
    elif op == "==": value = int(left == right)
    else: value = int(left != right)
    result_unsigned = unsigned and op not in COMPARISONS
    if op in ("&", "|", "^"):
        value &= MASK
        if not result_unsigned:
            value = signed(value)
    elif result_unsigned:
        value &= MASK
    elif not MINIMUM <= value <= MAXIMUM:
        return None
    return value, result_unsigned


def make_cases():
    cases = []
    for left_text, left, left_unsigned in VALUES:
        for right_text, right, right_unsigned in VALUES:
            unsigned = left_unsigned or right_unsigned
            a = left & MASK if unsigned else left
            b = right & MASK if unsigned else right
            for op in OPERATORS:
                result = binary(a, b, op, unsigned)
                if result is not None:
                    cases.append((f"(({left_text}) {op} ({right_text}))", *result))
            for condition in (0, 1):
                value = left if condition else right
                if unsigned:
                    value &= MASK
                cases.append((f"({condition} ? ({left_text}) : ({right_text}))", value, unsigned))
    for text, value, unsigned in VALUES:
        for shift in (0, 1, 7, 31, 32, 63):
            # The target documents arithmetic right shift for negative signed values.
            cases.append((f"(({text}) >> {shift})", value >> shift, unsigned))
            if unsigned:
                cases.append((f"(({text}) << {shift})", (value << shift) & MASK, True))
            elif value >= 0 and value <= MAXIMUM >> shift:
                cases.append((f"(({text}) << {shift})", value << shift, False))
    for text, value, unsigned in VALUES:
        # Unevaluated branches are parsed for type but must not be evaluated.
        cases.append((f"(0 && (({text}) / 0))", 0, False))
        cases.append((f"(1 || (({text}) / 0))", 1, False))
        cases.append((f"(1 ? ({text}) : (1 / 0))", value, unsigned))
    # These omit internal parentheses to exercise C operator precedence and
    # associativity rather than just the values of individual operators.
    cases.extend((
        ("1 + 2 * 3", 7, False), ("8 - 3 - 2", 3, False),
        ("16 / 4 / 2", 2, False), ("1 << 3 << 1", 16, False),
        ("1 + 2 << 3 + 1", 48, False), ("32 >> 2 + 1", 4, False),
        ("1 | 2 ^ 3 & 1", 3, False), ("4 == 2 < 3", 0, False),
        ("1 || 0 && 0", 1, False), ("0 && 1 / 0 || 1", 1, False),
        ("1 ? 2 : 0 ? 3 : 4", 2, False), ("0 ? 2 : 0 ? 3 : 4", 4, False),
        ("0 ? 1 / 0 : 1 ? -1 : 1U", MASK, True),
    ))
    for value in (0, 1, 2147483647, 2147483648, 0xffffffff, MAXIMUM, 1 << 63, MASK):
        for base, digits in ((10, str(value)), (8, f"0{value:o}"),
                             (16, f"0x{value:x}"), (16, f"0X{value:X}")):
            for suffix in SUFFIXES:
                unsigned = "u" in suffix.lower()
                if value > MAXIMUM and not unsigned:
                    if base == 10:
                        continue
                    unsigned = True
                token = digits + suffix
                cases.append((token, value, unsigned))
                cases.append((f"(1 ? -1LL : {token})", MASK if unsigned else -1, unsigned))
    return cases


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    compiler = str(parser.parse_args().compiler.resolve())
    cases = make_cases()
    lines = []
    for index, (expression, value, unsigned) in enumerate(cases):
        negative = int(not unsigned and value < 0)
        lines.extend((f"#if (({expression}) != {literal(value, unsigned)}) || "
                      f"((({expression}) < 0) != {negative})",
                      f"#error MCC_PP_CASE_{index}", "#endif"))
    source = "\n".join(lines) + "\n"
    for target in ("aarch64", "x86_64"):
        result = subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                                 "-pedantic-errors", "-E", "-P", "-"],
                                input=source, capture_output=True, text=True)
        if result.returncode or result.stdout.strip():
            print(f"{target}: preprocessing failed or produced unexpected output")
            match = re.search(r"MCC_PP_CASE_(\d+)", result.stderr)
            if match and int(match.group(1)) < len(cases):
                index = int(match.group(1))
                print(f"case {index}: {cases[index]}")
            print(result.stderr[:3000], end="")
            return 1
        for token in INVALID_LITERALS:
            invalid = subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                                      "-pedantic-errors", "-E", "-P", "-"],
                                     input=f"#if {token}\n#endif\n", capture_output=True, text=True)
            if invalid.returncode == 0:
                print(f"{target}: invalid preprocessing number {token!r} was accepted")
                return 1
    print(f"{len(cases)} preprocessing cases and {len(INVALID_LITERALS)} diagnostics passed per target")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
