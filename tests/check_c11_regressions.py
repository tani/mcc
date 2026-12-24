#!/usr/bin/env python3
"""Run focused C11 conformance probes, including known failing cases."""
import argparse
from pathlib import Path
import shlex
import subprocess
import sys
from tempfile import TemporaryDirectory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--target", choices=("aarch64-linux-gnu", "x86_64-linux-gnu"),
                        help="target for the compiler; configure its sysroot and executable runner separately")
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    probes = (
        "atomic-fenv-trap-mask.c",
        "atomic-fenv-trap-delivery.c",
        "c11-variadic-macro-c11.c",
        "c11-old-vla-bound.c",
        "c11-static-padding-zero.c",
        "c11-tgmath-selection.c",
        "c11-string-token-matrix.c",
        "c11-math-remainder-domain.c",
        "c11-math-required-domain.c",
        "c11-math-pow-boundaries.c",
        "c11-math-atan2-zero.c",
        "c11-math-comparison-boundaries.c",
        "c11-math-decomposition.c",
        "c11-integer-division-library.c",
    )
    failures = 0
    skipped = 0
    with TemporaryDirectory(prefix="mcc-c11-regressions-") as directory:
        if args.target:
            wrapper = Path(directory) / "target-compiler"
            wrapper.write_text("#!/bin/sh\nexec " + shlex.quote(str(args.compiler.resolve())) +
                               " --target=" + args.target + ' "$@"\n')
            wrapper.chmod(0o755)
            args.compiler = wrapper
        for probe in probes:
            output = Path(directory) / Path(probe).stem
            math_probe = probe.startswith(("c11-math-", "c11-tgmath-")) or probe.startswith("atomic-fenv-")
            compile_result = subprocess.run(
                [str(args.compiler.resolve()), "-std=c11", "-pedantic-errors",
                 str(root / "tests" / probe),
                 *(["-lm"] if math_probe else []),
                 "-o", str(output)],
                capture_output=True, text=True,
            )
            if compile_result.returncode:
                print(f"FAIL {probe}: compilation failed", flush=True)
                print(compile_result.stderr, file=sys.stderr, end="")
                failures += 1
                continue
            run_result = subprocess.run([str(output)], capture_output=True, text=True)
            if run_result.returncode == 77:
                print(f"SKIP {probe}: {run_result.stdout.strip()}", flush=True)
                skipped += 1
            elif run_result.returncode:
                print(f"FAIL {probe}: exit status {run_result.returncode}", flush=True)
                if run_result.stdout:
                    print(run_result.stdout, end="", flush=True)
                if run_result.stderr:
                    print(run_result.stderr, file=sys.stderr, end="")
                failures += 1
            else:
                print(f"PASS {probe}", flush=True)
        matrices = (
            "check_aggregate_abi.py",
            "check_utf8_identifiers.py",
            "check_include_macro_headers.py",
            "check_integer_arithmetic_matrix.py",
            "check_pp_integer_model.py",
            "check_complex_rational_range.py",
            "check_decimal_literals.py",
            "check_freestanding_tls.py",
        )
        for name in matrices:
            extra = (["--target", args.target.split("-")[0]]
                     if name == "check_freestanding_tls.py" and args.target else [])
            matrix = subprocess.run([sys.executable, str(root / "tests" / name),
                                     str(args.compiler.resolve()), *extra], capture_output=True, text=True)
            if matrix.returncode == 77:
                print(f"SKIP {name}: {matrix.stdout.strip()}", flush=True)
                skipped += 1
            elif matrix.returncode:
                print(f"FAIL {name}", flush=True)
                print(matrix.stdout + matrix.stderr, end="", flush=True)
                failures += 1
            else:
                print(f"PASS {name}: {matrix.stdout.strip()}", flush=True)
    print(f"{len(probes) + len(matrices) - failures - skipped} passed, {skipped} skipped, {failures} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
