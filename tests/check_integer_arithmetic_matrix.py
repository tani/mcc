#!/usr/bin/env python3
"""Check integer promotions and usual arithmetic conversions against a model."""
import argparse
from pathlib import Path
import subprocess
import tempfile

# Both supported Linux targets use ILP32 int and LP64 long; plain char is
# deliberately omitted because its signedness differs between the targets.
TYPES = (
    ("signed char", True, 8, 0), ("unsigned char", False, 8, 0),
    ("short", True, 16, 1), ("unsigned short", False, 16, 1),
    ("int", True, 32, 2), ("unsigned int", False, 32, 2),
    ("long", True, 64, 3), ("unsigned long", False, 64, 3),
    ("long long", True, 64, 4), ("unsigned long long", False, 64, 4),
)
OPS = ("+", "-", "*", "/", "%", "<", "<=", ">", ">=", "==", "!=", "&", "|", "^")
SHIFT_COUNTS = (0, 1, 7, 15, 31, 32, 63, 64)
MASK64 = (1 << 64) - 1


def promoted(t):
    return (True, 32, 2) if t[3] < 2 else t[1:]


def common(a, b):
    a, b = promoted(a), promoted(b)
    if a[0] == b[0]:
        return max((a, b), key=lambda t: t[2])
    signed, unsigned = (a, b) if a[0] else (b, a)
    if unsigned[2] >= signed[2]:
        return unsigned
    if signed[1] > unsigned[1]:
        return signed
    return (False, signed[1], signed[2])


def values(t):
    return (-(1 << (t[2] - 1)), -3, 0, 3, (1 << (t[2] - 1)) - 1) if t[1] else (0, 3, (1 << t[2]) - 1)


def convert(value, t):
    return value if t[0] else value % (1 << t[1])


def expected(a, b, t):
    a, b = convert(a, t), convert(b, t)
    quotient = (abs(a) // abs(b)) * (-1 if (a < 0) != (b < 0) else 1) if b else 0
    raw = (a + b, a - b, a * b, quotient, a - quotient * b,
           int(a < b), int(a <= b), int(a > b), int(a >= b), int(a == b), int(a != b),
           a & b, a | b, a ^ b)
    results, valid = [], 0
    for n, value in enumerate(raw):
        if n in (3, 4) and (not b or (t[0] and a == -(1 << (t[1] - 1)) and b == -1)):
            results.append(0)
            continue
        if n < 5 and t[0] and not -(1 << (t[1] - 1)) <= value < (1 << (t[1] - 1)):
            results.append(0)
            continue
        if n < 5 and not t[0]:
            value %= 1 << t[1]
        results.append(value & MASK64)
        valid |= 1 << n
    return results, valid


def expected_shift(value, count, left):
    signed, width, _ = promoted(left)
    if value < 0 or count >= width:
        return [0, 0], 0
    right = value >> count
    shifted = value << count
    if signed and shifted >= (1 << (width - 1)):
        return [0, right], 2
    return [shifted & ((1 << width) - 1), right], 3


def literal(value):
    return "(-9223372036854775807LL-1LL)" if value == -(1 << 63) else (f"{value}LL" if value < 0 else f"{value}ULL")


def source():
    lines = ["#include <stdio.h>",
             f"struct expect {{ unsigned long long value[{len(OPS)}]; unsigned mask; }};",
             "#define TYPE(X) _Generic((X), int:1, unsigned int:2, long:3, "
             "unsigned long:4, long long:5, unsigned long long:6)",
             "#define CHECK(N,EXPR) do { if ((row->mask & (1u << (N))) && "
             "(unsigned long long)(EXPR) != row->value[N]) { "
             "printf(\"pair %d,%d inputs %d,%d op %d\\n\", ai, bi, i, j, N); return 1; } } while (0)"]
    for ai, a in enumerate(TYPES):
        for bi, b in enumerate(TYPES):
            rows = [expected(x, y, common(a, b)) for x in values(a) for y in values(b)]
            for index, (x, y) in enumerate((x, y) for x in values(a) for y in values(b)):
                result, valid = rows[index]
                for n, op in enumerate(OPS):
                    if valid & (1 << n):
                        expr = f"(({a[0]}){literal(x)} {op} ({b[0]}){literal(y)})"
                        lines.append(f'_Static_assert((unsigned long long){expr} == {result[n]}ULL, '
                                     f'"constant pair {ai},{bi} input {index} op {n}");')
            lines.append(f"static int pair_{ai}_{bi}(void) {{")
            lines.append(f"  const int ai={ai}, bi={bi};")
            for name, t in (("a", a), ("b", b)):
                init = ",".join(f"({t[0]}){literal(x)}" for x in values(t))
                lines.append(f"  volatile {t[0]} {name}[{len(values(t))}] = {{{init}}};")
            result_type = common(a, b)
            type_code = 1 + (result_type[2] - 2) * 2 + (not result_type[0])
            for op in (*OPS[:5], *OPS[11:]):
                lines.append(f"  if (TYPE(a[0] {op} b[0]) != {type_code}) "
                             f"{{ printf(\"type pair {ai},{bi} {op}\\n\"); return 1; }}")
            lines.append(f"  if (TYPE(1 ? a[0] : b[0]) != {type_code}) "
                         f"{{ printf(\"conditional pair {ai},{bi}\\n\"); return 1; }}")
            lines.append(f"  static const struct expect rows[{len(rows)}] = {{")
            for result, valid in rows:
                lines.append("    {{" + ",".join(f"{x}ULL" for x in result) + f"}}, {valid}u}},")
            lines.append(f"  }}; for (int i=0;i<{len(values(a))};i++) for (int j=0;j<{len(values(b))};j++) {{")
            lines.append(f"    const struct expect *row=&rows[i*{len(values(b))}+j];")
            for n, op in enumerate(OPS):
                lines.append(f"    CHECK({n}, a[i] {op} b[j]);")
            lines.append("  } return 0; }")
    for ai, a in enumerate(TYPES):
        for bi, b in enumerate(TYPES):
            rows = [expected_shift(x, y, a) for x in values(a) for y in SHIFT_COUNTS]
            for index, (x, y) in enumerate((x, y) for x in values(a) for y in SHIFT_COUNTS):
                result, valid = rows[index]
                for n, op in enumerate(("<<", ">>")):
                    if valid & (1 << n):
                        expr = f"(({a[0]}){literal(x)} {op} ({b[0]}){literal(y)})"
                        lines.append(f'_Static_assert((unsigned long long){expr} == {result[n]}ULL, '
                                     f'"constant shift {ai},{bi} input {index} op {n}");')
            lines.append(f"static int shift_{ai}_{bi}(void) {{")
            lines.append(f"  const int ai={ai}, bi={bi};")
            init_a = ",".join(f"({a[0]}){literal(x)}" for x in values(a))
            init_b = ",".join(f"({b[0]}){literal(x)}" for x in SHIFT_COUNTS)
            lines.append(f"  volatile {a[0]} a[{len(values(a))}] = {{{init_a}}};")
            lines.append(f"  volatile {b[0]} b[{len(SHIFT_COUNTS)}] = {{{init_b}}};")
            result_type = promoted(a)
            type_code = 1 + (result_type[2] - 2) * 2 + (not result_type[0])
            for op in ("<<", ">>"):
                lines.append(f"  if (TYPE(a[0] {op} b[0]) != {type_code}) "
                             f"{{ printf(\"shift type {ai},{bi} {op}\\n\"); return 1; }}")
            lines.append(f"  static const struct expect rows[{len(rows)}] = {{")
            for result, valid in rows:
                lines.append("    {{" + ",".join(f"{x}ULL" for x in result) + f"}}, {valid}u}},")
            lines.append(f"  }}; for (int i=0;i<{len(values(a))};i++) for (int j=0;j<{len(SHIFT_COUNTS)};j++) {{")
            lines.append(f"    const struct expect *row=&rows[i*{len(SHIFT_COUNTS)}+j];")
            lines.append("    CHECK(0, a[i] << b[j]); CHECK(1, a[i] >> b[j]);")
            lines.append("  } return 0; }")
    lines.extend(("static int left_calls, right_calls;",
                  "static int left_index(void) { ++left_calls; return 0; }",
                  "static int shift_count(void) { ++right_calls; return 1; }"))
    lines.append("int main(void) {")
    for ai, a in enumerate(TYPES):
        lines.append(f"  {{ volatile {a[0]} v[2] = {{3,7}}; left_calls=right_calls=0;")
        lines.append(f"    if ((v[left_index()] <<= shift_count()) != 6 || "
                     f"left_calls != 1 || right_calls != 1 || v[0] != 6 || v[1] != 7) "
                     f'{{ puts("left compound shift {ai}"); return 1; }}')
        lines.append(f"    if ((v[left_index()] >>= shift_count()) != 3 || "
                     f"left_calls != 2 || right_calls != 2 || v[0] != 3 || v[1] != 7) "
                     f'{{ puts("right compound shift {ai}"); return 1; }} }}')
    for ai in range(len(TYPES)):
        for bi in range(len(TYPES)):
            lines.append(f"  if (pair_{ai}_{bi}() || shift_{ai}_{bi}()) return 1;")
    lines.append("  return 0; }")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mcc-integer-matrix-") as temp:
        path = Path(temp)
        (path / "matrix.c").write_text(source())
        for command in ([str(args.compiler.resolve()), "-std=c11", "-pedantic-errors",
                         str(path / "matrix.c"), "-o", str(path / "matrix")],
                        [str(path / "matrix")]):
            result = subprocess.run(command, capture_output=True, text=True)
            if result.returncode:
                print(result.stdout + result.stderr, end="")
                return 1
    checks = sum(mask.bit_count() for a in TYPES for b in TYPES
                 for x in values(a) for y in values(b)
                 for _, mask in [expected(x, y, common(a, b))])
    shifts = sum(mask.bit_count() for a in TYPES for _ in TYPES
                 for x in values(a) for y in SHIFT_COUNTS
                 for _, mask in [expected_shift(x, y, a)])
    print(f"100 type pairs, 1,600 arithmetic and 3,200 shift input pairs: "
          f"{checks} arithmetic and {shifts} shift operations passed at runtime and in constants")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
