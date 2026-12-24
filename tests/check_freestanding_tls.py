#!/usr/bin/env python3
"""Run C11 thread-local objects in a libc-free Linux static executable."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

STARTUP = {
    "aarch64": """.text
.global _start
_start:
 mov x0, sp
 bl freestanding_start
 mov x8, #93
 svc #0
.global set_thread_pointer
set_thread_pointer:
 msr tpidr_el0, x0
 mov x0, #0
 ret
""",
    "x86_64": """.text
.global _start
_start:
 movq %rsp, %rdi
 call freestanding_start
 movl %eax, %edi
 movl $60, %eax
 syscall
.global set_thread_pointer
set_thread_pointer:
 movq %rdi, %rsi
 movl $0x1002, %edi
 movl $158, %eax
 syscall
 ret
""",
}


def run(command):
    result = subprocess.run([str(x) for x in command], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"{command[0]} returned {result.returncode}:\n{result.stdout}{result.stderr}")
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", type=Path)
    parser.add_argument("--target", choices=STARTUP, default=platform.machine())
    parser.add_argument("--assembler", type=Path, default=os.environ.get("MCC_FREESTANDING_AS"))
    parser.add_argument("--linker", default=os.environ.get("MCC_FREESTANDING_LD"))
    parser.add_argument("--reference", type=Path,
                        help="compile the provider translation unit with this native compiler")
    args = parser.parse_args()
    if args.target not in STARTUP:
        print("Linux target unavailable")
        return 77
    if not args.linker:
        if args.target != platform.machine():
            print("cross-linker unavailable; set MCC_FREESTANDING_LD")
            return 77
        args.linker = shutil.which("ld")
    compiler = args.compiler.resolve()
    assembler = args.assembler.resolve() if args.assembler else compiler.parent / "mas"
    if not args.linker or not assembler.is_file():
        print("assembler or linker unavailable; set MCC_FREESTANDING_AS and MCC_FREESTANDING_LD")
        return 77
    root = Path(__file__).resolve().parent
    try:
        with tempfile.TemporaryDirectory(prefix="mcc-freestanding-tls-") as tmp:
            directory = Path(tmp)
            objects = []
            startup = directory / "start.s"
            startup.write_text(STARTUP[args.target])
            startup_object = directory / "start.o"
            run([assembler, f"--target={args.target}-linux-gnu", "-o", startup_object, startup])
            objects.append(startup_object)
            for name in ("bootstrap", "program", "provider"):
                obj = directory / f"{name}.o"
                reference = args.reference and name == "provider"
                selected = args.reference.resolve() if reference else compiler
                options = [] if reference else [f"--target={args.target}-linux-gnu"]
                run([selected, *options, "-std=c11", "-pedantic-errors", "-ffreestanding", "-c",
                     root / f"freestanding-tls-{name}.c", "-o", obj])
                objects.append(obj)
            executable = directory / "test"
            run([args.linker, "-static", "-e", "_start", "-o", executable, *objects])
            headers = run(["readelf", "-h", "-l", executable])
            if ("EXEC (Executable file)" not in headers or " TLS " not in headers or
                    "INTERP" in headers or run(["nm", "-u", executable]).strip()):
                raise RuntimeError("expected static ET_EXEC, TLS segment and no undefined symbols")
            run([executable, "argument", "second argument"])
    except (OSError, RuntimeError) as error:
        print(error)
        return 1
    print(f"{args.target}: initialized, zeroed, aligned and cross-unit TLS passed without libc")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
