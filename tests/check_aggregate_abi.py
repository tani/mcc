#!/usr/bin/env python3
"""Check C11 aggregate arguments and returns across translation units."""
import argparse
import random
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


CASES = (
    ("float a;", ("a",), False),
    ("float a,b;", ("a", "b"), False),
    ("float a,b,c;", ("a", "b", "c"), False),
    ("float a,b,c,d;", ("a", "b", "c", "d"), False),
    ("double a,b;", ("a", "b"), False),
    ("double a,b,c,d;", ("a", "b", "c", "d"), False),
    ("float a[3];", ("a[0]", "a[1]", "a[2]"), False),
    ("struct { float x,y; } a; float b;", ("a.x", "a.y", "b"), False),
    ("union { float x,y; } a; float b;", ("a.x", "b"), False),
    ("struct { double x,y; } a; double b;", ("a.x", "a.y", "b"), False),
    ("float _Complex a;", ("a",), True),
    ("float _Complex a,b;", ("a", "b"), True),
    ("double _Complex a;", ("a",), True),
    ("struct { float _Complex a; } x; float _Complex y;", ("x.a", "y"), True),
    ("float _Complex z; float a;", ("z", "a"), ("z",)),
    ("float a; float _Complex z;", ("a", "z"), ("z",)),
    ("double _Complex z; double a;", ("z", "a"), ("z",)),
    ("double _Complex z; int a;", ("z", "a"), ("z",)),
    ("long double _Complex a;", ("a",), True),
    ("long double _Complex a,b;", ("a", "b"), True),
    ("long double a;", ("a",), False),
    ("long double a,b;", ("a", "b"), False),
    ("long double a,b,c,d;", ("a", "b", "c", "d"), False),
    ("_Alignas(32) double a; double b;", ("a", "b"), False),
    ("struct { double a; } x[2];", ("x[0].a", "x[1].a"), False),
    ("int a; double b;", ("a", "b"), False),
    ("float a; int b; double c;", ("a", "b", "c"), False),
    ("struct { double x; int y; } a; long b;", ("a.x", "a.y", "b"), False),
)


def add_variadic_cases(header, provider, client):
    """Generate by-value returns and variadic aggregates after register exhaustion."""
    rng = random.Random(168402)
    choices = (("signed char", "scalar"), ("short", "scalar"), ("int", "scalar"),
               ("long", "scalar"), ("float", "scalar"), ("double", "scalar"),
               ("long double", "scalar"), ("float _Complex", "complex"),
               ("double _Complex", "complex"), ("float", "array"), ("double", "array"))
    for index in range(64):
        fields, initializers, checks, updated, increments = [], [], [], [], []
        for member in range(rng.randrange(1, 6)):
            kind, shape = rng.choice(choices)
            name = f"f{member}"
            alignment = "_Alignas(32) " if index % 13 == 0 and member == 0 else ""
            fields.append(f"{alignment}{kind} {name}" + ("[2]" if shape == "array" else "") + ";")
            for element in range(2 if shape == "array" else 1):
                field = name + (f"[{element}]" if shape == "array" else "")
                value = member * 2 + element + 2
                before = f"({value}+{value + 1}*I)" if shape == "complex" else str(value)
                after = f"({value + 1}+{value + 2}*I)" if shape == "complex" else str(value + 1)
                initializers.append(f"t.{field}={before};")
                checks.append(f"t.{field}!={before}")
                updated.append(f"t.{field}!={after}")
                increments.append(f"t.{field}+=" + ("1+I;" if shape == "complex" else "1;"))
        typ = f"V{index}"
        check = " || ".join(checks)
        copy_check = " || ".join(item.replace("t.", "u.") for item in checks)
        header.append(f"typedef struct {{ {' '.join(fields)} }} {typ};")
        header.append(f"{typ} variadic_mutate{index}({typ}, int); int variadic_check{index}(int,...);")
        provider.append(f"{typ} variadic_mutate{index}({typ} t,int marker) {{ "
                        f"if(marker!=31 || {check}) return ({typ}){{0}}; "
                        f"{' '.join(increments)} return t; }}")
        integer_checks = " ".join(f"if(va_arg(a,int)!={i})fail=1;" for i in range(1, 9))
        float_checks = " ".join(f"if(va_arg(a,double)!={i}.0)fail=1;" for i in range(1, 10))
        provider.append(f"int variadic_check{index}(int marker,...) {{ va_list a,b; "
                        f"va_start(a,marker); int fail=marker!=31; {integer_checks} {float_checks} "
                        f"va_copy(b,a); {typ} t=va_arg(a,{typ}); if({check})fail=1; "
                        f"{typ} u=va_arg(b,{typ}); if({copy_check})fail=1; "
                        "if(va_arg(a,int)!=47 || va_arg(b,int)!=47)fail=1; "
                        "va_end(a); va_end(b); return fail; }")
        prefix = ",".join([*(str(i) for i in range(1, 9)), *(f"{i}.0" for i in range(1, 10))])
        client.append(f"{{ {typ} t={{0}}; {' '.join(initializers)} "
                      f"if(variadic_check{index}(31,{prefix},t,47)) "
                      f'{{ printf("variadic case={index}\\n"); return 1; }} '
                      f"t=variadic_mutate{index}(t,31); if({' || '.join(updated)}) "
                      f'{{ printf("variadic return case={index}\\n"); return 1; }} }}')


def write_sources(directory):
    header = ["#include <complex.h>"]
    provider = ['#include "aggregate_cases.h"', "#include <stdarg.h>"]
    client = ['#include "aggregate_cases.h"', "#include <stdio.h>",
              "static int old_calls; static int old_callback(int x) { ++old_calls; return x*x; }",
              "int main(void) {"]
    for index, (fields, members, complex_values) in enumerate(CASES):
        header.append(f"typedef struct {{ {fields} }} T{index};")
        for count in (0, 4, 8):
            arguments = ", ".join([*(f"int i{n}" for n in range(count)),
                                   *(f"double d{n}" for n in range(count)),
                                   f"T{index} x", "int tail", "double z"])
            name = f"f{index}_{count}"
            header.append(f"T{index} {name}({arguments});")
            checks = " || ".join([*(f"i{n}!={n + 1}" for n in range(count)),
                                  *(f"d{n}!={n + 1}.25" for n in range(count)),
                                  "tail!=37", "z!=5.5"])
            provider.append(f"T{index} {name}({arguments}) {{ if ({checks}) {{ x.{members[0]}=99; return x; }}")
            for n, member in enumerate(members):
                is_complex = complex_values is True or isinstance(complex_values, tuple) and member in complex_values
                increment = f"({n + 1} + {n + 2} * I)" if is_complex else str(n + 1)
                provider.append(f" x.{member} += {increment};")
            provider.append(" return x; }")
            client.append(f"{{ T{index} x = {{0}};")
            for n, member in enumerate(members):
                is_complex = complex_values is True or isinstance(complex_values, tuple) and member in complex_values
                value = f"({n + 2} + {n + 4} * I)" if is_complex else str(n + 2)
                client.append(f" x.{member} = {value};")
            actual = ", ".join([*(str(n + 1) for n in range(count)),
                                *(f"{n + 1}.25" for n in range(count)), "x", "37", "5.5"])
            client.append(f" T{index} y = {name}({actual});")
            comparisons = []
            for n, member in enumerate(members):
                is_complex = complex_values is True or isinstance(complex_values, tuple) and member in complex_values
                value = f"({2*n + 3} + {2*n + 6} * I)" if is_complex else str(2*n + 3)
                comparisons.append(f"y.{member} != {value}")
            client.append(f' if ({" || ".join(comparisons)}) {{ printf("case={index} prefix={count}\\n"); return 1; }} }}')
    header.extend(("int old_vla_abi();", "int old_boundary_abi();"))
    header.extend(("int plain_char_arg(char);", "char plain_char_return(int);",
                   "int plain_char_stack(int,int,int,int,int,int,int,int,char);",
                   "int old_plain_char();"))
    provider.extend(("int plain_char_arg(char x) { return x; }",
                     "char plain_char_return(int x) { return (char)x; }",
                     "int plain_char_stack(int a,int b,int c,int d,int e,int f,int g,int h,char x) { "
                     "return a==1 && b==2 && c==3 && d==4 && e==5 && f==6 && g==7 && h==8 ? x : 999; }",
                     "int old_plain_char(x) char x; { return x; }"))
    provider.append("int old_vla_abi(n, a, b, fn, value) int n; int a[1][n++]; "
                    "int b[1][n++]; int fn(int); float value; { "
                    "return n*1000 + a[0][0]*100 + b[0][0]*10 + fn(3) + "
                    "(int)(value*4) + (int)(sizeof a[0]/sizeof(int))*10 + "
                    "(int)(sizeof b[0]/sizeof(int)); }")
    provider.append("int old_boundary_abi(a,b,c,d,e,f,g,h,i,j,k,l,"
                    "f0,f1,f2,f3,f4,f5,f6,f7,f8,f9,z,n,v,fn) "
                    "signed char a; unsigned char b; short c; unsigned short d; _Bool e; "
                    "int f,g,h,i,j,k,l; float f0,f1,f2,f3,f4,f5,f6,f7,f8,f9; "
                    "float _Complex z; int n; int (*v)[n]; int fn(); { "
                    "int fail=0; "
                    "if(a!=-128 || b!=255 || c!=-32768 || d!=65535 || e!=1) fail|=1; "
                    "if(f!=-100001 || g!=100002 || h!=-100003 || i!=100004 || "
                    "j!=-100005 || k!=100006 || l!=-100007) fail|=2; "
                    "if(f0!=-0.5f || f1!=1.25f || f2!=-2.5f || f3!=3.75f || "
                    "f4!=-4.5f || f5!=5.25f || f6!=-6.5f || f7!=7.75f || "
                    "f8!=-8.5f || f9!=9.25f) fail|=4; "
                    "if(z!=(-0.5f+2.0f*I)) fail|=8; "
                    "if(v[1][2]!=6 || fn(7)!=49) fail|=16; return fail; }")
    client.append("{ int a[1][4]={{2}}, b[1][5]={{3}}; int (*indirect)()=old_vla_abi; "
                  "if (old_vla_abi(4,a,b,old_callback,1.5f)!=6290 || "
                  "indirect(4,a,b,old_callback,1.5f)!=6290 || old_calls!=2) "
                  "{ puts(\"old VLA ABI\"); return 1; } }")
    boundary_args = ("(signed char)-128,(unsigned char)255,(short)-32768,"
                     "(unsigned short)65535,(_Bool)1,-100001,100002,-100003,"
                     "100004,-100005,100006,-100007,-0.5f,1.25f,-2.5f,3.75f,"
                     "-4.5f,5.25f,-6.5f,7.75f,-8.5f,9.25f,(-0.5f+2.0f*I),"
                     "3,values,old_callback")
    client.append("{ int values[2][3]={{1,2,3},{4,5,6}}; "
                  "int (*indirect)()=old_boundary_abi; "
                  f"int direct=old_boundary_abi({boundary_args}); "
                  f"int via_pointer=indirect({boundary_args}); "
                  "if(direct || via_pointer) { printf(\"old boundary ABI %d %d\\n\", "
                  "direct,via_pointer); return 1; } }")
    client.append("{ int (*indirect)(char)=plain_char_arg; int (*old_indirect)()=old_plain_char; "
                  "for (int i=0; i<256; i++) { char x=(char)(unsigned char)i; int expected=x; "
                  "if (plain_char_arg(x)!=expected || indirect(x)!=expected || "
                  "plain_char_return(i)!=x || plain_char_stack(1,2,3,4,5,6,7,8,x)!=expected || "
                  "old_plain_char(x)!=expected || old_indirect(x)!=expected) "
                  "{ printf(\"plain char ABI %d\\n\", i); return 1; } } }")
    add_variadic_cases(header, provider, client)
    client.append("return 0; }")
    for name, lines in (("aggregate_cases.h", header), ("provider.c", provider), ("client.c", client)):
        (directory / name).write_text("\n".join(lines) + "\n")


def run(command):
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode:
        print(f"FAIL {command[0]}: exit {result.returncode}\n{result.stdout}{result.stderr}")
        return False
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--runner", type=Path)
    args = parser.parse_args()
    compiler = str(args.compiler.resolve())
    reference = str(args.reference.resolve()) if args.reference else None
    runner = [str(args.runner.resolve())] if args.runner else []
    with TemporaryDirectory(prefix="mcc-aggregate-abi-") as temp:
        directory = Path(temp)
        write_sources(directory)
        combinations = [(compiler, compiler)]
        if reference:
            combinations += [(compiler, reference), (reference, compiler)]
        for index, (provider_compiler, client_compiler) in enumerate(combinations):
            provider, client, program = (directory / f"provider-{index}.o", directory / f"client-{index}.o",
                                         directory / f"program-{index}")
            provider_options = ["-O2"] if provider_compiler == reference else []
            client_options = ["-O2"] if client_compiler == reference else []
            commands = [
                [provider_compiler, "-std=c11", "-pedantic-errors", *provider_options, "-c", str(directory / "provider.c"), "-o", str(provider)],
                [client_compiler, "-std=c11", "-pedantic-errors", *client_options, "-c", str(directory / "client.c"), "-o", str(client)],
                [compiler, str(provider), str(client), "-o", str(program)],
                [*runner, str(program)],
            ]
            for command in commands:
                if not run(command):
                    return 1
    print(f"{len(CASES) * 3} aggregate, 64 variadic aggregate, 2 old-style and 256 plain-char ABI cases "
          f"passed across {len(combinations)} compiler combinations")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
