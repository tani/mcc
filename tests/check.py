import argparse
import concurrent.futures
import os
from pathlib import Path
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
static int consume(va_list args) { return va_arg(args, int); }
long double mcc_variadic(int count, ...) {
    va_list args, saved;
    va_start(args, count);
    va_copy(saved, args);
    struct Mixed mix = va_arg(args, struct Mixed);
    long double extended = va_arg(args, long double);
    struct Tiny tiny = va_arg(args, struct Tiny);
    int first = consume(args);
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


def smoke(compiler):
    with tempfile.TemporaryDirectory(prefix="mcc-smoke-") as tmp:
        root = Path(tmp)
        binary = root / "program"
        header = root / "header.h"
        header.write_text("#define CAT(a, b) a ## b\n#define STR(x) #x\n")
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
        ignored_pragma = br'_Pragma("GCC error \"must be ignored\"")' + b"\nint ok;\n"
        result = succeeded([compiler, "-std=c11", "-E", "-"], source=ignored_pragma)
        assert b"int ok" in result, result
        standard_header = root / "standard-line.h"
        standard_header.write_text("static int from_header = 41;\n")
        preprocessed = succeeded([compiler, "-std=c11", "-E", "-isystem", root, "-"],
                                source=b'#include <standard-line.h>\nint main(void) { return from_header != 41; }\n')
        assert b"#line " in preprocessed
        succeeded([compiler, "-std=c11", "-pedantic-errors", "-", "-o", binary], source=preprocessed)
        succeeded([binary])
        assert b"#line " not in succeeded([compiler, "-std=c11", "-E", "-P", "-isystem", root, "-"],
                                         source=b'#include <standard-line.h>\n')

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
        gcc = os.environ.get("MCC_TOOLCHAIN") or "gcc"
        target = succeeded([gcc, "-dumpmachine"]).split(b"-")[0]
        machine, loader = {
            b"aarch64": (b"AArch64", b"ld-linux-aarch64.so.1"),
            b"x86_64": (b"X86-64", b"ld-linux-x86-64.so.2"),
        }[target]
        elf = succeeded(["readelf", "-h", "-l", binary])
        assert machine in elf and loader in elf
        for arch, instruction in (("aarch64", b"movz"), ("x86_64", b"movabsq")):
            flag = f"--target={arch}-linux-gnu"
            source = f"#ifndef __{arch}__\n#error incorrect target\n#endif\nint f(void) {{ return 42; }}".encode()
            assert instruction in succeeded([compiler, flag, "-S", "-o", "-", "-"], source=source)

        first = root / "mcc.o"
        second = root / "gcc.o"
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
        functions[i - 1] = (worker)dlsym(h, "work");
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
        succeeded([compiler, "-std=c23", "-pedantic-errors", "-fsyntax-only", "-"], source=br"""
#if !__has_include(<stddef.h>) || __has_include(<mcc-nonexistent-header.h>)
#error C23 header availability query failed
#endif
#if __has_c_attribute(mcc_unknown)
#error unknown attribute unexpectedly reported as supported
#endif
""")

        succeeded([compiler, "-std=c23", "-pedantic-errors", "-", "-o", binary], source=br"""
#define LIST(...) { 1 __VA_OPT__(,) __VA_ARGS__ }
enum [[maybe_unused]] shade : unsigned char;
enum [[maybe_unused]] shade : unsigned char { dark = 1, light = 254 };
enum wide { largest = 18446744073709551615ULL, next };
_Static_assert(sizeof(enum shade) == 1, "fixed enum");
int main(void) {
    int a[] = LIST(); int b[] = LIST(2, 3); enum shade s = light;
    volatile enum wide w = next;
    volatile double converted = (double)w;
    return sizeof a / sizeof *a != 1 || b[1] != 2 || b[2] != 3 || s != 254 ||
           w / 2 != 9223372036854775808ULL || converted != 18446744073709551616.0;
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
extern inline int emitted(void) { return 3; }
inline int declared_later(void) { return 4; }
extern int declared_later(void);
static inline int local_value(void) { return 5; }
int main(void) {
    int (*p)(void) = shared;
    return p() != 7 || emitted() != 3 || declared_later() != 4 || local_value() != 5;
}
"""
        inline_provider = b"int shared(void) { return 7; }"
        for user_cc, provider_cc in ((compiler, gcc), (gcc, compiler)):
            user_flags = ["-x", "c"] if user_cc == gcc else []
            provider_flags = ["-x", "c"] if provider_cc == gcc else []
            succeeded([user_cc, *user_flags, "-std=c11", "-c", "-", "-o", first], source=inline_user)
            succeeded([provider_cc, *provider_flags, "-std=c11", "-c", "-", "-o", second], source=inline_provider)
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
        succeeded([compiler, "-std=c23", "-", "-o", binary], source=br"""
int main(void) { int n = 3; int a[n] = {}; return a[0] + a[1] + a[2]; }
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
        c90_vla = b"int f(int n) { int values[n]; return sizeof values; }"
        succeeded([compiler, "-std=c90", "-fsyntax-only", "-"], source=c90_vla)
        rejected = command([compiler, "-std=c90", "-pedantic-errors", "-fsyntax-only", "-"], source=c90_vla)
        assert rejected.returncode != 0
        invalid_goto = b"int f(int n) { goto inside; { int a[n]; inside: return a[0]; } }"
        assert command([compiler, "-std=c11", "-c", "-", "-o", root / "invalid.o"],
                       source=invalid_goto).returncode != 0
    print("mcc smoke tests passed")


def suite(compiler, directory):
    def case(source):
        try:
            with tempfile.TemporaryDirectory(prefix="mcc-case-") as tmp:
                binary = Path(tmp) / "program"
                flags = ["-std=c11", "-pedantic-errors"]
                result = command([compiler, *flags, source, "-lm", "-o", binary])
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
    args = parser.parse_args()
    compiler = args.compiler.resolve()
    if args.suite:
        return not suite(compiler, args.suite.resolve())
    smoke(compiler)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
