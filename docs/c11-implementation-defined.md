# C11 implementation-defined behavior

This is a partial inventory of choices owned by the mcc compiler and its
startup/runtime on x86-64 and little-endian AArch64 Linux. Choices that belong
to the target glibc, such as streams, file positioning, locales, character
conversion, memory allocation, calendar time, process termination, and signal
handling, are not documented here because mcc does not implement or interpose
on those facilities. The inventory is not complete; see
[the conformance page](c11-conformance.md).

## Diagnostics and optimization hints

Diagnostics are written to standard error and identified by `error:` or
`warning:`. When a source location is available, the diagnostic starts with
the source file, line and column; otherwise it starts with the program name.
The compiler stops printing errors after the first 20. Warnings can be suppressed
or promoted to errors by the corresponding command-line options.

Explicit conversions between function pointers and object pointers are
accepted by default, matching common extensions and POSIX practice such as
`(void (*)(void))dlsym(...)`. `-pedantic` or `-Wpedantic` diagnoses the
conversion as a warning, and `-pedantic-errors` diagnoses it as an error.
Null pointer constants remain valid in either direction. This is a
stricter-than-C11 diagnostic policy, not a C11 constraint violation: C11 6.5.4
requires scalar operands for casts, while the conversion semantics between
function and object pointers are outside the standard's defined conversions.

The `register` storage-class specifier enforces the standard restrictions on
addressing the declared object, but does not influence register allocation:
the compiler uses the same frame-slot treatment as for other automatic objects.
The `inline` specifier affects C linkage and definition rules, but does not
cause function calls to be expanded inline. Calls that remain after control-flow
lowering use ordinary function calls; unreachable internal inline definitions
may be omitted. `tests/check.py` checks diagnostic labels and a generated call;
`c-testsuite-extended/c11_cases.py` checks the address restrictions.

## Freestanding startup

`-ffreestanding` defines `__STDC_HOSTED__` as zero and relaxes hosted-only
rules such as the restrictions on `main`. It does not change the driver's
linking behavior: the ordinary driver still links the configured glibc startup
objects and libraries. A program can instead supply its own target-specific
entry code and link the resulting object files and mcc runtime separately, as
exercised in `tests/check.py`. In this arrangement the entry point and the
name and type of the first C function are chosen by the supplied startup code;
there is no implicit call to `main`. For the tested Linux setup, `_start` calls
`int freestanding_entry(void)` and passes its result to the Linux exit system
call (93 on AArch64, 60 on x86-64). This terminates the process directly and
does not provide hosted `exit` processing. The test compiles that C function
with `-ffreestanding`, assembles `_start` for the target, and statically links
both objects with the target's `libmccrt.a` using `_start` as the linker entry.
It checks that the C object has no `main` definition and that the executable
has no unresolved symbols or dynamic interpreter. The environment is responsible
for supplying any other startup, termination, and operating-system services
needed by the program.

The standalone test includes multiplication and division at
all three complex precisions and links without a C library; the runtime supplies
its own internal byte-copy operation for this purpose. The same standalone test
covers `long double` arithmetic, 64-bit unsigned integer conversion, subnormal
values in all three real types, scalar atomic fetch-add, and
lock-based aggregate load, store and compare-exchange. It also checks an
over-aligned multidimensional VLA and initialization and copying of a large
structure. Its variadic case exhausts integer and floating argument registers,
then reads a 32-byte-aligned structure, a long-double complex value and a
trailing integer through both the original and a copied `va_list`. It also
checks unsigned wraparound, real and complex floating-point and pointer atomic updates, and
thread and signal fences. It runs in one thread
and does not establish that every runtime operation is independent of libc.
A separate test startup demonstrates initializing the main thread's TLS for a
bounded, static non-PIE Linux executable before C code accesses thread-local
objects. It uses the ELF program headers and the target thread-pointer mechanism;
it is test code, not a general-purpose startup or a multi-thread TLS allocator.
The implementation does not yet document a
complete standalone startup and termination environment; that remains part of
the freestanding conformance work.

## Preprocessing whitespace and stringification

Outside header names, each nonempty run of horizontal whitespace (spaces,
tabs, vertical tabs and form feeds) is represented as a single separating
space; newlines outside comments remain distinct. The original whitespace is
retained when forming a bracketed header name. Each comment, including any
embedded newlines, is replaced by whitespace. Stringification
removes leading and trailing whitespace and represents each intervening run,
including newlines, by one space.

For an identifier or preprocessing number, stringification retains the original
universal-character-name spelling in the resulting string literal. That escape
is subsequently interpreted when the string literal is translated. Within a
character constant or string literal, the original spelling is also retained;
stringification inserts a backslash before the backslash that begins it. The
resulting string therefore contains the original spelling, for example
`STR("\u03B1")` produces the characters `"\u03B1"` including the quotation
marks and the backslash. Representative cases are in
`c-testsuite-extended/c11_cases.py`.

## Header lookup and pragmas

For `#include "name"`, mcc first searches the directory containing the
including physical file. For input from standard input it uses the current
working directory. Both quoted and `<name>` forms then search `-I` directories
in command-line order, followed by `-isystem` directories in command-line
order, then the configured compiler and target system include directories.
An absolute header path is opened directly. Macro-expanded include operands
are interpreted as quoted or bracketed header names after expansion. `#line`
changes the logical source location but not the directory used for lookup.
The configured directories and any applicable environment overrides are
described by the driver; freestanding mode uses the same search mechanism.
`tests/check.py` exercises collisions, fallback, macro expansion and nested
quoted includes.
The maximum include nesting depth is 128 files below the primary translation
unit; attempting to enter a 129th nested file produces an error. The
`include-depth` tests exercise both boundaries in hosted and freestanding
translation modes.

No non-STDC pragma has compiler semantics. Pragmas are preserved in
preprocessed output and ignored by the parser. The effective
`FENV_ACCESS` state is ON: runtime floating-point operations preserve the
effects of the floating-point environment, and translation-time evaluation of
static initializers uses the default round-to-nearest environment.
`fenv-default-runtime.c` checks default-state rounding and flags for the three
real types. `FP_CONTRACT` is effectively OFF: scalar floating-point expressions
are never contracted, including where the pragma permits contraction with ON.
The static and runtime cases in `fenv-contract-runtime.c` check representative
expressions in each real type, including nested pragma scopes.
`CX_LIMITED_RANGE` is effectively OFF: mcc uses its range-preserving complex
path regardless of the requested state. Under C11 these choices satisfy the
constraints of the three STDC pragmas: ignoring the permission to contract or
simplify expressions is always valid.

For each preprocessing translation unit, `__DATE__` and `__TIME__` use one
snapshot of the host's local calendar time. If the clock or local-time
conversion is unavailable, they use `"Jan  1 1970"` and `"00:00:00"`.
If the local year cannot be represented by four digits or the month or day is
out of range, the date uses the same fallback; if formatting the time fails,
only the time uses its fallback.
`tests/check.py` injects failures into these host calls and checks the results.

## Hosted program startup

In hosted mode mcc requires `main` to be defined with return type `int` and
either no parameters (`int main(void)`, or an equivalent identifier-list
definition with no parameters) or two parameters with types equivalent to
`int` and `char **` (for example `int main(int argc, char *argv[])`).
Other definitions in hosted mode are diagnosed. In freestanding mode `main`
has no special signature requirements. Hosted startup and termination follow
the target glibc conventions; see [c11-conformance.md](c11-conformance.md).

## Identifier significance

Identifiers and macro names are case-sensitive, and mcc compares their full
normalized spelling without a fixed significant-character cutoff. Universal
character names in identifiers are normalized to the corresponding UTF-8
bytes. Direct non-ASCII characters in identifiers must be well-formed UTF-8 and
are checked against the same C11 identifier ranges and initial-position rules
as their universal-character-name spellings. External symbol names are likewise compared in full by the assembler
and linker. Translation remains subject to available resources and file-format
limits; the scanner rejects a single source file larger than `INT_MAX - 3`
bytes. The smoke tests distinguish identifiers with common ASCII prefixes up
to 1023 characters, including external variables and functions referenced
across separately compiled translation units.

## Character and string literals

- `char` is 8 bits, signed on x86-64 and unsigned on AArch64. `wchar_t` is a
  32-bit signed integer on x86-64 and a 32-bit unsigned integer on AArch64.
- Universal character names in ordinary and `u8` string literals are encoded
  as UTF-8. Bytes written directly in ordinary string literals are retained.
  Non-escaped multibyte characters in wide literals are decoded as UTF-8.
- `u` strings use UTF-16 code units, including surrogate pairs; `U` and `L`
  strings use 32-bit Unicode code points on these targets. Compile-time
  literal conversion is independent of the runtime locale. Runtime multibyte
  and wide character conversion, `char16_t`/`char32_t` conversion functions,
  and wide stream I/O are supplied by the target glibc and are not implemented
  or interposed by mcc. The macros describing the runtime encodings follow the
  target glibc headers.
- An ordinary multi-byte or multi-character constant packs its execution bytes
  in source order, with the first byte in the most significant position; its
  value has type `int`. A single-byte constant follows the target's `char`
  signedness. Universal character names use the same UTF-8 encoding as the
  corresponding directly written characters.
- In preprocessing conditions, character constants have the same numeric
  value as the corresponding constants in ordinary expressions, before the
  preprocessing integer arithmetic rules are applied.
- A wide character constant containing multiple characters has the value of
  its last character. A `u` character constant whose final character needs a
  UTF-16 surrogate pair has the value of the low surrogate. The constant's type
  still follows its prefix.
- Differently prefixed wide string literals are not concatenated: their
  combination is diagnosed. An ordinary string literal may be concatenated with
  a consistently prefixed wide or UTF-8 literal.

Representative cases are in `c-testsuite-extended/c11_cases.py`; `string_matrix.py`
checks generated literal concatenations, encodings and embedded nulls.

## Signed right shift

On both supported targets, right-shifting a negative signed integer by a valid
count uses an arithmetic shift, rounding the corresponding division by a power
of two toward negative infinity. For example, `-7 >> 1` is `-4`. Runtime and
constant-expression behavior must agree. `integer-boundaries.c` checks selected
negative values including each type's minimum at every valid shift count for
`int`, `long` and `long long`, as well as constant-expression boundary cases.

## Integer conversions and bit-fields

On both targets, conversion of an integer value outside a signed integer type's
range retains the low-order bits of the destination width and interprets them
as a two's-complement signed value. No implementation-defined signal is raised.
For example, converting `UINT_MAX` to `int` yields `-1`, and converting `-129`
to `signed char` yields `127`. Constant and runtime cases are checked in
`c-testsuite-extended/integer-boundaries.c`.

A bit-field declared as plain `int` is signed on both targets. Representative
layout and execution cases are in `c-testsuite-extended/bitfield-runtime.c`.
Conversion of an out-of-range `int` value to a signed `int` bit-field retains
the low-order bits of the field width and interprets them as a two's-complement
value. `signed-bitfield-matrix` checks 81 boundary cases in static initializers
and volatile runtime assignments, including assignment results and adjacent
fields, against independently calculated integer results on both targets.
Bit-fields are allocated from the least significant bit upward within their
declared integer type's allocation unit; a field that would not fit starts at
the next unit boundary. An unnamed zero-width field advances to the next
boundary for its type. mcc permits other integer types for bit-fields, including
enumeration types; atomic-qualified bit-field types are not permitted. AArch64
includes unnamed bit-fields in the aggregate alignment calculation, whereas
x86-64 does not. The test checks representative offsets and bytes, rather than
assuming any particular values for padding bits.

For the supported `long` and `long long` bit-field types, the expression type
is the declared integer type. Their conversion rank exceeds that of `int`, so
integer promotions do not change them even when the field is narrower than
`int`. `wide-bitfield-integer-promotions` checks arithmetic, result types and
variadic calls. Other implementations may choose different permitted bit-field
types, so the case checks mcc's documented choice directly. For `unsigned int`
bit-fields, mcc gives assignment and increment expressions the declared
unqualified `unsigned int` type, while the narrow field itself promotes to
`int` when its range fits. The `bitfield-update-expression-types` case checks
these types, resulting values and variadic arguments directly.

## Integer types, pointers and enumerations

Both targets use 8-bit bytes and the LP64 data model: `short` is 16 bits,
`int` is 32 bits, and `long`, `long long` and object pointers are 64 bits.
Signed integer types use two's-complement representation. `size_t` is
`unsigned long`, and `ptrdiff_t` is `long`. The byte order is little-endian.

For a C11 enumeration, all enumerator values must fit in `int`. An enumeration
with a negative enumerator is compatible with `int`; one with no negative
enumerators is compatible with `unsigned int`. Each enumerator itself has type
`int`. This description does not cover later language modes or enum extensions.

The configured targets provide `intptr_t` and `uintptr_t`. Conversion of an
integer to an object or function pointer uses its value modulo 2^64 as the
pointer representation: narrower signed integers are sign-extended and narrower
unsigned integers are zero-extended. Integer zero yields a null pointer. A
conversion from a pointer to `uintptr_t` yields the same 64 representation bits;
converting them back to the original pointer type preserves the pointer. The
same round trip works for `intptr_t` on these targets. Loading, storing and
comparing these representations does not validate that they designate an
object or function: an arbitrary bit pattern does not grant a valid access or
call. `pointer-integer-representation.c` checks representative 64-bit patterns,
signed and narrower integers, static initializers, live object pointers and a
callable function pointer on both targets. These choices are also exercised in
`c-testsuite-extended/c11_cases.py`, `integer-boundaries.c` and `stdint-limits.c`.

## Floating-point types and evaluation

Both targets use radix 2, with 24-bit precision for `float` and 53-bit
precision for `double`. On x86-64, `long double` has 64-bit precision and uses
an 80-bit extended format stored in 16 bytes; on AArch64 it has 113-bit
precision and uses binary128 in 16 bytes. The supplied `<float.h>` sets
`FLT_EVAL_METHOD` to zero. It exposes the current rounding direction through
`FLT_ROUNDS`.

The supported environments provide subnormal values for all three types.
The range tests check gradual underflow, overflow and the corresponding
exception flags for representative operations under upward and downward
rounding. `fenv-modes-runtime.c` additionally checks both signs of halfway
rounding, exact and inexact underflow, negative overflow, division by zero and
invalid operations in all four rounding modes. `fenv-narrow-runtime.c` checks
long-double conversions to float and double around midpoints and the smallest
subnormal value in each rounding mode. `floating_matrix.py` checks generated
finite normal additions, subtractions, multiplications and divisions against
exact rational results under all four rounding directions, as well as
subnormal multiplication and division with their underflow and inexact flags.
These observations do not
establish all optional IEC 60559 behavior or every floating-point operation's
accuracy. See the remaining floating-point work in the conformance list.

A translation-time floating division by zero in a static initializer follows
the supported IEEE evaluation environment: a nonzero divided by signed zero
produces an infinity with the corresponding sign, and zero divided by zero
produces a quiet NaN. Runtime division produces the same IEEE results and
exception flags through the normal floating-point path. The static and runtime
cases in `c-testsuite-extended/c11_cases.py` and `fenv-modes-runtime.c` check
representative operations.

At the normal/subnormal boundary, the observed underflow flag depends on the
conversion path. For example, when a `long double` value halfway between the
largest float subnormal and `FLT_MIN` is converted to float under round-to-nearest,
the result is `FLT_MIN`. On AArch64, mcc's binary128 conversion does not raise
`FE_UNDERFLOW` for this case; the tested system compiler does. On x86-64 both
tested compilers raise it. The numeric results and `FE_INEXACT` are checked in
`fenv-boundary-runtime.c`; the test does not require the underflow flag to match
the system compiler. These observations do not establish every underflow case
or claim optional IEC 60559 conformance.

For decimal floating literals, mcc uses the host C library's floating conversion
with the compiler's default rounding environment. `float` and `double` use the
corresponding host conversion. For x86-64 `long double`, a compiler running on
x86-64 converts directly to x87; a compiler running on AArch64 first converts
to binary128 and then rounds to x87. The latter can select an adjacent x87
value near a midpoint because of double rounding. Representative midpoint cases
and repeated occurrences of the same literal are checked by the extended
suite. This observation does not establish conversion accuracy for every
decimal exponent or arbitrarily long input.

## Volatile object accesses

An evaluated read of a volatile scalar is emitted even when the resulting value
is discarded. A complex value is read as its two real components. A structure
or union value is copied byte by byte, and accessing a member addresses that
member in the original object. An unevaluated operand such as `sizeof` does not
read the object. The generated reads are checked for both targets in
`tests/check.py`, and value and member operations are exercised in
`c-testsuite-extended/c11_cases.py`. These observations do not yet document
every ordering and hardware-access detail.

In the tested scalar assignment, mcc stores once and uses the stored value as
the expression result without rereading the volatile object. For the tested
three-bit unsigned field, assignment reads and writes the containing unsigned
integer allocation unit, then reads it again to obtain the expression result.
The emitted code preserves the order of a scalar store, discarded read and
subsequent store in separate full expressions. These are checked on both target
backends; they are not a complete account of all volatile access patterns.

## Cross-thread access to automatic and thread storage

On the supported Linux targets, a pointer to an object with automatic storage
duration may be passed to another thread. While the owning invocation and its
object are alive, indirect access through that pointer refers to the original
object. The accesses must obey the ordinary C data-race rules; the pointer does
not extend the object's lifetime. `c-testsuite-extended/automatic-cross-access.c`
checks synchronized reads and writes in both directions between two threads,
including variable-length arrays in each thread's active stack frame.

On the supported Linux targets, a pointer to a thread-local object may be
passed to another thread. While the owning thread is alive, indirect accesses
through that pointer refer to the owner's instance, rather than the accessing
thread's instance. Such accesses obey the ordinary C data-race rules. The
synchronized read and write cases are exercised in
`c-testsuite-extended/thread-local-cross-access.c`; the test also checks that
the accessing thread's own instance remains independent.
