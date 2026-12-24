#!/usr/bin/env python3
"""Check equivalence of UTF-8 and universal names in C11 identifiers."""
import argparse
from pathlib import Path
import subprocess


def escaped(value):
    return f"\\u{value:04x}" if value <= 0xffff else f"\\U{value:08x}"


def run(compiler, target, source):
    return subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                           "-pedantic-errors", "-fsyntax-only", "-"],
                          input=source, capture_output=True)


# C11 N1570 Annex D.1 and D.2.  The adjacent points exercise transitions
# into and out of each allowed range and each initial-position restriction.
ALLOWED_RANGES = (
    (0x00a8,0x00a8), (0x00aa,0x00aa), (0x00ad,0x00ad), (0x00af,0x00af),
    (0x00b2,0x00b5), (0x00b7,0x00ba), (0x00bc,0x00be), (0x00c0,0x00d6),
    (0x00d8,0x00f6), (0x00f8,0x00ff), (0x0100,0x167f), (0x1681,0x180d),
    (0x180f,0x1fff), (0x200b,0x200d), (0x202a,0x202e), (0x203f,0x2040),
    (0x2054,0x2054), (0x2060,0x206f), (0x2070,0x218f), (0x2460,0x24ff),
    (0x2776,0x2793), (0x2c00,0x2dff), (0x2e80,0x2fff), (0x3004,0x3007),
    (0x3021,0x302f), (0x3031,0x303f), (0x3040,0xd7ff), (0xf900,0xfd3d),
    (0xfd40,0xfdcf), (0xfdf0,0xfe44), (0xfe47,0xfffd),
) + tuple((plane << 16, (plane << 16) + 0xfffd) for plane in range(1,15))
INITIAL_FORBIDDEN = ((0x0300,0x036f), (0x1dc0,0x1dff),
                     (0x20d0,0x20ff), (0xfe20,0xfe2f))


def contains(ranges, point):
    return any(first <= point <= last for first, last in ranges)


def boundary_points():
    points = set()
    for first, last in ALLOWED_RANGES + INITIAL_FORBIDDEN:
        points.update((first-1, first, last, last+1))
    points.update((0x07ff, 0x0800, 0xffff, 0x10000, 0x10ffff))
    # UTF-8 cannot encode surrogate code points; malformed forms are tested
    # separately below.  Other boundary points are valid Unicode scalars.
    return sorted(p for p in points if p >= 0xa0 and not 0xd800 <= p <= 0xdfff)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    compiler = str(parser.parse_args().compiler.resolve())
    combining = (0x0300, 0x036f, 0x1dc0, 0x1dff, 0x20d0, 0x20ff, 0xfe20, 0xfe2f)
    disallowed = (0x00a0, 0x1680, 0x200e, 0x2190, 0xfffe, 0xf0000)
    allowed = (0x00a8, 0x00aa, 0x00af, 0x00b2, 0x03b1, 0x10400, 0xefffd)
    malformed = (b"\x80", b"\xbf", b"\xc0\x80", b"\xc1\xbf", b"\xc2",
                 b"\xc2A", b"\xe0\x9f\xbf", b"\xe2\x82", b"\xed\xa0\x80",
                 b"\xf0\x8f\xbf\xbf", b"\xf4\x90\x80\x80", b"\xf5\x80\x80\x80")
    spelling_source = r"""#define RAW(x) #x
#define EXPAND(x) RAW(x)
#define α 41
#define CAT(a,b) a ## b
#define α_tail 31
RAW(\u03b1) RAW(α) RAW(3\u03b1) RAW(\U00010400) EXPAND(\u03b1)
CAT(\u03b1,_tail) CAT(α,_tail)
""".encode()
    spelling_expected = '"\\u03b1" "α" "3\\u03b1" "\\U00010400" "41"\n31 31\n'.encode()
    cases = 0
    for target in ("aarch64", "x86_64"):
        result = subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                                 "-pedantic-errors", "-E", "-P", "-"],
                                input=spelling_source, capture_output=True)
        if result.returncode or result.stdout != spelling_expected:
            print(f"{target}: original UCN spelling: {result.stdout!r}, {result.stderr!r}")
            return 1
        cases += 1
        phase_source = (b'#define RAW(x) #x\n#define FORWARD(x) x\n'
                        b'#line 300 "logical.c"\nFORWARD(\n__LINE__)\n'
                        b'RAW(\\u03\\\nb1)\n')
        phase_expected = b'301\n"\\u03b1"\n'
        phase = subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                                "-pedantic-errors", "-E", "-P", "-"],
                               input=phase_source, capture_output=True)
        if phase.returncode or phase.stdout != phase_expected:
            print(f"{target}: spliced UCN or logical line: {phase.stdout!r}, {phase.stderr!r}")
            return 1
        cases += 1
        # A pp-number is not an identifier: C11 6.4.8 permits a UCN as an
        # identifier-nondigit without applying Annex D's identifier rule.
        for ucn in (r"\u0024", r"\u0040", r"\u0060", r"\u00a0", r"\u1680",
                    r"\u200e", r"\u2190", r"\U000f0000"):
            source = f'#define S(x) #x\nconst char *p = S(1{ucn});\n'.encode()
            result = run(compiler, target, source)
            if result.returncode:
                print(f"{target}: legal pp-number UCN {ucn}: {result.stderr!r}")
                return 1
            pp = subprocess.run([compiler, f"--target={target}-linux-gnu", "-std=c11",
                                 "-pedantic-errors", "-E", "-P", "-"],
                                input=source, capture_output=True)
            if pp.returncode or f'"1{ucn}"'.encode() not in pp.stdout:
                print(f"{target}: pp-number spelling {ucn}: {pp.stdout!r}, {pp.stderr!r}")
                return 1
            cases += 1
        for ucn in (r"\u0001", r"\u009f", r"\ud800", r"\U00110000"):
            source = f'#define S(x) #x\nconst char *p = S(1{ucn});\n'.encode()
            result = run(compiler, target, source)
            if result.returncode == 0 or b"invalid universal character" not in result.stderr:
                print(f"{target}: invalid pp-number UCN {ucn}: {result.stderr!r}")
                return 1
            cases += 1
        for point in combining:
            raw = chr(point)
            for spelling in (raw, escaped(point)):
                result = run(compiler, target, f"int {spelling}x;\n".encode())
                if result.returncode == 0 or b"invalid universal character" not in result.stderr:
                    print(f"{target}: U+{point:04X} accepted at start: {result.stderr!r}")
                    return 1
                cases += 1
            # A combining character after an initial identifier character is valid.
            source = f"int x{raw}; extern int x{escaped(point)};\n".encode()
            result = run(compiler, target, source)
            if result.returncode:
                print(f"{target}: valid noninitial U+{point:04X}: {result.stderr!r}")
                return 1
            cases += 1
        for point in disallowed:
            for spelling in (chr(point), escaped(point)):
                for prefix in ("", "x"):
                    result = run(compiler, target, f"int {prefix}{spelling};\n".encode())
                    if result.returncode == 0 or b"invalid universal character" not in result.stderr:
                        print(f"{target}: disallowed U+{point:04X}: {result.stderr!r}")
                        return 1
                    cases += 1
        for point in allowed:
            raw, ucn = chr(point), escaped(point)
            source = (f"#define {raw} 17\n#if {ucn} != 17\n#error identifier mismatch\n#endif\n"
                      f"int x{ucn}; extern int x{raw};\n").encode()
            result = run(compiler, target, source)
            if result.returncode:
                print(f"{target}: valid U+{point:04X}: {result.stderr!r}")
                return 1
            cases += 1
        for point in boundary_points():
            raw, ucn = chr(point), escaped(point)
            for prefix in ("", "x"):
                valid = contains(ALLOWED_RANGES, point) and (
                    bool(prefix) or not contains(INITIAL_FORBIDDEN, point))
                if valid:
                    # Redeclaration and typedef use also verify both spellings
                    # designate the same identifier, not merely legal tokens.
                    source = f"typedef int {prefix}{raw}z; {prefix}{ucn}z value;\n".encode()
                    result = run(compiler, target, source)
                    if result.returncode:
                        print(f"{target}: legal boundary U+{point:04X}, prefix {prefix!r}: {result.stderr!r}")
                        return 1
                    cases += 1
                else:
                    for spelling in (raw, ucn):
                        source = f"int {prefix}{spelling}z;\n".encode()
                        result = run(compiler, target, source)
                        if result.returncode == 0 or b"invalid universal character" not in result.stderr:
                            print(f"{target}: illegal boundary U+{point:04X}, prefix {prefix!r}: {result.stderr!r}")
                            return 1
                        cases += 1
        for bad in malformed:
            result = run(compiler, target, b"int x" + bad + b";\n")
            if result.returncode == 0 or b"invalid UTF-8 in identifier" not in result.stderr:
                print(f"{target}: malformed UTF-8 {bad!r}: {result.stderr!r}")
                return 1
            cases += 1
    print(f"{cases} UTF-8 and universal-name identifier cases passed across both targets")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
