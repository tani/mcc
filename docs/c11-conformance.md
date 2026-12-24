# C11 conformance

The goal is full ISO C11 (N1570) support, hosted and freestanding, for x86-64
and little-endian AArch64 Linux. mcc owns translation, diagnostics, code
generation, the compiler runtime, and startup. Hosted standard library
functions come from the target glibc, and their behavior is outside mcc's
subject except where C11 or the implementation-defined choices in
[c11-implementation-defined.md](c11-implementation-defined.md) require a
compiler or startup decision.

This page summarizes existing evidence and known gaps. It is not a complete
conformance claim.

## Test evidence

Run the local suites with:

```sh
make check
make check-extended
make check-bootstrap
make check-c11-regressions
make check-strict        # when the upstream c-testsuite checkout is present
make check-gcc
```

- `tests/check.py` covers the driver, preprocessing, macros and rescanning,
  trigraphs, header search, diagnostics, C11 types and expressions, volatile
  access, code generation, interoperation with GCC, the link pipeline, C11
  atomics and fences, thread-local storage, VLA, aggregates, bit-fields, old
  style functions, complex arithmetic, and freestanding startup. It runs
  target-specific syntax/codegen checks for both x86-64 and AArch64.
- `c-testsuite-extended/check.py` runs more than 1,000 C11 constraint and
  execution cases against GCC as a reference. Matrices cover integer
  arithmetic and conversions, floating-point evaluation and subnormals,
  complex arithmetic and constants, initializers and designators, old-style
  ABI, string literals and UCN boundaries, translation limits, preprocessing
  integer arithmetic, type specifiers, tgmath selection, atomics, fenv,
  threads, and control flow. It also checks hosted `main` definition
  constraints and IEEE special results in static floating initializers.
- `tests/check_c11_regressions.py` (invoked by `make check-c11-regressions`) runs
  focused probes in `tests/` and the matrices
  `check_integer_arithmetic_matrix.py`, `check_pp_integer_model.py`,
  `check_aggregate_abi.py`, `check_utf8_identifiers.py`,
  `check_include_macro_headers.py`, `check_complex_rational_range.py`,
  `check_decimal_literals.py`, and `check_freestanding_tls.py`.
- `tests/check_elf_tools.py` exercises `mcc`, `mas`, and `mld` together,
  including a GCC-built runtime ABI caller with DWARF unwind data.
- `c-testsuite-extended/bootstrap.py` builds mcc with GCC and twice with
  itself, compares the stage 2 and stage 3 binaries, and reruns the local
  suites.
- `tests/check_gcc.py` builds mcc under pinned GCC 16 hardening, analyzer,
  UBSan, ASan, TSan, and HWASan profiles. Some profiles are native-host only.

Both backends are generated and inspected in tests. AArch64 execution is
verified natively on AArch64 and on x86-64 hosts through the configured QEMU
user-mode runner; x86-64 codegen and ABI cases are also compared with GCC by
cross-compiling and, where a runner is configured, executing. Tests that need
a libc feature report skip status (77) rather than failing when the host or
target environment lacks it.

## Clause areas

| Area | Status | Evidence |
| --- | --- | --- |
| Lexing, trigraphs, phases, predicates | Covered for C11 core | `tests/check.py`, `c-testsuite-extended` preprocessing cases |
| Preprocessing, macros, rescanning, conditionals | Broad coverage | `macro_*_rescan_matrix`, `check_pp_integer_model.py`, `preprocessing_*` matrices |
| Identifiers, UCNs, UTF-8 names, linkage | Broad coverage | `check_utf8_identifiers.py`, `significant_identifier_matrix`, `unicode_identifier_linkage_matrix` |
| Expressions and usual conversions | Broad coverage | `check_integer_arithmetic_matrix.py`, `c11_cases.py`, `integer_matrix.py` |
| Declarations, types, qualifiers, alignment | Broad coverage | `qualifier_declaration_cases`, `type_specifier_matrix`, `c11_cases.py` |
| Initializers and aggregates | Broad coverage | `initializer_matrix.py`, `initializer-runtime.c`, ABI matrices |
| Statements and control flow | Broad coverage | `c11_cases.py`, `tests/check.py` |
| Functions, prototypes, old-style definitions, ABI | Broad coverage | `old_abi_matrix.py`, `check_aggregate_abi.py`, `tests/check.py` |
| Floating types, evaluation, fenv | Partial to broad; IEC 60559 optional behavior not complete | `floating_matrix.py`, `fenv-*`, `floating-integer-conversions.c`, `floating-bool-conversions.c` |
| Complex arithmetic | Broad for arithmetic and constants | `complex_matrix.py`, `complex_constant_matrix`, `complex-runtime.c`, `check_complex_rational_range.py` |
| Bundled headers (`stdint`, `stddef`, `stdarg`, `stdatomic`, `stdalign`, `stdnoreturn`, `iso646`, `limits`, `stdbool`, `float`, `complex`, `tgmath`, `math`) | Covered for declared interfaces and common macros | `standard_headers`, `check_include_macro_headers.py`, header runtime cases |
| Atomics, fences, threads, TLS | Broad coverage of compiler ABI and C11 library entry points | `atomic-*`, `threads-*`, `fence-runtime.c`, `check_freestanding_tls.py` |
| Freestanding startup and runtime | Covered for the documented model | `freestanding-runtime.c`, `check_freestanding_tls.py`, `tests/check.py` |
| Hosted library headers/declarations | Provided by target glibc; header inclusion is smoke-tested | `standard_headers`, `glibc-compiler-headers` |

## Known gaps and limits

- Full C11 conformance has not been established. The suites are extensive but
  cannot prove every constraint, corner case, or optional behavior.
- Behavior fixed by glibc, including stream buffering, file positioning,
  `localeconv` and locale data, `scanf` grammar and allocation, `strtod`/`strtof`
  conversion and errno/exception details, `qsort`/`bsearch` behavior, and wide
  or multibyte character conversion, is not mcc's responsibility. mcc provides
  no interposing runtime for those facilities; programs call the target glibc.
- Compiler runtime coverage is deliberately narrow: binary128/quad floating
  arithmetic, complex helpers, integer helpers, floating ABI, C11 atomics and
  the `atomic_api` fence/flag functions, `__mcc_memcpy`, unwinding, and startup.
- Optional IEC 60559 behavior and every math domain/pole/underflow case remain
  incomplete. Static floating division by zero, AArch64 normal/subnormal
  boundary underflow flags, exact decimal literal conversion, and the hosted
  `main` signature are checked for the documented forms, but this does not
  establish all optional floating-point behavior. The implementation-defined
  behavior inventory remains partial.
- The freestanding model covers the documented startup and runtime operations;
  it is not a general-purpose TLS allocator or a complete libc replacement.
- Non-C11 dialects, GNU extensions, inline assembly, and OpenMP/OpenACC are
  outside scope.
