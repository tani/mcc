"""Generate concatenated string literals with independently computed code units."""

from random import Random


def universal_character_boundary_matrix():
    """Compare literal encodings at UTF-8 and UTF-16 boundaries."""
    codepoints = (0x24, 0x40, 0x60, 0xa0, 0x7ff, 0x800, 0xd7ff, 0xe000,
                  0xfffd, 0x10000, 0x103ff, 0x10400, 0x1f600, 0x10fffd)
    types = (("", "char"), ("u8", "char"), ("u", "char16_t"),
             ("U", "char32_t"), ("L", "wchar_t"))
    declarations = ["#include <stddef.h>", "#include <uchar.h>"]
    checks = ["int main(void) {"]
    for i, cp in enumerate(codepoints):
        spelling = f"\\u{cp:04x}" if cp <= 0xffff else f"\\U{cp:08x}"
        for j, (prefix, typ) in enumerate(types):
            if prefix in ("", "u8"):
                units = list(chr(cp).encode("utf-8"))
                cast = "(unsigned char)"
            elif prefix == "u" and cp > 0xffff:
                units = [0xd800 + ((cp - 0x10000) >> 10), 0xdc00 + ((cp - 0x10000) & 1023)]
                cast = ""
            else:
                units, cast = [cp], ""
            units.append(0)
            name = f"s_{i}_{j}"
            declarations.append(f'static const {typ} {name}[] = {prefix}"{spelling}";')
            checks.append(f'_Static_assert(sizeof {name} / sizeof *{name} == {len(units)}, "size");')
            checks.extend(f"if ({cast}{name}[{index}] != {unit}) return 1;"
                          for index, unit in enumerate(units))
    return "\n".join(declarations + checks + ["return 0; }"])


def string_literal_matrix():
    rng = Random(83921)
    # Numeric escapes denote code units, whereas non-ASCII characters and
    # universal character names are encoded for the literal's character type.
    fragments = (("A", 65, False), ("z", 122, False), (r"\0", 0, True),
                 (r"\n", 10, True), (r"\x41", 65, True), (r"\101", 65, True),
                 (r"\x80", 128, True), (r"\xff", 255, True), (r"\377", 255, True),
                 (r"\u00e9", 233, False), ("é", 233, False),
                 (r"\U0001f600", 128512, False), ("😀", 128512, False))
    types = (("", "char"), ("u8", "char"), ("u", "char16_t"),
             ("U", "char32_t"), ("L", "wchar_t"))
    declarations = ["#include <stddef.h>", "#include <uchar.h>"]
    body = ["int main(void) {"]
    for i in range(100):
        prefix, typ = types[i % len(types)]
        items = [rng.choice(fragments) for _ in range(rng.randint(3, 8))]
        selected = rng.randrange(len(items))
        literals = [(prefix if k == selected else "") + '"' + spelling + '"'
                    for k, (spelling, _, _) in enumerate(items)]
        declarations.append(f"#define SEG{i} {literals[0]}")
        expression = " ".join((f"SEG{i}", *literals[1:]))
        expected = []
        for _, codepoint, numeric in items:
            if prefix in ("", "u8"):
                expected.extend((codepoint,) if numeric else chr(codepoint).encode("utf-8"))
            elif prefix == "u" and codepoint > 0xffff:
                expected.extend((0xd800 + ((codepoint - 0x10000) >> 10),
                                 0xdc00 + ((codepoint - 0x10000) & 1023)))
            else:
                expected.append(codepoint)
        expected.append(0)
        declarations.append(f"static const {typ} static_{i}[] = {expression};")
        body.append(f"{{ {typ} local[] = {expression}; "
                    f'_Static_assert(sizeof static_{i} / sizeof *static_{i} == {len(expected)}, "size{i}");')
        cast = "(unsigned char)" if prefix in ("", "u8") else ""
        for j, value in enumerate(expected):
            body.append(f"if ({cast}static_{i}[{j}] != {value} || "
                        f"{cast}local[{j}] != {value}) return {i + 1};")
        body.append("}")
    body.append("return 0; }")
    return "\n".join(declarations + body)
