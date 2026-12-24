#!/usr/bin/env python3
"""Check computed C11 include operands using generated local headers."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


NAMES = (
    "simple.h", "sub/nested.h", "x-y.h", "x+y.h", "@name:part.h",
    "square[2].h", "dollar$.h", "hash#file.h", "less<than.h",
    "percent%:file.h", "di<:graph.h",
)
TEMPLATES = (
    "#define H <{name}>\n#include H\n#undef H",
    '#define H "{name}"\n#include H\n#undef H',
    "#define H <{name}>\n#include ID(H)\n#undef H",
    "#include WRAP({name})",
    "#include EXPAND_STRING({name})",
    "#define H <{name}>\n#include EMPTY H EMPTY\n#undef H",
    "#include CHOOSE({name},ignored)",
    "#include FIRST(<{name}>,unused)",
    "#define HEADER_0 <{name}>\n#include CONCAT(HEADER_,0)\n#undef HEADER_0",
)
DEFINITIONS = (
    "#define ID(x) x", "#define WRAP(x) <x>", "#define STRING(x) #x",
    "#define EXPAND_STRING(x) STRING(x)", "#define EMPTY",
    "#define CHOOSE(x,y) <x>", "#define FIRST(x,...) x",
    "#define CONCAT(a,b) a ## b",
)
INVALID = (
    "#define H <simple.h>\n#include H trailing\n",
    '#define H "simple.h"\n#include H trailing\n',
    "#define H <simple.h\n#include H\n",
    "#define H nothing\n#include H\n",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    compiler = str(parser.parse_args().compiler.resolve())
    with TemporaryDirectory(prefix="mcc-include-macro-") as directory:
        root = Path(directory)
        source = root / "include-cases.c"
        lines = list(DEFINITIONS)
        expected = []
        for index, name in enumerate(NAMES):
            header = root / name
            header.parent.mkdir(parents=True, exist_ok=True)
            marker = f"MCC_HEADER_MARK_{index}"
            header.write_text(marker + "\n", encoding="utf-8")
            for template in TEMPLATES:
                lines.append(template.format(name=name))
                expected.append(marker)
        source.write_text("\n".join(lines) + "\n", encoding="utf-8")
        (root / "sibling.h").write_text("WRONG_SIBLING\n", encoding="utf-8")
        (root / "sub" / "sibling.h").write_text("MCC_NESTED_SIBLING\n", encoding="utf-8")
        (root / "sub" / "driver.h").write_text(
            '#define NESTED_HEADER "sibling.h"\n#line 240 "virtual/location.h"\n'
            '#include NESTED_HEADER\n__LINE__\n', encoding="utf-8")
        for target in ("aarch64", "x86_64"):
            command = [compiler, f"--target={target}-linux-gnu", "-std=c11",
                       "-pedantic-errors", "-E", "-P", "-I", directory]
            result = subprocess.run([*command, str(source)], capture_output=True, text=True)
            if result.returncode or result.stdout.split() != expected:
                print(f"{target}: computed include mismatch: {result.stderr}")
                actual = result.stdout.split()
                for index, (got, want) in enumerate(zip(actual, expected)):
                    if got != want:
                        print(f"case {index}: got {got}, expected {want}")
                        break
                print(f"got {len(actual)} markers, expected {len(expected)}")
                return 1
            for index, invalid in enumerate(INVALID):
                result = subprocess.run([*command, "-"], input=invalid,
                                        capture_output=True, text=True)
                if result.returncode == 0:
                    print(f"{target}: invalid include case {index} was accepted")
                    return 1
            nested = subprocess.run([*command, "-"], input="#include <sub/driver.h>\n",
                                    capture_output=True, text=True)
            if nested.returncode or nested.stdout.split() != ["MCC_NESTED_SIBLING", "241"]:
                print(f"{target}: nested include or #line mismatch: {nested.stdout!r} {nested.stderr!r}")
                return 1
    print(f"{len(expected)} computed includes, nested #line and {len(INVALID)} diagnostics per target passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
