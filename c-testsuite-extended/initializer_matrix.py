"""Generate nested C11 initializers and independent expected member values."""

from random import Random


def aggregate_expression_continuation_matrix():
    """Preserve untouched members of an aggregate-valued initializer."""
    lines = [
        "struct Triple { int x, y, z; };",
        "struct Box { struct Triple value; int tail; };",
        "struct Outer { struct Box boxes[2]; int last; };",
        "static int calls;",
        "static struct Triple make(void) { calls++; return (struct Triple){2, 3, 5}; }",
        "int main(void) {",
    ]
    fields = ("boxes[1].value.x", "boxes[1].value.y", "boxes[1].value.z",
              "boxes[1].tail", "last")
    for start in range(3):
        for count in range(1, len(fields) - start + 1):
            expected = [2, 3, 5, 0, 0]
            values = [20 + start * 10 + i for i in range(count)]
            expected[start:start + count] = values
            initializer = f".boxes[1].value = make(), .{fields[start]} = {values[0]}"
            initializer += "".join(f", {value}" for value in values[1:])
            condition = " || ".join(f"o.{field} != {value}" for field, value in zip(fields, expected))
            # If all three subobjects are overwritten, the call may be omitted.
            call_check = "calls > 1" if start == 0 and count >= 3 else "calls != 1"
            lines.append(f"{{ calls = 0; struct Outer o = {{{initializer}}}; "
                         f"if ({call_check} || {condition}) return 1; }}")
    lines.append("return 0; }")
    return "\n".join(lines)


def designator_continuation_matrix():
    """Follow positional initializers across nested array and member boundaries."""
    declarations = ["struct S { int a[2][3]; int b[2]; int c; };"]
    body = ["int main(void) {"]
    fields = [f"a[{i}][{j}]" for i in range(2) for j in range(3)] + ["b[0]", "b[1]", "c"]
    case = 0
    for start in range(len(fields)):
        for count in range(1, len(fields) - start + 1):
            values = [0] * len(fields)
            for offset in range(count):
                values[start + offset] = case * 10 + offset + 1
            initializer = f".{fields[start]} = {values[start]}"
            initializer += "".join(f", {values[start + i]}" for i in range(1, count))
            checks = " || ".join(f"v.{field} != {value}" for field, value in zip(fields, values))
            declarations.append(f"static struct S s{case} = {{{initializer}}};")
            body.append(f"{{ struct S v = {{{initializer}}}; if ({checks}) return {case + 1}; "
                        f"v = s{case}; if ({checks}) return {case + 1}; }}")
            case += 1
    body.append("return 0; }")
    return "\n".join(declarations + body)


def initializer_matrix():
    rng = Random(1732)
    declarations = ["struct S { int a[3]; struct { int b[2]; int c; } d; int e; };"]
    body = ["int main(void) {"]
    for index in range(120):
        a, b, c, e = [0, 0, 0], [0, 0], 0, 0
        initializers = []
        for _ in range(rng.randrange(3, 11)):
            action, value = rng.randrange(7), rng.randrange(-100, 101)
            if action == 0:
                member = rng.randrange(3)
                a[member] = value
                initializers.append(f".a[{member}]={value}")
            elif action == 1:
                member = rng.randrange(2)
                b[member] = value
                initializers.append(f".d.b[{member}]={value}")
            elif action == 2:
                c = value
                initializers.append(f".d.c={value}")
            elif action == 3:
                e = value
                initializers.append(f".e={value}")
            elif action == 4:
                a = [value, 0, 0]
                initializers.append(f".a={{{value}}}")
            elif action == 5:
                b = [value, 0]
                initializers.append(f".d.b={{{value}}}")
            else:
                b, c = [0, value], 0
                initializers.append(f".d={{.b[1]={value}}}")
        initializer = ", ".join(initializers)
        checks = ([f"x.a[{i}] != {a[i]}" for i in range(3)] +
                  [f"x.d.b[{i}] != {b[i]}" for i in range(2)] +
                  [f"x.d.c != {c}", f"x.e != {e}"])
        condition = " || ".join(checks)
        declarations.append(f"static struct S s{index} = {{{initializer}}};")
        body.append(f"{{ struct S x = {{{initializer}}}; if ({condition}) return {index + 1}; "
                    f"x = s{index}; if ({condition}) return {index + 1}; }}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def union_initializer_matrix():
    rng = Random(42019)
    declarations = ["union U { int a[3]; struct { int x, y, z; } s; };"]
    body = ["int main(void) {"]
    for index in range(100):
        active, values, initializers = None, [0, 0, 0], []
        for _ in range(rng.randrange(3, 11)):
            member, element = rng.choice(("a", "s")), rng.randrange(3)
            value = rng.randrange(-100, 101)
            if member != active:
                active, values = member, [0, 0, 0]
            if rng.randrange(5) == 0:
                values = [value, 0, 0]
                initializers.append(f".{member} = {{{value}}}")
            else:
                values[element] = value
                field = f"a[{element}]" if member == "a" else "s." + "xyz"[element]
                initializers.append(f".{field} = {value}")
        fields = [f"a[{i}]" if active == "a" else "s." + "xyz"[i] for i in range(3)]
        condition = " || ".join(f"v.{field} != {value}" for field, value in zip(fields, values))
        initializer = ", ".join(initializers)
        declarations.append(f"static union U s{index} = {{{initializer}}};")
        body.append(f"{{ union U v = {{{initializer}}}; if ({condition}) return {index + 1}; "
                    f"v = s{index}; if ({condition}) return {index + 1}; }}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def nested_union_continuation_matrix():
    """Continue from a union member through its enclosing arrays and structs."""
    declarations = ["union U { int a[3]; struct { int x,y,z; } s; };",
                    "struct S { int head; union U u; int tail; };"]
    body = ["int main(void) {"]
    case = 0
    for member in ("a", "s"):
        for first in range(3):
            fields = (["[0].head"] +
                      [f"[0].u.a[{i}]" if member == "a" else f"[0].u.s.{field}"
                       for i, field in enumerate("xyz")] +
                      ["[0].tail", "[1].head"] +
                      [f"[1].u.a[{i}]" for i in range(3)] + ["[1].tail"])
            start = 1 + first
            for count in range(1, len(fields) - start + 1):
                for overwritten in (False, True):
                    values = [0] * len(fields)
                    for offset in range(count):
                        values[start + offset] = 10 * case + offset + 1
                    initializer = fields[start] + " = " + str(values[start])
                    initializer += "".join(f", {values[start + i]}" for i in range(1, count))
                    if overwritten:
                        prior = "[0].u.s.x" if member == "a" else "[0].u.a[0]"
                        initializer = f"{prior} = 999, " + initializer
                    condition = " || ".join(f"v{field} != {value}" for field, value in zip(fields, values))
                    declarations.extend((f"static struct S s{case}[2] = {{{initializer}}};",
                                         f"static _Thread_local struct S t{case}[2] = {{{initializer}}};"))
                    body.append(f"{{ struct S a[2] = {{{initializer}}}; "
                                f"struct S *v = a; if ({condition}) return 1; "
                                f"v = s{case}; if ({condition}) return 2; "
                                f"v = t{case}; if ({condition}) return 3; }}")
                    case += 1
    body.append("return 0; }")
    return "\n".join(declarations + body)


def anonymous_union_continuation_matrix():
    """Continue through anonymous unions, nested arrays, and enclosing arrays."""
    declarations = ["struct S { int prefix; union { struct { int a[2]; int b; }; "
                    "int raw[3]; }; int tail; };"]
    body = ["int main(void) {"]
    case = 0
    for member in ("a", "raw"):
        first_fields = (["[0].a[0]", "[0].a[1]", "[0].b"] if member == "a" else
                        ["[0].raw[0]", "[0].raw[1]", "[0].raw[2]"])
        fields = (first_fields + ["[0].tail", "[1].prefix", "[1].a[0]",
                                  "[1].a[1]", "[1].b", "[1].tail"])
        for start in range(3):
            for count in range(1, len(fields) - start + 1):
                for overwritten in (False, True):
                    values = [0] * len(fields)
                    for offset in range(count):
                        values[start + offset] = 10 * case + offset + 1
                    initializer = fields[start] + " = " + str(values[start])
                    initializer += "".join(", " + str(values[start + i]) for i in range(1, count))
                    if overwritten:
                        prior = "[0].raw[0]" if member == "a" else "[0].a[0]"
                        initializer = f"{prior} = 999, " + initializer
                    condition = " || ".join(f"v{field} != {value}"
                                             for field, value in zip(fields, values))
                    condition = "v[0].prefix != 0 || " + condition
                    declarations.extend((f"static struct S s{case}[2] = {{{initializer}}};",
                                         f"static _Thread_local struct S t{case}[2] = {{{initializer}}};"))
                    body.append(f"{{ struct S a[2] = {{{initializer}}}; "
                                f"struct S *v = a; if ({condition}) return 1; "
                                f"v = s{case}; if ({condition}) return 2; "
                                f"v = t{case}; if ({condition}) return 3; }}")
                    if start + count > 4:
                        declarations.extend((f"static struct S u{case}[] = {{{initializer}}};",
                                             f"static _Thread_local struct S w{case}[] = {{{initializer}}};",
                                             f"_Static_assert(sizeof u{case}/sizeof *u{case} == 2, \"bound\");",
                                             f"_Static_assert(sizeof w{case}/sizeof *w{case} == 2, \"bound\");"))
                        body.append(f"{{ struct S a[] = {{{initializer}}}; "
                                    f"if (sizeof a / sizeof *a != 2) return 4; "
                                    f"struct S *v = a; if ({condition}) return 5; "
                                    f"v = u{case}; if ({condition}) return 6; "
                                    f"v = w{case}; if ({condition}) return 7; }}")
                    case += 1
    body.append("return 0; }")
    return "\n".join(declarations + body)


def bitfield_initializer_matrix():
    """Check overridden bit-fields and adjacent members without padding assumptions."""
    rng = Random(50266)
    declarations = ["struct S { unsigned a:5; struct { signed b:7; _Bool c:1; "
                    "unsigned :0; unsigned d:10; } s; int x; unsigned e:4; };"]
    body = ["int main(void) {"]
    fields = ("a", "s.b", "s.c", "s.d", "x", "e")
    for index in range(120):
        values, initializers = [0] * len(fields), []
        for _ in range(rng.randint(4, 12)):
            choice = rng.randrange(7)
            if choice == 6:
                b, c = rng.randrange(-64, 64), rng.randrange(2)
                values[1:4] = [b, c, 0]
                initializers.append(f".s={{{b},{c}}}")
            else:
                ranges = ((0, 32), (-64, 64), (0, 2), (0, 1024), (-100, 101), (0, 16))
                value = rng.randrange(*ranges[choice])
                values[choice] = value
                initializers.append(f".{fields[choice]}={value}")
        initializer = ",".join(initializers)
        declarations.append(f"static struct S s{index} = {{{initializer}}};")

        def condition():
            return " || ".join(f"v.{field} != {value}" for field, value in zip(fields, values))

        body.append(f"{{ struct S v = {{{initializer}}}; if ({condition()}) return {index + 1}; "
                    f"v = s{index}; if ({condition()}) return {index + 1};")
        for member, value in ((3, 1023 - values[3]), (1, -1 - values[1]),
                              (2, 1 - values[2]), (0, 31 - values[0]),
                              (5, 15 - values[5])):
            values[member] = value
            body.append(f"v.{fields[member]} = {value}; if ({condition()}) return {index + 1};")
        body.append("}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def incomplete_array_initializer_matrix():
    """Infer array bounds from sparse designators and positional continuation."""
    rng = Random(51820)
    declarations = []
    body = ["int main(void) {"]
    for case in range(60):
        values, entries = {}, []
        for _ in range(rng.randint(3, 8)):
            row, column = rng.randrange(9), rng.randrange(3)
            position = row * 3 + column
            value = rng.randrange(1, 1000)
            entries.append(f"[{row}][{column}] = {value}")
            values[position] = value
            for _ in range(rng.randrange(4)):
                position += 1
                value = rng.randrange(1, 1000)
                entries.append(str(value))
                values[position] = value
        rows = max(values) // 3 + 1
        initializer = ", ".join(entries)
        declarations.append(f"static int s{case}[][3] = {{{initializer}}};")
        declarations.append(f"static _Thread_local int t{case}[][3] = {{{initializer}}};")
        body.append(f"{{ int a[][3] = {{{initializer}}}; "
                    f"if (sizeof a != {rows} * 3 * sizeof(int) || "
                    f"sizeof s{case} != sizeof a || sizeof t{case} != sizeof a) return 1;")
        for position in range(rows * 3):
            row, column = divmod(position, 3)
            expected = values.get(position, 0)
            body.append(f"if (a[{row}][{column}] != {expected} || "
                        f"s{case}[{row}][{column}] != {expected} || "
                        f"t{case}[{row}][{column}] != {expected}) return 2;")
        body.append("}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def union_array_override_matrix():
    """Track overrides in separate union-array elements and surrounding fields."""
    rng = Random(917532)
    declarations = ["union U {int a[3]; struct {int x,y,z;} s;};",
                    "struct S {union U u[2]; int tail[2];};"]
    body = ["int main(void) {"]
    for index in range(300):
        active, values, tail, initializers = ["a", "a"], [[0, 0, 0], [0, 0, 0]], [0, 0], []
        for _ in range(rng.randint(4, 15)):
            action, item, element, value = rng.randrange(6), rng.randrange(2), rng.randrange(3), rng.randint(-99, 99)
            if action < 2:
                member = "a" if action == 0 else "s"
                if active[item] != member:
                    active[item], values[item] = member, [0, 0, 0]
                values[item][element] = value
                designator = f"a[{element}]" if member == "a" else f"s.{'xyz'[element]}"
                initializers.append(f".u[{item}].{designator}={value}")
            elif action < 4:
                member = "a" if action == 2 else "s"
                active[item], values[item] = member, [value, value + 1, value + 2]
                initializers.append(f".u[{item}]={{.{member}={{{value},{value + 1},{value + 2}}}}}")
            elif action == 4:
                tail[item] = value
                initializers.append(f".tail[{item}]={value}")
            else:
                values[item] = [value, 0, 0]
                initializers.append(f".u[{item}].{active[item]}={{{value}}}")
        fields = [(f"u[{item}].a[{element}]" if active[item] == "a" else
                   f"u[{item}].s.{'xyz'[element]}", values[item][element])
                  for item in range(2) for element in range(3)]
        fields += [(f"tail[{item}]", tail[item]) for item in range(2)]
        initializer = ", ".join(initializers)
        condition = " || ".join(f"v.{field} != {value}" for field, value in fields)
        declarations.append(f"static struct S s{index} = {{{initializer}}};")
        body.append(f"{{ struct S v = {{{initializer}}}; if ({condition}) return 1; "
                    f"v = s{index}; if ({condition}) return 1; }}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def mixed_string_bitfield_override_matrix(start=0, count=300):
    """Track string, bit-field and integer overrides in nested structures."""
    rng = Random(77129)
    declarations = ["struct T {char name[4]; unsigned flag:3; int nums[3];};",
                    "struct S {struct T t[2]; int tail;};"]
    body = ["int main(void) {"]
    for index in range(start + count):
        names, flags, numbers, tail = [[0] * 4 for _ in range(2)], [0, 0], [[0] * 3 for _ in range(2)], 0
        initializers = []
        for _ in range(rng.randint(4, 15)):
            action, item, element, value = rng.randrange(6), rng.randrange(2), rng.randrange(3), rng.randint(1, 7)
            if action == 0:
                text = rng.choice(("abc", "xy", "q", ""))
                names[item] = [ord(ch) for ch in text] + [0] * (4 - len(text))
                initializers.append(f'.t[{item}].name="{text}"')
            elif action == 1:
                names[item][element] = value + 65
                initializers.append(f".t[{item}].name[{element}]={value + 65}")
            elif action == 2:
                flags[item] = value
                initializers.append(f".t[{item}].flag={value}")
            elif action == 3:
                numbers[item][element] = value
                initializers.append(f".t[{item}].nums[{element}]={value}")
            elif action == 4:
                names[item], flags[item], numbers[item] = [ord("p"), ord("q"), 0, 0], value, [value, value + 1, 0]
                initializers.append(f'.t[{item}]={{.name="pq", .flag={value}, .nums={{{value},{value + 1}}}}}')
            else:
                tail = value
                initializers.append(f".tail={value}")
        if index < start:
            continue
        fields = [(f"t[{item}].name[{element}]", names[item][element])
                  for item in range(2) for element in range(4)]
        fields += [(f"t[{item}].flag", flags[item]) for item in range(2)]
        fields += [(f"t[{item}].nums[{element}]", numbers[item][element])
                   for item in range(2) for element in range(3)]
        fields.append(("tail", tail))
        initializer = ", ".join(initializers)
        condition = " || ".join(f"v.{field} != {value}" for field, value in fields)
        declarations.append(f"static struct S s{index} = {{{initializer}}};")
        body.append(f"{{ struct S v = {{{initializer}}}; if ({condition}) return 1; "
                    f"v = s{index}; if ({condition}) return 1; }}")
    body.append("return 0; }")
    return "\n".join(declarations + body)


def aggregate_override_side_effect_matrix():
    """Track partially overridden aggregate calls and scalar side effects."""
    rng = Random(601769)
    lines = [
        "struct T {int a[2]; int b;};",
        "struct S {struct T t[2]; int tail;};",
        "static int aggregate_calls[2], scalar_calls[16];",
        "static struct T make(int i) { ++aggregate_calls[i]; return (struct T){{10*i+1, 10*i+2}, 10*i+3}; }",
        "static int take(int i, int value) { ++scalar_calls[i]; return value; }",
        "int main(void) {",
    ]
    for case in range(200):
        values = [[1, 2, 3], [11, 12, 13]]
        origin = [[True] * 3 for _ in range(2)]
        winners = [[None] * 3 for _ in range(2)]
        initializers = [".t[0]=make(0)", ".t[1]=make(1)"]
        for serial in range(rng.randint(2, 12)):
            action, item, element, value = rng.randrange(4), rng.randrange(2), rng.randrange(2), rng.randrange(20, 90)
            expression = f"take({serial},{value})"
            if action == 0:
                values[item][element], origin[item][element], winners[item][element] = value, False, serial
                initializers.append(f".t[{item}].a[{element}]={expression}")
            elif action == 1:
                values[item][2], origin[item][2], winners[item][2] = value, False, serial
                initializers.append(f".t[{item}].b={expression}")
            elif action == 2:
                values[item][:2], origin[item][:2], winners[item][:2] = [value, 0], [False] * 2, [serial, None]
                initializers.append(f".t[{item}].a={{{expression}}}")
            else:
                values[item], origin[item], winners[item] = [value, 0, 0], [False] * 3, [serial, None, None]
                initializers.append(f".t[{item}]={{.a={{{expression}}}}}")
        fields = [(f"t[{i}].a[{j}]", values[i][j]) for i in range(2) for j in range(2)]
        fields += [(f"t[{i}].b", values[i][2]) for i in range(2)]
        fields.append(("tail", 0))
        condition = " || ".join(f"v.{field}!={value}" for field, value in fields)
        calls = [f"aggregate_calls[{i}]{'!=1' if any(origin[i]) else '>1'}" for i in range(2)]
        required = {winner for item in winners for winner in item if winner is not None}
        calls += [f"scalar_calls[{i}]{'!=1' if i in required else '>1'}" for i in range(12)]
        lines.append("{ for (int i=0;i<2;i++) aggregate_calls[i]=0; "
                     "for (int i=0;i<16;i++) scalar_calls[i]=0;")
        lines.append(f" struct S v={{{', '.join(initializers)}}};")
        lines.append(f" if ({condition} || {' || '.join(calls)}) return 1; }}")
    lines.append("return 0; }")
    return "\n".join(lines)
