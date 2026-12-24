#!/usr/bin/env python3
"""C11 constraints and execution regressions for mcc."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from decimal import Decimal, localcontext
from itertools import permutations, product
import os
import operator
from pathlib import Path
from random import Random
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from c11_cases import EXECUTION, CONSTRAINTS
from complex_matrix import (complex_constant_matrix, complex_product_cancellation_matrix,
                            complex_static_runtime_matrix)
from floating_matrix import (floating_constant_environment_matrix, floating_operation_matrix, floating_static_matrix,
                             floating_static_subnormal_matrix, floating_subnormal_matrix,
                             hexadecimal_literal_matrix, integer_to_floating_matrix, x87_product_midpoint_matrix)
from complex_constant_matrix import nested_complex_constant_matrix
from initializer_matrix import (aggregate_expression_continuation_matrix, aggregate_override_side_effect_matrix,
                                anonymous_union_continuation_matrix,
                                bitfield_initializer_matrix, designator_continuation_matrix,
                                incomplete_array_initializer_matrix, initializer_matrix,
                                mixed_string_bitfield_override_matrix,
                                nested_union_continuation_matrix, union_array_override_matrix,
                                union_initializer_matrix)
from old_abi_matrix import old_abi_matrix
from integer_matrix import (binary_conversion_matrix, binary128_to_integer_boundaries, bitfield_update_matrix, compound_conversion_matrix, floating_to_integer_matrix, nested_mixed_expression_matrix, nested_unsigned_matrix,
                            integer_constant_matrix, signed_bitfield_matrix)
from limits import translation_limits
from string_matrix import string_literal_matrix, universal_character_boundary_matrix


@dataclass(frozen=True)
class Case:
    name: str
    source: str
    diagnostic: str = ""
    executable: bool = False
    freestanding: bool = False
    libraries: tuple = ()
    reference_libraries: tuple = ()
    reference_flags: tuple = ()
    compare_reference: bool = True
    headers: tuple = ()

    @property
    def flags(self):
        return ["-std=c11", "-pedantic-errors"] + (["-ffreestanding"] if self.freestanding else [])


def types():
    qualifiers = [(), ("const",), ("volatile",), ("const", "volatile")]
    for left, right in product(qualifiers, repeat=2):
        def spelling(parts, base="int"):
            return " ".join((*parts, base, "*"))

        def label(parts):
            return "-".join(parts) or "plain"

        key = f"{label(left)}-{label(right)}"
        a, b = spelling(left), spelling(right)
        common = spelling(sorted(set(left + right)))
        for op, name in (("==", "eq"), ("!=", "ne"), ("<", "lt"), ("<=", "le"),
                         (">", "gt"), (">=", "ge"), ("-", "subtract")):
            yield Case(f"{name}-{key}", f"long f({a} x, {b} y) {{ return x {op} y; }}")
        yield Case(f"conditional-{key}", f"int f(int c, {a} x, {b} y) {{ "
                   f"_Static_assert(_Generic(c ? x : y, {common}: 1, default: 0), \"type\"); "
                   "return 0; }")
        keep = set(right) <= set(left)
        yield Case(f"assignment-{key}", f"void f({a} x, {b} y) {{ x = y; }}",
                   "" if keep else "qualifier")
        v = spelling(right, "void")
        common = spelling(sorted(set(left + right)), "void")
        for order in ("object-first", "void-first"):
            yes, no = ("x", "y") if order == "object-first" else ("y", "x")
            yield Case(f"void-conditional-{key}-{order}", f"int f(int c, {a} x, {v} y) {{ "
                       f"_Static_assert(_Generic(c ? {yes} : {no}, {common}: 1, default: 0), \"type\"); "
                       "return x == y; }")


def array_void_qualifiers():
    """C11 qualifies array elements, not the array pointed to by a pointer."""
    qualifiers = [(), ("const",), ("volatile",), ("const", "volatile")]
    for base, shape, element_q, void_q in product(
            ("int", "_Atomic(int)"), ("[3]", "[2][3]"), qualifiers, qualifiers):
        element = " ".join((*element_q, base))
        void_type = " ".join((*void_q, "void"))
        element_label = "-".join(element_q) or "plain"
        void_label = "-".join(void_q) or "plain"
        label = f"{'atomic' if base.startswith('_') else 'int'}-{shape.count('[')}d-{element_label}-{void_label}"
        declaration = f"{element} (*p){shape}, {void_type} *v"
        expected = f"{void_type} *"
        yield Case(f"array-void-conditional-{label}",
                   f"void f(int c, {declaration}) {{ "
                   f'_Static_assert(_Generic(c ? p : v, {expected}: 1, default: 0), "forward"); '
                   f'_Static_assert(_Generic(c ? v : p, {expected}: 1, default: 0), "reverse"); '
                   f"void *plain = p; {element} (*roundtrip){shape} = plain; "
                   "(void)roundtrip; (void)(p == v); }")
        if void_q:
            yield Case(f"array-void-discard-{label}",
                       f"void f({void_type} *v) {{ {element} (*p){shape} = v; (void)p; }}",
                       "pointer conversion discards qualifiers")


def offsetof_nested_matrix():
    """Check constant offsets against actual addresses in nested aggregates."""
    source = ["#include <stddef.h>",
              "struct Item { unsigned char tag; _Alignas(16) long key; double value[3]; };",
              "union Payload { struct Item item[4][5]; long double alignment; };",
              "struct Container { char prefix; union Payload payload; int tail; };",
              "int main(void) { struct Container object = {0};",
              "unsigned char *base = (unsigned char *)&object;"]
    for i, j, k in product(range(4), range(5), range(3)):
        path = f"payload.item[{i}][{j}].value[{k}]"
        expected = (f"offsetof(struct Container, payload) + "
                    f"({i} * 5 + {j}) * sizeof(struct Item) + "
                    f"offsetof(struct Item, value) + {k} * sizeof(double)")
        source.append(f'_Static_assert(offsetof(struct Container, {path}) == {expected}, "offset");')
        source.append(f"if ((unsigned char *)&object.{path} - base != "
                      f"(ptrdiff_t)offsetof(struct Container, {path})) return 1;")
    source.append("return 0; }")
    return Case("offsetof-nested-matrix", "\n".join(source), executable=True)


def nulls():
    for spelling, name in (("0", "integer"), ("(9 - 9)", "expression"), ("(void *)0", "void-cast"),
                           ("(int)0.0", "float-cast-to-int")):
        for kind, signature in (("object", "const char *"), ("function", "FP")):
            for reverse in (False, True):
                yes, no = (spelling, "p") if reverse else ("p", spelling)
                yield Case(f"null-{name}-{kind}-{reverse}",
                           f"typedef int (*FP)(void); int f(int c, {signature} p) {{ "
                           f"_Static_assert(_Generic(c ? {yes} : {no}, {signature}:1, default:0), \"type\"); "
                           f"{signature} q = {spelling}; return ({yes} == {no}) && q == p; }}")


def constraints():
    for name, source, diagnostic in [
        ("return-const", "char *f(const char *p) { return p; }", "qualifier"),
        ("argument-volatile", "void g(char *); void f(volatile char *p) { g(p); }", "qualifier"),
        ("deep-assignment", "void f(char **x, const char **y) { y = x; }", "incompatible pointer"),
        ("deep-equality", "int f(char **x, const char **y) { return x == y; }", "pointer"),
        ("deep-conditional", "void f(int c, char **x, const char **y) { (void)(c ? x : y); }", "pointer"),
        ("different-equality", "int f(int *x, char *y) { return x == y; }", "pointer"),
        ("nonzero-equality", "int f(int *x) { return x == 1; }", "pointer"),
        ("variable-zero", "int f(int *x) { int z = 0; return x == z; }", "pointer"),
        ("float-zero", "int f(int *x) { return x == 0.0; }", "pointer"),
        ("null-order", "int f(int *x) { return x < 0; }", "pointer"),
        ("void-order", "int f(int *x, void *p) { return x < p; }", "pointer"),
        ("function-order", "int f(int (*x)(void), int (*y)(void)) { return x < y; }", "pointer"),
        ("function-void-assignment", "void *f(int (*p)(void)) { return p; }", "pointer"),
        ("function-void-equality", "int f(int (*x)(void), void *y) { return x == y; }", "pointer"),
        ("function-void-conditional", "void f(int c, int (*x)(void), void *y) { (void)(c ? x : y); }", "pointer"),
        ("qualified-void-not-null", "int f(int (*x)(void)) { return x == (const void *)0; }", "pointer"),
        ("typed-null-not-constant", "int f(char *x) { return x == (int *)0; }", "pointer"),
        ("integer-cast-pointer-not-null", "int f(int *x) { return x == (long)(void *)0; }", "pointer"),
        ("unevaluated-call-not-null", "int g(void); int f(int *x) { return x == (0 && g()); }", "pointer"),
        ("unrelated-function-prototypes", "typedef void F(const int *); typedef void G(int *); int f(F *a,G *b){return a==b;}", "pointer"),
        ("distinct-enums", "enum A { A }; enum B { B }; int f(enum A *x, enum B *y) { return x == y; }", "pointer"),
        ("incompatible-subtraction", "long f(char **x, const char **y) { return x - y; }", "pointer"),
        ("incompatible-redeclaration", "extern int *p; extern const int *p;", "conflicting declaration"),
        ("incompatible-prototypes", "void f(int *); void f(const int *);", "conflicting declaration"),
        ("unprototyped-promotions", "int f(); int f(float);", "conflicting declaration"),
        ("unprototyped-variadic", "int f(); int f(int, ...);", "conflicting declaration"),
        ("restrict-nonpointer", "typedef int Value; restrict Value value;", "restrict"),
        ("restrict-function-pointer", "typedef int (*FP)(void); FP restrict value;", "restrict"),
        ("const-subobject", "struct S { const int value; }; void f(struct S *p, struct S x) { *p = x; }", "modifiable lvalue"),
        ("const-array-subobject", "struct S { const int value[2]; }; void f(struct S *p, struct S x) { *p = x; }", "modifiable lvalue"),
        ("conditional-non-lvalue", "struct S { int v; }; void f(int c, struct S a, struct S b) { (void)&((c ? a : b).v); }", "not an lvalue"),
        ("cast-non-lvalue", "void f(int *p) { (void)&((int *)p); }", "not an lvalue"),
    ]:
        yield Case(name, source, diagnostic)


def preprocessing_integer_matrix():
    # Compare each result with the system compiler without assuming the result
    # of implementation-defined signed shifts or out-of-range operations.
    values = ("0", "1", "-1", "2U", "-2", "0xffffffff", "0xffffffffffffffffU")
    operators = ("==", "!=", "<", "<=", ">", ">=")
    parts = ["#include <stdio.h>", "int main(void) {"]
    for a, b, op in product(values, values, operators):
        parts.extend((f"#if ({a}) {op} ({b})", "putchar('1');", "#else",
                      "putchar('0');", "#endif"))
    parts.extend(("return 0;", "}"))
    yield Case("preprocessor-integer-matrix", "\n".join(parts), executable=True)


def preprocessing_conditional_matrix():
    # Both arms determine the conditional type even when one is not evaluated.
    values = ("-1", "0", "1U", "0xffffffffffffffffU")
    comparisons = ("-1", "0", "1U")
    parts = ["#include <stdio.h>", "int main(void) {"]
    for condition, yes, no, op, other in product(("0", "1"), values, values,
                                                  ("==", "<", ">"), comparisons):
        parts.extend((f"#if ({condition} ? {yes} : {no}) {op} {other}",
                      "putchar('1');", "#else", "putchar('0');", "#endif"))
    parts.append("return 0; }")
    yield Case("preprocessor-conditional-matrix", "\n".join(parts), executable=True)


def preprocessing_arithmetic_matrix():
    # Keep signed operations in range, while exercising unsigned wrap and
    # conversions across arithmetic, division, and bitwise operators.
    left = ("-5", "-1", "0", "1", "5", "0xffffffffffffffffU")
    right = ("1", "2", "3U", "7")
    operators = ("+", "-", "*", "/", "%", "|", "&", "^")
    comparisons = ("-1", "0", "1U")
    parts = ["#include <stdio.h>", "int main(void) {"]
    for a, b, op, other in product(left, right, operators, comparisons):
        parts.extend((f"#if (({a}) {op} ({b})) < ({other})", "putchar('1');", "#else",
                      "putchar('0');", "#endif"))
    parts.append("return 0; }")
    yield Case("preprocessor-arithmetic-matrix", "\n".join(parts), executable=True)


def preprocessing_nested_matrix():
    """Compare nested conditional and unsigned shift expressions."""
    rng = Random(64461)
    values = ("0LL", "1LL", "-1LL", "2ULL", "7LL", "0xffffffffffffffffULL",
              "0x8000000000000000ULL", "0x7fffffffffffffffLL")

    def expression(depth):
        if depth == 0:
            return rng.choice(values)
        kind = rng.randrange(5)
        if kind == 0:
            return f"({expression(depth - 1)} ? {expression(depth - 1)} : {expression(depth - 1)})"
        if kind == 1:
            return f"({rng.choice(('~', '!', '+'))}({expression(depth - 1)}))"
        if kind == 2:
            return f"((({expression(depth - 1)}) | 0ULL) {rng.choice(('<<', '>>'))} {rng.randrange(64)}ULL)"
        op = rng.choice(("&", "|", "^", "==", "!=", "<", ">", "<=", ">=", "&&", "||"))
        return f"(({expression(depth - 1)}) {op} ({expression(depth - 1)}))"

    parts = ["#include <stdio.h>", "int main(void) {"]
    for _ in range(1000):
        parts.extend((f"#if {expression(3)}", "putchar('1');", "#else", "putchar('0');", "#endif"))
    parts.append("return 0; }")
    yield Case("preprocessor-nested-matrix", "\n".join(parts), executable=True)


def preprocessing_nested_arithmetic_matrix():
    """Combine unsigned arithmetic with nested conditions and conversions."""
    rng = Random(92925)
    values = ("0LL", "1LL", "-1LL", "7LL", "-9LL", "0xffffffffffffffffULL",
              "0x8000000000000000ULL", "0x7fffffffffffffffLL")

    def expression(depth):
        if not depth:
            return rng.choice(values)
        kind = rng.randrange(8)
        if kind == 6:
            return f"(1 ? ({expression(depth-1)}) : (1ULL / 0))"
        if kind == 7:
            return f"(0 ? (1LL / 0) : ({expression(depth-1)}))"
        if kind == 0:
            return f"({expression(depth-1)} ? {expression(depth-1)} : {expression(depth-1)})"
        if kind == 1:
            return f"({rng.choice(('!', '~', '+'))}({expression(depth-1)}))"
        if kind == 2:
            return f"((({expression(depth-1)}) | 0ULL) {rng.choice(('<<', '>>'))} {rng.randrange(64)})"
        if kind == 3:
            op = rng.choice(("+", "-", "*", "/", "%"))
            nonzero = "1ULL" if op in ("/", "%") else "0ULL"
            return f"((({expression(depth-1)}) | 0ULL) {op} (({expression(depth-1)}) | {nonzero}))"
        op = rng.choice(("&", "|", "^", "==", "!=", "<", ">", "<=", ">=", "&&", "||"))
        return f"(({expression(depth-1)}) {op} ({expression(depth-1)}))"

    parts = ["#include <stdio.h>", "int main(void) {"]
    for index in range(4000):
        depth = 3 if index < 3000 else 4
        parts.extend((f"#if {expression(depth)}", "putchar('1');", "#else", "putchar('0');", "#endif"))
    parts.append("return 0; }")
    yield Case("preprocessor-nested-arithmetic-matrix", "\n".join(parts), executable=True)


def preprocessing_shift_matrix():
    """Check preprocessing shifts with independently computed 64-bit results."""
    values = (("(-9223372036854775807LL - 1LL)", -(1 << 63), False),
              ("-123456789LL", -123456789, False), ("-1LL", -1, False),
              ("0LL", 0, False), ("1LL", 1, False),
              ("123456789LL", 123456789, False),
              ("9223372036854775807LL", (1 << 63) - 1, False),
              ("0ULL", 0, True), ("1ULL", 1, True),
              ("0x8000000000000000ULL", 1 << 63, True),
              ("0xffffffffffffffffULL", (1 << 64) - 1, True))
    parts = []
    count = 0
    for (literal, value, unsigned), shift, op, count_suffix in product(
            values, (0, 1, 7, 31, 32, 62, 63), ("<<", ">>"), ("LL", "ULL")):
        if op == "<<" and not unsigned and (value < 0 or value << shift > (1 << 63) - 1):
            continue
        result = (value << shift) & ((1 << 64) - 1) if op == "<<" else value >> shift
        if unsigned:
            expected = f"{result}ULL"
        elif result == -(1 << 63):
            expected = "(-9223372036854775807LL - 1LL)"
        else:
            expected = f"({result}LL)"
        parts.extend((f"#if (({literal}) {op} {shift}{count_suffix}) != {expected}",
                      f"#error preprocessing shift {count}", "#endif"))
        count += 1
    parts.extend((
        "#if (1 ? -1 : (0 ? 1U / 0 : 1)) < 0",
        "#error unchosen nested conditional must still determine unsigned type",
        "#endif",
        "#if 0 && (1LL << 64) || !(1 || (1LL / 0))",
        "#error unevaluated arithmetic must not be evaluated",
        "#endif",
        "int main(void) { return 0; }",
    ))
    yield Case("preprocessor-shift-matrix", "\n".join(parts), executable=True)


def x87_boundary_representations():
    rng = Random(5173)
    declarations = ["#include <float.h>", "#include <string.h>", "#if LDBL_MANT_DIG == 64"]
    checks = ["int main(void) {"]
    for index in range(400):
        mode = index % 4
        if mode == 0:
            a, b = rng.randrange(1, 1 << 63), rng.randrange(1, 1 << 63)
            left, right = f"0x0.{2 * a:016x}p-16382L", f"0x0.{2 * b:016x}p-16382L"
        elif mode == 1:
            a, b = rng.randrange(1, 1 << 63), rng.randrange(1, 1 << 63)
            left = f"0x0.{2 * a:016x}p-16382L"
            right = f"0x1.{2 * b:016x}p{rng.randrange(8000, 16380)}L"
        elif mode == 2:
            a, b = rng.randrange(1, 1 << 63), rng.randrange(1, 1 << 63)
            left = f"0x1.{2 * a:016x}p{rng.randrange(-7000, 7000)}L"
            right = f"0x1.{2 * b:016x}p{rng.randrange(-7000, 7000)}L"
        else:
            left = rng.choice(("0.0L", "0x1p-16445L", "0x1p-16382L", "0x1.fffffffffffffffep-16383L"))
            right = rng.choice(("0x1p-16445L", "0x1p-16382L", "0x1p0L", "0x1p63L"))
        left = ("-" if rng.randrange(2) else "") + left
        right = ("-" if rng.randrange(2) else "") + right
        op = rng.choice(("+", "-", "*", "/"))
        declarations.append(f"static long double value{index} = ({left}) {op} ({right});")
        checks.append(f"{{ volatile long double a = ({left}), b = ({right}); "
                      f"long double result = a {op} b; unsigned char x[sizeof result], y[sizeof result]; "
                      f"memcpy(x, &value{index}, sizeof x); memcpy(y, &result, sizeof y); "
                      f"if (memcmp(x, y, 10)) return {index % 200 + 1}; }}")
    checks.extend(("return 0; }", "#else", "int main(void) { return 0; }", "#endif"))
    return Case("x87-boundary-representations", "\n".join(declarations + checks), executable=True)


def x87_exact_sums():
    declarations = ["#include <float.h>", "#include <string.h>", "#if LDBL_MANT_DIG == 64"]
    checks = ["int main(void) {"]
    index = 0
    for base in range(2, 16):
        left = f"0x1.{2 * base:016x}p0L"
        for op, right, expected_index in (
            ("+", "0x1.0000000000000002p-64L", base + 1),
            ("+", "0x1.fffffffffffffffep-65L", base),
            ("-", "0x1.0000000000000002p-64L", base - 1),
            ("-", "0x1.fffffffffffffffep-65L", base),
        ):
            expected = f"0x1.{2 * expected_index:016x}p0L"
            declarations.append(f"static long double sum{index} = {left} {op} {right};")
            checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                          f"if (sum{index} != {expected} || sum{index} != a {op} b) "
                          f"return {index + 1}; }}")
            index += 1
    rng = Random(5421)
    for sample in range(224):
        left_exp = rng.randrange(-16382, 16380)
        gap = rng.choice((0, 0, 1, 2, 3, 10, 63, 64, 65, 112, 113, 127, 128, 200, 1000))
        right_exp = max(-16382, left_exp - gap)
        left_bits, right_bits = rng.getrandbits(63), rng.getrandbits(63)
        left_sign, right_sign = ("-" if rng.randrange(2) else "" for _ in range(2))
        left = f"{left_sign}0x1.{2 * left_bits:016x}p{left_exp}L"
        right = f"{right_sign}0x1.{2 * right_bits:016x}p{right_exp}L"
        op = rng.choice(("+", "-"))
        declarations.append(f"static long double random_sum{sample} = {left} {op} {right};")
        checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                      f"if (random_sum{sample} != a {op} b) return {sample % 100 + 1}; }}")
    for sample in range(160):
        if sample < 96:
            exponent = rng.randrange(-16382, 16380)
            left_bits = rng.randrange(3, (1 << 63) - 3)
            right_bits = left_bits + rng.randrange(-3, 4)
            left = f"0x1.{2 * left_bits:016x}p{exponent}L"
            right = f"0x1.{2 * right_bits:016x}p{exponent}L"
        else:
            left_bits, right_bits = rng.randrange(1, 1 << 63), rng.randrange(1, 1 << 63)
            left = f"0x0.{2 * left_bits:016x}p-16382L"
            right = f"0x0.{2 * right_bits:016x}p-16382L"
        declarations.append(f"static long double cancellation{sample} = {left} - {right};")
        checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                      f"if (cancellation{sample} != a - b) return {sample % 100 + 1}; }}")
    declarations.extend(("static long double smallest = 0x1p-16382L - 0x0.fffffffffffffffep-16382L;",
                         "static long double zero = -0.0L + -0.0L;"))
    checks.extend(("if (smallest != 0x1p-16445L) return 100;",
                   "unsigned char bytes[sizeof zero]; memcpy(bytes, &zero, sizeof bytes);",
                   "if (zero != 0.0L || !(bytes[9] & 128)) return 101;",
                   "return 0; }", "#else", "int main(void) { return 0; }", "#endif"))
    return Case("x87-exact-sums", "\n".join(declarations + checks), executable=True)


def x87_exact_quotients():
    # Construct ratios whose exact remainders lie one integer unit to either
    # side of the halfway point. Do not use floating arithmetic as the oracle.
    unit = 1 << 63
    declarations = ["#include <float.h>", "#include <string.h>", "#if LDBL_MANT_DIG == 64"]
    checks = ["int main(void) {"]
    index = 0
    for offset in range(1, 64, 2):
        denominator = unit + offset
        for delta in (-1, 1):
            target = (denominator + delta) // 2
            numerator = (target * pow(unit, -1, denominator)) % denominator
            if numerator < unit:
                numerator += denominator
            if numerator >= 2 * unit:
                continue
            quotient, remainder = divmod(numerator * unit, denominator)
            rounded = quotient + (2 * remainder > denominator or
                                  (2 * remainder == denominator and quotient & 1))
            left = f"0x1.{2 * (numerator - unit):016x}p0L"
            right = f"0x1.{2 * (denominator - unit):016x}p0L"
            expected = f"0x1.{2 * (rounded - unit):016x}p0L"
            declarations.append(f"static long double quotient{index} = {left} / {right};")
            checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                          f"if (quotient{index} != {expected} || quotient{index} != a / b) "
                          f"return {index + 1}; }}")
            index += 1
    rng = Random(628)
    for sample in range(224):
        while True:
            right_exp = rng.randrange(-16382, 16384)
            if sample >= 160:
                result_exp = -16382 - rng.randrange(65)
            else:
                result_exp = rng.randrange(-16446, 16381)
            left_exp = right_exp + result_exp
            if -16382 <= left_exp <= 16383:
                break
        left_bits, right_bits = rng.getrandbits(63), rng.getrandbits(63)
        left_sign, right_sign = ("-" if rng.randrange(2) else "" for _ in range(2))
        left = f"{left_sign}0x1.{2 * left_bits:016x}p{left_exp}L"
        right = f"{right_sign}0x1.{2 * right_bits:016x}p{right_exp}L"
        declarations.append(f"static long double random_quotient{sample} = {left} / {right};")
        checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                      f"if (random_quotient{sample} != a / b) return {sample % 100 + 1}; }}")
    declarations.extend(("static long double tiny = 0x3p-16445L / 2.0L;",
                         "static long double half_normal = 0x1p-16382L / 2.0L;",
                         "static long double negative_zero = -0x1p-16445L / 2.0L;",
                         "static long double subnormal_ratio = 0x3p-16445L / 0x2p-16445L;",
                         "static long double min_to_normal = 0x1p-16445L / 0x1p-16382L;",
                         "static long double normal_to_min = 0x1p-16382L / 0x1p-16445L;"))
    checks.extend(("if (tiny != 0x1p-16444L || half_normal != 0x1p-16383L) return 100;",
                   "if (subnormal_ratio != 1.5L || min_to_normal != 0x1p-63L || "
                   "normal_to_min != 0x1p63L) return 102;",
                   "unsigned char bytes[sizeof negative_zero];",
                   "memcpy(bytes, &negative_zero, sizeof bytes);",
                   "if (negative_zero != 0.0L || !(bytes[9] & 128)) return 101;",
                   "return 0; }", "#else", "int main(void) { return 0; }", "#endif"))
    return Case("x87-exact-quotients", "\n".join(declarations + checks), executable=True)


def x87_exact_products():
    # Choose 64-bit significands whose exact products lie one bit above or
    # below an x87 midpoint. Python integers provide the independently rounded
    # result without passing through binary128.
    unit = 1 << 63
    declarations = ["#include <float.h>", "#include <string.h>", "#if LDBL_MANT_DIG == 64"]
    checks = ["int main(void) {"]
    index = 0
    for a in range(1, 32, 2):
        for delta in (-1, 1):
            b = ((unit // 2 + delta) * pow(a, -1, unit)) % unit
            exact = (unit + a) * (unit + b)
            if exact >= 2 * unit * unit:
                continue
            quotient, remainder = divmod(exact, unit)
            rounded = quotient + (remainder > unit // 2 or
                                  (remainder == unit // 2 and quotient & 1))
            left, right = f"0x1.{2 * a:016x}p0L", f"0x1.{2 * b:016x}p0L"
            expected = f"0x1.{2 * (rounded - unit):016x}p0L"
            declarations.append(f"static long double product{index} = {left} * {right};")
            checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                          f"if (product{index} != {expected} || product{index} != a * b) "
                          f"return {index + 1}; }}")
            index += 1
    rng = Random(225)
    for sample in range(224):
        if sample >= 160:
            left_exp = -8191
            right_exp = -8191 - rng.randrange(65)
        else:
            while True:
                left_exp, right_exp = rng.randrange(-16382, 16384), rng.randrange(-16382, 16384)
                if -16446 <= left_exp + right_exp <= 16380:
                    break
        left_bits, right_bits = rng.getrandbits(63), rng.getrandbits(63)
        left_sign, right_sign = ("-" if rng.randrange(2) else "" for _ in range(2))
        left = f"{left_sign}0x1.{2 * left_bits:016x}p{left_exp}L"
        right = f"{right_sign}0x1.{2 * right_bits:016x}p{right_exp}L"
        declarations.append(f"static long double random_product{sample} = {left} * {right};")
        checks.append(f"{{ volatile long double a = {left}, b = {right}; "
                      f"if (random_product{sample} != a * b) return {sample % 100 + 1}; }}")
    declarations.extend(("static long double tiny = 0x1p-16445L * 0x1.8p0L;",
                         "static long double half_normal = 0x1p-16382L * 0.5L;",
                         "static long double negative_zero = -0x1p-16445L * 0.5L;"))
    checks.extend(("if (tiny != 0x1p-16444L || half_normal != 0x1p-16383L) return 100;",
                   "unsigned char bytes[sizeof negative_zero];",
                   "memcpy(bytes, &negative_zero, sizeof bytes);",
                   "if (negative_zero != 0.0L || !(bytes[9] & 128)) return 101;",
                   "return 0; }", "#else", "int main(void) { return 0; }", "#endif"))
    return Case("x87-exact-products", "\n".join(declarations + checks), executable=True)


def x87_decimal_midpoints():
    # The C11 decimal-literal rule allows the nearest value or either immediate
    # neighbor. Use exact decimal arithmetic to construct values on both sides
    # of an x87 midpoint and check each occurrence of the same source spelling.
    declarations = ["#include <float.h>", "#if LDBL_MANT_DIG == 64"]
    checks = ["int main(void) {"]
    with localcontext() as context:
        context.prec = 300
        step = Decimal(2) ** -63
        delta = Decimal(2) ** -200
        index = 0
        for base in range(2, 16):
            midpoint = Decimal(1) + Decimal(base) * step + step / 2
            for offset in (-delta, delta):
                literal = format(midpoint + offset, "f") + "L"
                nearest = base + (offset > 0)
                candidates = [f"0x1.{2 * value:016x}p0L"
                              for value in (nearest - 1, nearest, nearest + 1)]
                declarations.append(f"static long double value{index} = {literal};")
                declarations.append(f"static int compare{index} = {literal} > "
                                    f"0x1.{2 * base:016x}p0L;")
                checks.append(f"{{ long double local = {literal}; "
                              f"if (local != value{index} || "
                              + " && ".join(f"local != {candidate}" for candidate in candidates)
                              + f" || compare{index} != (local > 0x1.{2 * base:016x}p0L)) "
                              + f"return {index + 1}; }}")
                index += 1
    declarations.append("static int rounded_sum = (1.0L + 0x1p-64L) == 1.0L;")
    checks.append("if (!rounded_sum) return 29;")
    checks.extend(("return 0; }", "#else", "int main(void) { return 0; }", "#endif"))
    return Case("x87-decimal-midpoints", "\n".join(declarations + checks), executable=True)


def type_specifier_matrix():
    combinations = (
        (("signed", "char"), "signed char"),
        (("unsigned", "char"), "unsigned char"),
        (("signed", "short", "int"), "short"),
        (("unsigned", "short", "int"), "unsigned short"),
        (("signed", "long", "int"), "long"),
        (("unsigned", "long", "int"), "unsigned long"),
        (("signed", "long", "long", "int"), "long long"),
        (("unsigned", "long", "long", "int"), "unsigned long long"),
        (("long", "double", "_Complex"), "long double _Complex"),
        (("double", "_Complex"), "double _Complex"),
        (("float", "_Complex"), "float _Complex"),
    )
    parts = []
    index = 0
    for words, expected in combinations:
        for order in sorted(set(permutations(words))):
            for specifiers, qualifiers in ((" ".join(order), ""),
                                           (" const ".join(order), "const "),
                                           (order[0] + " volatile " + " ".join(order[1:]), "volatile ")):
                parts.append(f"typedef {specifiers} Type{index};")
                parts.append(f'_Static_assert(_Generic((Type{index} *)0, '
                             f'{qualifiers}{expected} *: 1, default: 0), "type {index}");')
                index += 1
    return Case("type-specifier-matrix", "\n".join(parts))


def unsigned_expression_matrix():
    # The supported targets have 32-bit unsigned int and 64-bit unsigned long long.
    # Compute the expected results independently using arbitrary-precision integers.
    rng = Random(91317)
    operations = (("+", operator.add), ("-", operator.sub), ("*", operator.mul),
                  ("/", operator.floordiv), ("%", operator.mod), ("&", operator.and_),
                  ("|", operator.or_), ("^", operator.xor), ("<<", operator.lshift),
                  (">>", operator.rshift))
    parts = ["int main(void) {"]
    for index in range(450):
        bits = rng.choice((32, 64))
        a = rng.getrandbits(bits)
        op, calculate = rng.choice(operations)
        b = rng.randrange(bits) if op in ("<<", ">>") else rng.getrandbits(bits) or 1
        typename, suffix = (("unsigned int", "U") if bits == 32 else
                            ("unsigned long long", "ULL"))
        left = f"0x{a:x}{suffix}"
        right = f"{b}U" if op in ("<<", ">>") else f"0x{b:x}{suffix}"
        expected = f"0x{calculate(a, b) & ((1 << bits) - 1):x}{suffix}"
        parts.append(f'_Static_assert(({left} {op} {right}) == {expected}, "case {index}");')
        parts.append(f"{{ volatile {typename} a = {left}, b = {right}; "
                     f"if ((a {op} b) != {expected}) return {1 + index % 200}; }}")
    parts.append("return 0; }")
    return Case("unsigned-expression-matrix", "\n".join(parts), executable=True)


def tgmath_type_matrix():
    real = (("0.5f", "float"), ("0.5", "double"), ("0.5L", "long double"),
            ("1", "double"))
    complex_values = (("CMPLXF(1, 2)", "float _Complex"),
                      ("CMPLX(1, 2)", "double _Complex"),
                      ("CMPLXL(1, 2)", "long double _Complex"))
    both = ("acos", "asin", "atan", "acosh", "asinh", "atanh", "cos", "sin", "tan",
            "cosh", "sinh", "tanh", "exp", "log", "sqrt")
    real_only = ("cbrt", "ceil", "erf", "erfc", "exp2", "expm1", "floor", "lgamma",
                 "log10", "log1p", "log2", "logb", "nearbyint", "rint", "round", "tgamma", "trunc")
    parts = ["#include <tgmath.h>",
             "#define TYPE(e, t) _Static_assert(_Generic((e), t: 1, default: 0), #e)"]
    for name, (value, result) in product(both, real + complex_values):
        parts.append(f"TYPE({name}({value}), {result});")
    for name, (value, result) in product(real_only, real):
        parts.append(f"TYPE({name}({value}), {result});")
    for (name, result), (value, _) in product(
            (("ilogb", "int"), ("lrint", "long"), ("lround", "long"),
             ("llrint", "long long"), ("llround", "long long")), real):
        parts.append(f"TYPE({name}({value}), {result});")
    for name, (value, value_type) in product(("fabs", "carg", "cimag", "creal", "conj", "cproj"),
                                             real + complex_values):
        base = value_type.removesuffix(" _Complex")
        result = base + " _Complex" if name in ("conj", "cproj") else base
        parts.append(f"TYPE({name}({value}), {result});")
    precision = {"float": 0, "double": 1, "long double": 2}
    names = ("float", "double", "long double")
    for (x, xt), (y, yt) in product(real + complex_values, repeat=2):
        a, b = xt.removesuffix(" _Complex"), yt.removesuffix(" _Complex")
        result = names[max(precision[a], precision[b])]
        if "_Complex" in xt or "_Complex" in yt:
            result += " _Complex"
        parts.append(f"TYPE(pow({x}, {y}), {result});")
    for (x, xt), (y, yt), (z, zt) in product(real, repeat=3):
        result = names[max(precision[xt], precision[yt], precision[zt])]
        parts.append(f"TYPE(fma({x}, {y}, {z}), {result});")
    for name, (x, xt), (y, yt) in product(
            ("atan2", "copysign", "fdim", "fmax", "fmin", "fmod", "hypot", "nextafter", "remainder"),
            real, real):
        result = names[max(precision[xt], precision[yt])]
        parts.append(f"TYPE({name}({x}, {y}), {result});")
    for (x, xt), (y, _) in product(real, repeat=2):
        parts.append(f"TYPE(nexttoward({x}, {y}), {xt});")
    for x, xt in real:
        parts.extend((f"TYPE(frexp({x}, &(int){{0}}), {xt});",
                      f"TYPE(modf({x}, &(double){{0}}), double);",
                      f"TYPE(ldexp({x}, 1), {xt});",
                      f"TYPE(scalbn({x}, 1), {xt});",
                      f"TYPE(scalbln({x}, 1L), {xt});"))
    for (x, xt), (y, yt) in product(real, repeat=2):
        result = names[max(precision[xt], precision[yt])]
        parts.append(f"TYPE(remquo({x}, {y}, &(int){{0}}), {result});")
    return Case("tgmath-type-matrix", "\n".join(parts))


def standard_headers():
    # Each header must work by itself, including the headers required for a
    # freestanding implementation. The remaining library headers are hosted.
    freestanding = {"float", "iso646", "limits", "stdalign", "stdarg", "stdbool",
                    "stddef", "stdint", "stdnoreturn"}
    hosted = {"assert", "complex", "ctype", "errno", "fenv", "inttypes", "locale",
              "math", "setjmp", "signal", "stdatomic", "stdio", "stdlib", "string",
              "tgmath", "threads", "time", "uchar", "wchar", "wctype"}
    for name in sorted(freestanding | hosted):
        source = f"#include <{name}.h>\n#include <{name}.h>\nint header_test;\n"
        yield Case(f"header-{name}", source)
        if name in freestanding:
            yield Case(f"freestanding-header-{name}", source, freestanding=True)


def specialized():
    # #line changes diagnostic locations, not the physical include directory.
    yield Case("include-after-line-directive", """\
#include <string.h>
#line 45 "caller-virtual.c"
#include "sub/outer.h"
enum { caller_line = __LINE__ };
int main(void) {
    return strcmp(inner_file, "inner-virtual.h") || inner_line != 32 ||
           strcmp(outer_file, "outer-virtual.h") || outer_line != 702 ||
           outer_after != 705 || strcmp(outer_after_file, "outer-virtual.h") ||
           caller_line != 46 || strcmp(__FILE__, "caller-virtual.c");
}
""", executable=True, headers=(
        ("sub/outer.h", """\
#line 701 "outer-virtual.h"
static const char *outer_file = __FILE__;
enum { outer_line = __LINE__ };
#define INNER_HEADER "inner.h"
#include INNER_HEADER
enum { outer_after = __LINE__ };
static const char *outer_after_file = __FILE__;
"""),
        ("sub/inner.h", """\
#line 31 "inner-virtual.h"
static const char *inner_file = __FILE__;
enum { inner_line = __LINE__ };
"""),
    ))
    # Each body generates substantially more than 1 MiB of AArch64 code.
    # Exercise both outcomes of a forward conditional and a backward do-loop
    # conditional, independently of the size of the floating-point matrix.
    long_branch_body = "v += 1;\n" * 12000
    yield Case("large-conditional-branches", "\n".join((
        "static volatile int v;",
        "static int run(int flag) { int n = 2; v = 0; if (flag) {",
        long_branch_body,
        "} do {",
        long_branch_body,
        "} while (--n); return v; }",
        "int main(void) { return run(0) != 24000 || run(1) != 36000; }",
    )), executable=True)
    yield Case("freestanding-main-specifiers", """
        inline int main(void) { return 0; }
        void g(void) { inline int main(void); }
    """, freestanding=True)
    yield Case("freestanding-noreturn-main", """
        _Noreturn int main(void) { for (;;) {} }
        void g(void) { _Noreturn int main(void); }
    """, freestanding=True)
    # GCC diagnoses these anonymous outer types despite the nested tag and
    # enumerator being declarations in the enclosing scope (C11 6.7p2).
    yield Case("anonymous-record-nested-declarations", """
        struct { struct Nested { int value; } member; };
        union { enum { ITEM = 3 } member; };
        int main(void) { struct Nested n = { ITEM }; return n.value != 3; }
        """, executable=True, compare_reference=False)
    yield Case("glibc-compiler-headers", """
        #include <stdio.h>
        #include <stdarg.h>
        #include <stddef.h>
        #include <stdbool.h>
        #include <float.h>

        _Static_assert(_Alignof(max_align_t) >= _Alignof(long double), "maximum alignment");
        _Static_assert(FLT_MANT_DIG == 24 && DBL_MANT_DIG == 53, "float and double formats");
        #if defined(__x86_64__)
        _Static_assert(LDBL_MANT_DIG == 64 && (wchar_t)-1 < 0, "x86-64 scalar formats");
        #else
        _Static_assert(LDBL_MANT_DIG == 113 && (wchar_t)-1 > 0, "AArch64 scalar formats");
        #endif
        _Static_assert(_Generic(L'X', wchar_t: 1, default: 0), "wide character type");

        static int print(const char *format, ...) {
            va_list args;
            va_start(args, format);
            int result = vprintf(format, args);
            va_end(args);
            return result;
        }

        int main(void) {
            bool smallest_float_is_positive = FLT_TRUE_MIN > 0.0f;
            return !smallest_float_is_positive || print("%d %.1Lf\\n", 17, 2.5L) < 0;
        }
    """, executable=True)
    yield Case("offsetof-zero", """
        #include <stddef.h>
        struct S { int first; };
        int f(int *a) { return a == offsetof(struct S, first); }
    """)
    yield Case("qualified-forward-tag", """
        struct S;
        static const volatile struct S *p;
        struct S { int value; };
        int f(void) {
            _Static_assert(sizeof *p == sizeof(struct S), "complete after definition");
            _Static_assert(_Generic(&p->value, const volatile int *:1, default:0), "type");
            return p->value;
        }
    """)
    yield Case("enum-underlying", """
        enum E { E0 };
        int f(enum E *a, unsigned int *b) { return a == b; }
    """)
    yield Case("pointee-restrict-union", """
        int f(int c, int *restrict *a, int *const *b) {
            _Static_assert(_Generic(c ? a : b, int *const restrict *:1, default:0), "type");
            return a == b;
        }
    """)
    yield Case("array-composite", """
        int f(int c, int (*x)[], int (*y)[4]) {
            _Static_assert(sizeof *(c ? x : y) == sizeof(int[4]), "complete array");
            _Static_assert(sizeof *(c ? y : x) == sizeof(int[4]), "complete array");
            return 0;
        }
    """)
    yield Case("function-composite", """
        int f(int c, int (*old)(), int (*proto)(int)) { return (c ? old : proto)(1); }
    """)
    yield Case("function-composite-arity", """
        int f(int c, int (*old)(), int (*proto)(int)) { return (c ? old : proto)(); }
    """, "number of function arguments")
    yield Case("member-qualifiers", """
        struct S { int x; char text[2]; };
        int f(const volatile struct S *s) {
            _Static_assert(_Generic(&s->x, const volatile int *:1, default:0), "member");
            _Static_assert(_Generic(s->text, const volatile char *:1, default:0), "array member");
            return 0;
        }
    """)
    yield Case("qualified-array-typedef", """
        typedef int Arr[3];
        int f(const volatile Arr a) {
            _Static_assert(_Generic(a, const volatile int *:1, default:0), "array typedef");
            return 0;
        }
    """)
    yield Case("gnu-restrict-discarded", """
        int f(int *restrict *p) { int **q = p; return *q != 0; }
    """, "pointer conversion discards qualifiers")
    yield Case("runtime", (Path(__file__).parent / "pointer-runtime.c").read_text(), executable=True)
    yield Case("flexible-array-runtime", (Path(__file__).parent / "flexible-array-runtime.c").read_text(),
               executable=True)
    yield Case("arithmetic-conversions", (Path(__file__).parent / "arithmetic-conversions.c").read_text(),
               executable=True)
    yield Case("integer-boundaries", (Path(__file__).parent / "integer-boundaries.c").read_text(),
               executable=True)
    yield Case("stdint-limits", (Path(__file__).parent / "stdint-limits.c").read_text(),
               executable=True)
    yield Case("floating-integer-conversions", (Path(__file__).parent / "floating-integer-conversions.c").read_text(),
               executable=True)
    yield Case("atomic-floating-runtime", (Path(__file__).parent / "atomic-floating-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_libraries=("-latomic",))
    # The x86-64 reference runtime faults on its 16-byte atomic operation under QEMU.
    yield Case("atomic-floating-threads", (Path(__file__).parent / "atomic-floating-threads.c").read_text(),
               executable=True, libraries=("-pthread", "-lm"), compare_reference=False)
    yield Case("atomic-aggregate-sizes", (Path(__file__).parent / "atomic-aggregate-sizes.c").read_text(),
               executable=True, reference_libraries=("-latomic",))
    yield Case("atomic-aggregate-parameters", (Path(__file__).parent / "atomic-aggregate-parameters.c").read_text(),
               executable=True, reference_libraries=("-latomic",))
    # The reference compiler faults on a 16-byte atomic operation when this
    # type was qualified before its structure definition was complete.
    yield Case("atomic-incomplete-type", (Path(__file__).parent / "atomic-incomplete-type.c").read_text(),
               executable=True, compare_reference=False)
    yield Case("nested-member-qualifiers", (Path(__file__).parent / "nested-member-qualifiers.c").read_text(),
               executable=True)
    yield Case("atomic-orders-runtime", (Path(__file__).parent / "atomic-orders-runtime.c").read_text(),
               executable=True, reference_libraries=("-latomic",))
    yield Case("atomic-compound-runtime", (Path(__file__).parent / "atomic-compound-runtime.c").read_text(),
               executable=True, reference_libraries=("-latomic",))
    yield Case("atomic-bool-update", (Path(__file__).parent / "atomic-bool-update.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    # The reference x86-64 runtime can fault on 16-byte atomics under QEMU.
    yield Case("atomic-fenv-runtime", (Path(__file__).parent / "atomic-fenv-runtime.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("atomic-fenv-state", (Path(__file__).parent / "atomic-fenv-state.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("atomic-retry-fenv", (Path(__file__).parent.parent / "tests" / "atomic-retry-fenv-repro.c").read_text(),
               executable=True, libraries=("-pthread", "-lm"), compare_reference=False)
    # The expected pointer movement is in elements; use the C rule as the oracle.
    yield Case("atomic-pointer-arithmetic", (Path(__file__).parent / "atomic-pointer-arithmetic.c").read_text(),
               executable=True, compare_reference=False)
    yield Case("atomic-function-pointer", (Path(__file__).parent / "atomic-function-pointer.c").read_text(),
               executable=True)
    yield Case("old-abi-matrix", old_abi_matrix(), executable=True)
    yield Case("atomic-pointer-wrap-runtime", (Path(__file__).parent / "atomic-pointer-wrap-runtime.c").read_text(),
               executable=True, compare_reference=False)
    yield Case("atomic-compare-failure-acquire", (Path(__file__).parent / "atomic-compare-failure-acquire.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("tgmath-pow-matrix", (Path(__file__).parent / "tgmath-pow-matrix.c").read_text(),
               executable=True, libraries=("-lm",))
    # Some reference compilers reject valid address constants in these initializers.
    yield Case("static-bool-address", (Path(__file__).parent / "static-bool-address.c").read_text(),
               executable=True, compare_reference=False)
    yield Case("pointer-integer-representation", (Path(__file__).parent / "pointer-integer-representation.c").read_text(),
               executable=True)
    yield Case("preprocessor-substitution", (Path(__file__).parent / "preprocessor-substitution.c").read_text(),
               executable=True)
    yield Case("atomic-anonymous-members", (Path(__file__).parent / "atomic-anonymous-members.c").read_text(),
               executable=True)
    yield Case("atomic-api-functions", (Path(__file__).parent / "atomic-api-functions.c").read_text(),
               executable=True, compare_reference=False)
    yield Case("compound-alignment", (Path(__file__).parent / "compound-alignment.c").read_text(),
               executable=True)
    yield Case("atomic-compare-guards", (Path(__file__).parent / "atomic-compare-guards.c").read_text(),
               executable=True, libraries=("-lm",), reference_libraries=("-latomic",),
               reference_flags=("-frounding-math",))
    yield Case("va-vla-type-runtime", (Path(__file__).parent / "va-vla-type-runtime.c").read_text(),
               executable=True)
    yield Case("compound-vla-pointer-runtime",
               (Path(__file__).parent / "compound-vla-pointer-runtime.c").read_text(), executable=True)
    # GCC's atomic pointer fetch-add uses byte offsets rather than C pointer scaling.
    yield Case("atomic-compound-vla-runtime",
               (Path(__file__).parent / "atomic-compound-vla-runtime.c").read_text(),
               executable=True, compare_reference=False)
    mixed_comparison = (Path(__file__).parent / "math-comparison-mixed.c").read_text()
    yield Case("math-comparison-mixed", mixed_comparison,
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    # The reference raises FE_INVALID for mixed-type signaling NaNs.
    yield Case("math-comparison-signaling", "#define MCC_TEST_SIGNALING_NAN 1\n" + mixed_comparison,
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("floating-bool-conversions", (Path(__file__).parent / "floating-bool-conversions.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("fenv-bool-arithmetic", (Path(__file__).parent / "fenv-bool-arithmetic.c").read_text(),
               executable=True, libraries=("-lm",), reference_libraries=("-latomic",),
               reference_flags=("-frounding-math",))
    yield Case("nested-complex-constant-matrix", nested_complex_constant_matrix(),
               executable=True, libraries=("-lm",))
    yield Case("fenv-runtime", (Path(__file__).parent / "fenv-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    # The default FENV_ACCESS state is implementation-defined.
    yield Case("fenv-default-runtime", (Path(__file__).parent / "fenv-default-runtime.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("fenv-literals-runtime", (Path(__file__).parent / "fenv-literals-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("fenv-pragma-runtime", (Path(__file__).parent / "fenv-pragma-runtime.c").read_text(),
               executable=True, libraries=("-lm",),
               reference_flags=("-frounding-math", "-ffp-contract=off"))
    yield Case("fenv-contract-runtime", (Path(__file__).parent / "fenv-contract-runtime.c").read_text(),
               executable=True, libraries=("-lm",),
               reference_flags=("-frounding-math", "-ffp-contract=off"))
    yield Case("fenv-scope-runtime", (Path(__file__).parent / "fenv-scope-runtime.c").read_text(),
               executable=True, libraries=("-lm",),
               reference_flags=("-frounding-math", "-ffp-contract=off"))
    yield Case("fenv-environment-runtime", (Path(__file__).parent / "fenv-environment-runtime.c").read_text(),
               executable=True, libraries=("-lm",),
               reference_flags=("-frounding-math", "-ffp-contract=off"))
    yield Case("fenv-threads-runtime", (Path(__file__).parent / "fenv-threads-runtime.c").read_text(),
               executable=True, libraries=("-lm", "-pthread"),
               reference_flags=("-frounding-math", "-ffp-contract=off"))
    yield Case("fenv-range-runtime", (Path(__file__).parent / "fenv-range-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("fenv-modes-runtime", (Path(__file__).parent / "fenv-modes-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("fenv-narrow-runtime", (Path(__file__).parent / "fenv-narrow-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("fenv-boundary-runtime", (Path(__file__).parent / "fenv-boundary-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    yield Case("math-classify-runtime", (Path(__file__).parent / "math-classify-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    yield Case("nan-comparisons-runtime", (Path(__file__).parent / "nan-comparisons-runtime.c").read_text(),
               executable=True, libraries=("-lm",), reference_flags=("-frounding-math",))
    # GCC can fold inexact constants despite FENV_ACCESS and -frounding-math.
    yield Case("fenv-constant-runtime", (Path(__file__).parent / "fenv-constant-runtime.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("complex-runtime", (Path(__file__).parent / "complex-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    yield Case("complex-integer-matrix", (Path(__file__).parent / "complex-integer-matrix.c").read_text(),
               executable=True, libraries=("-lm",))
    # Exact integer results provide a stronger accuracy check than C11 requires.
    yield Case("complex-integer-quotient", (Path(__file__).parent / "complex-integer-quotient.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("complex-construct-runtime", (Path(__file__).parent / "complex-construct-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    yield Case("complex-range-runtime", (Path(__file__).parent / "complex-range-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    # The reference fails this target-specific subnormal/exception check;
    # check the expected target behavior directly.
    yield Case("complex-underflow-fenv", (Path(__file__).parent / "complex-underflow-fenv.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    # Some reference runtimes round both products before cancellation.
    yield Case("complex-cancellation-runtime", (Path(__file__).parent / "complex-cancellation-runtime.c").read_text(),
               executable=True, libraries=("-lm",), compare_reference=False)
    yield Case("tgmath-runtime", (Path(__file__).parent / "tgmath-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    yield Case("tgmath-qualified-runtime", (Path(__file__).parent / "tgmath-qualified-runtime.c").read_text(),
               executable=True, libraries=("-lm",))
    yield Case("tgmath-types", (Path(__file__).parent / "tgmath-types.c").read_text())
    yield Case("effective-type-runtime", (Path(__file__).parent / "effective-type-runtime.c").read_text(),
               executable=True, reference_flags=("-O2",))
    yield Case("functions-runtime", (Path(__file__).parent / "functions-runtime.c").read_text(), executable=True)
    yield Case("initializer-runtime", (Path(__file__).parent / "initializer-runtime.c").read_text(), executable=True)
    yield Case("vla-runtime", (Path(__file__).parent / "vla-runtime.c").read_text(), executable=True)
    yield Case("bitfield-runtime", (Path(__file__).parent / "bitfield-runtime.c").read_text(), executable=True)
    yield Case("atomic-runtime", (Path(__file__).parent / "atomic-runtime.c").read_text(), executable=True)
    yield Case("atomic-consume-runtime", (Path(__file__).parent / "atomic-consume-runtime.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("threads-runtime", (Path(__file__).parent / "threads-runtime.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("threads-destructor-runtime", (Path(__file__).parent / "threads-destructor-runtime.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("threads-broadcast-detach", (Path(__file__).parent / "threads-broadcast-detach.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("thread-local-cross-access", (Path(__file__).parent / "thread-local-cross-access.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("automatic-cross-access", (Path(__file__).parent / "automatic-cross-access.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("threads-timed-runtime", (Path(__file__).parent / "threads-timed-runtime.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("fence-runtime", (Path(__file__).parent / "fence-runtime.c").read_text(),
               executable=True, libraries=("-pthread",))
    yield Case("atomic-aggregate-threads", (Path(__file__).parent / "atomic-aggregate-threads.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("atomic-aggregate-contention", (Path(__file__).parent / "atomic-aggregate-contention.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("atomic-const-aggregate", (Path(__file__).parent / "atomic-const-aggregate.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("atomic-release-sequence", (Path(__file__).parent / "atomic-release-sequence.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("atomic-seq-cst-runtime", (Path(__file__).parent / "atomic-seq-cst-runtime.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("atomic-iriw-runtime", (Path(__file__).parent / "atomic-iriw-runtime.c").read_text(),
               executable=True, libraries=("-pthread",), reference_libraries=("-latomic",))
    yield Case("signal-fence-runtime", (Path(__file__).parent / "signal-fence-runtime.c").read_text(),
               executable=True)
    yield Case("freestanding-runtime", (Path(__file__).parent / "freestanding-runtime.c").read_text(),
               freestanding=True, executable=True, reference_libraries=("-latomic",))


def run(argv, source=None):
    return subprocess.run(argv, input=source, text=True, capture_output=True, timeout=60)


def verify(case, compiler, reference, directory, compiler_flags=()):
    if not case.compare_reference:
        reference = None
    include_directory = directory / (case.name + "-includes")
    if case.headers:
        include_directory.mkdir()
    for name, content in case.headers:
        path = include_directory / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content)

    def compile_with(tool, oracle=False):
        command = [tool, *(compiler_flags if not oracle else ()), *case.flags]
        if case.headers:
            command += ["-I", include_directory]
        if oracle:
            command += [*case.reference_flags, "-x", "c"]
        output = directory / (case.name + ("-gcc" if oracle else ""))
        command += ["-", "-o", output] if case.executable else ["-fsyntax-only", "-"]
        command += list(case.libraries)
        if oracle:
            command += list(case.reference_libraries)
        source = case.source
        if source and not source.endswith(("\n", "\r")):
            source += "\n"
        result = run(command, source)
        if result.returncode < 0:
            return f"compiler terminated by signal {-result.returncode}", None
        if case.diagnostic:
            if not result.returncode:
                return "invalid program accepted", None
            if result.returncode != 1:
                return f"compiler exit {result.returncode}: {result.stderr.strip()}", None
            if not oracle and case.diagnostic not in result.stderr:
                return f"wrong diagnostic: {result.stderr.strip()}", None
            return "", None
        if result.returncode:
            return result.stderr.strip() or f"compiler exit {result.returncode}", None
        if case.executable:
            result = run([output])
            if result.returncode:
                return f"program exit {result.returncode}: {result.stderr.strip()}", None
            return "", result.stdout
        return "", None

    try:
        if reference:
            error, expected = compile_with(reference, oracle=True)
            if error:
                # Some reference versions accept a named void parameter or
                # mis-handle the atomic parameter typedef after a definition.
                # Preserve comparison when the reference supports these cases.
                known_difference = (
                    case.name == "atomic-function-parameter-compatibility" and
                    "incompatible pointer type" in error
                ) or (
                    case.name == "constant-signed-left-shift-overflow" and
                    error == "invalid program accepted"
                ) or (
                    case.name == "old-multidimensional-vla-parameter" and
                    ("during GIMPLE pass" in error or "internal compiler error" in error)
                )
                if not known_difference:
                    return f"reference compiler: {error}"
                print(f"{case.name}: reference comparison skipped (known compiler difference)")
                reference = None
        error, actual = compile_with(compiler)
        if not error and case.executable and reference and expected != actual:
            return f"stdout differs: got {actual!r}, expected {expected!r}"
        return error
    except (OSError, subprocess.TimeoutExpired) as error:
        return str(error)


def const_aggregate_declaration_cases():
    """A const member prevents assignment through nested aggregates and arrays."""
    const_types = ["typedef struct { const int value; } C0;"]
    pointee_types = ["typedef struct { const int *value; } P0;"]
    for depth in range(1, 13):
        if depth % 2:
            const_types.append(f"typedef struct {{ C{depth - 1} values[2]; }} C{depth};")
            pointee_types.append(f"typedef struct {{ P{depth - 1} values[2]; }} P{depth};")
        else:
            const_types.append(f"typedef union {{ C{depth - 1} value; int spare; }} C{depth};")
            pointee_types.append(f"typedef union {{ P{depth - 1} value; int spare; }} P{depth};")
        declaration = f"void f(C{depth} *a, C{depth} *b) {{ *a = *b; }}"
        yield Case(f"const-aggregate-depth-{depth}", "\n".join(const_types + [declaration]),
                   "assignment requires a modifiable lvalue")
    assignments = [f"void f{depth}(P{depth} *a, P{depth} *b) {{ *a = *b; }}"
                   for depth in range(13)]
    yield Case("const-pointee-aggregate-assignment", "\n".join(pointee_types + assignments))
    yield Case("const-unnamed-bitfield-assignment",
               "struct S { const int : 3; int value; }; "
               "void f(struct S *a, struct S *b) { *a = *b; }",
               "assignment requires a modifiable lvalue")
    yield Case("const-flexible-member-assignment",
               "struct S { int n; const int values[]; }; "
               "void f(struct S *a, struct S *b) { *a = *b; }",
               "assignment requires a modifiable lvalue")
    yield Case("const-pointee-flexible-member-assignment",
               "struct S { int n; const int *values[]; }; "
               "void f(struct S *a, struct S *b) { *a = *b; }")


def qualifier_declaration_cases():
    """Check qualifiers on scalar, pointer and typedef-defined array types."""
    prelude = ("typedef int *IP; typedef int (*FP)(void); typedef int Array[3]; "
               "typedef int *PA[3]; struct S {int n;};\n")
    bases = ("int", "void", "struct S", "IP", "FP", "Array", "PA", "_Atomic(int)",
             "_Atomic(IP)", "_Atomic(struct S)")
    qualifiers = ("", "const", "volatile", "restrict", "_Atomic", "const volatile",
                  "const restrict", "volatile restrict", "const _Atomic", "restrict _Atomic",
                  "const volatile restrict")
    shapes = ("x", "*x", "* restrict x", "* const x", "x[2]")
    declarations = []
    for index, (base, quals, shape) in enumerate(product(bases, qualifiers, shapes)):
        if "restrict" in quals and base not in ("IP", "PA", "_Atomic(IP)"):
            continue
        if "_Atomic" in quals and base in ("Array", "PA"):
            continue
        if base == "void" and shape in ("x", "x[2]"):
            continue
        declarations.append(f"{quals} {base} {shape.replace('x', f'v{index}')};")
    yield Case("qualifier-declaration-valid-matrix", prelude + "\n".join(declarations))
    for index, (base, shape) in enumerate(product(("int", "void", "struct S", "FP", "Array"), shapes)):
        yield Case(f"qualifier-restrict-invalid-{index}", prelude + f"restrict {base} {shape};",
                   "restrict requires")
    for index, (base, shape) in enumerate(product(("Array", "PA"), shapes)):
        yield Case(f"qualifier-atomic-array-invalid-{index}", prelude + f"_Atomic {base} {shape};",
                   "_Atomic cannot qualify")


def physical_newline_cases():
    """Exercise phase ordering and physical line numbers for common line endings."""
    lines = [
        '#line 100 "physical.c"',
        '#define VALUE (1 + ??/',
        '2)',
        'int main(void) {',
        '    int n = 1; // spliced comment ??/',
        '    n = 9;',
        '    return VALUE != 3 || n != 1 || __LINE__ != 105;',
        '}',
        '',
    ]
    for name, newline in (("lf", "\n"), ("crlf", "\r\n"), ("cr", "\r")):
        yield Case("physical-newline-" + name, newline.join(lines), executable=True)


def include_depth_cases():
    """Check the documented include-depth boundary in both C environments."""
    for freestanding in (False, True):
        for count in (128, 129):
            headers = tuple((f"depth_{i}.h", f'#include "depth_{i + 1}.h"\n'
                             if i + 1 < count else "#define DEPTH_REACHED 1\n")
                            for i in range(count))
            mode = "freestanding" if freestanding else "hosted"
            yield Case(f"include-depth-{mode}-{count}",
                       '#include "depth_0.h"\nint main(void) { return !DEPTH_REACHED; }\n',
                       diagnostic="include nesting exceeds 128 levels" if count > 128 else "",
                       executable=count == 128, freestanding=freestanding, headers=headers,
                       compare_reference=count == 128)


def optional_feature_cases():
    """Check feature-test macros together with the features they advertise."""
    for freestanding in (False, True):
        mode = "freestanding" if freestanding else "hosted"
        expected_hosted = 0 if freestanding else 1
        source = f"""
            #include <complex.h>
            #include <stdatomic.h>
            #if __STDC__ != 1 || __STDC_VERSION__ != 201112L || __STDC_HOSTED__ != {expected_hosted}
            #error incorrect standard environment
            #endif
            #if defined(__STDC_NO_ATOMICS__) || defined(__STDC_NO_COMPLEX__) || defined(__STDC_NO_VLA__)
            #error supported language feature reported absent
            #endif
            _Static_assert(_Generic(__STDC_VERSION__, long: 1, default: 0), "version type");
            _Static_assert(_Generic(__LINE__, int: 1, default: 0), "line type");
            static int check(int n) {{
                int values[n];
                _Atomic(int) value = ATOMIC_VAR_INIT(2);
                double _Complex z = CMPLX(3.0, 4.0);
                values[n - 1] = value;
                return values[n - 1] != 2 || z != CMPLX(3.0, 4.0);
            }}
            int main(void) {{ return check(7); }}
        """
        if not freestanding:
            source = "#if defined(__STDC_NO_THREADS__)\n#error threads reported absent\n#endif\n" + source
        yield Case(f"optional-features-{mode}", source, executable=True, freestanding=freestanding)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--reference", default=os.environ.get("MCC_TOOLCHAIN") or "gcc")
    parser.add_argument("--no-reference", action="store_true",
                        help="run mcc checks without a host reference compiler")
    parser.add_argument("--target", choices=("aarch64-linux-gnu", "x86_64-linux-gnu"),
                        help="target passed to mcc; configure its sysroot and executable runner separately")
    parser.add_argument("--static", action="store_true", help="link test executables statically")
    args = parser.parse_args()
    limit_source, limit_headers = translation_limits()
    freestanding_source, freestanding_headers = translation_limits(freestanding=True)
    cases = [*types(), *array_void_qualifiers(), *nulls(), *constraints(), *specialized(), *standard_headers(),
             offsetof_nested_matrix(),
             *physical_newline_cases(),
             *include_depth_cases(),
             *optional_feature_cases(),
             *qualifier_declaration_cases(),
             *const_aggregate_declaration_cases(),
             Case("translation-limits", limit_source, executable=True, headers=limit_headers),
             Case("freestanding-translation-limits", freestanding_source, executable=True,
                  freestanding=True, headers=freestanding_headers),
             Case("nested-initializer-matrix", initializer_matrix(), executable=True),
             # The reference compiler may discard untouched members of an
             # aggregate expression when a later initializer overrides a part.
             Case("aggregate-expression-continuation-matrix", aggregate_expression_continuation_matrix(),
                  executable=True, compare_reference=False),
             Case("aggregate-override-side-effect-matrix", aggregate_override_side_effect_matrix(),
                  executable=True, compare_reference=False),
             Case("incomplete-array-initializer-matrix", incomplete_array_initializer_matrix(), executable=True),
             Case("union-initializer-matrix", union_initializer_matrix(), executable=True),
             Case("union-array-override-matrix", union_array_override_matrix(), executable=True),
             *(Case(f"mixed-string-bitfield-override-matrix-{part}",
                    mixed_string_bitfield_override_matrix(part * 100, 100), executable=True)
               for part in range(3)),
             Case("bitfield-initializer-matrix", bitfield_initializer_matrix(), executable=True),
             Case("designator-continuation-matrix", designator_continuation_matrix(), executable=True),
             Case("compound-conversion-matrix", compound_conversion_matrix(), executable=True),
             Case("binary-conversion-matrix", binary_conversion_matrix(), executable=True),
             Case("nested-unsigned-matrix", nested_unsigned_matrix(), executable=True),
             Case("nested-mixed-expression-matrix", nested_mixed_expression_matrix(), executable=True),
             Case("floating-constant-environment-matrix", floating_constant_environment_matrix(),
                  executable=True, libraries=("-lm",), compare_reference=False),
             Case("floating-static-matrix", floating_static_matrix(), executable=True),
             Case("x87-product-midpoint-matrix", x87_product_midpoint_matrix(), executable=True),
             Case("hexadecimal-literal-matrix", hexadecimal_literal_matrix(),
                  executable=True, libraries=("-lm",)),
             Case("floating-static-subnormal-matrix", floating_static_subnormal_matrix(), executable=True),
             Case("integer-constant-matrix", integer_constant_matrix(), executable=True),
             Case("bitfield-update-matrix", bitfield_update_matrix(), executable=True),
             Case("signed-bitfield-matrix", signed_bitfield_matrix(), executable=True,
                  compare_reference=False),
             Case("string-literal-matrix", string_literal_matrix(), executable=True),
             Case("universal-character-boundary-matrix", universal_character_boundary_matrix(), executable=True),
             Case("integer-to-floating-matrix", integer_to_floating_matrix(), executable=True,
                  libraries=("-lm",), reference_flags=("-frounding-math",)),
             Case("nested-union-continuation-matrix", nested_union_continuation_matrix(), executable=True),
             Case("anonymous-union-continuation-matrix", anonymous_union_continuation_matrix(), executable=True),
             Case("complex-constant-matrix", complex_constant_matrix(), executable=True,
                  libraries=("-lm",)),
             Case("complex-product-cancellation-matrix", complex_product_cancellation_matrix(),
                  executable=True, libraries=("-lm",), compare_reference=False),
             Case("complex-static-runtime-matrix", complex_static_runtime_matrix(), executable=True,
                  libraries=("-lm",), compare_reference=False),
             Case("floating-to-integer-matrix", floating_to_integer_matrix(), executable=True,
                  libraries=("-lm",), reference_flags=("-frounding-math",)),
             Case("binary128-to-integer-boundaries", binary128_to_integer_boundaries(), executable=True,
                  libraries=("-lm",), reference_flags=("-frounding-math",)),
             Case("floating-operation-matrix", floating_operation_matrix(), executable=True,
                  libraries=("-lm",), reference_flags=("-frounding-math",)),
             Case("floating-subnormal-matrix", floating_subnormal_matrix(), executable=True,
                  libraries=("-lm",), reference_flags=("-frounding-math",)),
             *preprocessing_integer_matrix(),
             *preprocessing_conditional_matrix(),
             *preprocessing_nested_matrix(),
             *preprocessing_nested_arithmetic_matrix(),
             *preprocessing_arithmetic_matrix(),
             *preprocessing_shift_matrix(),
             x87_boundary_representations(),
             x87_exact_sums(),
             x87_exact_quotients(),
             x87_exact_products(),
             x87_decimal_midpoints(),
             type_specifier_matrix(),
             unsigned_expression_matrix(),
             tgmath_type_matrix(),
        # Reference pointer fetch uses byte offsets, and the old-style VLA
        # bounds are evaluated lazily (or trigger an optimizer failure).
        # The reference also drops _Atomic in the mixed void conditional;
        # C11 6.5.15p6 requires the result to retain both sets of qualifiers.
        # Its atomic_is_lock_free macro does not always evaluate its argument;
        # C11 7.1.4 requires a library function macro to evaluate it once.
        # mcc defines wide bit-fields as their declared long types; the reference
        # uses different implementation-defined bit-field expression types.
        # The bit-field update case checks mcc's declared unsigned-int result
        # type; the reference uses a distinct width-specific expression type.
        # The reference accepts address-of for qualified void objects even
        # though void, with or without qualifiers, is not an lvalue type.
        # C11 6.7.6.3p12 permits incomplete parameter types in a declaration
        # that is not a definition; GCC 16.2 rejects a named void parameter.
        # The reference applies identifier-only Annex D limits to UCNs in
        # pp-numbers, even when stringification consumes the pp-number.
        # For partial continuation, the reference discards a prior aggregate
        # expression instead of preserving its still-initialized members.
        *(Case(name, source, executable=True,
                    libraries=("-lm",) if name in ("unary-plus-values", "atomic-floating-and-pointer-exchange",
                                                    "old-prototype-complex-aggregate") else (),
                    reference_libraries=("-latomic",) if name in ("old-atomic-parameters",
                                                                  "atomic-update-expressions") else (),
                    compare_reference=name not in ("declaration-named-void-parameter",
                                                   "pp-number-ucn-stringification", "aggregate-expression-bitfield-string-override",
                                                   "atomic-pointer-fetch-scaling", "atomic-void-conditional-mixed",
                                                   "atomic-lock-free-argument-evaluation",
                                                   "wide-bitfield-integer-promotions",
                                                   "old-parameter-declaration-scope",
                                                   "old-vla-parameter-bound-evaluation",
                                                   "nested-tags-in-declarations-without-declarators",
                                                   "initializer-continuation-aggregate-expression",
                                                   "bitfield-update-expression-types"))
               for name, source in EXECUTION.items()),
             # The reference accepts removal of _Atomic through void pointers;
             # C11 6.5.16.1 requires the destination to retain the qualifiers.
        # It also accepts an identifier-list definition after a variadic
        # prototype, which C11 6.7.6.3p15 excludes from compatible types.
        # GCC also accepts qualified/atomic expected pointers in atomic
        # compare-exchange and nonconstant/overflowing offsetof array
        # subscripts, though C11 7.17.7.4 requires C *expected and 7.19p3
        # requires an address constant member designator.
             *(Case(name, source, diagnostic,
                    compare_reference=not (name.startswith("atomic-void-discard-") or
                                           name in ("void-object-definition", "void-object-internal",
                                                    "const-void-object-address", "atomic-void-object-address",
                                                    "old-variadic-prototype",
                                                    "atomic-compare-exchange-expected-atomic",
                                                    "atomic-compare-exchange-expected-volatile",
                                                    "offsetof-nonconstant-subscript",
                                                    "offsetof-overflow-subscript")))
               for name, (source, diagnostic) in CONSTRAINTS.items())]
    duplicates = sorted(name for name, count in Counter(case.name for case in cases).items() if count > 1)
    if duplicates:
        print("Duplicate case names: " + ", ".join(duplicates), file=sys.stderr)
        return 1
    failures = []
    compiler_flags = ([f"--target={args.target}"] if args.target else []) + (["-static"] if args.static else [])
    reference = None if args.no_reference else args.reference
    with TemporaryDirectory(prefix="mcc-extended-") as directory, ThreadPoolExecutor(8) as pool:
        for case, error in zip(cases, pool.map(
            lambda case: verify(case, args.compiler.resolve(), reference, Path(directory), compiler_flags), cases
        )):
            if error:
                print(f"{case.name}: {error}")
                failures.append(case.name)
    print(f"c-testsuite-extended: {len(cases) - len(failures)}/{len(cases)} passed")
    return bool(failures)


if __name__ == "__main__":
    raise SystemExit(main())
