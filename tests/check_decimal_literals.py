#!/usr/bin/env python3
"""Check decimal floating literals against exact integer rounding for both targets."""
import argparse
from fractions import Fraction
from pathlib import Path
from random import Random
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def power_of_two(exponent):
    return Fraction(1 << exponent, 1) if exponent >= 0 else Fraction(1, 1 << -exponent)


def parse_decimal(text):
    mantissa, marker, exponent_text = text.partition("e")
    exponent = int(exponent_text) if marker else 0
    if "." in mantissa:
        whole, fraction = mantissa.split(".")
    else:
        whole, fraction = mantissa, ""
    digits = (whole + fraction) or "0"
    value = Fraction(int(digits), 10 ** len(fraction))
    if exponent >= 0:
        return value * (10 ** exponent)
    return value / (10 ** -exponent)


def round_bits(text, precision, bias, fmt):
    value = parse_decimal(text)
    if not value:
        return 0
    negative = value < 0
    value = abs(value)
    exponent = value.numerator.bit_length() - value.denominator.bit_length()
    while value < power_of_two(exponent):
        exponent -= 1
    while value >= power_of_two(exponent + 1):
        exponent += 1
    minimum_normal = 1 - bias
    maximum_normal = bias
    minimum_subnormal = minimum_normal - precision + 1
    unit = minimum_subnormal if exponent < minimum_normal else exponent - precision + 1
    scaled = value / power_of_two(unit)
    significand, remainder = divmod(scaled.numerator, scaled.denominator)
    if 2 * remainder > scaled.denominator or (
        2 * remainder == scaled.denominator and significand & 1
    ):
        significand += 1
    if significand >= 1 << precision:
        significand >>= 1
        exponent += 1
    if exponent > maximum_normal:
        if fmt == "f":
            bits = 0xFF << 23
        elif fmt == "d":
            bits = 0x7FF << 52
        elif fmt == "L16":
            bits = 0x7FFF << 112
        else:
            bits = (0x7FFF << 64) | (1 << 63)
        if negative:
            bits |= 1 << {"f": 31, "d": 63, "L16": 127, "L10": 79}[fmt]
        return bits
    biased = 0 if significand < 1 << (precision - 1) else exponent + bias
    if fmt == "f":
        bits = (biased << 23) | (significand & ((1 << 23) - 1))
        return bits | ((1 << 31) if negative else 0)
    if fmt == "d":
        bits = (biased << 52) | (significand & ((1 << 52) - 1))
        return bits | ((1 << 63) if negative else 0)
    if fmt == "L16":
        bits = (biased << 112) | (significand & ((1 << 112) - 1))
        return bits | ((1 << 127) if negative else 0)
    low = significand & ((1 << 64) - 1)
    high = biased | (0x8000 if negative else 0)
    return (high << 64) | low


def literals():
    rng = Random(20261225)
    values = []
    for _ in range(180):
        count = rng.randrange(1, 90)
        digits = "".join(rng.choice("0123456789") for _ in range(count))
        if all(digit == "0" for digit in digits):
            digits = "1" + digits[1:]
        point = rng.randrange(len(digits) + 1)
        if point == 0:
            mantissa = "0." + digits
        elif point == len(digits):
            mantissa = digits + ".0"
        else:
            mantissa = digits[:point] + "." + digits[point:]
        exponent = rng.choice((0, 0, rng.randint(-340, 340), rng.randint(-17000, 17000)))
        values.append(f"{mantissa}e{exponent}" if exponent else mantissa)
    values.extend((
        "0.0", "1.0", "1.5", "0.1", "1.", ".5", "1e0", "1e9999", "1e-9999",
        "0." + "0" * 400 + "1", "9" * 400 + ".0", "1." + "0" * 255 + "1",
    ))
    return values


def compile_source(compiler, target, directory, values):
    lines = []
    for index, value in enumerate(values):
        lines.append(f"float dec_f_{index} = {value}f;")
        lines.append(f"double dec_d_{index} = {value};")
        lines.append(f"long double dec_l_{index} = {value}L;")
    source = directory / f"decimal-{target}.c"
    assembly = directory / f"decimal-{target}.s"
    source.write_text("\n".join(lines) + "\n")
    result = subprocess.run(
        [str(compiler), f"--target={target}", "-std=c11", "-S", "-o", assembly, source],
        capture_output=True, text=True, timeout=60,
    )
    if result.returncode:
        raise RuntimeError(result.stderr or f"compiler exit {result.returncode}")
    return assembly.read_text()


def check_target(compiler, target, directory, values):
    assembly = compile_source(compiler, target, directory, values)
    formats = {
        "f": ("f", 24, 127, "long"),
        "d": ("d", 53, 1023, "quad"),
        "l": ("L16" if target.startswith("aarch64") else "L10",
              113 if target.startswith("aarch64") else 64,
              16383, "quad"),
    }
    for prefix, (fmt, precision, bias, directive) in formats.items():
        pattern = re.compile(
            rf"^dec_{prefix}_(\d+):\s*\n\s*\.{directive}\s+([0-9]+)"
            + (r",\s*([0-9]+)" if prefix == "l" else ""),
            re.MULTILINE,
        )
        seen = {}
        for match in pattern.finditer(assembly):
            index = int(match.group(1))
            low = int(match.group(2))
            high = int(match.group(3)) if prefix == "l" else 0
            seen[index] = (low, high)
        if len(seen) != len(values):
            raise AssertionError(f"{target} {prefix}: emitted {len(seen)} of {len(values)} constants")
        for index, text in enumerate(values):
            bits = round_bits(text, precision, bias, fmt)
            if prefix == "f":
                expected = (bits, 0)
            elif prefix == "d":
                expected = (bits, 0)
            else:
                expected = (bits & ((1 << 64) - 1), (bits >> 64) & ((1 << 64) - 1))
            if seen[index] != expected:
                raise AssertionError(
                    f"{target} {text}: got {seen[index]}, expected {expected}"
                )


def check_x87_infinity(compiler, directory):
    source = directory / "x87-infinity.c"
    assembly = directory / "x87-infinity.s"
    source.write_text("long double decimal_inf = 1e9999L;\n"
                      "long double hex_inf = 0x1p99999L;\n")
    result = subprocess.run(
        [str(compiler), "--target=x86_64-linux-gnu", "-std=c11", "-S", "-o", assembly, source],
        capture_output=True, text=True, timeout=60,
    )
    if result.returncode:
        raise RuntimeError(result.stderr or f"compiler exit {result.returncode}")
    text = assembly.read_text()
    found = []
    for name in ("decimal_inf", "hex_inf"):
        match = re.search(rf"^{name}:\s*\n\s*\.quad\s+([0-9]+),\s*([0-9]+)", text, re.MULTILINE)
        if not match:
            raise AssertionError(f"x86-64 {name}: missing emitted constant")
        found.append((int(match.group(1)), int(match.group(2))))
    if found[0] != found[1] or found[0] != (1 << 63, 0x7FFF):
        raise AssertionError(f"x86-64 infinity mismatch: decimal={found[0]}, hex={found[1]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    values = literals()
    with TemporaryDirectory(prefix="mcc-decimal-literals-") as directory:
        path = Path(directory)
        for target in ("aarch64-linux-gnu", "x86_64-linux-gnu"):
            check_target(args.compiler.resolve(), target, path, values)
        check_x87_infinity(args.compiler.resolve(), path)
    print(f"{len(values)} decimal literals matched exact rounding for float, double and both long double formats")
    return 0


if __name__ == "__main__":
    sys.exit(main())
