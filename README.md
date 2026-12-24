# mcc

mcc is an ISO C11 compiler for x86-64 and little-endian AArch64 Linux. It
emits GNU-style assembly and uses the built-in `mas` assembler and `mld`
linker in the same process; both also run standalone. Hosted programs use the
target's glibc for standard library functions, while mcc supplies its compiler
runtime and startup objects.

## Build and use

Build on x86-64 or AArch64 Linux with GCC, GNU Make, Bison, Flex, GNU binutils,
glibc development files, and Python 3 for tests. The Nix development shell
supplies these and configures glibc paths (`nix develop path:.`).

```sh
make
printf '#include <stdio.h>\nint main(void) { puts("hello from mcc"); }\n' |
  build/mcc - -o hello
./hello
```

`build/mcc` accepts ISO C11 only: `-std=c11` is the default and
`-std=iso9899:2011` selects the same language. `-pedantic` and
`-pedantic-errors` are accepted for compatibility. C input comes from a `.c`
or `.i` file or stdin (`-`); `-o FILE` names the output.

| Option | Result |
| --- | --- |
| `-E` | Preprocess to stdout by default; `-P` omits line markers. |
| `-fsyntax-only` | Check C source without producing output. |
| `-S` | Compile C to GNU-style assembly (`.s`). |
| `-c` | Compile C or assemble a `.s` file into an ELF64 object (`.o`). |
| `-ffreestanding` | Define `__STDC_HOSTED__` as zero and search only the compiler include directory. |
| No stage option | Link C, assembly, objects, archives (`.a`), or shared libraries (`.so`) into `a.out` by default. |

Executables are PIE by default; use `-no-pie`, `-static`, or `-shared` for other
outputs. Use `-L`, `-l`, `-lm`, `-pthread`, and `-Wl,...` for linking.

### Targets and system files

`mcc`, `mas`, and `mld` default to the build architecture. Select
`--target=x86_64-linux-gnu` or `--target=aarch64-linux-gnu` for either target.
`mcc` uses the target's glibc headers; both `mcc` and `mld` link with its
startup objects and libraries. `-isystem DIR` adds a system header search path.

| Environment variable | Purpose |
| --- | --- |
| `MCC_SYSROOT` | Root for target header and library searches. |
| `MCC_SYSTEM_INCLUDE` | Override the glibc header directory. |
| `MCC_SYSTEM_LIB` | Override the glibc library and startup object directory. |
| `MCC_STATIC_LIB` | Add a search directory for static glibc archives. |
| `MCC_COMPILER_INCLUDE` | Override mcc's bundled header directory (default `include/`). |

Cross-compilation folds `long double` constants using the host's format before
encoding them for the target.

### Runtime

`mcc` and `mld` embed startup objects and `libmccrt.a` for both targets. The
compiler-owned runtime supplies binary128/quad `long double` arithmetic and
conversions, complex arithmetic, integer helpers, floating-point ABI support,
C11 atomics including the `atomic_api` fence and flag functions, `__mcc_memcpy`
for libc-free builds, and the C unwinding routines used by static glibc. The
startup objects initialize hosted and freestanding programs. Other hosted C11
library functions, including I/O, multibyte/wide conversions, `scanf`, `strtod`,
and locale facilities, come from glibc; mcc never interposes on them.

## Assembling and linking

- `mas [-o FILE] INPUT...` assembles GNU-style AArch64 or x86-64 AT&T syntax into an ELF64 object (default `a.o`; `-` reads stdin).
- `mld [--target=TARGET] [OPTIONS] INPUT...` links ELF64 objects with the target's glibc (default `a.out`). It supports `-no-pie`, `-static`, `-shared`, `-L`, `-l`, `-pthread`, `-rpath`, and `-soname`, plus indexed GNU archives and glibc's `INPUT`, `GROUP`, `AS_NEEDED`, and `OUTPUT_FORMAT` directives.

```sh
printf '#include <stdio.h>\nint main(void) { puts("hello from mld"); }\n' |
  build/mcc -S -o hello.s -
build/mas -o hello.o hello.s
build/mld -o hello hello.o
./hello
```

## Validation

```sh
make check
make check-extended
make check-bootstrap
make check-c11-regressions
make check-strict    # requires an upstream c-testsuite checkout
make check-gcc       # pinned GCC 16 profiles
```

`check` exercises the driver, preprocessor, codegen, GCC interoperation, and
the mcc–mas–mld pipeline. `check-extended` compares C11 constraint and execution
cases with GCC across preprocessing, expressions, declarations, initializers,
control flow, atomics, fenv, complex arithmetic, headers, and old-style
functions. `check-bootstrap` builds mcc with GCC, rebuilds twice in strict C11
mode, compares the self-hosted binaries, and reruns the suites.
`check-c11-regressions` runs probes and matrices for constants, conversions,
preprocessing, atomics, complex rational range, UTF-8 identifiers, include
operands, and freestanding TLS. `check-strict` runs the upstream cases with
`-std=c11 -pedantic-errors`. `check-gcc` runs hardening, analyzer, UBSan, ASan,
TSan, and HWASan profiles; select with `GCC_PROFILES='harden analyzer'`.

## Source layout

- [`src/cc/`](src/cc/): driver, Flex scanner, preprocessor, Bison parser, type checking, IR, and assembly backends.
- [`src/as/`](src/as/): assembler and instruction encoders for AArch64 and x86-64.
- [`src/ld/`](src/ld/): linker, ELF/archive input, relocations, and startup/library selection.
- [`src/rt/`](src/rt/): compiler runtime and startup objects built into the compiler and linker.
- [`include/`](include/): bundled compiler headers; [`tests/`](tests/) and [`c-testsuite-extended/`](c-testsuite-extended/): validation scripts and cases.

## Scope

mcc targets ISO C11, hosted and freestanding, on x86-64 and little-endian
AArch64 Linux. GNU extensions, non-C11 dialect modes, inline assembly, and
OpenMP/OpenACC are out of scope. Behavior C11 leaves to the C library or
platform, such as glibc stream buffering, locale data, and file positioning, is
not mcc's subject. See [C11 conformance](docs/c11-conformance.md) for test
evidence and gaps, and [implementation-defined behavior](docs/c11-implementation-defined.md)
for compiler/startup choices.
