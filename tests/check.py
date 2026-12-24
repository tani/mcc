import argparse
import concurrent.futures
import os
from pathlib import Path
import random
import re
import runpy
import select
import signal
import subprocess
import tempfile

STRICT_EXCEPTIONS = {
    "00095.c": "conversion between a function pointer and void pointer",
    "00144.c": "discarded const qualifier",
    "00170.c": "forward enum declaration",
    "00206.c": "nonstandard push_macro and pop_macro pragmas",
    "00209.c": "forward enum declaration",
    "00210.c": "conversion between a function pointer and void pointer",
    "00213.c": "statement expression",
    "00214.c": "statement expression",
    "00216.c": "empty aggregate",
}


def command(args, *, source=None, env=None):
    return subprocess.run(args, input=source, capture_output=True, timeout=15, env=env)


def succeeded(args, *, source=None, env=None):
    result = command(args, source=source, env=env)
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    return result.stdout


def asynchronous_signal_check(args):
    """Deliver SIGINT only after each handler installation has completed."""
    process = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        for _ in range(8):
            ready, _, _ = select.select([process.stdout], [], [], 10)
            if not ready or process.stdout.readline() != b"ready\n":
                raise RuntimeError("asynchronous signal test did not become ready")
            os.kill(process.pid, signal.SIGINT)
        output, errors = process.communicate(timeout=10)
        if process.returncode or output:
            raise RuntimeError(f"asynchronous signal test failed: {process.returncode}, {output!r}, {errors!r}")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


def x87_hex_matrix():
    """Compute expected x87 bits with exact integers, independently of the compiler."""
    rng = random.Random(1080)
    boundaries = (-16448, -16446, -16445, -16383, -16382, -1, 0, 1, 16382, 16383, 16384)
    literals = []
    for _ in range(256):
        digits = ''.join(rng.choice('0123456789abcdef') for _ in range(rng.randrange(1, 55)))
        point = rng.randrange(len(digits) + 1)
        exponent = rng.choice(boundaries) + rng.randrange(-4, 5)
        literals.append((digits, point, exponent))
    # The exponent may be large while the actual value is small after scaling.
    literals.extend((('0' * 25000 + '1', 0, 100004), ('1' + '0' * 25001, 25002, -100004)))

    declarations, expected = [], []
    for i, (digits, point, exponent) in enumerate(literals):
        number = int(digits, 16)
        scale = exponent - 4 * (len(digits) - point)
        power = number.bit_length() - 1 + scale
        if not number or power < -16446:
            sig, biased = 0, 0
        elif power > 16383:
            sig, biased = 1 << 63, 0x7fff
        else:
            biased = max(0, power + 16383)
            unit = power - 63 if biased else -16445
            shift = scale - unit
            if shift >= 0:
                sig = number << shift
            else:
                divisor = 1 << -shift
                sig, remainder = divmod(number, divisor)
                if 2 * remainder > divisor or (2 * remainder == divisor and sig & 1):
                    sig += 1
            if sig == 1 << 64:
                sig, biased = 1 << 63, biased + 1
            elif not biased and sig == 1 << 63:
                biased = 1
        mantissa = (digits[:point] or '0') + '.' + (digits[point:] or '0')
        negative = bool(i & 1)
        declarations.append(f'long double x87_{i} = {"-" if negative else ""}0x{mantissa}p{exponent}L;')
        expected.append(f'x87_{i}:\n\t.quad {sig}, {biased | (0x8000 if negative else 0)}'.encode())
    return '\n'.join(declarations).encode(), expected


def binary_hex_matrix(include_binary128):
    """Round hexadecimal literals independently using integer arithmetic."""
    rng = random.Random(1671)
    formats = [("float", "f", 24, -126, 127, 8),
               ("double", "", 53, -1022, 1023, 11)]
    if include_binary128:
        formats.append(("long double", "L", 113, -16382, 16383, 15))
    declarations, expected = [], []
    for kind, suffix, precision, minimum, maximum, exponent_bits in formats:
        exponents = (minimum - precision - 1, minimum - precision,
                     minimum - 2, minimum - 1, minimum, minimum + 1,
                     -1, 0, 1, maximum - 1)
        midpoint = 1 << (160 - precision)
        ulp = midpoint << 1
        fractions = [0, midpoint - 1, midpoint, midpoint + 1,
                     ulp + midpoint - 1, ulp + midpoint, ulp + midpoint + 1]
        fractions += [rng.getrandbits(160) for _ in range(12)]
        for index, (exponent, fraction) in enumerate((e, f) for e in exponents for f in fractions):
            number = (1 << 160) + fraction
            power = exponent
            unit = max(power - precision + 1, minimum - precision + 1)
            shift = unit - (exponent - 160)
            if shift > 0:
                value, remainder = divmod(number, 1 << shift)
                if remainder * 2 > 1 << shift or (remainder * 2 == 1 << shift and value & 1):
                    value += 1
            else:
                value = number << -shift
            if value >= 1 << precision:
                value >>= 1
                power += 1
            biased = max(power, minimum) - minimum + 1 if value >= 1 << (precision - 1) else 0
            fraction_bits = value & ((1 << (precision - 1)) - 1)
            sign = index & 1
            bits = ((sign << exponent_bits | biased) << (precision - 1)) | fraction_bits
            name = f"binary_{precision}_{index}"
            literal = f"{'-' if sign else ''}0x1.{fraction:040x}p{exponent}{suffix}"
            declarations.append(f"{kind} {name} = {literal};")
            if precision == 24:
                expected.append(f"{name}:\n\t.long {bits}\n".encode())
            elif precision == 53:
                expected.append(f"{name}:\n\t.quad {bits}\n".encode())
            else:
                expected.append(f"{name}:\n\t.quad {bits & ((1 << 64) - 1)}, {bits >> 64}\n".encode())
    return '\n'.join(declarations).encode(), expected


def binary_hex_random_matrix(include_binary128):
    """Check arbitrary mantissas and radix-point positions using exact integers."""
    rng = random.Random(0xc110202)
    formats = [("float", "f", 24, -126, 127, 8),
               ("double", "", 53, -1022, 1023, 11)]
    if include_binary128:
        formats.append(("long double", "L", 113, -16382, 16383, 15))
    declarations, expected = [], []
    for kind, suffix, precision, minimum, maximum, exponent_bits in formats:
        boundaries = (minimum - precision - 3, minimum - precision,
                      minimum - precision + 1, minimum - 2, minimum - 1,
                      minimum, minimum + 1, -1, 0, 1, maximum - 1,
                      maximum, maximum + 1, maximum + 3)
        for index in range(420):
            length = rng.randint(1, 160)
            digits = ''.join(rng.choice('0123456789abcdef') for _ in range(length))
            if index % 37 == 0:
                digits = '0' * length
            point = rng.randrange(length + 1)
            number = int(digits, 16)
            target = rng.choice(boundaries) if index % 3 else rng.randint(minimum - precision - 8, maximum + 8)
            exponent = target - (number.bit_length() - 1) + 4 * (length - point) if number else target
            scale = exponent - 4 * (length - point)
            power = number.bit_length() - 1 + scale
            if not number or power < minimum - precision:
                value, biased = 0, 0
            elif power > maximum:
                value, biased = 0, (1 << exponent_bits) - 1
            else:
                unit = max(power - precision + 1, minimum - precision + 1)
                shift = unit - scale
                if shift > 0:
                    value, remainder = divmod(number, 1 << shift)
                    if 2 * remainder > 1 << shift or (2 * remainder == 1 << shift and value & 1):
                        value += 1
                else:
                    value = number << -shift
                if value >= 1 << precision:
                    value >>= 1
                    power += 1
                biased = max(power, minimum) - minimum + 1 if value >= 1 << (precision - 1) else 0
                if power > maximum:
                    value, biased = 0, (1 << exponent_bits) - 1
            fraction = value & ((1 << (precision - 1)) - 1)
            sign = index & 1
            bits = ((sign << exponent_bits | biased) << (precision - 1)) | fraction
            name = f"random_binary_{precision}_{index}"
            mantissa = (digits[:point] or '0') + '.' + (digits[point:] or '0')
            declarations.append(f"{kind} {name} = {'-' if sign else ''}0x{mantissa}p{exponent}{suffix};")
            if precision == 24:
                expected.append(f"{name}:\n\t.long {bits}\n".encode())
            elif precision == 53:
                expected.append(f"{name}:\n\t.quad {bits}\n".encode())
            else:
                expected.append(f"{name}:\n\t.quad {bits & ((1 << 64) - 1)}, {bits >> 64}\n".encode())
    return '\n'.join(declarations).encode(), expected


def significant_identifier_matrix():
    """Keep names distinct well past the C11 minimum significance limits."""
    definitions, caller = [], ["int main(void) {"]
    for index, length in enumerate((31, 63, 127, 255, 1023)):
        external = "external_" + "x" * (length - len("external_"))
        function = "function_" + "y" * (length - len("function_"))
        local = "local_" + "z" * (length - len("local_"))
        macro = "MACRO_" + "m" * (length - len("MACRO_"))
        first, second = 2 * index + 3, 2 * index + 4
        definitions.extend((f"int {external}a = {first}, {external}b = {second};",
                            f"int {function}a(void) {{ return {first}; }}",
                            f"int {function}b(void) {{ return {second}; }}"))
        caller.extend((f"extern int {external}a, {external}b;",
                       f"int {function}a(void), {function}b(void);",
                       f"int {local}a = {first}, {local}b = {second};",
                       f"#define {macro}a {first}", f"#define {macro}b {second}",
                       f"if ({external}a != {first} || {external}b != {second} || "
                       f"{function}a() != {first} || {function}b() != {second} || "
                       f"{local}a != {first} || {local}b != {second} || "
                       f"{macro}a != {first} || {macro}b != {second}) return {index + 1};"))
    caller.append("return 0; }")
    return "\n".join(definitions).encode(), "\n".join(caller).encode()


def unicode_identifier_linkage_matrix():
    """Link escaped and UTF-8 spellings, including noninitial combining marks."""
    characters = ((r"\u03b1", "α"), (r"\u00e9", "é"),
                  (r"\U00010400", "𐐀"), (r"\u0300", "̀"),
                  (r"\u1dc0", "᷀"), (r"\u20d0", "⃐"), (r"\ufe20", "︠"))
    definitions, caller = [], ["int main(void) {"]
    for index, (escaped, literal) in enumerate(characters):
        var, fun = f"object{index}_", f"function{index}_"
        value = index + 13
        definitions.append(f"int {var}{escaped} = {value}; "
                           f"int {fun}{escaped}(int x) {{ return {var}{escaped} + x; }}")
        caller.append(f"extern int {var}{literal}; int {fun}{literal}(int); "
                      f"if ({var}{literal} != {value} || {fun}{literal}(2) != {value + 2}) return 1;")
    caller.append("return 0; }")
    return "\n".join(definitions).encode(), "\n".join(caller).encode()


def macro_rescan_matrix():
    """Generate nested calls, aliases and recursive macro names for rescanning."""
    rng = random.Random(5301)
    names = ("F", "G", "H", "R", "D", "A", "B", "C", "Q", "T")
    def expression(depth):
        if not depth:
            return rng.choice((*names, "Z", "1"))
        choice = rng.randrange(5)
        if choice < 2:
            return rng.choice(names) + "(" + expression(depth - 1) + ")"
        if choice == 2:
            return expression(depth - 1) + "(" + expression(depth - 1) + ")"
        if choice == 3:
            return "(" + expression(depth - 1) + ")"
        return expression(0)

    header = """\
#define F(x) x
#define G(x) F(x)
#define H(x) x(x)
#define R(x) R(x)
#define D(x) x+x
#define A F
#define B G
#define C H
#define Z Z
#define Q(x) A(x)
#define T(x) x(1)
"""
    expressions = [expression(3) for _ in range(1000)]
    source = header + "\n".join(f"M{i} {expr} END{i}" for i, expr in enumerate(expressions)) + "\n"
    return source.encode(), expressions


def macro_mutual_rescan_matrix():
    """Exercise mutual recursion and function-like names assembled by rescanning."""
    rng = random.Random(801931)
    names = "ABCDEFGHIJKLMNQ"

    def expression(depth):
        if not depth:
            return rng.choice((*names, "0", "1", "z"))
        choice = rng.randrange(6)
        if choice < 3:
            return rng.choice(names) + "(" + expression(depth - 1) + ")"
        if choice == 3:
            return expression(depth - 1) + "(" + expression(depth - 1) + ")"
        if choice == 4:
            return "(" + expression(depth - 1) + ")"
        return expression(0)

    header = """\
#define A(x) B(x) A
#define B(x) x C
#define C(x) D x
#define D(x) x(x)
#define E(x) E(x)
#define F(x) x x
#define G(x) (x)
#define H(x) x(A)
#define I A
#define J B
#define K E
#define L L
#define M(x) N(x)
#define N(x) M(x)
#define Q(x) x
"""
    expressions = [expression(4) for _ in range(5000)]
    source = header + "\n".join(f"M{i} {expr} END{i}" for i, expr in enumerate(expressions)) + "\n"
    return source.encode(), expressions


def macro_redefined_rescan_matrix():
    """Vary a mutually recursive macro graph between generated expressions."""
    rng = random.Random(1401)
    names = ("A", "B", "C", "D")

    def expression(depth):
        if not depth:
            return rng.choice(("x", *names, "0", "1"))
        choice = rng.randrange(5)
        if choice == 0:
            return rng.choice(names) + "(" + expression(depth - 1) + ")"
        if choice == 1:
            return "(" + expression(depth - 1) + "+" + expression(depth - 1) + ")"
        return expression(0)

    lines, cases = [], []
    for index in range(400):
        for name in names:
            lines.append(f"#undef {name}")
        for name in names:
            lines.append(f"#define {name}(x) {expression(3)}")
        invocation = rng.choice(names) + "(" + expression(3).replace("x", "1") + ")"
        cases.append(invocation)
        lines.append(f"M{index} {invocation} END{index}")
    return ("\n".join(lines) + "\n").encode(), cases


def macro_binary_rescan_matrix():
    """Vary aliases and nested two-argument calls, including recursive calls."""
    rng = random.Random(782130)

    def expression(depth, parameters):
        atoms = ("A", "B", "F", "G", "0", "1", "z")
        if parameters:
            atoms += ("x", "y")
        if depth and rng.randrange(3) == 0:
            return (rng.choice(("F", "G")) + "(" + expression(depth - 1, parameters) +
                    "," + expression(depth - 1, parameters) + ")")
        return rng.choice(atoms)

    lines, cases = [], []
    for index in range(512):
        for name in ("A", "B", "F", "G"):
            lines.append(f"#undef {name}")
        for name in ("A", "B"):
            lines.append(f"#define {name} {rng.choice(('A', 'B', 'F', 'G', 'z', '+'))}")
        for name in ("F", "G"):
            body = "+".join(expression(2, True) for _ in range(rng.randrange(1, 3)))
            lines.append(f"#define {name}(x,y) {body}")
        invocation = expression(2, False) + "+" + expression(2, False)
        cases.append(invocation)
        lines.append(f"M{index} {invocation} END{index}")
    return ("\n".join(lines) + "\n").encode(), cases


def macro_paste_rescan_matrix():
    """Combine empty and multi-token arguments with paste, rescanning and #."""
    rng = random.Random(812901)
    header = """\
#define X a
#define Y b
#define a A
#define A X
#define b B
#define ab VALUE
#define XY yx
#define PP(a,b,c) a ## b ## c
#define Q(a,b,c) PP(a,b,c)
#define RAW(x) #x
#define TEXT(x) RAW(x)
"""
    arguments = ("", "a", "b", "ab", "X", "Y", "X Y", "a b", "a X", "X a")
    cases = []
    for index in range(1000):
        values = [rng.choice(arguments) for _ in range(3)]
        name = rng.choice(("PP", "Q"))
        cases.append(f"M{index} TEXT({name}({', '.join(values)})) END{index}")
    return (header + "\n".join(cases) + "\n").encode(), cases


def macro_variadic_rescan_matrix():
    """Exercise C11 variadic arguments, stringification, paste and rescanning."""
    rng = random.Random(744001)
    header = """\
#define A alpha
#define B beta
#define N 13
#define E()
#define V(...) __VA_ARGS__
#define W(...) #__VA_ARGS__
#define X(...) W(__VA_ARGS__)
#define F(a,...) a + __VA_ARGS__
#define CAT(a,b) a ## b
#define C(a,b) CAT(a,b)
#define P(a,...) a ## __VA_ARGS__
#define Q(a,b,...) #a b ## __VA_ARGS__
#define STR(x) #x
#define ID(x) x
#define alpha_beta 5
#define prealpha 9
#define prebeta 11
"""
    leaves = ("A", "B", "N", "p", "q", "1", "2", "E()", "ID(A)",
              "C(A,_beta)", "CAT(pre,alpha)", "(A,B)", "STR(A + B)")

    def item(depth):
        if not depth or rng.randrange(3) == 0:
            return rng.choice(leaves)
        choice = rng.randrange(5)
        joined = ",".join(item(depth - 1) for _ in range(rng.randint(0, 4)))
        if choice == 0:
            return "V(" + joined + ")"
        if choice == 1:
            return "W(" + joined + ")"
        if choice == 2:
            return "X(" + joined + ")"
        if choice == 3:
            # A nonempty first token avoids the unresolved treatment of
            # whitespace after an argument that expands to no tokens.
            return "F(A,1" + ("," + joined if joined else "") + ")"
        return "W( V(" + joined + "))"

    expressions = []
    for index in range(2500):
        variant = rng.randrange(5)
        if variant == 0:
            expression = item(3)
        elif variant == 1:
            expression = "P(pre," + rng.choice(("A", "B", "alpha", "beta", "", "E()")) + ")"
        elif variant == 2:
            part = rng.choice(("A", "B", "alpha", "beta", "", "E()"))
            extra = rng.choice(("", ",A", ",B,N")) if part else ""
            expression = "Q(" + rng.choice(("A", "B", "(A,B)", "STR(A)")) + ",pre," + part + extra + ")"
        elif variant == 3:
            expression = "X(" + ",".join(item(2) for _ in range(rng.randrange(1, 5))) + ")"
        else:
            expression = "W(" + ",".join(item(2) for _ in range(rng.randrange(1, 5))) + ")"
        expressions.append(expression)
    source = header + "".join(f"case{index} {expression}\n" for index, expression in enumerate(expressions))
    return source.encode(), expressions


def array_function_composite():
    definitions = br"""
static int data[2][3] = {{1,2,3}, {4,5,6}};
int (*row(int index))[3] { return &data[index]; }
int total(int (*p)[3]) { return (*p)[0] + (*p)[1] + (*p)[2]; }
"""
    caller = br"""
int (*row(int index))[];
int (*row(int index))[3];
int total(int (*)[]);
int total(int (*)[3]);
int main(void) {
    _Static_assert(sizeof *row(0) == 3 * sizeof(int), "composite return");
    int (*pointer)[] = row(1);
    return total(row(0)) != 6 || total(pointer) != 15 || (*row(1))[2] != 6;
}
"""
    return definitions, caller


def nested_function_composite_abi():
    """Composite function types across units with arguments past registers."""
    definitions = br"""
static int rows[2][4] = {{1,2,3,4}, {5,6,7,8}};
int (*choose(int a,int b,int c,int d,int e,int f,int g,int h,int i,int j))[4] {
    return &rows[(a+b+c+d+e+f+g+h+i+j)&1];
}
static int sum(int (*a)[4]) { return (*a)[0]+(*a)[1]+(*a)[2]+(*a)[3]; }
int (*operation(int kind))(int (*)[4]) { (void)kind; return sum; }
"""
    caller = br"""
int (*choose(int,int,int,int,int,int,int,int,int,int))[];
int (*choose(int,int,int,int,int,int,int,int,int,int))[4];
int (*operation(int))(int (*)[]);
int (*operation(int))(int (*)[4]);
int main(void) {
    int calls=0;
    _Static_assert(sizeof *choose(++calls,0,0,0,0,0,0,0,0,0)==sizeof(int[4]),
                   "composite array return");
    int (*a)[4]=choose(1,2,3,4,5,6,7,8,9,1);
    int (*fn)(int (*)[4])=operation(0);
    return calls || (*a)[0]!=1 || fn(a)!=10 ||
           operation(0)(choose(1,0,0,0,0,0,0,0,0,0))!=26;
}
"""
    return definitions, caller


def complex_variadic_abi():
    """Copy a va_list as complex arguments cross the FP register boundary."""
    definition = br"""
#include <stdarg.h>
#include <complex.h>
int varcomplex(int tag, ...) {
    va_list ap, copy;
    va_start(ap, tag);
    int bad = tag != 99;
    for (int i = 1; i <= 7; ++i) bad |= va_arg(ap, double) != i + 0.5;
    va_copy(copy, ap);
    double _Complex d = va_arg(ap, double _Complex);
    float _Complex f = va_arg(ap, float _Complex);
    long double _Complex l = va_arg(ap, long double _Complex);
    double tail = va_arg(ap, double);
    int end = va_arg(ap, int);
    double _Complex d2 = va_arg(copy, double _Complex);
    float _Complex f2 = va_arg(copy, float _Complex);
    long double _Complex l2 = va_arg(copy, long double _Complex);
    double tail2 = va_arg(copy, double);
    int end2 = va_arg(copy, int);
    va_end(copy); va_end(ap);
    return bad || d != CMPLX(3, 4) || f != CMPLXF(5, 6) || l != CMPLXL(7, 8) ||
           tail != 9.5 || end != 23 || d2 != d || f2 != f || l2 != l || tail2 != tail || end2 != end;
}
"""
    caller = br"""
#include <complex.h>
int varcomplex(int, ...);
int main(void) {
    return varcomplex(99, 1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5,
                      CMPLX(3, 4), CMPLXF(5, 6), CMPLXL(7, 8), 9.5, 23);
}
"""
    return definition, caller


def external_address_initializers():
    """Link static and thread-local addresses to objects in another translation unit."""
    definitions = br"""
struct S { int values[3]; int tail; };
struct S table[2] = {{{2,3,5},7},{{11,13,17},19}};
int transform(int n) { return n + 23; }
"""
    caller = br"""
#include <stddef.h>
struct S { int values[3]; int tail; };
extern struct S table[2];
extern int transform(int);
static int *const element = &table[1].values[2];
static int *const first = &table[1].values[2] - 2;
static struct S *const end = table + 2;
static unsigned char *const bytes = (unsigned char *)&table[1] + sizeof(struct S);
static int (*const function)(int) = &transform;
static _Thread_local int *thread_element = &table[0].values[1];
int main(void) {
    return element != &table[1].values[2] || *element != 17 || first != table[1].values ||
           first[0] != 11 || end != &table[2] || bytes != (unsigned char *)end ||
           function(3) != 26 || thread_element != &table[0].values[1] || *thread_element != 3;
}
"""
    return definitions, caller


def compatible_records_across_units():
    """Use compatible record and array types declared independently in each unit."""
    definition = br"""
enum Color { RED = 1, BLUE = 4 };
union Payload { long integer; double real; };
struct Pair { double x, y; };
struct Box { int values[2]; enum Color color; union Payload payload; };
struct Box catalog[2] = {{{2, 3}, RED, {.integer = 7}}, {{5, 11}, BLUE, {.integer = 13}}};
struct Pair pair(double x, double y) { return (struct Pair){x, y}; }
struct Box update(struct Box value, struct Pair p) {
    value.values[0] += (int)p.x;
    value.values[1] += (int)p.y;
    value.color = BLUE;
    value.payload.integer += 17;
    return value;
}
"""
    caller = br"""
enum Color { RED = 1, BLUE = 4 };
typedef long Number;
union Payload { Number integer; double real; };
typedef double Real;
struct Pair { Real x; Real y; };
typedef int Row[2];
struct Box { Row values; enum Color color; union Payload payload; };
extern struct Box catalog[];
extern struct Box catalog[2];
struct Pair pair(Real, Real);
struct Box update(struct Box, struct Pair);
int main(void) {
    _Static_assert(sizeof catalog / sizeof *catalog == 2, "composite array type");
    struct Pair (*make)(double, double) = pair;
    struct Box (*change)(struct Box, struct Pair) = update;
    struct Pair p = make(4.0, 6.0);
    struct Box a = change(catalog[0], p), b = update(catalog[1], p);
    return p.x != 4.0 || p.y != 6.0 || a.values[0] != 6 || a.values[1] != 9 ||
           a.color != BLUE || a.payload.integer != 24 || b.values[0] != 9 ||
           b.values[1] != 17 || b.color != BLUE || b.payload.integer != 30 ||
           catalog[0].values[0] != 2 || catalog[1].payload.integer != 13;
}
"""
    return definition, caller


def incomplete_pointer_comparison_abi():
    """Compare incomplete struct pointers whose objects are defined elsewhere."""
    definition = br"""
struct item;
int compare_items(const struct item *a, volatile struct item *b) {
    _Static_assert(_Generic(1 ? a : b, const volatile struct item *: 1, default: 0), "combined type");
    const volatile void *first = a, *second = b;
    return a < b && b > a && a != b && first != second && a == first && b == second;
}
"""
    caller = br"""
struct item { long value; int tag; };
int compare_items(const struct item *, volatile struct item *);
int main(void) {
    struct item items[3] = {{1, 2}, {3, 4}, {5, 6}};
    return !compare_items(&items[0], &items[2]) || compare_items(&items[2], &items[0]);
}
"""
    return definition, caller


def setjmp_vla_cross_abi():
    """Jump across separately compiled recursive VLA scopes into two environments."""
    definition = br"""
#include <setjmp.h>
static void recurse(jmp_buf destination, int value, int depth) {
    volatile int elements[depth + 3];
    elements[0] = depth;
    elements[depth + 2] = depth + 1;
    if (depth) recurse(destination, value, depth - 1);
    else longjmp(destination, value);
}
void jump_from_other_unit(jmp_buf destination, int value) {
    recurse(destination, value, 8);
}
"""
    caller = br"""
#include <setjmp.h>
#include <stdint.h>
void jump_from_other_unit(jmp_buf, int);
static jmp_buf outer, inner;
int main(void) {
    volatile int phase = 0;
    int count = 19;
    _Alignas(64) int retained[count];
    for (int i = 0; i < count; ++i) retained[i] = i * 3;
    switch (setjmp(outer)) {
    case 0:
        phase = 1;
        if (setjmp(inner) == 0) jump_from_other_unit(inner, 0);
        if (phase != 1 || retained[18] != 54) return 1;
        phase = 2;
        jump_from_other_unit(outer, -7);
        return 2;
    case -7:
        if (phase != 2 || (uintptr_t)retained % 64) return 3;
        for (int i = 0; i < count; ++i) if (retained[i] != i * 3) return 4;
        return 0;
    default:
        return 5;
    }
}
"""
    return definition, caller


def enum_integer_abi():
    """Check documented enum compatibility across separately compiled units."""
    definition = br"""
#include <limits.h>
#include <stdarg.h>
enum Positive { ZERO = 0, MAXIMUM = INT_MAX };
enum Negative { MINIMUM = INT_MIN, MINUS_ONE = -1 };
enum Positive enum_flip(enum Positive value) {
    return value == (enum Positive)UINT_MAX ? MAXIMUM : (enum Positive)UINT_MAX;
}
unsigned enum_old(value, negative) enum Positive value; enum Negative negative; {
    return value == (enum Positive)UINT_MAX && negative == MINIMUM;
}
int enum_spill(long a, long b, long c, long d, long e, long f, long g, long h,
               enum Positive value, enum Negative negative) {
    return a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6 &&
           g == 7 && h == 8 && value == (enum Positive)UINT_MAX && negative == MINIMUM;
}
int enum_variadic(int count, ...) {
    va_list ap;
    va_start(ap, count);
    unsigned positive = va_arg(ap, unsigned);
    int negative = va_arg(ap, int);
    va_end(ap);
    return count == 2 && positive == UINT_MAX && negative == INT_MIN;
}
int enum_variadic_external(int, ...);
int enum_call_variadic(void) {
    return enum_variadic_external(2, (enum Positive)UINT_MAX, (enum Negative)MINIMUM);
}
"""
    caller = br"""
#include <limits.h>
#include <stdarg.h>
unsigned enum_flip(unsigned);
unsigned enum_old(unsigned, int);
int enum_spill(long, long, long, long, long, long, long, long, unsigned, int);
int enum_variadic(int, ...);
int enum_call_variadic(void);
int enum_variadic_external(int count, ...) {
    va_list ap;
    va_start(ap, count);
    unsigned positive = va_arg(ap, unsigned);
    int negative = va_arg(ap, int);
    va_end(ap);
    return count == 2 && positive == UINT_MAX && negative == INT_MIN;
}
int main(void) {
    unsigned (*pointer)(unsigned) = enum_flip;
    return enum_flip(UINT_MAX) != INT_MAX || pointer(0) != UINT_MAX ||
           !enum_old(UINT_MAX, INT_MIN) ||
           !enum_spill(1, 2, 3, 4, 5, 6, 7, 8, UINT_MAX, INT_MIN) ||
           !enum_variadic(2, UINT_MAX, INT_MIN) || !enum_call_variadic();
}
"""
    return definition, caller


def old_atomic_abi():
    """Pass promoted arguments to atomic old-style parameters across compilers."""
    definition = br"""
#include <stdatomic.h>
int old_atomic(x, y, z) _Atomic unsigned char x; _Atomic float y; volatile _Atomic int z; {
    int before = atomic_fetch_add(&x, 4);
    z += 3;
    return before == 5 && x == 9 && y == 1.25f && z == 10;
}
"""
    caller = br"""
int old_atomic(_Atomic int, _Atomic double, _Atomic int);
int main(void) {
    int (*typed)(_Atomic int, _Atomic double, _Atomic int) = old_atomic;
    return !old_atomic(5, 1.25, 7) || !typed((unsigned char)5, 1.25f, 7);
}
"""
    return definition, caller


def atomic_array_parameter_abi():
    """Check atomic-qualified array adjustment across translation units."""
    definition = br"""
#include <stdatomic.h>
int modern(_Atomic(int *));
int modern(int values[static _Atomic 3]) {
    int *prior = values++;
    return prior[0] == 2 && atomic_load(&values)[0] == 3;
}
int old(_Atomic(int *));
int old(values) int values[_Atomic 3]; {
    int *expected = values;
    if (!atomic_compare_exchange_strong(&values, &expected, values + 2)) return 0;
    return atomic_load(&values)[0] == 5;
}
"""
    caller = br"""
int modern(_Atomic(int *));
int old(_Atomic(int *));
int main(void) {
    int values[] = {2, 3, 5};
    return !modern(values) || !old(values) || values[0] != 2 || values[2] != 5;
}
"""
    return definition, caller


def atomic_aggregate_parameter_abi():
    """Pass lock-free atomic structure parameters across compiler boundaries."""
    sizes = (1, 2, 4, 8)
    types = "\n".join(f"struct S{n} {{ unsigned char bytes[{n}]; }};" for n in sizes)
    definition = ["#include <stdatomic.h>", "#include <stdint.h>", types]
    caller = [types, "int main(void) {"]
    for n in sizes:
        definition.append(f"int atomic_parameter_{n}(long a,long b,long c,long d,long e,long f,long g,long h,"
                          f"_Atomic(struct S{n}) value,long tail) {{ "
                          f"if ((uintptr_t)&value % _Alignof(_Atomic(struct S{n}))) return 0; "
                          f"struct S{n} copy = atomic_load(&value); "
                          f"for (int i = 0; i < {n}; ++i) if (copy.bytes[i] != i + 1) return 0; "
                          f"copy.bytes[{n - 1}] += 7; atomic_store(&value, copy); "
                          f"copy = atomic_load(&value); "
                          f"return copy.bytes[{n - 1}] == {n + 7} && a == 1 && b == 2 && c == 3 && "
                          "d == 4 && e == 5 && f == 6 && g == 7 && h == 8 && tail == 9; }")
        caller.append(f"int atomic_parameter_{n}(long,long,long,long,long,long,long,long,_Atomic(struct S{n}),long); "
                      f"struct S{n} item{n}; for (int i = 0; i < {n}; ++i) item{n}.bytes[i] = i + 1; "
                      f"if (!atomic_parameter_{n}(1,2,3,4,5,6,7,8,item{n},9) || "
                      f"item{n}.bytes[{n - 1}] != {n}) return {n};")
    caller.append("return 0; }")
    return "\n".join(definition).encode(), "\n".join(caller).encode()


def atomic_aggregate_return_abi():
    """Return atomic aggregates across separate compiler translation units."""
    sizes = (1, 2, 3, 4, 8, 12, 16, 24, 32)
    types = "\n".join(f"struct S{n} {{ unsigned char bytes[{n}]; }}; "
                      f'_Static_assert(sizeof(struct S{n}) == {n}, "padding");' for n in sizes)
    definition = [types]
    caller = [types, "int main(void) {"]
    for n in sizes:
        definition.append(f"_Atomic(struct S{n}) atomic_return_{n}(int seed) {{ "
                          f"struct S{n} value; for (int i = 0; i < {n}; ++i) "
                          "value.bytes[i] = seed + i; return value; }")
        caller.append(f"_Atomic(struct S{n}) atomic_return_{n}(int); "
                      f"_Atomic(struct S{n}) (*call{n})(int) = atomic_return_{n}; "
                      f"struct S{n} value{n} = call{n}(4); "
                      f"for (int i = 0; i < {n}; ++i) "
                      f"if (value{n}.bytes[i] != 4 + i) return {n};")
    padded = """
struct Small { char a; int b; };
struct Mixed { double x; short y; char z; };
struct Large { long a; char b; double c; };
_Static_assert(sizeof(struct Small) > sizeof(char) + sizeof(int), "Small padding");
_Static_assert(sizeof(struct Mixed) > sizeof(double) + sizeof(short) + sizeof(char), "Mixed padding");
_Static_assert(sizeof(struct Large) > sizeof(long) + sizeof(char) + sizeof(double), "Large padding");
"""
    definition.insert(0, padded)
    caller.insert(0, padded)
    definition.append("""
_Atomic(struct Small) small(int x) { return (struct Small){x, x + 100}; }
_Atomic(struct Mixed) mixed(int x) { return (struct Mixed){x + 0.5, x + 100, x}; }
_Atomic(struct Large) large(int x) { return (struct Large){x + 100, x, x + 0.25}; }
""")
    caller.append("""
_Atomic(struct Small) small(int);
_Atomic(struct Mixed) mixed(int);
_Atomic(struct Large) large(int);
struct Small a = small(7);
struct Mixed b = mixed(7);
struct Large c = large(7);
if (a.a != 7 || a.b != 107 || b.x != 7.5 || b.y != 107 || b.z != 7 ||
    c.a != 107 || c.b != 7 || c.c != 7.25) return 33;
""")
    caller.append("return 0; }")
    return "\n".join(definition).encode(), "\n".join(caller).encode()


def old_style_abi_matrix():
    """Exercise old-style argument promotions after register exhaustion."""
    integers = [(f"i{i}", ("signed char", "unsigned char", "short", "unsigned short", "_Bool")[i % 5],
                 (i % 2 if i % 5 == 4 else i + 1 if i % 5 in (1, 3) else -i - 1))
                for i in range(15)]
    floats = [(f"f{i}", "float", f"{i + 1}.25") for i in range(12)]
    parameters = [integers + floats,
                  [item for pair in zip(integers, floats) for item in pair] + integers[len(floats):]]
    definitions, caller = [], ["int main(void) {"]
    for i, args in enumerate(parameters):
        names = ", ".join(name for name, _, _ in args)
        declarations = " ".join(f"{kind} {name};" for name, kind, _ in args)
        checks = " && ".join(f"{name} == {value}" for name, _, value in args)
        definitions.append(f"int old_pressure{i}({names}) {declarations} {{ return {checks}; }}")
        prototype = ", ".join("double" if kind == "float" else "int" for _, kind, _ in args)
        values = ", ".join(f"({kind})({value})" for _, kind, value in args)
        caller.extend((f"int old_pressure{i}({prototype});",
                       f"int (*unprototyped{i})() = old_pressure{i};",
                       f"if (!old_pressure{i}({values}) || !unprototyped{i}({values})) return {i + 1};"))
    # The caller passes the promoted values; conversion to the declared old
    # parameter types happens in the callee, including for stack arguments.
    definitions.append("""
int old_narrow(a,b,c,d,e,f,g,h, x0,x1,x2,x3,x4,x5,x6,x7, byte,flag,number)
    int a,b,c,d,e,f,g,h;
    double x0,x1,x2,x3,x4,x5,x6,x7;
    unsigned char byte;
    _Bool flag;
    float number;
{
    return a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6 && g == 7 && h == 8 &&
           x0 == 1 && x1 == 2 && x2 == 3 && x3 == 4 && x4 == 5 && x5 == 6 && x6 == 7 && x7 == 8 &&
           byte == 2 && flag == 1 && number == 16777216.0f;
}
""")
    caller.extend(("int old_narrow(int,int,int,int,int,int,int,int,"
                   "double,double,double,double,double,double,double,double,int,int,double);",
                   "int (*old_narrow_unprototyped)() = old_narrow;",
                   "if (!old_narrow(1,2,3,4,5,6,7,8,1.,2.,3.,4.,5.,6.,7.,8.,258,9,16777217.)) return 3;",
                   "if (!old_narrow_unprototyped(1,2,3,4,5,6,7,8,1.,2.,3.,4.,5.,6.,7.,8.,258,9,16777217.)) return 4;"))
    caller.append("return 0; }")
    return "\n".join(definitions).encode(), "\n".join(caller).encode()


def generated_old_style_abi_matrix():
    path = Path(__file__).resolve().parent.parent / "c-testsuite-extended" / "old_abi_matrix.py"
    caller, definitions = runpy.run_path(str(path))["old_abi_sources"]()
    return definitions.encode(), caller.encode()


def old_style_return_abi():
    """Return function and array pointers from identifier-list definitions."""
    definitions = br"""
static int increment(int x) { return x + 1; }
static int decrement(int x) { return x - 1; }
static int rows[2][3] = {{2, 3, 5}, {7, 11, 13}};
int (*select_operation(int, double))(int);
int (*select_operation(mode, factor))(int) unsigned char mode; float factor; {
    return factor == 1.25f && mode == 1 ? increment : decrement;
}
int (*select_row(int, double))[3];
int (*select_row(index, factor))[3] short index; float factor; {
    return &rows[index == 1 && factor == 2.5f];
}
"""
    caller = br"""
int (*select_operation(int, double))(int);
int (*select_row(int, double))[3];
int main(void) {
    int (*(*old_operation)())(int) = select_operation;
    int (*(*old_row)())[3] = select_row;
    if (select_operation(1, 1.25)(10) != 11 || old_operation((unsigned char)0, 1.25f)(10) != 9)
        return 1;
    if ((*select_row(1, 2.5))[2] != 13 || (*old_row((short)0, 2.5f))[1] != 3)
        return 2;
    return 0;
}
"""
    return definitions, caller


def old_style_mixed_abi():
    """Cross-call old-style functions with mixed arguments beyond register limits."""
    common = """#include <complex.h>
struct old_pair { double number; int count; };
"""
    definition = common + """
int old_mixed(a,b,c,d,e,f,g,h, i,j,k,l,m,n,o,p, zf,zd,zl,pair,tail,small,fn,values)
    double a,b,c,d,e,f,g,h;
    long i,j,k,l,m,n,o,p;
    float _Complex zf;
    double _Complex zd;
    long double _Complex zl;
    struct old_pair pair;
    float tail;
    signed char small;
    int fn(int);
    const int values[];
{
    return a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6 && g == 7 && h == 8 &&
           i == 11 && j == 12 && k == 13 && l == 14 && m == 15 && n == 16 && o == 17 && p == 18 &&
           zf == CMPLXF(1.25f, -2.5f) && zd == CMPLX(3.25, -4.5) &&
           zl == CMPLXL(5.25L, -6.5L) &&
           pair.number == 7.25 && pair.count == 23 && tail == 8.5f && small == -9 &&
           fn(values[0]) == 32 && values[1] == 33;
}
"""
    caller = common + """
int old_mixed(double,double,double,double,double,double,double,double,
              long,long,long,long,long,long,long,long,
              float _Complex,double _Complex,long double _Complex,
              struct old_pair,double,int,int (*)(int),const int *);
static int add_one(int x) { return x + 1; }
int main(void) {
    int (*without_prototype)() = old_mixed;
    int values[] = {31, 33};
    float _Complex zf = CMPLXF(1.25f, -2.5f);
    double _Complex zd = CMPLX(3.25, -4.5);
    long double _Complex zl = CMPLXL(5.25L, -6.5L);
    struct old_pair pair = {7.25, 23};
#define ARGS 1.,2.,3.,4.,5.,6.,7.,8.,11L,12L,13L,14L,15L,16L,17L,18L, \\
             zf,zd,zl,pair,8.5f,(signed char)-9,add_one,values
    return !old_mixed(ARGS) || !without_prototype(ARGS);
}
"""
    return definition.encode(), caller.encode()


def bitfield_abi_matrix():
    """Check mixed bit-field layouts and updates across translation units."""
    rng = random.Random(12031)
    declarations, definitions, caller = [], [], ["int main(void) {"]
    for i in range(60):
        fields = []
        members = ["int anchor;"]
        for j in range(rng.randint(2, 8)):
            if rng.randrange(5) == 0:
                members.append("unsigned int :0;")
            kind = rng.choice(("unsigned int", "signed int", "int", "_Bool"))
            width = 1 if kind == "_Bool" else rng.choice(
                (1, 2, 3, 7, 15, 16, 31, 32) if kind == "unsigned int"
                else (2, 3, 7, 15, 16, 31, 32))
            initial = -1 if kind in ("signed int", "int") else 1
            final = 1 if initial == -1 else 0
            fields.append((j, initial, final))
            members.append(f"{kind} f{j}:{width};")
            if rng.randrange(5) == 0:
                members.append(f"char c{j};")
                fields.append((f"c{j}", 37, 42))
        names = [(f"f{j}" if isinstance(j, int) else j, initial, final)
                 for j, initial, final in fields]
        declarations.extend((f"struct B{i} {{ {' '.join(members)} }};",
                             f"int inspect{i}(struct B{i});",
                             f"int change{i}(struct B{i} *);"))
        checks = ["x.anchor == 123"] + [f"x.{name} == {initial}" for name, initial, _ in names]
        definitions.append(f"int inspect{i}(struct B{i} x) {{ return {' && '.join(checks)}; }}")
        changes = [f"int change{i}(struct B{i} *p) {{"]
        for index, (name, _, final) in enumerate(names):
            changes.append(f"p->{name} = {final};")
            checks = ["p->anchor == 123"] + [
                f"p->{other} == {changed if k <= index else initial}"
                for k, (other, initial, changed) in enumerate(names)]
            changes.append(f"if (!({' && '.join(checks)})) return {index + 1};")
        changes.append("return 0; }")
        definitions.append(" ".join(changes))
        caller.append(f"{{ struct B{i} x = {{0}}; x.anchor = 123;")
        caller.extend(f"x.{name} = {initial};" for name, initial, _ in names)
        caller.append(f"if (!inspect{i}(x) || change{i}(&x)) return {i + 1};")
        caller.extend(f"if (x.{name} != {final}) return {i + 1};"
                      for name, _, final in names)
        caller.append(f"if (x.anchor != 123) return {i + 1}; }}")
    caller.append("return 0; }")
    header = "\n".join(declarations) + "\n"
    return ((header + "\n".join(definitions)).encode(),
            (header + "\n".join(caller)).encode())


def mixed_float_bitfield_abi():
    """Mix floating members, bit-fields and argument register pressure."""
    rng = random.Random(7942)
    declarations, definitions, caller = [], [], ["int main(void) {"]
    for index in range(150):
        fields = []
        for i in range(rng.randrange(1, 5)):
            kind = rng.choice(("unsigned int", "signed int", "_Bool"))
            width = 1 if kind == "_Bool" else rng.choice((2, 3, 7, 15, 16, 31, 32))
            initial = -1 if kind == "signed int" else 1
            final = 1 if initial == -1 else 0
            fields.append((f"{kind} b{i}:{width};", f"b{i}", str(initial), str(final)))
        for i in range(rng.randrange(1, 4)):
            kind = rng.choice(("float", "double"))
            fields.append((f"{kind} f{i};", f"f{i}", f"{i+2}.5", f"{i+3}.5"))
        for i in range(rng.randrange(3)):
            kind = rng.choice(("char", "short", "int", "long"))
            fields.append((f"{kind} n{i};", f"n{i}", str(10+i), str(20+i)))
        rng.shuffle(fields)
        if rng.randrange(3) == 0:
            fields.insert(rng.randrange(len(fields)+1), ("unsigned int :0;", None, None, None))
        members = " ".join(field[0] for field in fields)
        named = [(name, initial, final) for _, name, initial, final in fields if name]
        declarations.append(f"struct S{index} {{ {members} }};")
        changes = " ".join(f"x.{name}={final};" for name, _, final in named)
        initializers = " ".join(f"x.{name}={initial};" for name, initial, _ in named)
        failures = " || ".join(f"x.{name}!={final}" for name, _, final in named)
        for integer_count, float_count in ((0, 0), (4, 4), (10, 8)):
            parameters = ([f"long p{i}" for i in range(integer_count)] +
                          [f"double q{i}" for i in range(float_count)])
            arguments = ([str(i + 1) for i in range(integer_count)] +
                         [f"{i + 1}.5" for i in range(float_count)])
            pressure_checks = ([f"p{i}=={i + 1}" for i in range(integer_count)] +
                               [f"q{i}=={i + 1}.5" for i in range(float_count)])
            signature = parameters + [f"struct S{index} x", "int *ok"]
            declaration = f"struct S{index} f{index}_{integer_count}({', '.join(signature)})"
            declarations.append(declaration + ";")
            checks = pressure_checks + [f"x.{name}=={initial}" for name, initial, _ in named]
            definitions.append(declaration + " { *ok=" + " && ".join(checks) + "; " + changes + " return x; }")
            actual = arguments + ["x", "&ok"]
            caller.append(f"{{ struct S{index} x={{0}}; int ok=0; {initializers} "
                          f"x=f{index}_{integer_count}({', '.join(actual)}); "
                          f"if(!ok || {failures}) return {index+1}; }}")
    caller.append("return 0; }")
    header = "\n".join(declarations) + "\n"
    return ((header + "\n".join(definitions)).encode(),
            (header + "\n".join(caller)).encode())


def mixed_float_bitfield_variadic_abi():
    """Read mixed bit-field aggregates through independent va_list copies."""
    rng = random.Random(64294)
    declarations, definitions, caller = ["#include <stdarg.h>"], [], ["int main(void) {"]
    for index in range(60):
        fields = []
        for i in range(rng.randrange(1, 5)):
            kind = rng.choice(("unsigned int", "signed int", "_Bool"))
            width = 1 if kind == "_Bool" else rng.choice((2, 3, 7, 15, 16, 31, 32))
            value = "-1" if kind == "signed int" else "1"
            fields.append((f"{kind} b{i}:{width};", f"b{i}", value))
        for i in range(rng.randrange(1, 4)):
            kind = rng.choice(("float", "double"))
            fields.append((f"{kind} f{i};", f"f{i}", f"{i+2}.5"))
        for i in range(rng.randrange(3)):
            kind = rng.choice(("char", "short", "int", "long"))
            fields.append((f"{kind} n{i};", f"n{i}", str(10+i)))
        rng.shuffle(fields)
        if rng.randrange(3) == 0:
            fields.insert(rng.randrange(len(fields)+1), ("unsigned int :0;", None, None))
        members = " ".join(field[0] for field in fields)
        named = [(name, value) for _, name, value in fields if name]
        declarations.append(f"struct V{index} {{ {members} }};")
        initializers = " ".join(f"x.{name}={value};" for name, value in named)
        for integers, floats in ((0, 0), (3, 4), (9, 9)):
            name = f"read{index}_{integers}"
            declarations.append(f"int {name}(int tag, ...);")
            prefix = ([f"bad |= va_arg(ap,long)!={i+1}L;" for i in range(integers)] +
                      [f"bad |= va_arg(ap,double)!={i+1}.5;" for i in range(floats)])
            checks = [f"a.{field}!={value} || b.{field}!={value}" for field, value in named]
            definitions.append(
                f"int {name}(int tag, ...) {{ va_list ap, copy; va_start(ap,tag); int bad=tag!=97; " +
                " ".join(prefix) + f" va_copy(copy,ap); struct V{index} a=va_arg(ap,struct V{index}); " +
                f"struct V{index} b=va_arg(copy,struct V{index}); " +
                "bad |= va_arg(ap,long)!=123L || va_arg(copy,long)!=123L; va_end(copy); va_end(ap); " +
                "return bad || " + " || ".join(checks) + "; }")
            args = ([f"{i+1}L" for i in range(integers)] + [f"{i+1}.5" for i in range(floats)] +
                    ["x", "123L"])
            caller.append(f"{{ struct V{index} x={{0}}; {initializers} "
                          f"if ({name}(97, {', '.join(args)})) return {index+1}; }}")
    caller.append("return 0; }")
    header = "\n".join(declarations) + "\n"
    return ((header + "\n".join(definitions)).encode(),
            (header + "\n".join(caller)).encode())


def aggregate_abi_matrix():
    """Build independently compiled callers and callees for varied layouts."""
    rng = random.Random(99112)
    types = ("char", "short", "int", "long", "float", "double", "long double",
             "unsigned char", "unsigned long long")
    pressure_parameters = ([f"long p{j}" for j in range(8)] +
                           [f"double q{j}" for j in range(10)])
    pressure_arguments = ([str(11 + j) for j in range(8)] +
                          [f"{j + 1}.5" for j in range(10)])
    pressure_checks = ([f"p{j} == {11 + j}" for j in range(8)] +
                       [f"q{j} == {j + 1}.5" for j in range(10)])
    declarations, definitions, caller = ["#include <stdarg.h>"], [], ["int main(void) {"]
    for i in range(100):
        fields = [(rng.choice(types), j, rng.choice((1, 1, 1, 2, 3)))
                  for j in range(rng.randint(1, 5))]
        members = " ".join(f"{t} f{j}" + (f"[{n}]" if n > 1 else "") + ";"
                           for t, j, n in fields)
        declarations.extend((f"struct S{i} {{ {members} }};",
                             f"struct S{i} identity{i}(struct S{i});",
                             f"struct S{i} pressure{i}({', '.join(pressure_parameters)}, "
                             f"struct S{i}, int *);",
                             f"struct S{i} variadic{i}(int, ...);",
                             f"struct S{i} variadic_direct{i}(int, ...);"))
        definitions.append(f"struct S{i} identity{i}(struct S{i} x) {{ return x; }}")
        definitions.append(f"struct S{i} pressure{i}({', '.join(pressure_parameters)}, "
                           f"struct S{i} x, int *ok) {{ *ok = {' && '.join(pressure_checks)}; "
                           "return x; }")
        reads = ([f"valid &= va_arg(args, int) == {11 + j};" for j in range(8)] +
                 [f"valid &= va_arg(args, double) == {j + 1}.5;" for j in range(10)])
        definitions.append(f"struct S{i} variadic{i}(int tag, ...) {{ va_list args; "
                           f"va_start(args, tag); int valid = tag == 777; {' '.join(reads)} "
                           f"struct S{i} x = va_arg(args, struct S{i}); "
                           "int *ok = va_arg(args, int *); *ok = valid; va_end(args); return x; }")
        definitions.append(f"struct S{i} variadic_direct{i}(int tag, ...) {{ va_list args; "
                           f"va_start(args, tag); struct S{i} x = va_arg(args, struct S{i}); "
                           "int *ok = va_arg(args, int *); *ok = tag == 777; va_end(args); return x; }")
        caller.append(f"{{ struct S{i} x;")
        for _, j, n in fields:
            for k in range(n):
                field = f"f{j}" + (f"[{k}]" if n > 1 else "")
                caller.append(f"x.{field} = {(i + j + k) % 40 + 1};")
        caller.append(f"struct S{i} y = identity{i}(x);")
        for _, j, n in fields:
            for k in range(n):
                field = f"f{j}" + (f"[{k}]" if n > 1 else "")
                caller.append(f"if (y.{field} != {(i + j + k) % 40 + 1}) return {i + 1};")
        caller.append(f"int ok = 0; y = variadic{i}(777, {', '.join(pressure_arguments)}, x, &ok);")
        caller.append(f"if (!ok) return {i + 1};")
        for _, j, n in fields:
            for k in range(n):
                field = f"f{j}" + (f"[{k}]" if n > 1 else "")
                caller.append(f"if (y.{field} != {(i + j + k) % 40 + 1}) return {i + 1};")
        caller.append(f"ok = 0; y = variadic_direct{i}(777, x, &ok);")
        caller.append(f"if (!ok) return {i + 1};")
        for _, j, n in fields:
            for k in range(n):
                field = f"f{j}" + (f"[{k}]" if n > 1 else "")
                caller.append(f"if (y.{field} != {(i + j + k) % 40 + 1}) return {i + 1};")
        caller.append(f"ok = 0; y = pressure{i}({', '.join(pressure_arguments)}, x, &ok);")
        caller.append(f"if (!ok) return {i + 1};")
        for _, j, n in fields:
            for k in range(n):
                field = f"f{j}" + (f"[{k}]" if n > 1 else "")
                caller.append(f"if (y.{field} != {(i + j + k) % 40 + 1}) return {i + 1};")
        caller.append("}")
    caller.append("return 0; }")
    header = "\n".join(declarations) + "\n"
    return ((header + "\n".join(definitions)).encode(),
            (header + "\n".join(caller)).encode())


def x86_abi(compiler, gcc, root):
    declarations = br"""
#include <stdarg.h>
struct Mixed { double fp; long gp; };
struct Large { long a, b, c; };
struct Tiny { unsigned char bytes[3]; };
struct Extended { long double value; };
struct Mixed mcc_mix(struct Mixed, int, int, int, int, int, int, struct Mixed);
struct Large mcc_large(struct Large);
struct Extended mcc_extended(struct Extended);
long double mcc_variadic(int, ...);
int gcc_check(void);
int gcc_variadic(int, ...);
"""
    first, second, binary = (root / name for name in ("abi-mcc.o", "abi-gcc.o", "abi"))
    succeeded([compiler, "-c", "-", "-o", first], source=declarations + br"""
struct Mixed mcc_mix(struct Mixed a, int b, int c, int d, int e, int f, int g, struct Mixed z) {
    return (struct Mixed){a.fp + z.fp, a.gp + b + c + d + e + f + g + z.gp};
}
struct Large mcc_large(struct Large x) { return (struct Large){x.b, x.c, x.a}; }
struct Extended mcc_extended(struct Extended x) {
    return (struct Extended){(x.value - 3.L) / 2.L};
}
static int consume(va_list *args) { return va_arg(*args, int); }
long double mcc_variadic(int count, ...) {
    va_list args, saved;
    va_start(args, count);
    va_copy(saved, args);
    struct Mixed mix = va_arg(args, struct Mixed);
    long double extended = va_arg(args, long double);
    struct Tiny tiny = va_arg(args, struct Tiny);
    int first = consume(&args);
    int second = va_arg(args, int);
    struct Mixed again = va_arg(saved, struct Mixed);
    va_end(saved);
    va_end(args);
    return count + mix.fp + mix.gp + extended + tiny.bytes[2] + first + second + again.gp;
}
int main(void) {
    volatile unsigned long maximum = 18446744073709551615UL;
    volatile double zero = 0.0;
    double nan = zero / zero;
    if ((unsigned long)(long double)maximum != maximum || nan == nan || nan <= 0.0 || !nan)
        return 1;
    return gcc_check() || gcc_variadic(7, (struct Mixed){4.0, 3}, 2.L, 1) != 17;
}
""")
    succeeded([gcc, "-x", "c", "-c", "-", "-o", second], source=declarations + br"""
int gcc_check(void) {
    struct Mixed mix = mcc_mix((struct Mixed){1.5, 5}, 1,2,3,4,5,6, (struct Mixed){2.0, 7});
    struct Large large = mcc_large((struct Large){1, 2, 3});
    struct Extended ext = mcc_extended((struct Extended){13.L});
    long double sum = mcc_variadic(5, (struct Mixed){2.0, 4}, 3.L, (struct Tiny){{1, 2, 6}}, 7, 8);
    return mix.fp != 3.5 || mix.gp != 33 || large.a != 2 || large.b != 3 || large.c != 1 ||
           ext.value != 5.L || sum != 39.L;
}
int gcc_variadic(int n, ...) {
    va_list args;
    va_start(args, n);
    struct Mixed mix = va_arg(args, struct Mixed);
    long double extended = va_arg(args, long double);
    int i = va_arg(args, int);
    va_end(args);
    return n + mix.fp + mix.gp + extended + i;
}
""")
    succeeded([compiler, first, second, "-o", binary])
    succeeded([binary])


def atomic_retry_injected(compiler, root, runner=()):
    """Force one failed compare-exchange in each generated atomic update."""
    source = Path(__file__).resolve().parent / "atomic-retry-injected.c"
    assembly = succeeded([compiler, "-std=c11", "-pedantic-errors", "-S", "-o", "-", source])
    assembly, replacements = re.subn(rb"(\b(?:bl|call)\s+)__mcc_atomic_compare\b",
                                      rb"\1mcc_test_compare", assembly)
    assert replacements == 6, replacements
    assembly_file = root / "atomic-retry-injected.s"
    hook = root / "atomic-retry-hook.o"
    binary = root / "atomic-retry-injected"
    assembly_file.write_bytes(assembly)
    succeeded([compiler, "-std=c11", "-pedantic-errors", "-DTEST_RETRY_HOOK=1",
               "-c", source, "-o", hook])
    succeeded([compiler, assembly_file, hook, "-lm", "-o", binary])
    succeeded([*runner, binary])


def smoke(compiler):
    gcc = os.environ.get("MCC_TOOLCHAIN") or "gcc"
    with tempfile.TemporaryDirectory(prefix="mcc-smoke-") as tmp:
        root = Path(tmp)
        atomic_retry_injected(compiler, root)
        binary = root / "program"
        basic_message = ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 "
                         "!\"#%&'()*+,-./:;<=>?[\\]^_{|}~")
        message_literal = basic_message.replace("\\", "\\\\").replace('"', '\\"')
        for prefix in ("", "L", "u8", "u", "U"):
            assertion = f'_Static_assert(0, {prefix}"{message_literal}");'
            for source in (assertion, f"struct S {{ {assertion} int x; }};",
                           f"union U {{ int x; {assertion} }};", f"void f(void) {{ {assertion} }}"):
                for arch in ("aarch64", "x86_64"):
                    diagnostic = command([compiler, f"--target={arch}-linux-gnu", "-std=c11",
                                          "-pedantic-errors", "-fsyntax-only", "-"], source=source.encode())
                    assert diagnostic.returncode and basic_message.encode() in diagnostic.stderr, diagnostic
        header = root / "header.h"
        header.write_text("#define CAT(a, b) a ## b\n#define STR(x) #x\n")
        digraph_header = root / "header<:file.h"
        digraph_header.write_text("#define DIGRAPH_HEADER_VALUE 19\n")
        source = b'#include <header<:file.h>\nint main(void) { return DIGRAPH_HEADER_VALUE != 19; }\n'
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-I", root, "-", "-o", binary], source=source)
        succeeded([binary])
        # Hosted startup supplies modifiable arguments; falling off main must
        # behave like returning zero and run normal termination handlers.
        hosted_startup = br"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(__STDC_HOSTED__ == 1, "hosted implementation");
static void finish(void) { putchar('D'); }
int main(int argc, char **argv) {
    if (argc != 4 || !argv[0] || !argv[1] || !argv[2] || !argv[3] || argv[argc] ||
        strcmp(argv[1], "alpha") || strcmp(argv[2], "two words") || argv[3][0]) return 1;
    if (argv[0][0]) {
        char saved = argv[0][0];
        argv[0][0] = saved == 'X' ? 'Y' : 'X';
        if (argv[0][0] == saved) return 4;
        argv[0][0] = saved;
    }
    argv[3][0] = '\0';
    argv[1][0] = 'A';
    argv[2][3] = '_';
    char *first = argv[1];
    argv[1] = argv[2];
    argv[2] = first;
    if (strcmp(argv[1], "two_words") || strcmp(argv[2], "Alpha") || argv[argc]) return 2;
    if (atexit(finish)) return 3;
}
"""
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary],
                  source=hosted_startup)
        assert succeeded([binary, "alpha", "two words", ""]) == b"D"
        # Header names are single preprocessing tokens, not ordinary punctuators.
        for i, name in enumerate(("ends-colon:", "at@sign.h", "before<.h", "question??=.h")):
            (root / name).write_text(f"#define HEADER_TOKEN_{i} {i + 1}\n")
        header_tokens = (b"%: include /* comment */ <ends-colon:>\n"
                         b"#include <at@sign.h>\n"
                         b"# include <before<.h>\n"
                         b"#include <question?\\\n?=.h>\n"
                         b"#define HEADER_ALIAS <before<.h>\n"
                         b"#include HEADER_ALIAS\n"
                         b"int main(void) { return HEADER_TOKEN_0 + HEADER_TOKEN_1 + "
                         b"HEADER_TOKEN_2 + HEADER_TOKEN_3 != 10; }\n")
        for arch in ("aarch64", "x86_64"):
            succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11", "-pedantic-errors",
                       "-I", root, "-fsyntax-only", "-"], source=header_tokens)
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-I", root, "-", "-o", binary],
                  source=header_tokens)
        succeeded([binary])
        # Other non-whitespace characters are preprocessing tokens too: they
        # can be discarded by a conditional or stringified without becoming C tokens.
        other_tokens = (b"#if 0\n@ ` $\n#endif\n"
                        b"#define DISCARD @\n#define RAW(x) #x\n"
                        b"#define STRING(x) RAW(x)\n"
                        b"int main(void) { const char *s = STRING(DISCARD); "
                        b"return s[0] != 64 || s[1] != 0; }\n")
        for arch in ("aarch64", "x86_64"):
            succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11", "-pedantic-errors",
                       "-fsyntax-only", "-"], source=other_tokens)
        preprocessed = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-"],
                                 source=other_tokens)
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])
        rejected = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                           source=b"int x = @;\n")
        assert rejected.returncode != 0 and b"unexpected token" in rejected.stderr, rejected
        spaced_names = (" leading.h", "trailing.h ", "two  spaces.h", "\ttab\t.h")
        includes = []
        for i, name in enumerate(spaced_names):
            (root / name).write_text(f"#define HEADER_VALUE_{i} {i + 1}\n")
            includes.append(f"#include <{name}>")
        includes.extend(("#define MACRO_HEADER <two  spaces.h>", "#include MACRO_HEADER",
                         "_Static_assert(HEADER_VALUE_0 + HEADER_VALUE_1 + "
                         "HEADER_VALUE_2 + HEADER_VALUE_3 == 10, \"header whitespace\");"))
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-I", root, "-fsyntax-only", "-"],
                  source="\n".join(includes).encode())
        local, first_include, second_include, system_include = (
            root / name for name in ("local", "first", "second", "system"))
        for directory in (local, first_include, second_include, system_include):
            directory.mkdir()
        for directory, value in ((local, 10), (first_include, 20),
                                 (second_include, 30), (system_include, 40)):
            (directory / "choice.h").write_text(f"#define CHOICE {value}\n")
        (second_include / "fallback.h").write_text("#define FALLBACK 30\n")
        (system_include / "fallback.h").write_text("#define FALLBACK 40\n")
        (system_include / "system-only.h").write_text("#define SYSTEM_ONLY 40\n")
        nested = first_include / "nested"
        nested.mkdir()
        (nested / "inner.h").write_text('#line 7 "virtual/elsewhere.h"\n#include "choice.h"\n')
        (nested / "choice.h").write_text("#define NESTED_CHOICE 50\n")
        search_source = local / "search.c"
        search_source.write_text('''\
#include "choice.h"
enum { quoted = CHOICE };
#undef CHOICE
#include <choice.h>
enum { bracketed = CHOICE };
#include <fallback.h>
#define SYSTEM_HEADER <system-only.h>
#include SYSTEM_HEADER
#include <nested/inner.h>
_Static_assert(quoted == 10 && bracketed == 20 && FALLBACK == 30 &&
               SYSTEM_ONLY == 40 && NESTED_CHOICE == 50, "header search");
''')
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-isystem", system_include,
                   "-I", first_include, "-I", second_include, "-fsyntax-only", search_source])
        source = br"""
#include "header.h"
#if defined(OFF) || (!defined(ON) && 42 / 0)
#error unexpected branch
#elif ON != 3
#error wrong value
#endif
STR(two words) CAT(12,34)
"""
        output = succeeded([compiler, "-E", "-I", tmp, "-DON=1", "-UON", "-DON=3", "-"],
                           source=source)
        assert output.split() == [b'"two', b'words"', b'1234'], output
        rescan = br"""
#define STEP(x) STEP(2*(x))
#define ALIAS STEP
#define REPEAT REPEAT[0]
#define CALL(x) x(ARG)
#define ARG 0,1
#define PASS(x) x
#define CAT3(a,b,c) a ## b ## c
#define OPEN ALIAS(~
STEP(STEP(REPEAT))
PASS(PASS(ALIAS)(0)+PASS)(1)
CALL(STEP)
CALL(CALL)
OPEN 5)
CAT3(he,,llo) CAT3(,hello,) CAT3(,,hello)
"""
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=rescan)
        assert b"".join(output.split()) == (b"STEP(2*(STEP(2*(REPEAT[0]))))"
                                           b"STEP(2*(0))+PASS(1)"
                                           b"STEP(2*(0,1))CALL(0,1)STEP(2*(~5))hellohellohello"), output
        source, expressions = macro_rescan_matrix()
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=source)
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        actual_lines, reference_lines = output.splitlines(), reference.splitlines()
        assert len(actual_lines) == len(reference_lines) == len(expressions)
        token = rb"[A-Za-z_][A-Za-z_0-9]*|[0-9]+|[()+]"
        for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
            assert re.findall(token, actual) == re.findall(token, expected), (expr, actual, expected)
        source, expressions = macro_mutual_rescan_matrix()
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=source)
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        actual_lines, reference_lines = output.splitlines(), reference.splitlines()
        assert len(actual_lines) == len(reference_lines) == len(expressions)
        for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
            assert re.findall(token, actual) == re.findall(token, expected), (expr, actual, expected)
        source, expressions = macro_redefined_rescan_matrix()
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=source)
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        actual_lines, reference_lines = output.splitlines(), reference.splitlines()
        assert len(actual_lines) == len(reference_lines) == len(expressions)
        for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
            assert re.findall(token, actual) == re.findall(token, expected), (expr, actual, expected)
        source, expressions = macro_binary_rescan_matrix()
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=source)
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        actual_lines, reference_lines = output.splitlines(), reference.splitlines()
        assert len(actual_lines) == len(reference_lines) == len(expressions)
        binary_tokens = rb"[A-Za-z_][A-Za-z_0-9]*|[0-9]+|\+\+|[()+,]"
        for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
            assert re.findall(binary_tokens, actual) == re.findall(binary_tokens, expected), (expr, actual, expected)
        source, expressions = macro_paste_rescan_matrix()
        output = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"], source=source)
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        actual_lines, reference_lines = output.splitlines(), reference.splitlines()
        assert len(actual_lines) == len(reference_lines) == len(expressions)
        tokens = rb'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9]*'
        for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
            assert re.findall(tokens, actual) == re.findall(tokens, expected), (expr, actual, expected)
        source, expressions = macro_variadic_rescan_matrix()
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=source)
        reference_lines = reference.splitlines()
        tokens = rb'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9]*|[0-9]+|\+\+|[()+,]'
        for arch in ("aarch64", "x86_64"):
            output = succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11",
                                "-pedantic-errors", "-E", "-P", "-"], source=source)
            actual_lines = output.splitlines()
            assert len(actual_lines) == len(reference_lines) == len(expressions)
            for expr, actual, expected in zip(expressions, actual_lines, reference_lines):
                assert re.findall(tokens, actual) == re.findall(tokens, expected), (arch, expr, actual, expected)
        hints = br"""
static inline int hinted_helper(int n) { return n + 2; }
int hinted_caller(int n) { register int value = n; return hinted_helper(value); }
"""
        assembly = succeeded([compiler, "-std=c11", "-pedantic-errors", "-S", "-o", "-", "-"],
                             source=hints)
        assert re.search(rb"\b(?:bl|call)\s+hinted_helper\b", assembly), assembly
        diagnostic = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                             source=b"int f(void) { return missing_name; }\n")
        assert diagnostic.returncode != 0 and b"<stdin>:1:" in diagnostic.stderr
        assert b": error: " in diagnostic.stderr
        diagnostic = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                             source=b"_Noreturn void f(void) { return; }\n")
        assert diagnostic.returncode == 0 and b"<stdin>:1:" in diagnostic.stderr
        assert b": warning: " in diagnostic.stderr
        function_object_cast = b"void f(void); void *p = (void *)f;\n"
        succeeded([compiler, "-std=c11", "-fsyntax-only", "-"], source=function_object_cast)
        diagnostic = command([compiler, "-std=c11", "-pedantic", "-fsyntax-only", "-"],
                             source=function_object_cast)
        assert diagnostic.returncode == 0 and b": warning: " in diagnostic.stderr
        diagnostic = command([compiler, "-std=c11", "-Wpedantic", "-fsyntax-only", "-"],
                             source=function_object_cast)
        assert diagnostic.returncode == 0 and b": warning: " in diagnostic.stderr
        diagnostic = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                             source=function_object_cast)
        assert diagnostic.returncode != 0 and b": error: " in diagnostic.stderr
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                  source=b"typedef void (*F)(void); F p = (F)(void *)0;\n")
        crlf = (b'#define STRING(x) #x\r\n'
                b'#define VALUE (2 + ??/\r\n3)\r\n'
                b'_Static_assert(__LINE__ == 4, "physical line");\r\n'
                b'int main(void) {\r\n'
                b'  const char *a = STRING(alpha\\\r\nbeta);\r\n'
                b'  const char *b = STRING(alpha/**/beta);\r\n'
                b'  return VALUE != 5 || a[5] != \'b\' || b[5] != \' \';\r\n}\r\n')
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=crlf)
        succeeded([binary])
        # C11 prohibits defining or undefining the mandatory predefined macros.
        for name in (b"__STDC__", b"__STDC_HOSTED__", b"__STDC_VERSION__",
                     b"__STDC_UTF_16__", b"__STDC_UTF_32__",
                     b"__FILE__", b"__LINE__", b"__DATE__", b"__TIME__"):
            for directive in (b"#define " + name + b" 1\n", b"#undef " + name + b"\n"):
                result = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                                 source=directive + b"int x;\n")
                assert result.returncode and b"cannot " in result.stderr, result.stderr
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"], source=br"""
#include <stdio.h>
#ifdef __STDC_IEC_559__
#error __STDC_IEC_559__ must not be defined
#endif
#ifdef __STDC_IEC_559_COMPLEX__
#error __STDC_IEC_559_COMPLEX__ must not be defined
#endif
#ifdef __STDC_IEC_60559_BFP__
#error __STDC_IEC_60559_BFP__ must not be defined
#endif
#ifdef __STDC_IEC_60559_COMPLEX__
#error __STDC_IEC_60559_COMPLEX__ must not be defined
#endif
""")
        # Inject clock failures to exercise the required valid date/time fallback.
        clock_mock = root / "clock-mock.so"
        succeeded([gcc, "-x", "c", "-shared", "-fPIC", "-o", clock_mock, "-"], source=br"""
#include <stdlib.h>
#include <string.h>
#include <time.h>
time_t time(time_t *out) {
    time_t value = !strcmp(getenv("MCC_TEST_CLOCK"), "clock") ? (time_t)-1 : (time_t)0;
    if (out) *out = value;
    return value;
}
struct tm *localtime_r(const time_t *input, struct tm *out) {
    (void)input;
    if (!strcmp(getenv("MCC_TEST_CLOCK"), "localtime")) return 0;
    *out = (struct tm){0};
    out->tm_year = !strcmp(getenv("MCC_TEST_CLOCK"), "year") ? 9000 : 100;
    out->tm_mon = 5; out->tm_mday = 15;
    return out;
}
size_t strftime(char *out, size_t size, const char *format, const struct tm *date) {
    (void)format; (void)date;
    if (!strcmp(getenv("MCC_TEST_CLOCK"), "format")) { if (size) out[0] = 'X'; return 0; }
    if (size < 9) return 0;
    memcpy(out, "12:34:56", 9);
    return 8;
}
""")
        preload = (os.environ["LD_PRELOAD"] + " " if os.environ.get("LD_PRELOAD") else "") + str(clock_mock)
        for mode, date, clock in (("normal", b"Jun 15 2000", b"12:34:56"),
                                  ("clock", b"Jan  1 1970", b"00:00:00"),
                                  ("localtime", b"Jan  1 1970", b"00:00:00"),
                                  ("year", b"Jan  1 1970", b"12:34:56"),
                                  ("format", b"Jun 15 2000", b"00:00:00")):
            env = {**os.environ, "LD_PRELOAD": preload, "MCC_TEST_CLOCK": mode}
            if os.environ.get("ASAN_OPTIONS") is not None:
                env["ASAN_OPTIONS"] = os.environ["ASAN_OPTIONS"] + ":verify_asan_link_order=0"
            for target in ("aarch64", "x86_64"):
                output = succeeded([compiler, f"--target={target}-linux-gnu", "-std=c11", "-E", "-P", "-"],
                                   source=b"__DATE__ __TIME__ __DATE__ __TIME__\n", env=env)
                assert re.findall(rb'"[^"]*"', output) == [b'"' + date + b'"', b'"' + clock + b'"'] * 2, output
        # Signed left shifts that cannot be represented are not constant expressions.
        for expression in (b"(1 << 31) < 0", b"(-1 << 1) < 0"):
            source = b'_Static_assert(' + expression + b', "overflow");\n'
            result = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"], source=source)
            assert result.returncode and b"integer constant expression" in result.stderr, result.stderr
        ignored_pragma = br'_Pragma("GCC error \"must be ignored\"")' + b"\nint ok;\n"
        result = succeeded([compiler, "-std=c11", "-E", "-"], source=ignored_pragma)
        assert b"int ok" in result, result
        # C11 removes any encoding prefix, not only L, during destringization.
        # The reference compiler rejects some standard-prefixed operands here.
        pragma_prefixes = br'''
#define WIDE L"STDC FP_CONTRACT OFF"
_Pragma("STDC FP_CONTRACT OFF")
_Pragma(WIDE)
_Pragma(u8"STDC FP_CONTRACT OFF")
_Pragma(u"STDC FP_CONTRACT OFF")
_Pragma(U"STDC FP_CONTRACT OFF")
_Pragma("mcc_marker \"a\\\\b\"")
int main(void) { return 0; }
'''
        for arch in ("aarch64", "x86_64"):
            flag = f"--target={arch}-linux-gnu"
            preprocessed = succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                                     source=pragma_prefixes)
            assert preprocessed.count(b"#pragma STDC FP_CONTRACT OFF\n") == 5, preprocessed
            assert br'#pragma mcc_marker "a\\b"' in preprocessed, preprocessed
            assert b"_Pragma" not in preprocessed, preprocessed
            succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                      source=preprocessed)
        # Phase 2 can create a trigraph spelling in a string after phase 1.
        # _Pragma retokenizes only through phase 3; it must not translate it again.
        trigraph_keys = b"=/'()!<>-"
        pragma_trigraphs = b"".join(
            br'_Pragma("mcc_marker \"?' + b"\\\n?" + bytes([key]) + br'\"")' + b"\n"
            for key in trigraph_keys
        )
        for arch in ("aarch64", "x86_64"):
            output = succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11",
                                "-pedantic-errors", "-E", "-P", "-"], source=pragma_trigraphs)
            replay = succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11",
                                "-pedantic-errors", "-E", "-P", "-"], source=output)
            assert output.replace(b"\\\n", b"") == replay.replace(b"\\\n", b""), replay
            output = output.replace(b"\\\n", b"")
            for key in trigraph_keys:
                assert b'#pragma mcc_marker "??' + bytes([key]) + b'"\n' in output, output
        reference = succeeded([gcc, "-x", "c", "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                              source=pragma_trigraphs)
        for key in trigraph_keys:
            assert b'#pragma mcc_marker "??' + bytes([key]) + b'"\n' in reference, reference
        trigraph_literals = b",\n".join(
            b'"?' + b"\\\n?" + bytes([key]) + b'"' for key in trigraph_keys
        )
        trigraph_program = (b"static const char *const values[] = {\n" + trigraph_literals +
                            b"\n};\nint main(void) { const char *keys = \"=/'()!<>-\"; "
                            b"for (int i = 0; i < 9; ++i) "
                            b"if (values[i][0] != '?' || values[i][1] != '?' || "
                            b"values[i][2] != keys[i] || values[i][3] != 0) return 1; return 0; }\n")
        for arch in ("aarch64", "x86_64"):
            flag = f"--target={arch}-linux-gnu"
            preprocessed = succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                                     source=trigraph_program)
            assert preprocessed.count(b"?\\\n?") >= 9, preprocessed
            succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                      source=preprocessed)
        preprocessed = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-P", "-"],
                                 source=trigraph_program)
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])
        # Protect trigraph spellings in both generated #line file names and __FILE__.
        line_trigraphs = b"".join(
            f'#line {200 + index} "f?'.encode() + b"\\\n?" + bytes([key]) +
            f'.c"\n#pragma STDC FP_CONTRACT OFF\nstatic const char name{index}[] = __FILE__;\n'
            f'_Static_assert(__LINE__ == {202 + index}, "logical line");\n'.encode()
            for index, key in enumerate(trigraph_keys)
        )
        line_trigraphs += b"int main(void) {\n" + b"".join(
            (f"if (name{index}[0] != 'f' || name{index}[1] != '?' || name{index}[2] != '?' || "
             f"name{index}[3] != {key} || name{index}[4] != '.' || name{index}[5] != 'c' || "
             f"name{index}[6] != 0) return 1;\n").encode()
            for index, key in enumerate(trigraph_keys)
        ) + b"return 0; }\n"
        for arch in ("aarch64", "x86_64"):
            flag = f"--target={arch}-linux-gnu"
            preprocessed = succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-E", "-"],
                                     source=line_trigraphs)
            assert preprocessed.count(b"?\\\n?") >= 18, preprocessed
            succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                      source=preprocessed)
        preprocessed = succeeded([compiler, "-std=c11", "-pedantic-errors", "-E", "-"],
                                 source=line_trigraphs)
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])
        standard_header = root / "standard-line.h"
        standard_header.write_text("static int from_header = 41;\n")
        preprocessed = succeeded([compiler, "-std=c11", "-E", "-isystem", root, "-"],
                                source=b'#include <standard-line.h>\nint main(void) { return from_header != 41; }\n')
        assert b"#line " in preprocessed
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])
        assert b"#line " not in succeeded([compiler, "-std=c11", "-E", "-P", "-isystem", root, "-"],
                                         source=b'#include <standard-line.h>\n')

        line_escapes = (br'#line 41 "a\\b\"c\t.c"' + b'\n#pragma STDC FP_CONTRACT OFF\n' +
                        br'int main(void) { const char *a = __FILE__, *b = "a\\b\"c\t.c"; '
                        br'while (*a && *a == *b) a++, b++; return *a != *b; }' + b'\n')
        preprocessed = succeeded([compiler, "-std=c11", "-E", "-"], source=line_escapes)
        assert b'#line ' in preprocessed and b'\\011' in preprocessed
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])

        once_header = root / "once.h"
        once_header.write_text("#pragma once\nint repeated;\n")
        repeated = succeeded([compiler, "-std=c11", "-E", "-I", tmp, "-"],
                             source=b'#include "once.h"\n#include "once.h"\n')
        assert repeated.count(b"repeated") == 2, repeated
        rejected = command([compiler, "-std=c11", "-E", "-"], source=b'#import "once.h"\n')
        assert rejected.returncode and b"unsupported preprocessing directive #import" in rejected.stderr

        first_source = root / "first.c"
        second_source = root / "second.c"
        first_source.write_text("int first;\n")
        second_source.write_text("int second;\n")
        combined = root / "combined.i"
        succeeded([compiler, "-E", first_source, second_source, "-o", combined])
        assert combined.read_text().split() == ["int", "first", ";", "int", "second", ";"]

        duplicate = root / "nested" / first_source.name
        duplicate.parent.mkdir()
        duplicate.write_text("int duplicate;\n")
        for mode, suffix in (("-c", ".o"), ("-S", ".s")):
            result = subprocess.run([compiler, mode, first_source, duplicate], cwd=root,
                                    capture_output=True, timeout=15)
            assert result.returncode == 1 and b"multiple inputs map" in result.stderr
            assert first_source.with_suffix(suffix).exists()

        source = br"""
#include <stdio.h>
typedef int Index;
static int data[] = {1, 2, 3, 4};
int accumulate(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) {
    return a+b+c+d+e+f+g+h+i+j;
}
int main(void) {
    int sum = 0;
    for (Index i = 0; i < 4; i++)
        sum += *(data + i);
    if (accumulate(1,2,3,4,5,6,7,8,9,10) != 55 || sum != 10)
        return 1;
    double x = 1.5;
    if (x + 0.5 != 2.0)
        return 2;
    puts("mcc");
    return 0;
}
"""
        hosted = subprocess.run([compiler, "-", "-o", binary], input=source, capture_output=True,
                                timeout=15, env={**os.environ, "MCC_TOOLCHAIN": str(root / "missing-gcc")})
        assert hosted.returncode == 0, hosted.stderr
        assert succeeded([binary]) == b"mcc\n"
        target = succeeded([gcc, "-dumpmachine"]).split(b"-")[0]
        machine, loader = {
            b"aarch64": (b"AArch64", b"ld-linux-aarch64.so.1"),
            b"x86_64": (b"X86-64", b"ld-linux-x86-64.so.2"),
        }[target]
        elf = succeeded(["readelf", "-h", "-l", binary])
        assert machine in elf and loader in elf

        startup = {
            b"aarch64": b".text\n.global _start\n_start:\n bl freestanding_entry\n mov x8, #93\n svc #0\n",
            b"x86_64": b".text\n.global _start\n_start:\n call freestanding_entry\n movl %eax, %edi\n movl $60, %eax\n syscall\n",
        }[target]
        compiler_root = Path(compiler).resolve().parent
        startup_object = root / "freestanding-start.o"
        program_object = root / "freestanding-main.o"
        freestanding_source = Path(__file__).resolve().parent.parent / "c-testsuite-extended/freestanding-runtime.c"
        runtime = compiler_root / "rt" / target.decode() / "libmccrt.a"
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-ffreestanding",
                   "-Dmain=freestanding_entry", "-c",
                   freestanding_source, "-o", program_object])
        symbols = succeeded(["nm", "--defined-only", program_object])
        assert b" freestanding_entry\n" in symbols and b" main\n" not in symbols
        succeeded([compiler_root / "mas", "-o", startup_object, "-"], source=startup)
        succeeded(["ld", "-static", "-e", "_start", "-o", binary, startup_object, program_object, runtime])
        succeeded([binary])
        assert b".dynamic" not in succeeded(["readelf", "-S", binary])
        assert b"INTERP" not in succeeded(["readelf", "-l", binary])
        assert not succeeded(["nm", "-u", binary]).strip()

        signal_source = Path(__file__).resolve().parent.parent / "c-testsuite-extended/asynchronous-signal.c"
        for cc in (compiler, gcc):
            succeeded([cc, "-std=c11", "-pedantic-errors", signal_source, "-o", binary])
            asynchronous_signal_check([binary])

        termination_source = Path(__file__).resolve().parent.parent / "c-testsuite-extended/hosted-termination.c"
        for cc in (compiler, gcc):
            succeeded([cc, "-std=c11", "-pedantic-errors", termination_source, "-o", binary])
            for arguments, status in (([], 17), (["quick"], 23)):
                result = command([binary, *arguments])
                assert result.returncode == status, result.stderr

        for arch, instruction in (("aarch64", b"movz"), ("x86_64", b"movabsq")):
            flag = f"--target={arch}-linux-gnu"
            source = f"#ifndef __{arch}__\n#error incorrect target\n#endif\nint f(void) {{ return 42; }}".encode()
            assert instruction in succeeded([compiler, flag, "-S", "-o", "-", "-"], source=source)
            # A discarded volatile aggregate or complex expression still reads
            # the object, while sizeof does not evaluate its operand.
            volatile_source = b"""
struct S { int x, y; };
union U { int x; long y; };
struct Bits { volatile unsigned x:3; volatile unsigned y:5; };
void complex_read(volatile double _Complex *p) { (void)*p; }
void struct_read(volatile struct S *p) { (void)*p; }
void union_read(volatile union U *p) { (void)*p; }
void unevaluated(volatile double _Complex *p) { (void)sizeof *p; }
void ordered(volatile int *p) { *p = 1; (void)*p; *p = 2; }
int scalar_assign(volatile int *p) { return *p = 3; }
unsigned field_assign(volatile struct Bits *p) { return p->x = 7; }
"""
            assembly = succeeded([compiler, flag, "-std=c11", "-pedantic-errors", "-S", "-o", "-", "-"],
                                 source=volatile_source)
            complex_body = assembly.split(b"complex_read:", 1)[1].split(b".size complex_read", 1)[0]
            struct_body = assembly.split(b"struct_read:", 1)[1].split(b".size struct_read", 1)[0]
            union_body = assembly.split(b"union_read:", 1)[1].split(b".size union_read", 1)[0]
            sizeof_body = assembly.split(b"unevaluated:", 1)[1].split(b".size unevaluated", 1)[0]
            ordered_body = assembly.split(b"ordered:", 1)[1].split(b".size ordered", 1)[0]
            scalar_body = assembly.split(b"scalar_assign:", 1)[1].split(b".size scalar_assign", 1)[0]
            field_body = assembly.split(b"field_assign:", 1)[1].split(b".size field_assign", 1)[0]
            load = (rb"ldr x\d+, \[x\d+\]" if arch == "aarch64"
                    else rb"movq \([^)]*\), %rax")
            copy = b"ldrb w11, [x10]" if arch == "aarch64" else b"rep movsb"
            assert len(re.findall(load, complex_body)) >= 3 and copy in struct_body and copy in union_body, assembly
            assert not re.search(load, sizeof_body) and copy not in sizeof_body, assembly
            scalar_load = (rb"ldrsw x\d+, \[x\d+\]" if arch == "aarch64"
                           else rb"movslq \([^)]*\), %rax")
            scalar_store = (rb"str w\d+, \[x\d+\]" if arch == "aarch64"
                            else rb"movl %eax, \([^)]*\)")
            field_load = (rb"ldr w\d+, \[x\d+\]" if arch == "aarch64"
                          else rb"movl \([^)]*\), %eax")
            ordered_stores = list(re.finditer(scalar_store, ordered_body))
            ordered_loads = list(re.finditer(scalar_load, ordered_body))
            assert len(ordered_stores) == 2 and len(ordered_loads) == 1, assembly
            assert ordered_stores[0].start() < ordered_loads[0].start() < ordered_stores[1].start(), assembly
            assert len(re.findall(scalar_store, scalar_body)) == 1 and not re.search(scalar_load, scalar_body), assembly
            field_loads = list(re.finditer(field_load, field_body))
            field_stores = list(re.finditer(scalar_store, field_body))
            assert len(field_loads) == 2 and len(field_stores) == 1, assembly
            assert field_loads[0].start() < field_stores[0].start() < field_loads[1].start(), assembly

        first = root / "mcc.o"
        second = root / "gcc.o"
        # Universal character names must denote the same external ELF symbols.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", first], source=br"""
extern int \u03B2;
extern int \u03B3(int);
int main(void) { return \u03B2 != 5 || \u03B3(2) != 7; }
""")
        succeeded([gcc, "-std=c11", "-pedantic-errors", "-x", "c", "-c", "-", "-o", second], source=br"""
int \u03B2 = 5;
int \u03B3(int x) { return \u03B2 + x; }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])
        # Old-style definitions and unprototyped calls must follow the system ABI.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", first], source=br"""
double mcc_old(a, b) float a; unsigned char b; { return a + b; }
double gcc_old();
int main(void) { return gcc_old(1.25f, 250) != 251.25; }
""")
        succeeded([gcc, "-std=c11", "-pedantic-errors", "-x", "c", "-c", "-", "-o", second], source=br"""
double mcc_old();
double gcc_old(a, b) float a; unsigned char b;
{ return mcc_old(a, b); }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])
        # FLT_ROUNDS observes the target's current floating-point rounding mode.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <fenv.h>
#include <float.h>
#pragma STDC FENV_ACCESS ON
int main(void) {
    int old = fegetround();
#ifdef FE_TONEAREST
    if (fesetround(FE_TONEAREST) || FLT_ROUNDS != 1) return 1;
#endif
#ifdef FE_TOWARDZERO
    if (fesetround(FE_TOWARDZERO) || FLT_ROUNDS != 0) return 2;
#endif
#ifdef FE_UPWARD
    if (fesetround(FE_UPWARD) || FLT_ROUNDS != 2) return 3;
#endif
#ifdef FE_DOWNWARD
    if (fesetround(FE_DOWNWARD) || FLT_ROUNDS != 3) return 4;
#endif
    return fesetround(old) != 0;
}
""")
        succeeded([binary])
        # C11 long-double conversions from external objects use target ABI helpers.
        succeeded([gcc, "-std=c11", "-O0", "-x", "c", "-c", "-", "-o", second], source=br"""
volatile long double input = 1234.0L;
unsigned int convert(void) { return (unsigned int)input; }
int main(void) { return convert() != 1234; }
""")
        succeeded([compiler, second, "-static", "-o", binary])
        succeeded([binary])
        # External C11 complex arithmetic may call compiler runtime helpers.
        succeeded([gcc, "-std=c11", "-O0", "-x", "c", "-c", "-", "-o", second], source=br"""
float _Complex mulf(float _Complex a, float _Complex b) { return a * b; }
double _Complex muld(double _Complex a, double _Complex b) { return a * b; }
long double _Complex mull(long double _Complex a, long double _Complex b) { return a * b; }
long double _Complex divl(long double _Complex a, long double _Complex b) { return a / b; }
""")
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", first], source=br"""
#include <complex.h>
float _Complex mulf(float _Complex, float _Complex);
double _Complex muld(double _Complex, double _Complex);
long double _Complex mull(long double _Complex, long double _Complex);
long double _Complex divl(long double _Complex, long double _Complex);
int main(void) {
    float _Complex f = mulf(CMPLXF(1, 2), CMPLXF(3, -4));
    double _Complex d = muld(CMPLX(1, 2), CMPLX(3, -4));
    long double _Complex l = mull(CMPLXL(1, 2), CMPLXL(3, -4));
    long double _Complex q = divl(l, CMPLXL(3, -4));
    return crealf(f) != 11 || cimagf(f) != 2 || creal(d) != 11 || cimag(d) != 2 ||
           creall(l) != 11 || cimagl(l) != 2 || creall(q) != 1 || cimagl(q) != 2;
}
""")
        succeeded([compiler, first, second, "-static", "-lm", "-o", binary])
        succeeded([binary])
        succeeded([compiler, "-c", "-", "-o", first], source=br"""
extern long from_gcc(long,long,long,long,long,long,long,long,long);
long from_mcc(long a, long b, long c, long d, long e, long f, long g, long h, long i) {
    return a + i;
}
int main(void) { return from_gcc(8,2,3,4,5,6,7,8,5) != 26; }
""")
        succeeded([gcc, "-x", "c", "-c", "-", "-o", second], source=br"""
extern long from_mcc(long,long,long,long,long,long,long,long,long);
long from_gcc(long a, long b, long c, long d, long e, long f, long g, long h, long i) {
    return 2 * from_mcc(a,b,c,d,e,f,g,h,i);
}
""")
        succeeded([compiler, first, second, "-static", "-o", binary])
        succeeded([binary])
        union_types = br"""
union Small { long n; double d; };
union Big { long a[3]; double d; };
union Small mcc_small(union Small);
union Big mcc_big(union Big);
union Small gcc_small(union Small);
union Big gcc_big(union Big);
int gcc_union_check(void);
"""
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", first],
                  source=union_types + br"""
union Small mcc_small(union Small x) { x.n += 4; return x; }
union Big mcc_big(union Big x) { x.a[0] += x.a[1]; return x; }
int main(void) {
    union Small a = {.n = 9};
    union Big b = {.a = {1, 2, 3}};
    a = gcc_small(a); b = gcc_big(b);
    return gcc_union_check() || a.n != 12 || b.a[0] != 1 || b.a[1] != 5 || b.a[2] != 3;
}
""")
        succeeded([gcc, "-std=c11", "-pedantic-errors", "-x", "c", "-c", "-", "-o", second],
                  source=union_types + br"""
union Small gcc_small(union Small x) { x.n += 3; return x; }
union Big gcc_big(union Big x) { x.a[1] += x.a[2]; return x; }
int gcc_union_check(void) {
    union Small a = {.n = 6};
    union Big b = {.a = {2, 3, 4}};
    a = mcc_small(a); b = mcc_big(b);
    return a.n != 10 || b.a[0] != 5 || b.a[1] != 3 || b.a[2] != 4;
}
""")
        succeeded([compiler, first, second, "-static", "-o", binary])
        succeeded([binary])
        if target == b"x86_64":
            x86_abi(compiler, gcc, root)

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct Inner { int x, y; };
struct Outer { struct Inner a; int z; };
struct Parent { struct Outer row[2]; int last; };
static struct Outer resumed = { .a.x = 11, 12, 13 };
static struct Parent deep = { .row[0].a.y = 21, 22, {{23, 24}, 25}, 26 };
static struct Inner *literal = &(struct Inner){31, 32};
int main(void) {
    struct Outer local = { .a.x = 44, 45, 46 };
    return resumed.a.x != 11 || resumed.a.y != 12 || resumed.z != 13 ||
           deep.row[0].a.x != 0 || deep.row[0].a.y != 21 || deep.row[0].z != 22 ||
           deep.row[1].a.x != 23 || deep.row[1].a.y != 24 || deep.row[1].z != 25 ||
           deep.last != 26 || local.a.x != 44 || local.a.y != 45 || local.z != 46 ||
           literal->x != 31 || literal->y != 32;
}
""")
        succeeded([binary])

        # The linker must still honor init/fini arrays in objects produced elsewhere.
        succeeded([gcc, "-x", "c", "-c", "-", "-o", first], source=br"""
#include <stdio.h>
__attribute__((constructor)) static void start(void) { putchar('A'); }
__attribute__((destructor)) static void finish(void) { putchar('C'); }
""")
        succeeded([compiler, "-std=c11", "-c", "-", "-o", second], source=br"""
#include <stdio.h>
int main(void) { putchar('B'); return 0; }
""")
        succeeded([compiler, first, second, "-o", binary])
        assert succeeded([binary]) == b"ABC"

        # Preserve linker support for custom sections in external objects.
        succeeded([gcc, "-x", "c", "-c", "-", "-o", first], source=br"""
__attribute__((section("registry"))) const unsigned long item = 27;
""")
        succeeded([compiler, "-std=c11", "-c", "-", "-o", second], source=br"""
extern const unsigned long __start_registry[], __stop_registry[];
int main(void) { return __stop_registry - __start_registry != 1 || __start_registry[0] != 27; }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])

        # External ELF indirect functions remain linkable and callable.
        succeeded([gcc, "-x", "c", "-c", "-", "-o", first], source=br"""
static int implementation(void) { return 42; }
static int (*resolver(void))(void) { return implementation; }
int selected(void) __attribute__((ifunc("resolver")));
""")
        succeeded([compiler, "-std=c11", "-c", "-", "-o", second], source=br"""
int selected(void);
int main(void) { return selected() != 42; }
""")
        for mode in ([], ["-static"]):
            succeeded([compiler, *mode, first, second, "-o", binary])
            succeeded([binary])

        # Weak definitions in external objects must still yield to C definitions.
        succeeded([gcc, "-x", "c", "-c", "-", "-o", first], source=br"""
__attribute__((weak)) int hook(void) { return 1; }
""")
        succeeded([compiler, "-std=c11", "-c", "-", "-o", second], source=br"""
int hook(void) { return 2; }
int main(void) { return hook() != 2; }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])

        # Large C11 atomics in independently loaded DSOs share the executable lock.
        plugin = root / "atomic-plugin.so"
        plugin_copy = root / "atomic-plugin-copy.so"
        succeeded([compiler, "-std=c11", "-shared", "-", "-o", plugin], source=br"""
#include <stdatomic.h>
struct value { unsigned long a, b, c; };
void work(_Atomic(struct value) *v) {
    for (int i = 0; i < 5000; ++i) {
        struct value old = atomic_load(v), next;
        do { next = (struct value){old.a + 1, old.b + 1, old.c + 1}; }
        while (!atomic_compare_exchange_weak(v, &old, next));
    }
}
""")
        plugin_copy.write_bytes(plugin.read_bytes())
        symbols = succeeded(["readelf", "--dyn-syms", "-W", plugin])
        assert b"WEAK" in symbols and b"__mcc_atomic_object_lock" in symbols
        atomic_host = br"""
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
struct value { unsigned long a, b, c; };
typedef void (*worker)(_Atomic(struct value) *);
static _Atomic(struct value) shared;
static worker functions[2];
static void *run(void *arg) { functions[*(unsigned *)arg](&shared); return 0; }
int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) return 1;
    for (int i = 1; i < argc; ++i) {
        void *h = dlopen(argv[i], RTLD_NOW | RTLD_LOCAL);
        if (!h) return 2;
        void *address = dlsym(h, "work");
        if (!address) return 3;
        memcpy(&functions[i - 1], &address, sizeof functions[i - 1]);
        if (!functions[i - 1]) return 3;
    }
    if (argc == 2) functions[1] = functions[0];
    pthread_t threads[4]; unsigned indexes[4] = {0, 1, 0, 1};
    for (int i = 0; i < 4; ++i) if (pthread_create(&threads[i], 0, run, &indexes[i])) return 4;
    for (int i = 0; i < 4; ++i) if (pthread_join(threads[i], 0)) return 5;
    struct value result; memcpy(&result, (const void *)&shared, sizeof result);
    return result.a != 20000 || result.b != result.a || result.c != result.a;
}
"""
        succeeded([compiler, "-std=c11", "-pthread", "-", "-o", binary], source=atomic_host)
        succeeded([binary, plugin, plugin_copy])
        succeeded([gcc, "-x", "c", "-std=c11", "-pthread", "-", "-o", binary], source=atomic_host)
        succeeded([binary, plugin])

        # Preserve hidden symbols supplied by external ELF objects.
        succeeded([gcc, "-x", "c", "-fPIC", "-c", "-", "-o", first], source=br"""
__attribute__((visibility("hidden"))) int private_data = 41;
int read_private(void) { return private_data + 1; }
""")
        library = root / "visibility.so"
        succeeded([compiler, "-shared", first, "-o", library])
        dynamic = succeeded(["readelf", "--dyn-syms", "-W", library])
        assert b"read_private" in dynamic and b"private_data" not in dynamic
        succeeded([compiler, "-std=c11", "-", library, "-o", binary], source=br"""
int read_private(void);
int main(void) { return read_private() != 42; }
""")
        succeeded([binary])

        # Ordinary bit-fields and alignment must retain the platform ABI.
        succeeded([gcc, "-x", "c", "-std=c11", "-c", "-", "-o", first], source=br"""
struct bits { signed a:3; unsigned b:7; unsigned :0; unsigned c:5; char d; };
int inspect(struct bits *p) { return p->a == -2 && p->b == 73 && p->c == 19 && p->d == 7; }
""")
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", second], source=br"""
#include <stddef.h>
struct bits { signed a:3; unsigned b:7; unsigned :0; unsigned c:5; char d; };
struct aligned { _Alignas(16) int x; char y; };
_Static_assert(_Alignof(struct aligned) == 16 && offsetof(struct aligned, y) == 4, "alignment");
int inspect(struct bits *);
int main(void) { struct bits value = {-2, 73, 19, 7}; value.b = 73; return !inspect(&value); }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])

        # Check bit-field layout and by-value calling convention in both directions.
        bitfield_types = br"""
struct SmallBits { unsigned a:3; signed b:5; unsigned :0; unsigned c:9; char d; };
struct LargeBits { unsigned a:4; signed b:7; unsigned :0; unsigned c:12; long tail[3]; };
"""
        bitfield_provider = bitfield_types + br"""
struct SmallBits small_bits(struct SmallBits x) { x.a += 2; x.b -= 1; x.c += 3; return x; }
struct LargeBits large_bits(struct LargeBits x) { x.a += 1; x.b += 2; x.c -= 2; x.tail[1] += 5; return x; }
"""
        bitfield_caller = bitfield_types + br"""
struct SmallBits small_bits(struct SmallBits);
struct LargeBits large_bits(struct LargeBits);
int main(void) {
    struct SmallBits a = {3, -4, 200, 9};
    struct LargeBits b = {7, -3, 1000, {10, 20, 30}};
    struct SmallBits x = small_bits(a);
    struct LargeBits y = large_bits(b);
    return x.a != 5 || x.b != -5 || x.c != 203 || x.d != 9 ||
           y.a != 8 || y.b != -1 || y.c != 998 ||
           y.tail[0] != 10 || y.tail[1] != 25 || y.tail[2] != 30 ||
           a.a != 3 || b.tail[1] != 20;
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=bitfield_provider)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=bitfield_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        # Exercise va_copy after register exhaustion and aligned stack arguments.
        vararg_types = br"""
struct Triple { double a, b, c; };
struct MixedArg { double d; long n; };
"""
        vararg_provider = b"#include <stdarg.h>\n" + vararg_types + br"""
int vararg_stress(int marker, ...) {
    va_list ap, copy;
    va_start(ap, marker);
    for (int i = 1; i <= 7; ++i) if (va_arg(ap, int) != i) return 1;
    for (int i = 1; i <= 7; ++i) if (va_arg(ap, double) != i + 0.5) return 2;
    va_copy(copy, ap);
    struct Triple t = va_arg(ap, struct Triple);
    double d = va_arg(ap, double);
    long double ld = va_arg(ap, long double);
    struct MixedArg m = va_arg(ap, struct MixedArg);
    int end = va_arg(ap, int);
    struct Triple t2 = va_arg(copy, struct Triple);
    double d2 = va_arg(copy, double);
    va_end(copy); va_end(ap);
    return marker != 99 || t.a != 1.0 || t.b != 2.0 || t.c != 3.0 ||
           d != 4.5 || ld != 7.25L || m.d != 8.5 || m.n != 19 || end != 23 ||
           t2.a != t.a || t2.b != t.b || t2.c != t.c || d2 != d;
}
"""
        vararg_caller = vararg_types + br"""
int vararg_stress(int, ...);
int main(void) {
    return vararg_stress(99, 1, 2, 3, 4, 5, 6, 7,
                         1.5, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5,
                         (struct Triple){1, 2, 3}, 4.5, 7.25L,
                         (struct MixedArg){8.5, 19}, 23);
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=vararg_provider)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=vararg_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        aligned_provider = br"""
_Alignas(64) int aligned_external = 17;
_Alignas(64) _Thread_local int aligned_thread = 23;
"""
        aligned_caller = br"""
#include <stdint.h>
extern int aligned_external;
_Alignas(64) extern int aligned_external;
extern _Thread_local int aligned_thread;
_Alignas(64) extern _Thread_local int aligned_thread;
int main(void) {
    return (uintptr_t)&aligned_external % 64 || (uintptr_t)&aligned_thread % 64 ||
           aligned_external != 17 || aligned_thread != 23;
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=aligned_provider)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=aligned_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        # An over-aligned aggregate's type must agree across translation units,
        # including the ABI used for both argument passing and return values.
        for alignment in (32, 64):
            shape = f"struct Aligned {{ _Alignas({alignment}) int x; long long y; }};\n"
            provider = ("#include <stdarg.h>\n" + shape + "struct Aligned produce(int n) { "
                        "struct Aligned value = {n, 123456789}; return value; }\n"
                        "long long consume(struct Aligned value) { return value.x + value.y; }\n"
                        "int consume_variadic(int marker, ...) { va_list ap, copy; int bad = 0; "
                        "va_start(ap, marker); for (int i = 1; i <= 8; i++) "
                        "bad |= va_arg(ap, int) != i; va_copy(copy, ap); "
                        "struct Aligned a = va_arg(ap, struct Aligned); "
                        "int tail = va_arg(ap, int); "
                        "struct Aligned b = va_arg(copy, struct Aligned); "
                        "int tail_copy = va_arg(copy, int); va_end(copy); va_end(ap); "
                        "return bad || marker != 99 || a.x != 11 || a.y != 123456789 || "
                        "b.x != a.x || b.y != a.y || tail != 27 || tail_copy != 27; }\n").encode()
            caller = ("#include <stdint.h>\n" + shape +
                      "struct Aligned produce(int); long long consume(struct Aligned); "
                      "int consume_variadic(int, ...);\n"
                      "int main(void) { struct Aligned value = produce(11); "
                      f"return (uintptr_t)&value % {alignment} || "
                      "value.x != 11 || value.y != 123456789 || consume(value) != 123456800 || "
                      "consume_variadic(99, 1, 2, 3, 4, 5, 6, 7, 8, value, 27); }\n").encode()
            for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
                definition_flags = ["-x", "c"] if definition_cc == gcc else []
                caller_flags = ["-x", "c"] if caller_cc == gcc else []
                succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                           "-c", "-", "-o", first], source=provider)
                succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                           "-c", "-", "-o", second], source=caller)
                succeeded([compiler, first, second, "-o", binary])
                succeeded([binary])

        # A type name inside an alignment specifier can declare a tag or enumerator.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"], source=br"""
_Alignas(struct AlignTag { int value; }) int;
_Alignas(8) _Alignas(sizeof(enum AlignEnum { ALIGN_ENUM_VALUE = 8 })) int;
_Alignas(struct NewAlignTag *) int;
struct NewAlignTag *pointer;
_Atomic(struct NewAtomicTag *) ;
struct NewAtomicTag *atomic_pointer_target;
_Atomic(enum NewAtomicEnum { ATOMIC_ENUM_VALUE = 9 });
int atomic_enum_value = ATOMIC_ENUM_VALUE;
struct AlignTag object;
int value = ALIGN_ENUM_VALUE;
""")

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#include <stddef.h>
typedef int (*callback)(int);
static int twice(int x) { return 2 * x; }
static int sum(int a[static restrict 3], callback fn) { return fn(a[0] + a[1] + a[2]); }
struct aligned_value { _Alignas(16) int x; char y; };
int main(void) {
    int a[3] = {1, 2, 3};
    return sum(a, twice) != 12 || _Alignof(struct aligned_value) != 16 ||
           offsetof(struct aligned_value, y) != 4;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct fields { unsigned int u : 3; signed int s : 3; };
int main(void) {
    struct fields v = {0, 0};
    if ((v.u = 9) != 1 || (v.u += 7) != 0 || ++v.u != 1 || v.u++ != 1 || v.u != 2)
        return 1;
    if ((v.s = 7) != -1 || (v.s += 2) != 1)
        return 2;
    return 0;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
static int count;
static int yes(void) { return 11; }
static int no(void) { return 22; }
int main(void) {
    int (*selected)(void) = count ? no : yes;
    if ((count++, 1) ? selected() != 11 : 1) return 1;
    if (((count++, 0) ? no : yes)() != 11 || count != 2) return 2;
    return 0;
}
""")
        succeeded([binary])

        # A typedef followed by ':' is an unnamed bit-field, not a label.
        succeeded([gcc, "-std=c11", "-x", "c", "-c", "-", "-o", first], source=br"""
typedef unsigned word;
struct bits { word :3, a:4; word :0; word b:5; };
int inspect_typedef_bits(struct bits *p) { return p->a == 9 && p->b == 17; }
""")
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-c", "-", "-o", second], source=br"""
typedef unsigned word;
struct bits { word :3, a:4; word :0; word b:5; };
int inspect_typedef_bits(struct bits *);
int main(void) { struct bits value = {9, 17}; return !inspect_typedef_bits(&value); }
""")
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])

        # Standard variadic macros work in system headers as in user headers.
        system_header = root / "system_layout.h"
        system_header.write_text("""
#define SYSTEM_UNNAMED(first, ...) {first, __VA_ARGS__}
#define SYSTEM_PASS(x) (x)
""")
        abi_source = br"""
#include <stddef.h>
#include <system_layout.h>
static int three[] = SYSTEM_UNNAMED(7,);
static int four[] = SYSTEM_UNNAMED(7, 8);
int main(void) {
    return sizeof three / sizeof *three != 1 || four[1] != 8;
}
"""
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-isystem", root, "-", "-o", binary], source=abi_source)
        succeeded([binary])
        invalid_system_argument = br"""
#include <system_layout.h>
int invalid(void) { return SYSTEM_PASS(sizeof(void)); }
"""
        assert command([compiler, "-std=c11", "-pedantic-errors", "-isystem", root,
                        "-fsyntax-only", "-"], source=invalid_system_argument).returncode != 0
        succeeded([compiler, "--target=x86_64-linux-gnu", "-std=c11", "-pedantic-errors", "-isystem", root,
                   "-fsyntax-only", "-"], source=abi_source)
        x87_constants = root / "x87-hex-constants.s"
        succeeded([compiler, "--target=x86_64-linux-gnu", "-std=c11", "-pedantic-errors",
                   "-S", "-o", x87_constants, "-"], source=br"""
long double above = 0x1.000000000000000100000000000001p0L;
long double tie = 0x1.0000000000000001p0L;
long double tiny = 0x1.000000000000000000000000000001p-16446L;
""")
        x87_assembly = x87_constants.read_bytes()
        assert b"above:\n\t.quad 9223372036854775809, 16383" in x87_assembly
        assert b"tie:\n\t.quad 9223372036854775808, 16383" in x87_assembly
        assert b"tiny:\n\t.quad 1, 0" in x87_assembly
        source, expected = x87_hex_matrix()
        succeeded([compiler, "--target=x86_64-linux-gnu", "-std=c11", "-pedantic-errors",
                   "-S", "-o", x87_constants, "-"], source=source)
        x87_assembly = x87_constants.read_bytes()
        for value in expected:
            assert value in x87_assembly, value

        for arch in ("x86_64", "aarch64"):
            for matrix in (binary_hex_matrix, binary_hex_random_matrix):
                source, expected = matrix(arch == "aarch64")
                succeeded([compiler, f"--target={arch}-linux-gnu", "-std=c11", "-pedantic-errors",
                           "-S", "-o", x87_constants, "-"], source=source)
                assembly = x87_constants.read_bytes()
                for value in expected:
                    assert value in assembly, value

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#ifdef __STDC_NO_VLA__
#error variable length arrays are supported
#endif
int main(void) {
    volatile int n = 3;
    int values[n];
    values[2] = 17;
    return sizeof values != 3 * sizeof(int) || values[2] != 17;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#define SUM(a, ...) ((a) + (__VA_ARGS__))
#define JOIN(a,b) a ## b
#define TEXT(a) #a
#define FORWARD(...) JOIN(__VA_ARGS__,)
int main(void) {
    int xy = 4;
    return SUM(3, JOIN(x,y)) != 7 || JOIN(,xy) != 4 || JOIN(xy,) != 4 ||
           FORWARD(xy) != 4 || sizeof(TEXT(JOIN(x,y))) != 10;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <tgmath.h>
_Static_assert(_Generic(sqrt(1.0f), float: 1, default: 0), "float selection");
_Static_assert(_Generic(sqrt(1), double: 1, default: 0), "integer selection");
_Static_assert(_Generic(sqrt(1.0L), long double: 1, default: 0), "long double selection");
_Static_assert(_Generic(pow(2.0f, 3), double: 1, default: 0), "mixed integer selection");
_Static_assert(_Generic(fma(2.0f, 3.0, 4.0f), double: 1, default: 0), "mixed fma selection");
_Static_assert(_Generic(pow(1.0f, 1.0f + 1.0f * I), float _Complex: 1, default: 0), "complex selection");
_Static_assert(_Generic(pow(1.0f + 1.0f * I, 1), double _Complex: 1, default: 0), "complex integer selection");
_Static_assert(_Generic(fabs(1.0f + 1.0f * I), float: 1, default: 0), "complex absolute value");
_Static_assert(_Generic(conj(1.0L), long double _Complex: 1, default: 0), "real to complex selection");
_Static_assert(_Generic(nexttoward(1.0f, 2.0L), float: 1, default: 0), "fixed second parameter");
_Static_assert(_Generic(ldexp(1.0f, 2), float: 1, default: 0), "integer exponent");
int main(void) {
    volatile float x = 9.0f;
    volatile double y = 4.0;
    float _Complex z = CMPLXF(2.0f, 3.0f);
    float _Complex inverse = conj(z);
    float side = 2.0f;
    double result = pow(side++, 3.0);
    return sqrt(x) != 3.0f || pow(y, 2) != 16.0 || side != 3.0f || result != 8.0 ||
           creal(inverse) != 2.0f || cimag(inverse) != -3.0f;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <complex.h>
#include <math.h>
#include <fenv.h>
int main(void) {
    volatile double negative_zero = -0.0;
    double _Complex value = CMPLX(1.0, negative_zero);
    int old = fegetround();
    if (old < 0 || fesetround(FE_DOWNWARD) || fegetround() != FE_DOWNWARD) return 1;
    if (fesetround(old)) return 2;
    return creal(value) != 1.0 || !signbit(cimag(value));
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <math.h>
int main(void) {
    volatile double zero = -0.0;
    volatile float zero_f = -0.0f;
    volatile long double zero_l = -0.0L;
    double infinity = INFINITY, nan = NAN;
    static float static_infinity = INFINITY, static_nan = NAN;
    static double huge = HUGE_VAL;
    static float hugef = HUGE_VALF;
    static long double hugel = HUGE_VALL;
    float values[] = {0.0f, 1.0f};
    int index = 0;
    return !signbit(zero_f) || !signbit(zero) || !signbit(zero_l) || !isnan(nan) || !isinf(infinity) ||
           !isnan(static_nan) || !isinf(static_infinity) ||
           !isinf(huge) || !isinf(hugef) || !isinf(hugel) ||
           fpclassify(values[index++]) != FP_ZERO || index != 1 ||
           !isunordered(nan, zero) || isless(nan, zero) || isgreater(zero_f, 0.0f) ||
           !isfinite(zero) || fpclassify(zero) != FP_ZERO ||
           !isgreater(infinity, zero) || isnormal(zero);
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <fenv.h>
#include <math.h>
int main(void) {
    volatile double qnan = nan("");
    volatile float a[] = {1.0f, 2.0f};
    volatile long double l = 2.0L;
    int x = 0, y = 0;
    if (feclearexcept(FE_ALL_EXCEPT)) return 1;
    volatile float macro_nan = NAN;
    if (!isnan(macro_nan) || fetestexcept(FE_INVALID)) return 7;
    if (!isunordered(qnan, l) || isgreater(qnan, l) || isgreaterequal(l, qnan) ||
        isless(qnan, l) || islessequal(l, qnan) || islessgreater(qnan, l)) return 2;
    if (fetestexcept(FE_INVALID)) return 3;
    if (!isless(a[x++], a[++y]) || x != 1 || y != 1) return 4;
    if (!isgreaterequal(l, a[1]) || !islessgreater(a[0], l)) return 5;
    if (ilogb(0.0) != FP_ILOGB0 || ilogb(qnan) != FP_ILOGBNAN) return 6;
    return 0;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
int f(int x) {
    int value = 0;
    switch (x) {
    case 1: value += 2; /* ordinary comment */
    case 2: switch (x) { case 1: value += 3; break; default: value += 5; }
    default: value += 7;
    }
    return value;
}
int main(void) { return f(1) != 12 || f(2) != 12 || f(9) != 7; }
""")
        succeeded([binary])
        rejected = command([compiler, "-std=c11", "-Werror", "-fsyntax-only", "-"],
                           source=b"void f(int x) { switch (x) { case 0: __attribute__((fallthrough)); default:; } }")
        assert rejected.returncode != 0 and b"fallthrough" in rejected.stderr

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-lm", "-o", binary], source=br"""
#include <complex.h>
static double complex initial = 3.0 + 4.0 * I;
int main(void) {
    volatile double complex a = initial;
    double complex b = CMPLX(1.0, -2.0);
    double complex product = a * b;
    double complex quotient = product / b;
    double complex negated = -a;
    return creal(product) != 11.0 || cimag(product) != -2.0 ||
           creal(quotient) != 3.0 || cimag(quotient) != 4.0 ||
           creal(negated) != -3.0 || cimag(negated) != -4.0 ||
           !a || (double complex)0.0;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#define PRESENT 42
#define VALUE 7
#if !defined(PRESENT) || !defined PRESENT || defined(ABSENT) || ABSENT
#error invalid preprocessing condition
#endif
#if defined(VALUE) && VALUE == 7 && (0 && (1 / 0) || 1)
int main(void) { return 0; }
#else
#error invalid macro expansion
#endif
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#define PRAGMA(x) _Pragma(#x)
PRAGMA(STDC FP_CONTRACT OFF)
int main(void) { return 0; }
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
int main(void) {
    int _Countof = 1, _Minof = 2, _Maxof = 3;
    int values[3] = { _Countof, _Minof, _Maxof };
    return sizeof values / sizeof values[0] != 3 || values[0] + values[1] + values[2] != 6;
}
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#define VALUE (1 + \
2)
#define SECOND (3 + ??/
4)
int main(void) { return VALUE != 3 || SECOND != 7 || '\n' != 10; }
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#line 123 "virtual.c"
_Static_assert(__LINE__ == 123, "line directive");
int main(void) { return __FILE__[0] != 'v'; }
""")
        succeeded([binary])

        inline_user = br"""
inline int shared(void) { return 7; }
inline int block_later(void) { return 11; }
int use_block_later(void) { extern int block_later(void); return block_later(); }
extern inline int emitted(void) { return 3; }
inline int declared_later(void) { return 4; }
extern int declared_later(void);
static inline int local_value(void) { return 5; }
int (*provider_address(void))(void);
int main(void) {
    int (*p)(void) = shared;
    int direct = shared(), indirect = p();
    int later = use_block_later();
    return p != provider_address() || (direct != 7 && direct != 9) ||
           (indirect != 7 && indirect != 9) ||
           (later != 11 && later != 13) || emitted() != 3 ||
           declared_later() != 4 || local_value() != 5;
}
"""
        inline_provider = br"""
int shared(void) { return 9; }
int block_later(void) { return 13; }
int (*provider_address(void))(void) { return shared; }
"""
        for user_cc, provider_cc in ((compiler, gcc), (gcc, compiler)):
            user_flags = ["-x", "c"] if user_cc == gcc else []
            provider_flags = ["-x", "c"] if provider_cc == gcc else []
            succeeded([user_cc, *user_flags, "-std=c11", "-c", "-", "-o", first], source=inline_user)
            succeeded([provider_cc, *provider_flags, "-std=c11", "-c", "-", "-o", second], source=inline_provider)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        # Only file-scope declarations determine whether a definition is an
        # inline definition.  A preceding block-scope extern must not cause an
        # external definition, even when it is the first declaration seen.
        inline_block_first = br"""
int call(void) { extern int value(void); return value(); }
inline int value(void) { return 17; }
int main(void) { int v = call(); return v != 17 && v != 19; }
"""
        inline_block_provider = br"int value(void) { return 19; }"
        succeeded([compiler, "-std=c11", "-c", "-", "-o", first], source=inline_block_first)
        succeeded([gcc, "-x", "c", "-std=c11", "-c", "-", "-o", second], source=inline_block_provider)
        succeeded([compiler, first, second, "-o", binary])
        succeeded([binary])

        # An identifier-list definition receives promoted arguments even when
        # the caller uses a compatible prototype from another translation unit.
        old_definition = br"""
double old_mix(n, x, values, fn, flag)
    int n;
    float x;
    int values[n];
    int fn(int);
    _Bool flag;
{
    return n + x + values[n - 1] + fn(2) + flag;
}
"""
        old_caller = br"""
double old_mix(int, double, int *, int (*)(int), int);
static int add_one(int x) { return x + 1; }
int main(void) {
    int values[] = {1, 2, 4};
    double (*without_prototype)() = old_mix;
    return old_mix(3, 1.25, values, add_one, 1) != 12.25 ||
           without_prototype(3, 1.25f, values, add_one, 1) != 12.25;
}
"""
        # The reference compiler cannot be used for this particular old-style
        # VLA bound with side effects: it fails or produces a different result.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
static int calls;
static int dimension(int n) { ++calls; return n; }
static int check(n, a) short n; int a[][dimension(n)];
{
    if (calls != 1 || sizeof *a != 3 * sizeof(int)) return 1;
    n = 6;
    return sizeof *a != 3 * sizeof(int) || calls != 1 || n != 6 || a[1][1] != 8;
}
int main(void) { int a[2][3] = {{1,2,3}, {7,8,9}}; return check(3, a); }
""")
        succeeded([binary])
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=old_definition)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=old_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        old_complex_definition = br"""
#include <complex.h>
struct Pair { double x; int n; };
int old_complex(f, z, value, callback, flag)
    register float f;
    float _Complex z;
    struct Pair value;
    int callback(int);
    _Bool flag;
{
    return f == 1.25f && z == CMPLXF(2.0f, 3.0f) && value.x == 4.5 &&
           callback(value.n) == 8 && flag == 1;
}
"""
        old_complex_caller = br"""
#include <complex.h>
struct Pair { double x; int n; };
int old_complex(double, float _Complex, struct Pair, int (*)(int), int);
static int twice(int n) { return n * 2; }
int main(void) {
    int (*unprototyped)() = old_complex;
    struct Pair value = {4.5, 4};
    return !old_complex(1.25, CMPLXF(2, 3), value, twice, 1) ||
           !unprototyped(1.25f, CMPLXF(2, 3), value, twice, 1);
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=old_complex_definition)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=old_complex_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        const_aggregate_definitions = br"""
struct Small { const int id; int count; };
struct Large { const int ids[2]; int index; double value; };
union Choice { const long integer; double real; };
struct Small small(struct Small x) { x.count += 2; return x; }
struct Large large(struct Large x) { x.index += 3; x.value += 1.5; return x; }
union Choice choice(union Choice x) { return x; }
"""
        const_aggregate_caller = br"""
struct Small { const int id; int count; };
struct Large { const int ids[2]; int index; double value; };
union Choice { const long integer; double real; };
struct Small small(struct Small);
struct Large large(struct Large);
union Choice choice(union Choice);
int main(void) {
    struct Small a = {11, 4};
    struct Large b = {{1, 2}, 5, 3.25};
    union Choice c = {.integer = 123};
    struct Small (*call)(struct Small) = small;
    struct Small x = call(a);
    struct Large y = large(b);
    union Choice z = choice(c);
    return x.id != 11 || x.count != 6 || a.count != 4 ||
           y.ids[0] != 1 || y.ids[1] != 2 || y.index != 8 || y.value != 4.75 ||
           b.index != 5 || b.value != 3.25 || z.integer != 123;
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=const_aggregate_definitions)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=const_aggregate_caller)
            succeeded([compiler, first, second, "-o", binary])
            succeeded([binary])

        for definitions, caller in (aggregate_abi_matrix(), bitfield_abi_matrix(), mixed_float_bitfield_abi(),
                                    mixed_float_bitfield_variadic_abi(),
                                    old_style_abi_matrix(),
                                    generated_old_style_abi_matrix(),
                                    enum_integer_abi(),
                                    old_style_return_abi(),
                                    old_style_mixed_abi(),
                                    old_atomic_abi(), atomic_array_parameter_abi(), atomic_aggregate_parameter_abi(),
                                    atomic_aggregate_return_abi(),
                                    external_address_initializers(),
                                    compatible_records_across_units(),
                                    incomplete_pointer_comparison_abi(), setjmp_vla_cross_abi(),
                                    complex_variadic_abi(),
                                    array_function_composite(),
                                    nested_function_composite_abi(),
                                    significant_identifier_matrix(), unicode_identifier_linkage_matrix()):
            for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
                definition_flags = ["-x", "c"] if definition_cc == gcc else []
                caller_flags = ["-x", "c"] if caller_cc == gcc else []
                succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                           "-c", "-", "-o", first], source=definitions)
                succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                           "-c", "-", "-o", second], source=caller)
                succeeded([compiler, first, second, "-o", binary])
                succeeded([binary])

        original = binary.read_bytes()
        failed = command([compiler, "-", "-o", binary], source=b"int main(void) { return missing; }")
        assert failed.returncode == 1 and b"<stdin>:1:" in failed.stderr
        assert binary.read_bytes() == original
        for option in ("-Wimplicit-fallthrough", "-Wimplicit-fallthrough=3", "-fstack-usage", "-fno-stack-usage", "-Wvla-larger-than=10", "-Wframe-larger-than=10", "-Wstack-usage=10", "-fno-plt", "-fpatchable-function-entry=2", "-fgnu89-inline", "-fno-gnu89-inline", "-fvisibility=hidden", "-fpack-struct", "-fno-pack-struct", "-fpack-struct=2", "-fshort-enums", "-fno-short-enums"):
            rejected = command([compiler, option, "-fsyntax-only", "-"], source=b"int x;")
            assert rejected.returncode != 0 and b"unknown option" in rejected.stderr
        for removed in (
            b"_Decimal32 value;",
            b"_Decimal64 value;",
            b"_Decimal128 value;",
            b"double value = 1.0DF;",
            b"double value = 1.0DD;",
            b"double value = 1.0DL;",
            b"int x = __builtin_classify_type(1);",
            b"int x = __builtin_types_compatible_p(int, int);",
            b"int x = __builtin_choose_expr(1, 2, 3);",
            b"int x = __builtin_constant_p(1);",
            b"int x = __builtin_has_attribute(int, aligned);",
            b"void *f(void) { return __builtin_thread_pointer(); }",
            b"int f(void) { return __builtin_aarch64_get_fpcr(); }",
            b"int f(void) { return __builtin_ia32_stmxcsr(); }",
            b"int f(void) { return __builtin_shuffle(1, 2); }",
            b"int f(void) { return __builtin_shufflevector(1, 2, 0); }",
            b"int f(void) { return __builtin_convertvector(1, int); }",
        ):
            assert command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"], source=removed).returncode != 0

        named_macro = b"#define USER_NAMED(x...) x\nint x = USER_NAMED(1);\n"
        assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=named_macro).returncode != 0
        for call in (b"USER_COMMA(1)", b"USER_COMMA(1, 2)"):
            source = b"#define USER_COMMA(a, ...) int x[] = {a, ##__VA_ARGS__};\n" + call
            assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=source).returncode != 0

        for declaration in (
            b"__thread int x;",
            b"__complex__ double x;",
            b"int f(int x) { return __real__ x; }",
            b"int f(int x) { return __imag__ x; }",
        ):
            assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=declaration).returncode != 0
        succeeded([compiler, "-std=c11", "-fsyntax-only", "-"], source=br"""
int asm, __asm, __asm__, __int128, __int128_t, __uint128_t, __attribute, __signed__, __alignof__,
    __const__, __volatile__, __restrict__, __restrict, __thread, __complex__, __real__, __imag__, __extension__,
    __builtin_complex, __builtin_va_list, __builtin_va_arg, __builtin_offsetof, __has_builtin;
""")


        for source in (
            b"register int global;",
            b"int f(void) { register int x; return &x != 0; }",
            b"int f(register int x) { return &x != 0; }",
            b"struct S { int x; }; int f(void) { register struct S r; return &r.x != 0; }",
        ):
            assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=source).returncode != 0
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"], source=br"""
#if __STDC_UTF_16__ != 1 || __STDC_UTF_32__ != 1 || __STDC_ISO_10646__ < 201112L
#error missing C11 Unicode environment macros
#endif
""")
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct S { int x; };
int f(register int n) { register int result = n + 1; return result; }
int main(void) { struct S value = {5}; register struct S *p = &value; return f(4) != 5 || &p->x != &value.x; }
""")
        succeeded([binary])

        for source in (
            b"void *f(void *p) { return p + 1; }",
            b"__extension__ void *f(void *p) { return p + 1; }",
            b"__extension__ int a[0];",
            b"int f(void) { return sizeof(void); }",
            b"struct Empty {};",
            b"int zero[0];",
            b"typedef int (*F)(void); void *f(F p) { return p; }",
        ):
            assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=source).returncode != 0
        succeeded([compiler, "-std=c11", "-fsyntax-only", "-"], source=br"""
#ifndef __STRICT_ANSI__
#error ISO dialect macro missing
#endif
int f(int *p) { return *(p + 1); }
""")

        for unsupported in (
            b"int f(int x) { switch (x) { case 1 ... 4: return 1; } return 0; }",
            b"int f(int x) { return x ?: 1; }",
            b"int f(void) { void *p = &&label; label: return 0; }",
            b"int f(void *p) { goto *p; }",
            b"int f(void) { __label__ label; label: return 0; }",
            b"int f(void) { int nested(void) { return 1; } return nested(); }",
            b'const char *s = R"(raw)";',
            b"int f(void) { auto int nested(void); return 0; }",
            b"int f(void) { return ({ int x = 1; x; }); }",
            b"int array[5] = { [1 ... 3] = 1 };",
            b"struct S { int x; }; struct S value = { x: 1 };",
            b"int array[5] = { [1] 2 };",
            b"int f(int n) { return sizeof((int[n]){}); }",
            b"int f(int n) { int a[n] = {}; return a[0]; }",
            b"int value = {};",
            b"int f(int n; int a[n], int n);",
            b"union U { int x; }; void f(union U); void g(void) { f(1); }",
            b"int f(void) { return __FUNCTION__[0]; }",
            b"int f(void) { return __PRETTY_FUNCTION__[0]; }",
            b"int f(int n) { struct S { int a[n]; }; return 0; }",
            b"int f(int n) { struct S { int (*a)[n]; }; return 0; }",
            b"int f(void) { __auto_type x = 1; return x; }",
            b"int f(void) { __typeof__(1) x = 1; return x; }",
        ):
            assert command([compiler, "-std=c11", "-fsyntax-only", "-"], source=unsupported).returncode != 0

        succeeded([compiler, "-pthread", "-", "-o", binary], source=br"""
#include <pthread.h>
#include <stdarg.h>
_Thread_local int number = 7;
static void *worker(void *arg) {
    int *result = arg;
    *result = number++;
    return 0;
}
static long double sum(int count, ...) {
    va_list list;
    va_start(list, count);
    long double value = 0.0L;
    for (int i = 0; i < count; i++)
        value += va_arg(list, long double);
    va_end(list);
    return value;
}
int main(void) {
    int result = 0;
    number = 11;
    pthread_t thread;
    if (pthread_create(&thread, 0, worker, &result)
        || pthread_join(thread, 0) || result != 7 || number != 11)
        return 1;
    return sum(10,1.L,2.L,3.L,4.L,5.L,6.L,7.L,8.L,9.L,10.L) != 55.L;
}
""")
        succeeded([binary])

        # Access the same C11 thread-local objects from separately translated
        # code, including code emitted by a different compiler.
        tls_definition = br"""
struct Block { int count; int values[2]; };
_Thread_local struct Block tls_block = {7, {2, 3}};
_Thread_local int tls_zero;
int *tls_address(void) { return &tls_block.count; }
int tls_step(int amount) { tls_zero += amount; return tls_block.count += amount; }
"""
        tls_caller = br"""
#include <threads.h>
struct Block { int count; int values[2]; };
extern _Thread_local struct Block tls_block;
extern _Thread_local int tls_zero;
int *tls_address(void);
int tls_step(int);
static int worker(void *unused) {
    (void)unused;
    if (tls_block.count != 7 || tls_block.values[0] != 2 || tls_block.values[1] != 3 ||
        tls_zero != 0 || tls_address() != &tls_block.count) return 1;
    if (tls_step(4) != 11 || tls_block.count != 11 || tls_zero != 4) return 2;
    return 0;
}
int main(void) {
    thrd_t thread;
    int result;
    if (tls_block.count != 7 || tls_zero != 0 || tls_address() != &tls_block.count) return 1;
    tls_block.count = 100;
    tls_zero = 55;
    if (thrd_create(&thread, worker, 0) != thrd_success ||
        thrd_join(thread, &result) != thrd_success || result) return 2;
    return tls_block.count != 100 || tls_zero != 55 || tls_step(2) != 102 || tls_zero != 57;
}
"""
        for definition_cc, caller_cc in ((compiler, gcc), (gcc, compiler)):
            definition_flags = ["-x", "c"] if definition_cc == gcc else []
            caller_flags = ["-x", "c"] if caller_cc == gcc else []
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", first], source=tls_definition)
            succeeded([caller_cc, *caller_flags, "-std=c11", "-pedantic-errors",
                       "-c", "-", "-o", second], source=tls_caller)
            succeeded([compiler, first, second, "-pthread", "-o", binary])
            succeeded([binary])

            tls_library = root / "libcross_tls.so"
            succeeded([definition_cc, *definition_flags, "-std=c11", "-pedantic-errors",
                       "-shared", "-", "-o", tls_library], source=tls_definition)
            succeeded([compiler, second, "-L", tmp, "-lcross_tls", "-pthread",
                       "-Wl,-rpath,$ORIGIN", "-o", binary])
            succeeded([binary])

        succeeded([compiler, "-", "-o", binary], source=br"""
struct Bits { unsigned number: 5; signed delta: 6; };
int main(void) {
    int count = 4;
    int times = 0;
again:
    ;
    int data[count];
    if (sizeof data != 4 * sizeof(int))
        return 1;
    struct Bits bits = { 12, -5 };
    data[3] = (bits.number += 3) + bits.delta;
    if (data[3] != 10)
        return 2;
    if (++times < 300000)
        goto again;
    return 0;
}
""")
        succeeded([binary])

        failed = command([compiler, "-fsyntax-only", "-"], source=b"""
int main(int argc, char **argv) {
    goto after;
    int array[argc];
after:
    return 0;
}
""")
        assert failed.returncode == 1 and b"jump enters the scope" in failed.stderr

        # Exercise Bison stack relocation and large Flex input under the sanitizers.
        expression = b"(" * 400 + b"0" + b")" * 400
        source = b"/*" + b"x" * 20000 + b"*/ int main(void) { return " + expression + b"; }"
        succeeded([compiler, "-", "-o", binary], source=source)
        succeeded([binary])

        library = root / "libsample.so"
        succeeded([compiler, "-shared", "-", "-o", library], source=br"""
_Thread_local long current = 9;
long step(void) { return current++; }
""")
        succeeded([compiler, "-", "-L", tmp, "-lsample", "-Wl,-rpath,$ORIGIN", "-o", binary],
                  source=br"""
#include <stddef.h>
struct S { int first; long values[2]; };
_Static_assert(offsetof(struct S, values[1]) == 16, "wrong nested offset");
extern long step(void);
int main(void) { return step() != 9 || step() != 10; }
""")
        succeeded([binary])

        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
int main(void) {
    int calls = 0;
    int values[4] = { [1] = ++calls, [3] = 8 };
    switch (calls) { case 1: break; default: return 1; }
    return values[0] || values[1] != 1 || values[2] || values[3] != 8;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
int f(int n) {
    int loops = 0;
again:
    { int a[n]; a[0] = 23; if (!loops++) goto again; return a[0] != 23; }
}
int main(void) { return f(4); }
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
#include <stdio.h>
#ifndef __extension__
#error glibc keyword fallback must remain a macro
#endif
#if defined(__DECIMAL_BID_FORMAT__) || defined(__DEC32_MANT_DIG__) || defined(__DEC64_MANT_DIG__) || defined(__DEC128_MANT_DIG__)
#error decimal floating-point extensions are unsupported
#endif
int main(void) {
    char text[64]; int number = 0; double value = 0;
    if (snprintf(text, sizeof text, "%d %.1f", 42, 2.5) < 0) return 1;
    if (sscanf(text, "%d %lf", &number, &value) != 2) return 2;
    return number != 42 || value != 2.5;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
#include <uchar.h>
int main(void) {
    const char *narrow = "A\n\u3042";
    const char *utf8 = u8"\u3042";
    const char16_t *wide = u"\u3042";
    return narrow[0] != 'A' || narrow[1] != '\n' ||
           (unsigned char)narrow[2] != 0xe3 || (unsigned char)utf8[1] != 0x81 ||
           wide[0] != 0x3042 || wide[1] != 0;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
#include <setjmp.h>
static jmp_buf saved;
static void jump(void) { longjmp(saved, 4); }
int main(void) {
    volatile int value = 0;
    if (setjmp(saved) == 0) { value = 7; jump(); }
    return value != 7;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
#include <stdatomic.h>
#include <stdint.h>
#include <stddef.h>
struct pair { long a, b; };
struct triple { long a, b, c; };
int main(void) {
    _Alignas(32) atomic_int n = ATOMIC_VAR_INIT(3);
    atomic_flag flag = ATOMIC_FLAG_INIT;
    _Atomic(struct pair) pair = ATOMIC_VAR_INIT(((struct pair){1,2}));
    int values[4] = {0};
    _Atomic(int *) ptr = ATOMIC_VAR_INIT(values);
    if ((uintptr_t)&n % 32 || !atomic_is_lock_free(&n)) return 1;
    if (atomic_fetch_add_explicit(&n, 4, memory_order_relaxed) != 3) return 2;
    int expected = 6;
    if (atomic_compare_exchange_strong(&n, &expected, 9) || expected != 7) return 3;
    if (!atomic_compare_exchange_strong(&n, &expected, 9) || atomic_load(&n) != 9) return 4;
    if (atomic_flag_test_and_set(&flag) || !atomic_flag_test_and_set(&flag)) return 5;
    atomic_flag_clear_explicit(&flag, memory_order_release);
    if (atomic_flag_test_and_set_explicit(&flag, memory_order_acquire)) return 6;
    if (atomic_fetch_add(&ptr, 2) != values || atomic_load(&ptr) != values + 2) return 7;
    struct pair p = atomic_load(&pair);
    if (p.a != 1 || p.b != 2) return 8;
    atomic_store(&pair, ((struct pair){3,4}));
    p = atomic_load(&pair);
    if (p.a != 3 || p.b != 4) return 9;
    struct pair expected_pair = {1, 2};
    struct pair desired_pair = {5, 6};
    if (atomic_compare_exchange_strong(&pair, &expected_pair, desired_pair) ||
        expected_pair.a != 3 || expected_pair.b != 4) return 10;
    if (!atomic_compare_exchange_strong(&pair, &expected_pair, desired_pair)) return 11;
    p = atomic_exchange(&pair, expected_pair);
    if (p.a != 5 || p.b != 6) return 12;
    p = atomic_load(&pair);
    if (p.a != 3 || p.b != 4) return 13;
    _Atomic(struct triple) triple = ATOMIC_VAR_INIT(((struct triple){1, 2, 3}));
    struct triple expected_triple = {4, 5, 6}, desired_triple = {7, 8, 9};
    if (atomic_is_lock_free(&triple) ||
        atomic_compare_exchange_strong(&triple, &expected_triple, desired_triple) ||
        expected_triple.a != 1 || expected_triple.b != 2 || expected_triple.c != 3) return 14;
    if (!atomic_compare_exchange_strong(&triple, &expected_triple, desired_triple)) return 15;
    struct triple t = atomic_exchange(&triple, expected_triple);
    if (t.a != 7 || t.b != 8 || t.c != 9) return 16;
    t = atomic_load(&triple);
    if (t.a != 1 || t.b != 2 || t.c != 3) return 17;
    atomic_thread_fence(memory_order_seq_cst);
    atomic_signal_fence(memory_order_acquire);
    return 0;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pthread", "-", "-o", binary], source=br"""
#include <pthread.h>
#include <stdatomic.h>
static atomic_int count = ATOMIC_VAR_INIT(0);
static void *worker(void *unused) {
    (void)unused;
    for (int i = 0; i < 5000; i++)
        atomic_fetch_add_explicit(&count, 1, memory_order_relaxed);
    return 0;
}
int main(void) {
    pthread_t threads[4];
    for (int i = 0; i < 4; i++)
        if (pthread_create(&threads[i], 0, worker, 0)) return 1;
    for (int i = 0; i < 4; i++)
        if (pthread_join(threads[i], 0)) return 2;
    return atomic_load(&count) != 20000;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-", "-o", binary], source=br"""
static int f(int n) {
    int total = 0;
    for (int i = 1; i <= n; i++) {
        int a[i];
        for (int j = 0; j < i; j++) a[j] = i + j;
        {
            int b[i + 1]; b[i] = a[i - 1];
            if (i & 1) goto done;
            total += b[i];
        }
        continue;
    done:
        total += a[0];
    }
    return total;
}
int main(void) { return f(4) != 14; }
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#include <stddef.h>
struct outer { int x; struct { long a[3]; } inner; };
int main(void) {
    int n = 3;
    size_t z = sizeof(int[n++]);
    if (z != 3 * sizeof(int) || n != 4) return 1;
    typedef int Row[n++];
    Row row;
    if (n != 5 || sizeof row != 4 * sizeof(int)) return 2;
    int (*p)[n] = 0;
    if (sizeof *p != 5 * sizeof(int)) return 3;
    int *a = (int[]){2, 4, 6};
    if (a[1] != 4 || offsetof(struct outer, inner.a[2]) != 24) return 4;
    return 0;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
static int rows(void *storage, int n, int a[static 1][sizeof(*(int (*)[n++])storage) / sizeof(int)]) {
    return n == 5 && sizeof *a == 4 * sizeof(int) && a[1][3] == 11;
}
int main(void) {
    int table[2][4] = {{0}, {0, 0, 0, 11}};
    return !rows(table, 4, table);
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
static int example(void) {
    int __FUNCTION__ = 3, __PRETTY_FUNCTION__ = 4;
    return sizeof __func__ != 8 || __func__[0] != 'e' || __func__[6] != 'e' ||
           __FUNCTION__ + __PRETTY_FUNCTION__ != 7;
}
int main(void) { return example(); }
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#include <assert.h>
int main(void) { int value = 3; assert(value == 3); return 0; }
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-Werror", "-", "-o", binary], source=br"""
#include <stdnoreturn.h>
#include <stdlib.h>
noreturn static void finish(int status);
static void finish(int status) { exit(status); }
_Static_assert(_Generic(&finish, void (*)(int): 1, default: 0), "function type");
int main(void) { void (*call)(int) = finish; call(0); return 1; }
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
static volatile int calls;
static int tick(int n) { calls = calls * 10 + n; return n; }
int main(void) {
    int cond = 1;
    (void)(cond ? tick(1) : tick(9));
    (void)(cond && tick(2));
    (void)(!cond || tick(3));
    (void)(tick(4), tick(5));
    return calls != 12345;
}
""")
        succeeded([binary])
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#include <stddef.h>
static int calls;
static int value = 7;
static int *result(int choose) { calls++; return choose ? &value : NULL; }
static int is_null(const int *p) { return !p && p == NULL; }
int main(void) {
    int *(*fn)(int) = result;
    if (!is_null(fn(0)) || calls != 1) return 1;
    if (fn(0) || calls != 2) return 2;
    if (!fn(1) || calls != 3) return 3;
    if ((fn(0) ? 1 : 2) != 2 || calls != 4) return 4;
    if ((int)!!fn(0) != 0 || calls != 5) return 5;
    if ((fn(0) == NULL) != 1 || calls != 6) return 6;
    if ((fn(1) != NULL) != 1 || calls != 7) return 7;
    return 0;
}
""")
        succeeded([binary])
        # Some reference compilers discard the other members of an aggregate
        # expression when a later designator overrides just one member.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct P { int a, b, values[2]; };
struct S { struct P p; int tail; };
union U { struct P p; long words[2]; };
struct Outer { union U u; };
static int calls;
static struct P make(void) { ++calls; return (struct P){1, 2, {3, 4}}; }
int main(void) {
    struct P source = {11, 12, {13, 14}};
    struct S first = {.p = make(), .p.a = 7, .p.values[1] = 9, .tail = 5};
    struct S second = {.p = source, .p.values[0] = 8};
    union U original = {.p = {21, 22, {23, 24}}};
    struct Outer third = {.u = original, .u.p.a = 31, .u.p.values[1] = 34};
    return calls != 1 || first.p.a != 7 || first.p.b != 2 ||
           first.p.values[0] != 3 || first.p.values[1] != 9 || first.tail != 5 ||
           second.p.a != 11 || second.p.b != 12 || second.p.values[0] != 8 ||
           second.p.values[1] != 14 || third.u.p.a != 31 || third.u.p.b != 22 ||
           third.u.p.values[0] != 23 || third.u.p.values[1] != 34;
}
""")
        succeeded([binary])
        # A braced subobject initializer replaces the whole subobject, even
        # when an earlier aggregate expression initialized its containing object.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct Inner { int first, second; };
struct P { struct Inner inner; char name[6]; int tail; };
struct Outer { struct P p; };
int main(void) {
    struct P source = {{1, 2}, "abcde", 9};
    struct Outer replace = {.p = source, .p.inner = {.first = 7}, .p.name = "x"};
    struct Outer partial = {.p = source, .p.inner.first = 8};
    return replace.p.inner.first != 7 || replace.p.inner.second != 0 ||
           replace.p.name[0] != 'x' || replace.p.name[1] != 0 ||
           replace.p.name[2] != 0 || replace.p.name[5] != 0 || replace.p.tail != 9 ||
           partial.p.inner.first != 8 || partial.p.inner.second != 2 ||
           partial.p.name[2] != 'c' || partial.p.tail != 9;
}
""")
        succeeded([binary])
        # Non-lvalue aggregates containing arrays have a temporary lifetime.
        # The reference compiler can alias these results with their source objects.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
struct S { int a[2]; };
struct Outer { struct S inner; };
static struct S make(void) { return (struct S){{3, 4}}; }
int main(void) {
    struct S a = {{1, 2}}, b = {{5, 6}}, dest = {{0, 0}};
    struct Outer outer = {{{11, 12}}};
    int *p;
    int x = (p = (0 ? a : b).a, b.a[0] = 9, *p);
    if (x != 5) return 1;
    x = (p = (dest = a).a, dest.a[0] = 8, *p);
    if (x != 1) return 2;
    x = (p = (0, b).a, b.a[0] = 7, *p);
    if (x != 9) return 3;
    x = (p = (0, outer).inner.a, outer.inner.a[0] = 13, *p);
    if (x != 11) return 4;
    x = (p = make().a, *p);
    return x != 3;
}
""")
        succeeded([binary])
        # The reference compiler's atomic pointer fetch arithmetic uses byte offsets;
        # C pointer arithmetic must scale by the pointed-to VLA's saved size.
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=br"""
#include <stdatomic.h>
int main(void) {
    int n = 3;
    int values[4][n];
    _Atomic(int (*)[n]) p = ATOMIC_VAR_INIT(values);
    n = 1;
    if (atomic_fetch_add_explicit(&p, 2, memory_order_relaxed) != values ||
        atomic_load(&p) != values + 2) return 1;
    if (atomic_fetch_sub(&p, 1) != values + 2 || atomic_load(&p) != values + 1) return 2;
    return 0;
}
""")
        succeeded([binary])
        invalid_goto = b"int f(int n) { goto inside; { int a[n]; inside: return a[0]; } }"
        assert command([compiler, "-std=c11", "-c", "-", "-o", root / "invalid.o"],
                       source=invalid_goto).returncode != 0
        incomplete_internal = b"struct S; static struct S x; struct S { int n; };"
        rejected = command([compiler, "-std=c11", "-pedantic-errors", "-fsyntax-only", "-"],
                           source=incomplete_internal)
        assert rejected.returncode != 0 and b"internal tentative definition has incomplete type" in rejected.stderr
    print("mcc smoke tests passed")


def suite(compiler, directory, compiler_flags=()):
    def case(source):
        try:
            with tempfile.TemporaryDirectory(prefix="mcc-case-") as tmp:
                binary = Path(tmp) / "program"
                flags = ["-std=c11", "-pedantic-errors"]
                result = command([compiler, *compiler_flags, *flags, source, "-lm", "-o", binary])
                if result.returncode:
                    detail = result.stderr.decode(errors="replace").splitlines()
                    return False, "\n".join(detail[:4]) if detail else "compiler exited unsuccessfully"
                program = subprocess.run([binary], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                         timeout=5)
                expected = source.with_suffix(".c.expected").read_bytes()
                if program.returncode or program.stdout != expected:
                    return False, (
                        f"exit {program.returncode}, expected stdout/stderr {expected[:100]!r}, "
                        f"got {program.stdout[:100]!r}"
                    )
        except subprocess.TimeoutExpired:
            return False, "timed out"
        return True, ""

    cases = sorted(directory.glob("*.c"))
    if not cases:
        raise RuntimeError(f"no cases in {directory}")
    cases = [source for source in cases if source.name not in STRICT_EXCEPTIONS]
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        results = list(pool.map(case, cases))
    for source, (passed, detail) in zip(cases, results):
        if not passed:
            print(f"{source.name}: {detail}")
    total = sum(passed for passed, _ in results)
    print(f"c11: {total}/{len(cases)} cases passed")
    return total == len(cases)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--suite", type=Path)
    parser.add_argument("--target", choices=("aarch64-linux-gnu", "x86_64-linux-gnu"))
    parser.add_argument("--static", action="store_true", help="link suite executables statically")
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    if args.suite:
        flags = ([f"--target={args.target}"] if args.target else []) + (["-static"] if args.static else [])
        return not suite(compiler, args.suite.resolve(), flags)
    if args.target or args.static:
        parser.error("--target and --static require --suite")
    smoke(compiler)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
