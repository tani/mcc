#!/usr/bin/env python3
"""Check finite double-complex range and accuracy against exact fractions."""
import argparse
from fractions import Fraction
import math
from pathlib import Path
import random
import struct
import subprocess
import tempfile


MAXIMUM = Fraction.from_float(float.fromhex("0x1.fffffffffffffp+1023"))
MINIMUM = Fraction(1, 1 << 1074)


def cases():
    rng = random.Random(0x34411)

    def value():
        if rng.randrange(20) == 0:
            return rng.choice((0, 1, 0x8000000000000000, 0x8000000000000001,
                               0x7fefffffffffffff, 0xffefffffffffffff))
        exponent = rng.choice((0, 1, 2, 3, 1022, 1023, 1024, 2044, 2045, 2046,
                               rng.randrange(2047)))
        return (rng.getrandbits(1) << 63) | (exponent << 52) | rng.getrandbits(52)

    result = []
    for index in range(7000):
        a, b, c, d = (value() for _ in range(4))
        if index % 5 == 0:
            b, d = a, c
        elif index % 5 == 1:
            b, d = a, c ^ 1
        elif index % 5 == 2:
            b = a ^ 1
        if not (c & 0x7fffffffffffffff or d & 0x7fffffffffffffff):
            d = 1
        result.append((a, b, c, d))
    return result


def exact(bits):
    values = [struct.unpack("<d", struct.pack("<Q", value))[0] for value in bits]
    a, b, c, d = map(Fraction.from_float, values)
    denominator = c * c + d * d
    return (a * c - b * d, a * d + b * c,
            (a * c + b * d) / denominator, (b * c - a * d) / denominator)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    args = parser.parse_args()
    source = Path(__file__).with_name("c11-complex-rational-range.c")
    values = cases()
    input_data = b"".join(struct.pack("<4Q", *case) for case in values)
    with tempfile.TemporaryDirectory(prefix="mcc-complex-rational-") as directory:
        binary = Path(directory) / "probe"
        subprocess.run([str(args.compiler.resolve()), "-std=c11", "-pedantic-errors",
                        str(source), "-o", str(binary), "-lm"], check=True)
        result = subprocess.run([str(binary)], input=input_data, capture_output=True, check=True)
    if len(result.stdout) != len(values) * 160:
        raise SystemExit(f"unexpected output length {len(result.stdout)}")
    for index, case in enumerate(values):
        expected = exact(case)
        for mode in range(4):
            offset = index * 160 + mode * 40
            actual = struct.unpack_from("<4d", result.stdout, offset)
            flags = struct.unpack_from("<2I", result.stdout, offset + 32)
            if any(flags):
                operands = " ".join(f"{value:016x}" for value in case)
                raise SystemExit(f"case {index}, rounding {mode}, operands {operands}, flags {flags}")
            for component, (wanted, got) in enumerate(zip(expected, actual)):
                bad = (math.isnan(got) or (abs(wanted) <= MAXIMUM and math.isinf(got)) or
                       (abs(wanted) >= MINIMUM and got == 0))
                if math.isfinite(got) and abs(wanted) <= MAXIMUM:
                    error = abs(Fraction.from_float(got) - wanted)
                    bad |= error > 16 * Fraction.from_float(math.ulp(got))
                if bad:
                    operands = " ".join(f"{value:016x}" for value in case)
                    raise SystemExit(f"case {index}, rounding {mode}, component {component}, "
                                     f"operands {operands}, actual {got.hex()}")
    print(f"{len(values)} finite operand sets, products, quotients and exception flags, four rounding modes")


if __name__ == "__main__":
    main()
