# GNU C extensions

GNU C extensions are outside mcc’s language scope. This document records the supported standard features and known limitations. Inline assembly, object-size and fortified builtins, `alloc_size` and `access` attributes are unsupported.

## Implementation inventory

| Area | Remaining implementation | Removal status |
| --- | --- | --- |
| Preprocessing and diagnostics | C23 header and attribute queries; `__VA_OPT__`; `_Pragma`; standard line directives; system header search and diagnostics | GNU preprocessing extensions and pragma handlers are unsupported |
| Expressions and declarations | `typeof_unqual` in C23 mode, C11 `_Alignas`, alignment queries, ISO inline linkage, fixed-base enums, static bit-field initialization, multidimensional VLAs, VLA typedefs and pointers | — |
| Control flow | VLA stack restoration, C11 `_Noreturn` | GNU `noreturn` attributes are unsupported |
| Attributes, layout, and assembly | C11 alignment and C23 attribute syntax. | GNU attributes and inline assembly are unsupported |
| Memory builtins | C11 variable-length arrays remain. | GNU alloca, object-size and fortified builtins, stack-usage reports, and size warnings are unsupported. |
| Builtins and numeric types | Internal 128-bit integer operations, floating-point complex arithmetic, binary conversions, and C11 atomics | GNU builtins and target intrinsics are unsupported |

### Known limitations

This list is not a complete C11 conformance report. The limitations below are separate from GNU C compatibility. OpenMP, OpenACC, and inline assembly are outside the project scope.

- **Atomics:** the lock-based fallback does not synchronize with unrelated
  atomic runtimes, or between a static executable and separately loaded
  objects. Full cross-runtime interoperability remains unresolved.
- **C11:** identifier-list function definitions are not implemented.
- **C11 verification:** the test suites cover representative behavior, not every standard requirement.

Atomic operations on naturally aligned 1-, 2-, 4-, and 8-byte objects are lock-free. The runtime uses sequentially consistent memory accesses for all C11 memory orders. Larger or unaligned operations use a lock-based fallback; sharing that fallback with unrelated atomic runtimes remains unsupported. The GNU atomic and sync builtins and hardware lock-elision hints are unsupported.

Both targets retain internal 128-bit integer handling for C23 enumerators. GNU
`__int128`, `__int128_t`, and `__uint128_t` and their external arithmetic runtime
ABI are unsupported; headers and objects depending on them cannot be used. Internal
integer conversions use the current rounding mode. Sixteen-byte atomics use the
runtime's lock-based path.

Inline assembly, explicit register variables, and assembler names are unsupported.
Standalone `.s` files remain supported by the assembler.

GNU attributes, including `packed`, `aligned`, `mode`, and `noreturn`, are unsupported even in system headers; code that relies on their ABI effects may not work. `__builtin_constant_p` and GNU named variadic macros are unsupported. Linux `types.h`, `swab.h`, `bpf.h`, and glibc `sys/rseq.h` when it includes Linux `rseq.h`, depend on removed GNU facilities and are unsupported.
On AArch64, glibc `sys/user.h` and `sys/ucontext.h` with `_GNU_SOURCE` or `_DEFAULT_SOURCE` depend on the removed `__uint128_t` type and are unsupported.
On x86-64, glibc `link.h` depends on the removed `__int128_t` type and is unsupported.
GNU attributes embedded in pointer qualifiers, array brackets, or parenthesized declarators are not supported.
GNU attributes in enum-specific positions and `mode` attributes after member declarators are not supported.
The GNU `__inline__` and `__inline` keyword spellings are unsupported.

Static bit-field initializers use the target's little-endian layout and share
bytes with adjacent fields. AArch64 and x86-64 apply their own alignment rules to
zero-width fields.

## Expressions and control flow

- **Non-returning functions** can use the C11 `_Noreturn` specifier or the `noreturn` macro from `<stdnoreturn.h>`. mcc diagnoses explicit returns during parsing. It emits traps on normal return paths in annotated functions and after calls to them. Nonlocal jumps remain available. [C11 draft, section 6.7.4](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf)

## Types and declarations

- **Type queries:** C23 `typeof` and `typeof_unqual` remain supported; GNU `__typeof__` and `__auto_type` are not implemented.
- **Member offsets:** The standard `offsetof` macro accepts nested member names and array subscripts.
- **Enumeration declarations** accept fixed underlying types such as `enum color : unsigned char` and forward declarations with a known size. [GCC manual](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Enum-Extensions.html)
- **Thread-local storage** C11 `_Thread_local` gives each thread its own instance of a variable; C23 provides the `thread_local` keyword. [GCC manual](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Thread-Local.html)

## Numeric types

- **128-bit integers** remain internally for C23 enumerator values, but GNU integer type names and external arithmetic helpers are unsupported.
- **Arrays** with a constant bound must have a positive bound, including in system headers; C11 flexible array members use separate standard rules.
- **Complex arithmetic** supports the C11 floating-point `_Complex` types.
- **Signaling NaN extensions:** the GNU `__builtin_nans*` and `__builtin_issignaling` operations are unsupported; glibc's optional `SNAN*` macros that expand to these builtins cannot be used.

mcc supports complex layout and calls, variadic arguments, conversions,
static initializers, and arithmetic for `float`, `double`, and `long double`.
Floating-point products
and quotients scale each intermediate product separately to retain terms
with widely differing exponents. The same arithmetic is used for static
initializers and runtime expressions. Arithmetic operators use the bundled
runtime. The C11 `<complex.h>` functions use glibc's math library.
- **Binary floating-point types:** The compiler implements the standard C `float`, `double`, and `long double` types. GNU `_FloatN` keywords, their literal suffixes, and associated predefined macros are not implemented. A system header may define `_FloatN` names as typedefs to standard types.
- **Binary128:** A private compiler type supports the binary128 runtime needed for self-hosting and target `long double` operations. The runtime still supplies binary128 arithmetic and conversions for the target ABI; this is not a public `_Float128` language extension.
- **Half precision:** The `_Float16` keyword, its literal suffix, and the dedicated conversion runtime are unsupported.

- **Decimal floating-point types:** The GNU `_Decimal32`, `_Decimal64`, and `_Decimal128` types, literal suffixes, and decimal rounding runtime are unsupported.
- **Fixed-point types:** `_Fract` and `_Accum` are unsupported.
- **Machine modes:** GNU integer mode attributes are unsupported.

## Arrays, structures, and unions

- **Variable-length arrays** support multiple dimensions, typedefs, pointers,
  and function parameters. The compiler retains evaluated
  bounds for pointer arithmetic and `sizeof` and evaluates variably modified
  `typeof` operands when the resulting type is used. [GCC arrays](https://gcc.gnu.org/onlinedocs/gcc-15.2.0/gcc/Variable-Length.html) · [GCC typeof](https://gcc.gnu.org/onlinedocs/gcc/Typeof.html)
- **Unnamed members:** C11 anonymous structures and unions expose their members through the containing object.
- **Compound literals** follow the C99 rules, including taking the address of a file-scope compound literal in a static pointer initializer. GNU initialization of a static aggregate from a matching compound literal is unsupported.
- **Other C99 features accepted in C90 mode** include subscripting an array member of a returned structure and using runtime expressions in automatic aggregate initializers. [Array subscripting](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Subscripting.html) · [Aggregate initializers](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Initializers.html)

## Language semantics and linkage

- **Dynamic lookup:** explicit casts between `void *` and function pointers use the ordinary pointer conversion path on the supported targets, including casts of POSIX `dlsym` results.
- **Variadic pointer arguments** can be retrieved with `va_arg(ap, void *)` regardless of the pointer type passed, under the POSIX XSI extension implemented by GCC. [GCC manual](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Variadic-Pointer-Args.html)
- **Pointers to qualified arrays** permit conversions such as `int (*)[5]` to `const int (*)[5]`. C23 standardized the underlying array qualification rules. [GCC manual](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Pointers-to-Arrays.html) · [C23 support](https://gcc.gnu.org/projects/c-status.html)
- **Old-style function definitions:** C11 identifier-list definitions are not implemented. Function declarations without prototypes remain supported.
- **Qualified function types:** GNU attribute semantics are not applied to `const` or `volatile` function typedefs.
- **Volatile accesses** follow GCC's documented rules, including what a discarded read does and how volatile and ordinary accesses are ordered. [GCC manual](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Volatiles.html)

## Tokens and preprocessing

- **Variadic macros** follow C11 rules; C23 adds `__VA_OPT__` and permits omitting the variable argument.
- **Line control:** Preprocessor output uses standard `#line` directives; GNU numeric line markers are unsupported.
- **Features accepted before their ISO modes** include `long long`, `_Bool`, `//` comments, mixed declarations and statements, and hexadecimal floating constants such as `0x1.8p+1` (C99). Binary constants such as `0b1010` and labels before declarations or at the end of blocks are standard since C23. [Integers](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Long-Long.html) · [Boolean type](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Boolean-Type.html) · [Comments](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/C_002b_002b-Comments.html) · [Declarations and labels](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Mixed-Labels-and-Declarations.html) · [Hex floats](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Hex-Floats.html) · [Binary constants](https://gcc.gnu.org/onlinedocs/gcc-16.2.0/gcc/Binary-constants.html)
- **System headers** are identified by the header search path. glibc's empty fallback macros for `__attribute__` and `__extension__` are expanded normally.
- **Feature checks:** C23 provides `__has_include(...)` and `__has_c_attribute(...)`. GNU `__has_builtin(...)` and `__has_attribute(...)` are unsupported. `__COUNTER__` is available in C2Y mode.

## Attributes, pragmas, and target features

- **Attributes:** GNU `__attribute__((...))` syntax is unsupported. Namespaced C23 attributes have no GNU-specific handling.
- **Explicit alignment** C11 `_Alignas` and `<stdalign.h>` set the alignment of an object or member. Both targets support power-of-two alignments through 64 KiB. [C11 draft](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf) · [GNU attribute syntax](https://gcc.gnu.org/onlinedocs/gcc/Attribute-Syntax.html)
- **Passing structures** On AArch64 and x86-64, zero-width bit-fields affect layout according to the target. By-value calls and returns classify the structure using its remaining members and completed size. This follows the ABI used by GCC 12 and later. [GCC ABI notes](https://gcc.gnu.org/gcc-12/changes.html#zero_width_bitfields)
- **Inline assembly** Basic and extended assembly statements, including `asm goto` and file-scope assembly, are unsupported. Assembler names and explicit register variables are unsupported.
- **OpenMP and OpenACC** are outside the project scope.

## Compiler built-ins

- **Floating-point classification and comparison:** The bundled C11 `<math.h>` uses the target library's classification functions and ordinary floating-point comparisons; link with `-lm` when using these macros. Quiet NaNs are checked before an ordered comparison, and arguments are evaluated once. `NAN` is a quiet NaN constant and does not raise the invalid floating-point exception when evaluated. GNU floating-point comparison builtins are unsupported.
- **Type-generic mathematics:** The bundled `<tgmath.h>` uses C11 `_Generic` to select the standard real and complex function families. Arguments are evaluated once. GNU `__builtin_tgmath` and the optional binary interchange and narrowing extensions are unsupported.
