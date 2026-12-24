"""C11 translation, constraint, and execution cases grouped by language feature."""

# Each executable checks observable behavior and exits zero on success.
EXECUTION = {
    "void-pointer-relational": r'''
        #include <stddef.h>
        int main(void) {
            int values[2] = {1, 2};
            void *first = values, *second = values + 1;
            return !(first < second && second > first &&
                     first <= first && second >= second);
        }
    ''',
    "declaration-named-void-parameter": r'''
        void f(void x);
        static inline int declared(void);
        int main(void) { return 0; }
    ''',
    "null-pointer-function-cast": r'''
        #include <stddef.h>
        typedef void (*F)(void);
        int main(void) {
            F first = (F)(void *)0;
            F second = (F)NULL;
            F third = (void *)0;
            return first != 0 || second != 0 || third != 0;
        }
    ''',
    "old-style-main": r'''
        int main(argc, argv)
            int argc;
            char *argv[];
        {
            return argc < 1 || !argv;
        }
    ''',
    "inline-declaration-then-definition": r'''
        inline int value(void);
        int value(void) { return 7; }
        int main(void) { return value() != 7; }
    ''',
    "static-floating-division-special": r'''
        static double nan_d = 0.0 / 0.0;
        static double inf_d = 1.0 / 0.0;
        static double ninf_d = 1.0 / -0.0;
        static float nan_f = 0.0f / 0.0f;
        static float inf_f = 1.0f / 0.0f;
        static float ninf_f = 1.0f / -0.0f;
        static long double nan_l = 0.0L / 0.0L;
        static long double inf_l = 1.0L / 0.0L;
        static long double ninf_l = 1.0L / -0.0L;
        int main(void) {
            if (!(nan_d != nan_d) || !(inf_d > 0) || !(ninf_d < 0)) return 1;
            if (!(nan_f != nan_f) || !(inf_f > 0) || !(ninf_f < 0)) return 2;
            if (!(nan_l != nan_l) || !(inf_l > 0) || !(ninf_l < 0)) return 3;
            return 0;
        }
    ''',
    "inline-function-typedef-declaration": r'''
        typedef int Function(int);
        inline Function value;
        inline int value(int n) { return n + 3; }
        extern Function value;
        int main(void) {
            Function *pointer = value;
            return value(4) != 7 || pointer(5) != 8;
        }
    ''',
    "void-expression-valid-contexts": r'''
        static int count;
        static void mark(int amount) { count += amount; }
        int main(void) {
            (1 ? mark(1) : mark(100));
            (0 ? mark(100) : (void)0);
            _Generic(0, int: mark(2), default: mark(100));
            (0, (void)0, mark(3));
            return count != 6;
        }
    ''',
    "call-incomplete-pointer-then-completed-value": r'''
        struct Item;
        static int is_null(struct Item *p) { return p == 0; }
        static int read_item(struct Item value);
        static int early(void) { return is_null(0); }
        struct Item { int value; };
        static int read_item(struct Item value) { return value.value; }
        int main(void) {
            struct Item item = {19};
            return !early() || is_null(&item) || read_item(item) != 19;
        }
    ''',
    "call-after-return-type-completion": r'''
        struct Result;
        static struct Result make(void);
        static struct Result (*factory)(void) = make;
        static int inspect(void) { return sizeof &make == sizeof factory; }
        struct Result { int value; };
        static struct Result make(void) { return (struct Result){17}; }
        int main(void) { return !inspect() || make().value != 17 || factory().value != 17; }
    ''',
    "call-void-comma-argument": r'''
        #include <stdarg.h>
        static int calls;
        static void mark(void) { ++calls; }
        static int fixed(int value) { return value; }
        static int variadic(int count, ...) {
            va_list args;
            va_start(args, count);
            int result = va_arg(args, int);
            va_end(args);
            return result;
        }
        int main(void) {
            int (*without_prototype)() = fixed;
            return fixed((mark(), 3)) != 3 || variadic(1, (mark(), 4)) != 4 ||
                   without_prototype((mark(), 5)) != 5 || calls != 3;
        }
    ''',
    "switch-enums-and-bitfield-promotions": r'''
        #include <limits.h>
        enum Positive { POS_ZERO = 0, POS_ONE = 1 };
        enum Signed { NEGATIVE = -1, SIGNED_ZERO = 0 };
        struct Fields { unsigned int small : 3; signed int signed_small : 4; _Bool flag : 1; };
        static int positive(enum Positive value) {
            switch (value) {
            case -1: return 1;
            case 0: return 2;
            case 1: return 3;
            default: return 4;
            }
        }
        static int negative(enum Signed value) {
            switch (value) {
            case UINT_MAX: return 1;
            case 0: return 2;
            default: return 3;
            }
        }
        static int fields(struct Fields value) {
            int result = 0;
            _Static_assert(_Generic(+value.small, int: 1, default: 0), "unsigned field promotion");
            _Static_assert(_Generic(+value.signed_small, int: 1, default: 0), "signed field promotion");
            _Static_assert(_Generic(+value.flag, int: 1, default: 0), "bool field promotion");
            switch (value.small) {
            case 0: result += 1; break;
            case 7: result += 2; break;
            case 8: result += 4; break;
            }
            switch (value.signed_small) {
            case -8: result += 8; break;
            case 7: result += 16; break;
            }
            switch (value.flag) {
            case 0: result += 32; break;
            case 1: result += 64; break;
            case 2: result += 128; break;
            }
            return result;
        }
        int main(void) {
            volatile unsigned int maximum = UINT_MAX;
            if (positive((enum Positive)maximum) != 1 || positive(POS_ZERO) != 2 ||
                positive(POS_ONE) != 3 || negative(NEGATIVE) != 1 || negative(SIGNED_ZERO) != 2)
                return 1;
            if (fields((struct Fields){7, -8, 1}) != 74 ||
                fields((struct Fields){0, 7, 0}) != 49) return 2;
            switch ((enum Positive)UINT_MAX) { case -1: break; default: return 3; }
            return 0;
        }
    ''',
    "for-static-assert-declaration": r'''
        #include <assert.h>
        struct Existing { int value; };
        enum ExistingEnum { positive = 1 };
        static int calls;
        static int dimension(void) { return ++calls + 2; }
        int main(void) {
            int count = 0, total = 0;
            for (_Static_assert(sizeof(int) >= 2, "integer size"); count < 3; ++count)
                total += count;
            for (static_assert(1, "assert header"); ; ) break;
            for (_Static_assert(sizeof(struct Existing) > 0 && positive, "existing names"); ; ) break;
            for (_Static_assert(sizeof(struct { int field; }) > 0, "anonymous type"); ; ) break;
            for (int n = 3, values[dimension()]; n > 0; --n) {
                if (calls != 1 || sizeof values != 3 * sizeof(int)) return 1;
                values[n - 1] = n;
                total += values[n - 1];
            }
            return count != 3 || total != 9 || calls != 1;
        }
    ''',
    "record-static-assertions": r'''
        #include <assert.h>
        #include <stddef.h>
        struct Inner {
            _Static_assert(sizeof(int) >= 2, "before first member");
            int value;
            static_assert(sizeof(char) == 1, "after member");
        };
        union Choice {
            _Static_assert(sizeof(struct Inner) >= sizeof(int), "union assertion");
            struct Inner inner;
            _Static_assert(1, "between members");
            long other;
        };
        struct Tagged {
            _Static_assert(sizeof(struct Introduced { int value; }) == sizeof(int), "struct tag");
            struct Introduced member;
            _Static_assert(sizeof(union IntroducedUnion { int value; }) == sizeof(int), "union tag");
            union IntroducedUnion alternate;
            _Static_assert(_Generic((struct Introduced *)0, struct Introduced *: 1, default: 0),
                           "generic selection");
        };
        struct Record {
            _Static_assert(sizeof(enum { WIDTH = 3 }) > 0, "enumerator scope");
            int values[WIDTH];
            union { _Static_assert(WIDTH == 3, "anonymous assertion"); int x; long y; };
            _Static_assert(1, "trailing assertion");
        };
        struct Flexible {
            int count;
            int values[];
            _Static_assert(WIDTH == 3, "after flexible member");
        };
        int main(void) {
            struct Inner inner = {7};
            union Choice choice = {.inner = inner};
            struct Tagged tagged = {{13}, {.value = 17}};
            struct Record record = {.values = {2, 3, 5}, .x = 11};
            _Static_assert(offsetof(struct Inner, value) == 0, "assertions occupy no storage");
            _Static_assert(offsetof(struct Flexible, values) >= sizeof(int), "flexible member");
            return WIDTH != 3 || choice.inner.value != 7 || tagged.member.value != 13 ||
                   tagged.alternate.value != 17 || record.values[2] != 5 || record.x != 11;
        }
    ''',
    "c11-qualified-array-void-pointer": r'''
        static const int data[2][3] = {{1, 2, 3}, {4, 5, 6}};
        static void *address(const int (*p)[2][3]) { return p; }
        static int read_pointer(void *p) {
            const int (*q)[2][3] = p;
            return (*q)[1][2];
        }
        int main(void) {
            void *p = &data;
            volatile int values[3] = {7, 8, 9};
            void *v = &values;
            volatile int (*q)[3] = v;
            const void *cv = &data;
            _Static_assert(_Generic(1 ? &data : p, void *:1, default:0), "unqualified array");
            _Static_assert(_Generic(1 ? cv : &data, const void *:1, default:0), "qualified void");
            return p != address(&data) || read_pointer(&data) != 6 || (*q)[2] != 9;
        }
    ''',
    "composite-nested-array-declarations": r'''
        static int grid[2][3] = {{1, 2, 3}, {4, 5, 6}};
        extern int (*matrix_ptr)[][3];
        extern int (*matrix_ptr)[2][3];
        int (*matrix_ptr)[2][3] = &grid;
        int (*matrix(void))[][3];
        int (*matrix(void))[2][3];
        int (*matrix(void))[2][3] { return &grid; }
        int read_matrix(int (*)[][3]);
        int read_matrix(int (*)[2][3]);
        int read_matrix(int (*p)[2][3]) { return (*p)[1][2]; }
        int main(void) {
            extern int (*matrix_ptr)[][3];
            _Static_assert(sizeof *matrix_ptr == 6 * sizeof(int), "pointer composite");
            _Static_assert(sizeof *matrix() == 6 * sizeof(int), "return composite");
            return (*matrix_ptr)[0][2] != 3 || (*matrix())[1][1] != 5 ||
                   read_matrix(&grid) != 6;
        }
    ''',
    "bitfield-update-expression-types": r'''
        #include <limits.h>
        #include <stdarg.h>
        struct Bits { volatile unsigned int narrow:3; unsigned int :0; unsigned int full:32; };
        static int check_args(int count, ...) {
            va_list args;
            va_start(args, count);
            unsigned int a = va_arg(args, unsigned int);
            unsigned int b = va_arg(args, unsigned int);
            va_end(args);
            return count != 2 || a != 0 || b != 7;
        }
        int main(void) {
            struct Bits value = {1, 0};
            _Static_assert(_Generic(+value.narrow, int: 1, default: 0), "field promotion");
            _Static_assert(_Generic((value.narrow = 2), unsigned int: 1, default: 0), "assignment type");
            _Static_assert(_Generic((value.narrow += 1), unsigned int: 1, default: 0), "compound type");
            _Static_assert(_Generic((value.narrow++), unsigned int: 1, default: 0), "postfix type");
            _Static_assert(_Generic((++value.narrow), unsigned int: 1, default: 0), "prefix type");
            if (sizeof(value.narrow = 3) != sizeof(unsigned int) || value.narrow != 1) return 1;
            if ((value.narrow = 0) - 1 != UINT_MAX || value.narrow != 0) return 2;
            if ((value.narrow += 7) != 7 || value.narrow++ != 7 || value.narrow != 0) return 3;
            if (check_args(2, (value.narrow = 0), (value.full = 7))) return 4;
            return value.narrow != 0 || value.full != 7;
        }
    ''',
    "return-value-conversions": r'''
        #include <stddef.h>
        struct Pair { const int x; int y; };
        typedef int Function(int);
        static int increment(int x) { return x + 1; }
        static Function *choose(void) { return increment; }
        static const int *add_qualifier(int *p) { return p; }
        static _Bool is_present(void *p) { return p; }
        static struct Pair identity(const struct Pair value) { return value; }
        static void stop(void) { return; }
        int main(void) {
            int values[] = {2, 3};
            struct Pair pair = {4, 5};
            struct Pair copy = identity(pair);
            stop();
            return choose()(3) != 4 || add_qualifier(values)[1] != 3 ||
                   !is_present(values) || is_present(NULL) || copy.x != 4 || copy.y != 5;
        }
    ''',
    "address-of-void-dereference": r'''
        static void *p = &*(void *)0;
        int main(void) {
            int value = 7;
            void *q = &value;
            void *result = &*q;
            return p != 0 || result != &value;
        }
    ''',
    "extern-incomplete-void-declarations": r'''
        typedef void V;
        extern void first;
        extern V first;
        extern const void qualified;
        extern _Atomic(void) atomic_object;
        extern _Thread_local void thread_object;
        static int check(void) {
            extern void first;
            extern volatile void block_only;
            extern _Thread_local void thread_object;
            return 0;
        }
        int main(void) { return check(); }
    ''',
    "initializer-continuation-aggregate-expression": r'''
        struct Pair { int x, y; };
        struct Triple { int x, y, z; };
        struct Box { struct Triple value; int tail; };
        struct Outer { struct Box boxes[2]; int last; };
        static int calls;
        static struct Pair make(void) { ++calls; return (struct Pair){6, 7}; }
        static struct Triple make_triple(void) { ++calls; return (struct Triple){2, 3, 5}; }
        int main(void) {
            struct Pair values[] = {[1] = make(), [0].y = 3, 4};
            if (calls != 1 || values[0].x != 0 || values[0].y != 3 ||
                values[1].x != 4 || values[1].y != 7) return 1;
            calls = 0;
            struct Outer nested = {.boxes[1].value = make_triple(),
                                   .boxes[0].tail = 7, 11, 12};
            if (calls != 1 || nested.boxes[0].tail != 7 || nested.boxes[1].value.x != 11 ||
                nested.boxes[1].value.y != 12 || nested.boxes[1].value.z != 5 ||
                nested.boxes[1].tail != 0 || nested.last != 0) return 2;
            calls = 0;
            struct Outer replaced = {.boxes[1].value = make_triple(),
                                     .boxes[0].tail = 7, 11, 12, 13, 14, 15};
            if (calls > 1 || replaced.boxes[0].tail != 7 || replaced.boxes[1].value.x != 11 ||
                replaced.boxes[1].value.y != 12 || replaced.boxes[1].value.z != 13 ||
                replaced.boxes[1].tail != 14 || replaced.last != 15) return 3;
            return 0;
        }
    ''',
    "initializer-continuation-string": r'''
        static char text[][4] = {[1] = "hi", [0][3] = 'Z', 'X'};
        static _Thread_local char thread_text[][4] = {[1] = "hi", [0][3] = 'Z', 'X'};
        int main(void) {
            char local[][4] = {[1] = "hi", [0][3] = 'Z', 'X'};
            return text[0][3] != 'Z' || text[1][0] != 'X' || text[1][1] != 'i' || text[1][2] ||
                   thread_text[0][3] != 'Z' || thread_text[1][0] != 'X' || thread_text[1][1] != 'i' || thread_text[1][2] ||
                   local[0][3] != 'Z' || local[1][0] != 'X' || local[1][1] != 'i' || local[1][2];
        }
    ''',
    "initializer-continuation-revisits-union": r'''
        union U { struct { int a, b; } s; int array[2]; };
        struct V { union U u; int x; };
        static struct V same[] = {[1].u.s.b = 7, [0].x = 3, 4};
        static struct V changed[] = {[1].u.array[1] = 7, [0].x = 3, 4};
        int main(void) {
            struct V local_same[] = {[1].u.s.b = 7, [0].x = 3, 4};
            struct V local_changed[] = {[1].u.array[1] = 7, [0].x = 3, 4};
            return same[1].u.s.a != 4 || same[1].u.s.b != 7 ||
                   changed[1].u.s.a != 4 || changed[1].u.s.b != 0 ||
                   local_same[1].u.s.a != 4 || local_same[1].u.s.b != 7 ||
                   local_changed[1].u.s.a != 4 || local_changed[1].u.s.b != 0;
        }
    ''',
    "old-atomic-parameters": r'''
        #include <stdatomic.h>
        static int old(_Atomic int, _Atomic double, _Atomic int);
        static int old(x, y, z) _Atomic unsigned char x; _Atomic float y; volatile _Atomic int z; {
            int before = atomic_fetch_add(&x, 4);
            y += 0.5f;
            z += 3;
            return before == 5 && x == 9 && y == 1.75f && z == 10;
        }
        static int modern(_Atomic int x) { return atomic_fetch_add(&x, 2) == 6 && x == 8; }
        int main(void) {
            int (*typed)(_Atomic int, _Atomic double, _Atomic int) = old;
            return !old(5, 1.25, 7) || !typed((unsigned char)5, 1.25f, 7) || !modern(6);
        }
    ''',
    "nested-tags-in-declarations-without-declarators": r'''
        struct { enum { FIRST = 3 } member; };
        _Alignas(_Alignof(struct Align { int value; })) int;
        _Atomic(struct Atom { int value; });
        struct { struct Nested { int value; } member; };
        int main(void) {
            struct Align a = {1};
            struct Atom b = {2};
            struct Nested c = {3};
            return FIRST != 3 || a.value + b.value + c.value != 6;
        }
    ''',
    "static-double-division-rounding": r'''
        static double quotient = 0x1085d2123f14e3p-52 / 0x1f4066c44a9420p-52;
        int main(void) {
            volatile double a = 0x1085d2123f14e3p-52;
            volatile double b = 0x1f4066c44a9420p-52;
            return quotient != 0x10eb1e73bce8e3p-53 || quotient != a / b;
        }
    ''',
    "synchronous-signal-longjmp": r'''
        #include <setjmp.h>
        #include <signal.h>
        static jmp_buf saved;
        static volatile sig_atomic_t received;
        static void handler(int value) {
            received = value;
            longjmp(saved, 5);
        }
        int main(void) {
            void (*previous)(int) = signal(SIGTERM, handler);
            if (previous == SIG_ERR) return 1;
            switch (setjmp(saved)) {
            case 0:
                if (raise(SIGTERM)) return 2;
                return 3;
            case 5:
                if (received != SIGTERM) return 4;
                break;
            default: return 5;
            }
            return signal(SIGTERM, previous) == SIG_ERR;
        }
    ''',
    "setjmp-recursive-vla-scopes": r'''
        #include <setjmp.h>
        static jmp_buf saved;
        _Noreturn static void jump(unsigned depth, int result) {
            volatile unsigned values[1024 + depth];
            values[0] = depth;
            values[1023 + depth] = depth + 1;
            if (depth) jump(depth - 1, result);
            longjmp(saved, result + (int)(values[0] != 0));
        }
        int main(void) {
            volatile unsigned round = 0;
            switch (setjmp(saved)) {
            case 0: if (round != 0) return 1; break;
            case 1: if (round == 0 || round >= 512) return 2; break;
            case 37: if (round != 512) return 3; break;
            default: return 4;
            }
            if (round < 512) {
                ++round;
                jump(8, round == 512 ? 37 : 0);
            }
            return round != 512;
        }
    ''',
    "old-function-name-in-parameter-declarations": r'''
        static int self(n, a) int n; int a[sizeof &self]; {
            return n + a[0];
        }
        static int shadow(shadow) int shadow[sizeof &shadow]; {
            return shadow[0];
        }
        int main(void) {
            int values[sizeof &self] = {3};
            return self(4, values) != 7 || shadow(values) != 3;
        }
    ''',
    "old-parameter-declaration-scope": r'''
        #include <stddef.h>
        static int count = 7, observed;
        static int bound(int value) { observed = value; return value; }
        static int outer_name(count, array) int array[][bound(count)]; int count; {
            size_t width = sizeof *array;
            return observed != 7 || width != 7 * sizeof(int) ||
                   count != 2 || array[1][6] != 12;
        }
        static int same_declaration(n, array) int n, array[][n]; {
            size_t width = sizeof *array;
            n = 9;
            return width != 3 * sizeof(int) || sizeof *array != width || array[1][2] != 6;
        }
        int main(void) {
            int a[2][7] = {{0}, {0, 0, 0, 0, 0, 0, 12}};
            int b[2][3] = {{1, 2, 3}, {4, 5, 6}};
            return outer_name(2, a) || same_declaration(3, b);
        }
    ''',
    "anonymous-designator-continuation": r'''
        struct S { int start; union { struct { int a, b; }; int c; }; int tail; };
        #define INITIALIZERS \
            {.a = 1, 2, 3}, {.a = 4, .b = 5, 6}, {.b = 7, 8}, \
            {.c = 9, 10}, {.a = 1, .c = 9, .b = 2}
        static struct S values[] = {INITIALIZERS};
        static int check(const struct S *v) {
            return v[0].start || v[0].a != 1 || v[0].b != 2 || v[0].tail != 3 ||
                   v[1].start || v[1].a != 4 || v[1].b != 5 || v[1].tail != 6 ||
                   v[2].start || v[2].a || v[2].b != 7 || v[2].tail != 8 ||
                   v[3].start || v[3].c != 9 || v[3].tail != 10 ||
                   v[4].start || v[4].a || v[4].b != 2 || v[4].tail;
        }
        int main(void) {
            struct S local[] = {INITIALIZERS};
            return check(values) || check(local);
        }
    ''',
    "conditional-null-pointer-runtime": r'''
        static int calls;
        static int add_one(int value) { ++calls; return value + 1; }
        int main(void) {
            int value = 7, control = 1;
            int *const plain = &value;
            const int *qualified = &value;
            volatile int *observed = &value;
            _Static_assert(_Generic(1 ? qualified : observed,
                                    const volatile int *:1, default:0), "qualifiers");
            _Static_assert(_Generic(1 ? add_one : (void *)0,
                                    int (*)(int):1, default:0), "function pointer");
            const volatile int *chosen = control++ ? qualified : observed;
            if (control != 2 || chosen != plain || *chosen != 7) return 1;
            int (*function)(int) = control++ ? add_one : (1 ? 0 : (1 / 0));
            if (control != 3 || !function || function(4) != 5 || calls != 1) return 2;
            function = control++ == 3 ? (void *)0 : add_one;
            if (control != 4 || function != 0 || calls != 1) return 3;
            return (control++ == 4 ? plain : (void *)0) != &value || control != 5;
        }
    ''',
    "conditional-vla-void-sequencing": r'''
        #include <stddef.h>
        static int observed, calls;
        static void change(int branch, int condition) {
            observed = 10 * branch + condition;
            calls++;
        }
        int main(void) {
            for (int choice = 0; choice < 2; choice++) {
                int condition = choice, n = 2, m = 3;
                size_t result = condition++ ? sizeof(int[n++]) : sizeof(int[m++]);
                if (condition != choice + 1 || n != 2 + choice || m != 4 - choice ||
                    result != (size_t)(choice ? 2 : 3) * sizeof(int)) return 1;
                condition = choice; calls = 0; observed = 0;
                condition++ ? change(1, condition) : change(2, condition);
                if (condition != choice + 1 || calls != 1 ||
                    observed != (choice ? 11 : 21) + choice) return 2;
                condition = choice; calls = 0;
                (void)(condition++ ? (change(1, condition), 0) : (change(2, condition), 0));
                if (condition != choice + 1 || calls != 1 ||
                    observed != (choice ? 11 : 21) + choice) return 3;
            }
            return 0;
        }
    ''',
    "macro-paste-and-rescan-forms": r'''
        #include <string.h>
        #define JOIN_RAW(a, b) a ## b
        #define JOIN(a, b) JOIN_RAW(a, b)
        #define STRING_RAW(x) #x
        #define STRING(x) STRING_RAW(x)
        #define FIRST 1
        #define SECOND 2
        #define FIRSTSECOND 34
        #define LEFT alpha
        #define RIGHT beta
        #define LEFTRIGHT 56
        #define alphabeta 78
        #define KEY1 3
        #define KEY2 4
        #define KEY1KEY2 90
        #if JOIN_RAW(FIRST, SECOND) != 34 || JOIN(FIRST, SECOND) != 12
        #error incorrect token pasting or rescan
        #endif
        _Static_assert(JOIN_RAW(LEFT, RIGHT) == 56, "raw identifiers");
        _Static_assert(JOIN(LEFT, RIGHT) == 78, "expanded identifiers");
        _Static_assert(JOIN_RAW(KEY1, KEY2) == 90 && JOIN(KEY1, KEY2) == 34,
                       "macro names and numeric tokens");
        _Static_assert(JOIN(123, ULL) == 123ULL, "integer suffix");
        static double hexadecimal = JOIN_RAW(0x1, p3);
        static double decimal = JOIN_RAW(1, e2);
        int main(void) {
            if (hexadecimal != 8.0 || decimal != 100.0) return 1;
            if (strcmp(STRING(JOIN_RAW(FIRST, SECOND)), "34") ||
                strcmp(STRING(JOIN(FIRST, SECOND)), "12")) return 2;
            if (JOIN_RAW(, FIRST) != 1 || JOIN_RAW(SECOND, ) != 2 ||
                strcmp(STRING_RAW(JOIN(LEFT, RIGHT)), "JOIN(LEFT, RIGHT)")) return 3;
            return 0;
        }
    ''',
    "qualified-unary-and-shift-values": r'''
        #include <stdatomic.h>
        static int take(long value) { return value == 7; }
        int main(void) {
            volatile _Atomic long negative = ATOMIC_VAR_INIT(-7);
            const volatile unsigned long bits = 5;
            _Atomic unsigned long shifted = ATOMIC_VAR_INIT(3);
            volatile _Atomic double a = ATOMIC_VAR_INIT(1.5), b = ATOMIC_VAR_INIT(2.0);
            _Static_assert(_Generic(-negative, long:1, default:0), "unary minus");
            _Static_assert(_Generic(~bits, unsigned long:1, default:0), "complement");
            _Static_assert(_Generic(shifted << 2, unsigned long:1, default:0), "shift");
            _Static_assert(_Generic(a + b, double:1, default:0), "floating sum");
            if (!take(-negative) || ~bits != ~5UL || (shifted << 2) != 12UL) return 1;
            if ((1 ? -negative : 0L) != 7 || (shifted >> 1) != 1UL || a + b != 3.5) return 2;
            atomic_store(&negative, -9);
            atomic_store(&shifted, 5);
            return -negative != 9 || (shifted << 1) != 10UL;
        }
    ''',
    "qualified-enum-bitfield-promotions": r'''
        #include <stdarg.h>
        enum Positive { ZERO, THREE = 3 };
        enum Negative { MINUS = -1, PLUS = 1 };
        struct Fields {
            const enum Positive positive:2;
            volatile enum Negative negative:2;
            unsigned char small:3;
            _Bool flag:1;
        };
        static int check(int marker, ...) {
            va_list ap;
            va_start(ap, marker);
            int positive = va_arg(ap, int), negative = va_arg(ap, int);
            int small = va_arg(ap, int), flag = va_arg(ap, int);
            va_end(ap);
            return marker != 1 || positive != 3 || negative != -1 || small != 7 || flag != 1;
        }
        int main(void) {
            struct Fields fields = {THREE, MINUS, 7, 1};
            _Static_assert(_Generic(+fields.positive, int:1, default:0), "positive enum");
            _Static_assert(_Generic(+fields.negative, int:1, default:0), "negative enum");
            _Static_assert(_Generic(+fields.small, int:1, default:0), "unsigned char");
            _Static_assert(_Generic(+fields.flag, int:1, default:0), "bool");
            if (check(1, fields.positive, fields.negative, fields.small, fields.flag)) return 1;
            fields.negative = PLUS;
            return fields.positive != THREE || fields.negative != PLUS || fields.small != 7;
        }
    ''',
    "wide-bitfield-integer-promotions": r'''
        #include <limits.h>
        #include <stdarg.h>
        struct Fields { unsigned long u:3; long s:3; unsigned long long q:3; };
        static int check(int marker, ...) {
            va_list ap;
            va_start(ap, marker);
            unsigned long u = va_arg(ap, unsigned long);
            long s = va_arg(ap, long);
            unsigned long long q = va_arg(ap, unsigned long long);
            va_end(ap);
            return marker != 1 || u != 0 || s != -3 || q != 7;
        }
        int main(void) {
            struct Fields x = {0, -3, 7};
            _Static_assert(_Generic(+x.u, unsigned long:1, default:0), "unsigned long");
            _Static_assert(_Generic(+x.s, long:1, default:0), "long");
            _Static_assert(_Generic(+x.q, unsigned long long:1, default:0), "unsigned long long");
            _Static_assert(_Generic(x.u << 1, unsigned long:1, default:0), "shift");
            _Static_assert(_Generic(1 ? x.q : 0, unsigned long long:1, default:0), "conditional");
            return x.u - 1 != ULONG_MAX || ~x.u != ULONG_MAX ||
                   check(1, x.u, x.s, x.q);
        }
    ''',
    "offsetof-anonymous-nested-members": r'''
        #include <stddef.h>
        struct Outer {
            char tag;
            union {
                long alternate;
                struct { short first; int values[3]; };
            };
            char tail;
        };
        _Static_assert(offsetof(struct Outer, values[2]) ==
                       offsetof(struct Outer, values) + 2 * sizeof(int), "array element");
        _Static_assert(offsetof(struct Outer, first) == offsetof(struct Outer, alternate),
                       "anonymous union");
        enum { LAST = offsetof(struct Outer, values[2]) };
        int main(void) {
            struct Outer item = {.tag = 1, .first = 2, .values = {3, 4, 5}, .tail = 6};
            char *base = (char *)&item;
            return base + offsetof(struct Outer, first) != (char *)&item.first ||
                   base + LAST != (char *)&item.values[2] ||
                   base + offsetof(struct Outer, tail) != (char *)&item.tail ||
                   item.tag != 1 || item.first != 2 || item.values[2] != 5 || item.tail != 6;
        }
    ''',
    "enum-reference-after-definition": r'''
        enum E { A = 3 };
        enum F { B = sizeof(enum E *) };
        static enum E value = A;
        int main(void) {
            enum E *p = &value;
            return *p != A || B != sizeof(p);
        }
    ''',
    "atomic-kill-dependency-values": r'''
        #include <stdatomic.h>
        struct Pair { int a, b; };
        static atomic_int shared = ATOMIC_VAR_INIT(7);
        int main(void) {
            int array[2] = {3, 4};
            struct Pair pair = {5, 6};
            int calls = 0;
            _Static_assert(_Generic(kill_dependency(array), int *: 1, default: 0),
                           "array argument converts to pointer");
            _Static_assert(_Generic(kill_dependency(shared), int: 1, default: 0),
                           "atomic argument produces a non-atomic value");
            struct Pair copy = kill_dependency(pair);
            int *p = kill_dependency(array);
            int value = kill_dependency(++calls);
            return p != array || p[1] != 4 || copy.a != 5 || copy.b != 6 ||
                   kill_dependency(shared) != 7 || value != 1 || calls != 1;
        }
    ''',
    "atomic-lock-free-argument-evaluation": r'''
        #include <stdatomic.h>
        static atomic_int value;
        static int calls;
        static atomic_int *object(void) { ++calls; return &value; }
        int main(void) {
            (void)atomic_is_lock_free(object());
            return calls != 1;
        }
    ''',
    "old-prototype-complex-aggregate": r'''
        #include <complex.h>
        struct Pair { double x; int y; };
        double mixed(int, double, float _Complex, struct Pair, int);
        double mixed(a, b, z, pair, flag)
            short a;
            float b;
            float _Complex z;
            struct Pair pair;
            _Bool flag;
        {
            return a + b + crealf(z) + cimagf(z) + pair.x + pair.y + flag;
        }
        int main(void) {
            double (*no_prototype)() = mixed;
            struct Pair pair = {3.5, 4};
            float _Complex z = CMPLXF(1.25f, -0.5f);
            return mixed(2, 0.75, z, pair, 1) != 12.0 ||
                   no_prototype((short)2, 0.75f, z, pair, 1) != 12.0;
        }
    ''',
    "variadic-list-pointer-and-copy": r'''
        #include <stdarg.h>
        struct Pair { long a, b; };
        static int take_int(va_list *list) { return va_arg(*list, int); }
        static double take_double(va_list *list) { return va_arg(*list, double); }
        static struct Pair take_pair(va_list *list) { return va_arg(*list, struct Pair); }
        static int check(int marker, ...) {
            va_list list, saved;
            va_start(list, marker);
            va_copy(saved, list);
            int a = take_int(&list);
            double b = take_double(&list);
            struct Pair c = take_pair(&list);
            int d = va_arg(list, int);
            int copy_a = take_int(&saved);
            double copy_b = va_arg(saved, double);
            struct Pair copy_c = take_pair(&saved);
            int copy_d = va_arg(saved, int);
            va_end(saved);
            va_end(list);
            return marker != 9 || a != 3 || b != 4.5 || c.a != 5 || c.b != 6 || d != 7 ||
                   copy_a != a || copy_b != b || copy_c.a != c.a || copy_c.b != c.b || copy_d != d;
        }
        int main(void) {
            float promoted = 4.5f;
            return check(9, (short)3, promoted, (struct Pair){5, 6}, 7);
        }
    ''',
    "variadic-list-indexed-side-effects": r'''
        #include <stdarg.h>
        struct Pair { long a, b; };
        static int check(int marker, ...) {
            va_list lists[2];
            int start = 0, destination = 1, source = 0, index = 0;
            va_start(lists[start++], marker);
            va_copy(lists[destination++], lists[source++]);
            unsigned int first = va_arg(lists[index++], unsigned int);
            double second = va_arg(lists[0], double);
            void *third = va_arg(lists[0], void *);
            struct Pair fourth = va_arg(lists[0], struct Pair);
            int copy_first = va_arg(lists[1], int);
            double copy_second = va_arg(lists[1], double);
            char *copy_third = va_arg(lists[1], char *);
            struct Pair copy_fourth = va_arg(lists[1], struct Pair);
            va_end(lists[0]);
            va_end(lists[1]);
            return marker != 1 || start != 1 || destination != 2 || source != 1 || index != 1 ||
                   first != 7 || second != 1.5 || third != copy_third ||
                   fourth.a != 11 || fourth.b != 12 || copy_first != 7 || copy_second != 1.5 ||
                   copy_fourth.a != 11 || copy_fourth.b != 12;
        }
        int main(void) {
            char text[] = "ok";
            return check(1, 7, 1.5f, text, (struct Pair){11, 12});
        }
    ''',
    "restrict-array-typedef": r'''
        typedef int *Row[2];
        typedef Row Matrix[2];
        typedef int *const ConstRow[2];
        struct Incomplete;
        typedef struct Incomplete *IncompleteRow[2];
        typedef void *VoidRow[2];
        int main(void) {
            int a = 1, b = 2, c = 3, d = 4;
            restrict Matrix m = {{&a, &b}, {&c, &d}};
            restrict ConstRow p = {&a, &b};
            restrict IncompleteRow incomplete = {0, 0};
            restrict VoidRow generic = {0, 0};
            int n = 2;
            typedef int *VariableRow[n];
            restrict VariableRow variable;
            variable[0] = &c;
            int calls = 0, e = 9;
            typedef int *SavedRow[(++calls, n)];
            restrict SavedRow saved;
            const restrict SavedRow fixed_pointers;
            n = 7;
            saved[0] = &e;
            _Static_assert(_Generic(&m[0][0], int *restrict *: 1, default: 0),
                           "restrict applies to pointer elements");
            _Static_assert(_Generic(&p[0], int *const restrict *: 1, default: 0),
                           "restrict combines with typedef element qualifiers");
            _Static_assert(_Generic(&saved[0], int *restrict *: 1, default: 0),
                           "restrict qualifies saved VLA pointer elements");
            _Static_assert(_Generic(&fixed_pointers[0], int *const restrict *: 1, default: 0),
                           "const restrict qualifies saved VLA pointer elements");
            *m[0][0] = 5;
            *m[1][1] = 8;
            *variable[0] = 6;
            return *m[0][0] != 5 || *variable[0] != 6 || *m[1][1] != 8 || *p[1] != 2 ||
                   sizeof variable != 2 * sizeof(int *) || sizeof saved != 2 * sizeof(int *) ||
                   sizeof fixed_pointers != 2 * sizeof(int *) || calls != 1 || *saved[0] != 9 ||
                   incomplete[0] || generic[1];
        }
    ''',
    "hex-long-double-rounding": r'''
        #include <float.h>
        #if LDBL_MANT_DIG == 64
        #define ABOVE 0x1.000000000000000100000000000001p0L
        #define BELOW 0x1.0000000000000000ffffffffffffffp0L
        #define TIE_EVEN 0x1.0000000000000001p0L
        #define TIE_ODD 0x1.0000000000000003p0L
        static volatile long double above = ABOVE, below = BELOW, tie = TIE_EVEN;
        static volatile long double odd = TIE_ODD;
        static volatile long double tiny_up = 0x1.000000000000000000000000000001p-16446L;
        static volatile long double tiny_tie = 0x1p-16446L;
        static int folded = (int)((ABOVE - 1.0L) / LDBL_EPSILON);
        static long double runtime(void) { return ABOVE; }
        int main(void) {
            return above != 1.0L + LDBL_EPSILON || below != 1.0L || tie != 1.0L ||
                   odd != 1.0L + 2 * LDBL_EPSILON || tiny_up != LDBL_TRUE_MIN ||
                   tiny_tie != 0.0L || runtime() != above || folded != 1;
        }
        #else
        int main(void) { return 0; }
        #endif
    ''',
    "generic-atomic-qualifier-matrix": r'''
        #define TYPE_OF(p) _Generic((p), \
            int *: 0, const int *: 1, volatile int *: 2, const volatile int *: 3, \
            _Atomic int *: 4, const _Atomic int *: 5, \
            volatile _Atomic int *: 6, const volatile _Atomic int *: 7)
        int main(void) {
            int a = 0;
            const int b = 1;
            volatile int c = 2;
            const volatile int d = 3;
            _Atomic int e = 4;
            const _Atomic int f = 5;
            volatile _Atomic int g = 6;
            const volatile _Atomic int h = 7;
            if (TYPE_OF(&a) != 0 || TYPE_OF(&b) != 1 || TYPE_OF(&c) != 2 ||
                TYPE_OF(&d) != 3 || TYPE_OF(&e) != 4 || TYPE_OF(&f) != 5 ||
                TYPE_OF(&g) != 6 || TYPE_OF(&h) != 7) return 1;
            _Static_assert(_Generic(g, int: 1, _Atomic int: 0, default: 0),
                           "lvalue conversion removes atomic and volatile");
            _Static_assert(_Generic(&g, _Atomic volatile int *: 1, default: 0),
                           "pointer retains target qualifiers");
            int calls = 0;
            int choice = _Generic((calls++, g), int: 9, default: 0);
            return choice != 9 || calls != 0;
        }
    ''',
    "atomic-void-conditional-mixed": r'''
        typedef _Atomic(void) AtomicVoid;
        static _Atomic(int) object = 3;
        int main(void) {
            _Atomic(int) *p = &object;
            void *q = 0;
            _Static_assert(_Generic(1 ? p : q, AtomicVoid *: 1, default: 0),
                           "conditional combines atomic object and void qualifiers");
            _Static_assert(_Generic(1 ? q : p, AtomicVoid *: 1, default: 0),
                           "conditional qualifier union is symmetric");
            return (1 ? p : q) != p;
        }
    ''',
    "atomic-void-pointers": r'''
        typedef void Void;
        typedef _Atomic(void) AtomicVoid;
        static _Atomic void *first;
        static AtomicVoid *second;
        static const _Atomic Void *third;
        _Static_assert(_Generic(first, AtomicVoid *: 1, default: 0), "atomic void type");
        _Static_assert(_Generic(third, const AtomicVoid *: 1, default: 0), "qualified atomic void type");
        _Static_assert(_Generic(1 ? first : second, AtomicVoid *: 1, default: 0),
                       "conditional retains atomic void");
        _Static_assert(_Generic(1 ? first : third, const AtomicVoid *: 1, default: 0),
                       "conditional combines atomic and const");
        int main(void) { return first != second || third != first; }
    ''',
    "thread-local-redeclarations-and-shadowing": r'''
        static _Thread_local int hidden = 3;
        extern _Thread_local int shared;
        _Thread_local int shared = 4;
        static int check(void) {
            extern _Thread_local int hidden;
            extern _Thread_local int shared;
            hidden += 1;
            shared += 2;
            return hidden != 4 || shared != 6;
        }
        int main(void) {
            if (check()) return 1;
            {
                int hidden = 8;
                if (hidden != 8) return 2;
            }
            return hidden != 4 || shared != 6;
        }
    ''',
    "alignas-matching-declarations": r'''
        #include <stdint.h>
        extern int object;
        _Alignas(64) extern int object;
        _Alignas(32) _Alignas(64) int object = 5;
        static _Alignas(64) int local;
        static int check(void) {
            _Alignas(64) extern int object;
            extern int local;
            return (uintptr_t)&object % 64 || (uintptr_t)&local % 64;
        }
        int main(void) { return check() || object != 5; }
    ''',
    "atomic-floating-and-pointer-exchange": r'''
        #include <stdatomic.h>
        #include <math.h>
        #define CHECK_FLOAT(type) do { \
            volatile _Atomic(type) value = ATOMIC_VAR_INIT(1.5); \
            type expected = 2.5; \
            if (atomic_compare_exchange_strong(&value, &expected, 3.5) || expected != 1.5) return 1; \
            if (!atomic_compare_exchange_strong(&value, &expected, 3.5)) return 2; \
            if (atomic_exchange_explicit(&value, -0.0, memory_order_acq_rel) != 3.5) return 3; \
            expected = 0.0; \
            if (atomic_compare_exchange_strong(&value, &expected, 1.0) || !signbit(expected)) return 4; \
            if (!atomic_compare_exchange_strong(&value, &expected, 1.0)) return 5; \
            if (atomic_load(&value) != 1.0) return 6; \
        } while (0)
        static int first, second;
        int main(void) {
            CHECK_FLOAT(float);
            CHECK_FLOAT(double);
            volatile _Atomic(int *) value = ATOMIC_VAR_INIT(&first);
            int *expected = &second;
            if (atomic_compare_exchange_strong(&value, &expected, 0) || expected != &first) return 7;
            if (!atomic_compare_exchange_strong(&value, &expected, &second)) return 8;
            if (atomic_exchange(&value, 0) != &second || atomic_load(&value)) return 9;
            return 0;
        }
    ''',
    "preprocessing-character-values": r'''
        #if '\xff\xff\xff\xff' != -1
        #error multi-character constant should be sign-extended
        #endif
        #if '\x80\x00\x00\x00' != (-2147483647 - 1)
        #error multi-character constant should retain its int value
        #endif
        #if '\x7f\xff\xff\xff' != 2147483647
        #error positive multi-character constant has an incorrect value
        #endif
        int main(void) {
            return '\xff\xff\xff\xff' != -1 ||
                   '\x80\x00\x00\x00' != (-2147483647 - 1) ||
                   '\x7f\xff\xff\xff' != 2147483647;
        }
    ''',
    "preprocessing-wide-character-values": r'''
        #include <stddef.h>
        #include <uchar.h>
        #if u'\xffff' != 65535U || U'\xffffffff' != 4294967295U
        #error incorrect unsigned wide character value
        #endif
        #if defined(__x86_64__)
        #if L'\xffffffff' != -1
        #error signed wchar_t character must be sign-extended
        #endif
        #else
        #if L'\xffffffff' != 4294967295U
        #error unsigned wchar_t character must be zero-extended
        #endif
        #endif
        int main(void) {
            return u'\xffff' != (char16_t)65535U ||
                   U'\xffffffff' != (char32_t)4294967295U ||
                   L'\xffffffff' != (wchar_t)4294967295U;
        }
    ''',
    "translation-phases-trigraphs": r'''
        ??=define STRING(x) ??=x
        ??=define TOTAL (1 + ??/
        2)
        ??=define COMMENTED 2/**/+3
        static int equal(const char *a, const char *b) ??<
            while (*a && *a == *b) a++, b++;
            return *a == *b;
        ??>
        int main(void) ??<
            int values??(2??) = ??<3, 5??>;
            int n = 1; // the following physical line is still a comment ??/
            n = 9;
            const char *s = "a??/nb";
            return n != 1 || values??(1??) != 5 || TOTAL != 3 || COMMENTED != 5 ||
                   (1 ??! 2) != 3 || (7 ??' 3) != 4 || (??-0) != -1 ||
                   s[1] != '\n' || !equal(STRING(??=), "#") ||
                   !equal(STRING(alpha/**/beta), "alpha beta");
        ??>
    ''',
    "digraph-spelling-and-expansion": r'''
        %:define STRING(x) %:x
        %:define EXPAND_STRING(x) STRING(x)
        %:define JOIN(a,b) a %:%: b
        %:define OPEN <:
        static int equal(const char *a, const char *b) <%
            while (*a && *a == *b) a++, b++;
            return *a == *b;
        %>
        int main(void) <%
            int a<:2:> = <% 4, 7 %>;
            return a<:1:> != 7 || !equal(STRING(<:), "<:") ||
                   !equal(STRING(:>), ":>") || !equal(STRING(<%), "<%") ||
                   !equal(STRING(%>), "%>") || !equal(STRING(%:), "%:") ||
                   !equal(STRING(%:%:), "%:%:") || !equal(EXPAND_STRING(OPEN), "<:") ||
                   !equal(EXPAND_STRING(JOIN(<,:)), "<:") ||
                   !equal(EXPAND_STRING(JOIN(%:,%:)), "%:%:");
        %>
    ''',
    "macro-definition-whitespace": r'''
        #define PLUS/**/+1
        #define VALUE (3)
        #define ADD(x) ((x) + 1)
        #define EMPTY
        #define NOTHING()
        int main(void) {
            int n = 2 PLUS;
            EMPTY NOTHING()
            return n != 3 || VALUE != 3 || ADD(4) != 5;
        }
    ''',
    "tag-definition-shadows-different-kind": r'''
        union S { int x; };
        struct U { int x; };
        int main(void) {
            struct S { struct S *next; int value; } s = {0, 3};
            union U { int pair[2]; } u = {.pair = {4, 5}};
            return s.next != 0 || s.value != 3 || u.pair[1] != 5;
        }
    ''',
    "variadic-macro-identifier-context": r'''
        #if 0
        int __VA_ARGS__;
        #define BAD __VA_ARGS__
        #endif
        #define ADD(first, ...) ((first) + (__VA_ARGS__))
        #define STRING(...) #__VA_ARGS__
        int main(void) {
            const char *text = STRING(token);
            const char *literal = "__VA_ARGS__";
            return ADD(2, 3) != 5 || text[0] != 't' || literal[1] != '_';
        }
    ''',
    "preprocessing-line-filename-escapes": r'''
        #line 40 "a\\b\"c\t\u00e9.c"
        _Static_assert(__LINE__ == 40, "line number");
        int main(void) {
            const char *actual = __FILE__;
            const char *expected = "a\\b\"c\t\u00e9.c";
            while (*actual && *actual == *expected) { actual++; expected++; }
            return *actual != *expected;
        }
    ''',
    "include-header-followed-by-empty-macros": r'''
        #define EMPTY
        #define DISCARD(x)
        #define stddef wrong
        #include <stddef.h> EMPTY
        #include "stddef.h" DISCARD(123)
        #include <stddef.h>EMPTY
        #include "stddef.h"DISCARD(123)
        #undef stddef
        #define ANGLE <stddef.h>
        #define QUOTED "stddef.h"
        #define MAKE_ANGLE(x) <x.h>
        #define HEADER_STEM stddef
        #define IDENTITY(x) x
        #define STRINGIFY(x) #x
        #define EXPAND_STRINGIFY(x) STRINGIFY(x)
        #define HEADER_TOKENS stddef.h
        #include ANGLE EMPTY
        #include EMPTY QUOTED DISCARD(1)
        #include MAKE_ANGLE(HEADER_STEM) EMPTY
        #include IDENTITY(QUOTED)DISCARD(1)
        #include EXPAND_STRINGIFY(HEADER_TOKENS) EMPTY
        int main(void) { size_t value = 3; return value != 3; }
    ''',
    "predefined-standard-macros": r'''
        #include <string.h>
        #if __STDC__ != 1 || __STDC_HOSTED__ != 1 || __STDC_VERSION__ != 201112L
        #error incorrect C11 predefined macros
        #endif
        #define CURRENT_LINE __LINE__
        #line 42 "logical-name.c"
        enum { logical_line = CURRENT_LINE };
        static const char *logical_file = __FILE__;
        #line 100 "predefined-test.c"
        static const char first_date[] = __DATE__, second_date[] = __DATE__;
        static const char first_time[] = __TIME__, second_time[] = __TIME__;
        static int digit(char c) { return c >= '0' && c <= '9'; }
        static int valid_month(const char *s) {
            static const char *const months[] = {
                "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
            };
            for (unsigned i = 0; i < sizeof months / sizeof *months; ++i)
                if (!strncmp(s, months[i], 3)) return 1;
            return 0;
        }
        int main(void) {
            if (logical_line != 42 || strcmp(logical_file, "logical-name.c")) return 1;
            if (sizeof first_date != 12 || sizeof first_time != 9 ||
                strcmp(first_date, second_date) || strcmp(first_time, second_time)) return 2;
            if (strcmp(first_date, "??? ?? ????") &&
                (!valid_month(first_date) || first_date[3] != ' ' || first_date[6] != ' ' ||
                 !(first_date[4] == ' ' || digit(first_date[4])) || !digit(first_date[5]) ||
                 !digit(first_date[7]) || !digit(first_date[8]) ||
                 !digit(first_date[9]) || !digit(first_date[10]))) return 3;
            if (strcmp(first_time, "??:??:??") &&
                (!digit(first_time[0]) || !digit(first_time[1]) || first_time[2] != ':' ||
                 !digit(first_time[3]) || !digit(first_time[4]) || first_time[5] != ':' ||
                 !digit(first_time[6]) || !digit(first_time[7]))) return 4;
            return 0;
        }
    ''',
    "preprocessing-skipped-directives-and-line": r'''
        #if 0
        #ifdef
        #else ignored tokens
        #endif
        #if 0
        #error skipped
        #endif ignored tokens
        #endif
        #if 1
        #elif 1 / 0
        #error skipped
        #endif
        #define LINE 120
        #define FILE_NAME "virtual.c"
        #line LINE FILE_NAME
        _Static_assert(__LINE__ == 120, "logical line");
        int main(void) { return __FILE__[0] != 'v' || __FILE__[8] != 'c'; }
    ''',
    "preprocessing-line-decimal-boundaries": r'''
        #define MAX_LINE 2147483647
        #line MAX_LINE "maximum.c"
        enum { maximum = __LINE__ };
        #line 0000000009 "minimum.c"
        enum { leading_zero = __LINE__ };
        #line 1 "reset.c"
        int main(void) { return maximum != 2147483647 || leading_zero != 9; }
    ''',
    "variadic-compatible-exceptions": r'''
        #include <stdarg.h>
        static int check(int n, ...) {
            va_list args;
            va_start(args, n);
            int signed_value = va_arg(args, int);
            unsigned int unsigned_value = va_arg(args, unsigned int);
            char *text = va_arg(args, char *);
            void *object = va_arg(args, void *);
            va_end(args);
            return signed_value != 7 || unsigned_value != 8 || text != object || text[0] != 'x';
        }
        int main(void) { char text[] = "x"; return check(0, 7u, 8, (void *)text, text); }
    ''',
    "variadic-unreached-unpromoted-types": r'''
        #include <stdarg.h>
        static int take(int n, ...) {
            va_list args;
            va_start(args, n);
            if (n < 0) {
                (void)va_arg(args, float);
                (void)va_arg(args, signed char);
                (void)va_arg(args, unsigned short);
                (void)va_arg(args, _Bool);
            }
            int value = va_arg(args, int);
            va_end(args);
            return value;
        }
        int main(void) { return take(1, 4) != 4; }
    ''',
    "variadic-registers-and-copy": r'''
        #include <stdarg.h>
        struct pair { long x, y; };
        static int check(int count, ...) {
            va_list a, copy;
            va_start(a, count);
            va_copy(copy, a);
            int total = 0;
            for (int i = 0; i < count; i++) total += va_arg(a, int);
            double x = va_arg(a, double), y = va_arg(a, double);
            struct pair p = va_arg(a, struct pair);
            int first = va_arg(copy, int), second = va_arg(copy, int);
            va_end(copy);
            va_end(a);
            return total != 36 || x != 1.25 || y != 2.5 || p.x != 4 || p.y != 5 ||
                   first != 1 || second != 2;
        }
        int main(void) {
            signed char one = 1;
            float x = 1.25f;
            return check(8, one, 2, 3, 4, 5, 6, 7, 8, x, 2.5, (struct pair){4, 5});
        }
    ''',
    "alignas-storage-and-members": r'''
        #include <stdint.h>
        struct S { _Alignas(64) int a; int b; };
        extern int global;
        _Alignas(64) extern int global;
        _Alignas(64) int global = 7;
        static _Thread_local _Alignas(128) int thread_value = 9;
        static struct S echo(struct S s) { s.b++; return s; }
        static int check(int n) {
            _Alignas(0) _Alignas(2) _Alignas(64) int x = 2;
            _Alignas(128) int vla[n];
            _Alignas(struct S) int y = 3;
            struct S a[2] = {{4, 5}, {6, 7}};
            struct S result = echo(a[1]);
            vla[0] = 8; vla[n - 1] = 10;
            return (uintptr_t)&x % 64 || (uintptr_t)vla % 128 || (uintptr_t)&y % 64 ||
                   (uintptr_t)&a[0] % 64 || (uintptr_t)&a[1] % 64 ||
                   x + y + result.a + result.b + vla[0] + vla[n - 1] != 37;
        }
        int main(void) {
            return (uintptr_t)&global % 64 || (uintptr_t)&thread_value % 128 ||
                   global != 7 || thread_value != 9 || check(3);
        }
    ''',
    "prototype-star-array-parameters": r'''
        static int sum(int n, int a[*][n]);
        static int sum(int n, int a[][n]) { return a[0][0] + a[1][n - 1]; }
        static int apply(int (*f)(int, int [*][*]), int n, int a[][n]) {
            return f(n, a);
        }
        int main(void) {
            int a[2][3] = {{2, 3, 4}, {5, 6, 7}};
            int (*f)(int, int [*][*]) = sum;
            return f(3, a) != 9 || apply(sum, 3, a) != 9;
        }
    ''',
    "repeated-qualifiers-and-thread-storage": r'''
        typedef const int ConstInt;
        const const volatile volatile int x = 3;
        ConstInt const y = 4;
        _Thread_local static int thread_a = 5;
        static _Thread_local int thread_b = 6;
        static inline inline int sum(int * restrict restrict p) { return *p + x + y; }
        int main(void) { int n = 2; return sum(&n) != 9 || thread_a != 5 || thread_b != 6; }
    ''',
    "generic-selected-expressions": r'''
        #include <stdatomic.h>
        static int calls;
        static int add(int x) { calls++; return x + 2; }
        static int other(int x) { calls += 10; return x + 3; }
        struct bits { unsigned x:3; };
        int main(void) {
            int a[3] = {1, 2, 3}, b[3] = {4, 5, 6};
            _Atomic int value = ATOMIC_VAR_INIT(2);
            struct bits bits = {5};
            _Static_assert(sizeof _Generic(1, int: a, default: b) == sizeof a,
                           "selected array retains array type");
            _Static_assert(_Generic(&(_Generic(1, int: a, default: b)),
                                    int (*)[3]: 1, default: 0), "array lvalue");
            if (_Generic(value++, int: add, default: other)(4) != 6 || calls != 1 ||
                atomic_load(&value) != 2) return 1;
            _Generic(0, int: value, default: value) += 3;
            if (atomic_load(&value) != 5) return 2;
            _Generic(0, int: bits.x, default: bits.x) = 7;
            if (bits.x != 7 || _Generic(1, int: a, default: b)[2] != 3) return 3;
            const int *p = a;
            _Static_assert(_Generic(p, const int *: 1, int *: 0), "pointed-to qualifier");
            _Static_assert(_Generic(*(const int *)0, const int: 0, int: 1), "lvalue conversion");
            _Generic(1, int: (void)++calls, default: (void)0);
            return calls != 2;
        }
    ''',
    "sizeof-unevaluated-operands": r'''
        #include <stddef.h>
        struct bits { unsigned int value:3; };
        static int calls;
        static int side(void) { calls++; return 4; }
        static int *pointer(void) { calls++; return 0; }
        int main(void) {
            int i = 0, n = 3;
            int array[4] = {0};
            int vla[2][n];
            int (*p)[n] = vla;
            struct bits b = {7};
            _Static_assert(sizeof(int[3]) == 3 * sizeof(int), "array size");
            _Static_assert(sizeof(+b.value) == sizeof(int), "promoted bit-field");
            _Static_assert(_Alignof(int[3]) == _Alignof(int), "array alignment");
            _Static_assert(_Generic((0, array), int *: 1, default: 0), "comma array conversion");
            _Static_assert(_Generic((0, side), int (*)(void): 1, default: 0), "comma function conversion");
            if (sizeof i++ != sizeof(int) || sizeof side() != sizeof(int) ||
                sizeof *pointer() != sizeof(int) || sizeof(array) != 4 * sizeof(int)) return 1;
            if (sizeof(i++, array) != sizeof(int *) || sizeof(i++, vla) != sizeof(int (*)[n]) ||
                sizeof(i++, side) != sizeof(int (*)(void))) return 5;
            if (i != 0 || calls != 0) return 2;
            int selected = _Generic(i++, int: side(), default: 0);
            if (i != 0 || calls != 1 || selected != 4) return 3;
            int *q = (i++, array);
            int (*function)(void) = (i++, side);
            int (*rows)[n] = (i++, vla);
            if (i != 3 || q != array || function != side || rows != vla) return 6;
            size_t width = sizeof *p++;
            if (width != 3 * sizeof(int) || p != vla + 1) return 4;
            return 0;
        }
    ''',
    "alignof-vla-type-names": r'''
        #include <stddef.h>
        static int alignment(int n) {
            _Static_assert(_Alignof(int[n++]) == _Alignof(int), "VLA alignment is constant");
            _Static_assert(_Generic(_Alignof(int), size_t: 1, default: 0), "result type");
            size_t a = _Alignof(int[n++]);
            size_t b = _Alignof(int[n++][n++]);
            size_t c = _Alignof(int (*)[n++]);
            if (n != 3 || a != _Alignof(int) || b != _Alignof(int) || c != _Alignof(int *)) return 1;
            return 0;
        }
        int main(void) { return alignment(3); }
    ''',
    "unary-plus-values": r'''
        #include <complex.h>
        #include <math.h>
        _Static_assert(+2 == 2 && +(-3) == -3, "integer constant expression");
        static double value = +2.5;
        static double _Complex z = +CMPLX(2.0, -3.0);
        struct bits { unsigned int n:3; };
        int main(void) {
            volatile int x = 4;
            struct bits b = {7};
            _Static_assert(_Generic(+b.n, int: 1, default: 0), "bit-field promotion");
            _Static_assert(_Generic(+x, int: 1, default: 0), "unqualified value");
            double negative_zero = -0.0;
            return +x != 4 || +b.n != 7 || value != 2.5 ||
                   creal(+z) != 2.0 || cimag(+z) != -3.0 || !signbit(+negative_zero);
        }
    ''',
    "control-scalar-conditions": r'''
        #include <complex.h>
        static int called;
        static int side(void) { called++; return 1; }
        int main(void) {
            int x = 1, count = 0, array[1] = {0};
            int *p = &x;
            double _Complex z = CMPLX(0.0, 2.0);
            if (!p || !z || 0.0) return 1;
            if (array) count++;
            if (side) count--;
            while (z) { count++; z = CMPLX(0.0, 0.0); }
            do { count++; } while (p && 0);
            for (; p && count < 3; p = 0) count++;
            switch (1) { if (side()) case 1: break; }
            return count != 3 || called != 0;
        }
    ''',
    "switch-vla-control-flow": r'''
        int f(int n) {
            int total = 0;
            for (int i = 0; i < 4; i++) {
                int a[n]; a[0] = i;
                switch (i) {
                    case 0: total += a[0] + 1; continue;
                    case 1: { int b[n + 1]; b[n] = 3; total += b[n]; break; }
                    case 2: goto out;
                    default: return 99;
                }
                total += 10;
            }
        out:
            return total;
        }
        int g(int x) {
            switch (x) { for (int i = 0; i < 2; i++) { case 1: return 7; }
                         default: return 3; }
        }
        int main(void) { return f(3) != 14 || g(1) != 7 || g(4) != 3; }
    ''',
    "control-statement-typedef-restoration": r'''
        typedef int T;
        int main(void) {
            if (sizeof(enum { T = 1 })) ;
            T a = 1;
            if (sizeof(enum { T = 2 })) ; else ;
            T b = 2;
            while (sizeof(enum { T = 3 })) break;
            T c = 3;
            do ; while (sizeof(enum { T = 4 }) && 0);
            T d = 4;
            switch (sizeof(enum { T = 5 })) { default: break; }
            T e = 5;
            for (int T = 0; T < 1; T++) ;
            T f = 6;
            return a + b + c + d + e + f != 21;
        }
    ''',
    "control-statement-scopes": r'''
        int main(void) {
            int a = 5, b = 6, c = 7, d = 8, e = 9, f = 10;
            if (sizeof(enum { a = 1 })) { if (a != 1) return 1; }
            while (sizeof(enum { b = 2 })) { if (b != 2) return 2; break; }
            switch (sizeof(enum { c = 3 })) { default: if (c != 3) return 3; }
            do { } while (sizeof(enum { d = 4 }) && 0);
            if (1) (void)sizeof(enum { e = 11 });
            else (void)sizeof(enum { e = 12 });
            for (int i = 0; i < 1; i++) (void)sizeof(enum { f = 13 });
            do (void)sizeof(enum { g = 14 }); while (sizeof(enum { g = 15 }) && 0);
            return a != 5 || b != 6 || c != 7 || d != 8 || e != 9 || f != 10;
        }
    ''',
    "atomic-update-expressions": r'''
        #include <stdatomic.h>
        int main(void) {
            int n = 3, a[5][n], count = 0;
            _Atomic(int (*)[n]) p = ATOMIC_VAR_INIT(a);
            n = 1;
            if (p++ != a || atomic_load(&p) != a + 1) return 1;
            if (++p != a + 2 || atomic_load(&p) != a + 2) return 2;
            if ((p += ++count) != a + 3 || count != 1) return 3;
            if ((p -= 2) != a + 1) return 4;
            _Atomic int x = ATOMIC_VAR_INIT(5);
            int index = 0;
            if ((x += ++index) != 6 || index != 1) return 5;
            if (x++ != 6 || x != 7 || --x != 6) return 6;
            _Atomic double d = ATOMIC_VAR_INIT(1.25);
            if ((d += .5) != 1.75 || d++ != 1.75 || d != 2.75) return 7;
            _Atomic _Bool flag = ATOMIC_VAR_INIT(1);
            if (flag++ != 1 || flag != 1 || (flag += 1) != 1 || flag != 1) return 8;
            if ((flag -= 1) != 0 || flag != 0 || ++flag != 1 || flag != 1) return 9;
            if ((flag ^= 1) != 0 || flag != 0 || (flag |= 1) != 1) return 10;
            return 0;
        }
    ''',
    "conditional-composite-vla-and-fixed": r'''
        #include <stddef.h>
        int main(void) {
            int n = 3, m = 3;
            int data[3][3] = {{1,2,3}, {4,5,6}, {7,8,9}};
            int (*variable)[n] = data;
            int (*fixed)[3] = data;
            int (*outer_fixed)[3][m] = &data;
            int (*inner_fixed)[n][3] = &data;
            _Static_assert(sizeof *(1 ? variable : fixed) == 3 * sizeof(int), "fixed second");
            _Static_assert(sizeof *(1 ? fixed : variable) == 3 * sizeof(int), "fixed first");
            _Static_assert(sizeof *(1 ? outer_fixed : inner_fixed) == 9 * sizeof(int), "nested");
            _Static_assert(sizeof *(1 ? inner_fixed : outer_fixed) == 9 * sizeof(int), "nested reverse");
            int choose = 0;
            if (sizeof *(choose++ ? variable : fixed) != 3 * sizeof(int) || choose != 0 ||
                sizeof *(choose++ ? fixed : variable) != 3 * sizeof(int) || choose != 0) return 1;
            return (*(1 ? variable : fixed))[2] != 3 ||
                   (*(0 ? fixed : variable))[2] != 3 ||
                   (*((1 ? variable : fixed) + 1))[2] != 6 ||
                   (*(1 ? outer_fixed : inner_fixed))[2][2] != 9 ||
                   (*(0 ? inner_fixed : outer_fixed))[1][1] != 5;
        }
    ''',
    "function-return-vla-cast-and-composite": r'''
        #include <stddef.h>
        static int row[3], calls;
        static int (*get(void))[3] { ++calls; return &row; }
        static int static_pointer(int n) {
            static int (*(*saved)(void))[n++] = get;
            if (n != 4) return 1;
            n = 9;
            return sizeof *saved() != 3 * sizeof(int) || n != 9;
        }
        int main(void) {
            if (static_pointer(3) || static_pointer(3) || calls != 2) return 1;
            int n = 3;
            int (*(*variable)(void))[n] = (int (*(*)(void))[n++])get;
            if (n != 4) return 2;
            n = 9;
            if (sizeof *variable() != 3 * sizeof(int) || calls != 3) return 3;
            int m = 3;
            size_t size = sizeof *((int (*(*)(void))[m++])get)();
            if (m != 4 || size != 3 * sizeof(int) || calls != 4) return 4;
            int (*(*fixed)(void))[3] = get;
            int choose = 0;
            _Static_assert(sizeof *((1 ? variable : fixed)()) == 3 * sizeof(int),
                           "composite function return type");
            if (sizeof *((choose++ ? variable : fixed)()) != 3 * sizeof(int) || choose || calls != 4 ||
                sizeof *((choose++ ? fixed : variable)()) != 3 * sizeof(int) || choose || calls != 4)
                return 5;
            return 0;
        }
    ''',
    "conditional-composite-vla-and-incomplete": r'''
        #include <stddef.h>
        static int calls;
        static int bound(void) { ++calls; return 3; }
        int main(void) {
            int data[2][3] = {{1,2,3}, {4,5,6}};
            int (*variable)[bound()] = data;
            int (*unknown)[] = data;
            int choose = 0;
            if (calls != 1 || sizeof *(choose++ ? variable : unknown) != 3 * sizeof(int) ||
                choose != 1 || calls != 1) return 1;
            if (sizeof *(choose++ ? unknown : variable) != 3 * sizeof(int) ||
                choose != 2 || calls != 1) return 2;
            return (*((choose ? unknown : variable) + 1))[2] != 6;
        }
    ''',
    "block-linkage-composite-types": r'''
        int visible[4];
        void first(void) { extern int array[3]; (void)sizeof array; }
        void earlier_prototype(void) { int callee(int); }
        void later_no_prototype(void) { int callee(); if (0) callee(1, 2); }
        int callee(int n) { return n; }
        int array[3] = {2, 3, 5};
        int main(void) {
            extern int visible[];
            extern int array[];
            return sizeof visible != 4 * sizeof(int) || sizeof array != 3 * sizeof(int)
                || array[2] != 5 || callee(6) != 6;
        }
    ''',
    "block-linkage-merge-in-scope": r'''
        void earlier(void) { extern int array[3]; }
        int array[3];
        int main(void) {
            extern int array[];
            extern int array[3];
            { extern int array[]; if (sizeof array != 3 * sizeof(int)) return 1; }
            return sizeof array != 3 * sizeof(int);
        }
    ''',
    "block-linkage-merge-without-file-declaration": r'''
        void earlier(void) { extern int array[3]; }
        int check(void) {
            extern int array[];
            extern int array[3];
            { extern int array[]; return sizeof array == 3 * sizeof(int); }
        }
        int array[3];
        int main(void) { return !check(); }
    ''',
    "block-linkage-scope": r'''
        typedef int value;
        void set(void) { extern int value; (void)sizeof value; }
        int value_storage;
        void set_again(void) { extern int value_storage; value_storage = 9; }
        int main(void) { value n = 2; set_again(); return n != 2 || value_storage != 9; }
    ''',
    "block-extern-before-definition": r'''
        void set(void) { extern int value; value = 9; }
        int value;
        int main(void) { set(); return value != 9; }
    ''',
    "internal-declarations-complete": r'''
        static int a[] = {1, 2};
        static int b[2];
        static int b[];
        static int v = 3;
        int main(void) {
            extern int v;
            static int local = 4;
            return a[1] != 2 || b[0] != 0 || v != 3 || local != 4;
        }
    ''',
    "float-round-default": r'''
        #include <float.h>
        int main(void) { return FLT_ROUNDS != 1; }
    ''',
    "iso646-operators": r'''
        #include <iso646.h>
        int main(void) {
            int a = 6, b = 3, c = 0;
            c or_eq a bitand b;
            c xor_eq 3;
            c and_eq 7;
            return not (a and b) or (a bitor b) not_eq 7 or
                   (a xor b) not_eq 5 or (compl 0) not_eq -1 or c not_eq 1;
        }
    ''',
    "universal-identifiers": r'''
        #define \u03B1 7
        #define STR(x) #x
        #define CAT(a, b) a ## b
        #define EXPAND_STR(x) STR(x)
        int \u03B2 = 5;
        int main(void) {
            int \u00e9 = 3;
            int \U00010400 = 9;
            int CAT(\u03B3, suffix) = 4;
            const char *s = STR(\u03B4);
            const char *number = STR(1\u03B5);
            const char *pasted = EXPAND_STR(CAT(1, \u03B5));
            return α != 7 || β != 5 || é != 3 || 𐐀 != 9 || γsuffix != 4 ||
                   (unsigned char)s[0] != 0xce || (unsigned char)s[1] != 0xb4 ||
                   number[0] != '1' || (unsigned char)number[1] != 0xce ||
                   (unsigned char)number[2] != 0xb5 || pasted[0] != '1' ||
                   (unsigned char)pasted[1] != 0xce || (unsigned char)pasted[2] != 0xb5;
        }
    ''',
    "pp-number-ucn-stringification": r'''
        #define STRING(x) #x
        int main(void) {
            const unsigned char *dollar = (const unsigned char *)STRING(1\u0024);
            const unsigned char *arrow = (const unsigned char *)STRING(1\u2190);
            const unsigned char *astral = (const unsigned char *)STRING(1\U000f0000);
            return dollar[0] != '1' || dollar[1] != '$' || dollar[2] != 0 ||
                   arrow[0] != '1' || arrow[1] != 0xe2 || arrow[2] != 0x86 ||
                   arrow[3] != 0x90 || arrow[4] != 0 || astral[0] != '1' ||
                   astral[1] != 0xf3 || astral[2] != 0xb0 || astral[3] != 0x80 ||
                   astral[4] != 0x80 || astral[5] != 0;
        }
    ''',
    "ucn-macro-parameter-identity": r'''
        #include <string.h>
        #define SUM(\u03b1, ...) (α + __VA_ARGS__)
        #define SUM(\u03b1, ...) (α + __VA_ARGS__)
        #define TEXT(α) #\u03b1
        #define PAIR(\u03b2) α ## β
        int αword = 9;
        int main(void) {
            return SUM(3, 4) != 7 || strcmp(TEXT(word), "word") || PAIR(word) != 9;
        }
    ''',
    "preprocessor-identical-redefinitions": r'''
        #define A (1 + 2)
        #define A   (1 /* same separation */ +   2)
        #define F(x, y) ((x) + (y))
        #define F(x,y) ((x) + (y))
        #define V(x, ...) (x + __VA_ARGS__)
        #define V(x,...) (x + __VA_ARGS__)
        #undef A
        #define A 4
        int main(void) { return A != 4 || F(2, 3) != 5 || V(3, 4) != 7; }
    ''',
    "preprocessor-constant-boundaries": r'''
        #if (9223372036854775807LL + 0) != 9223372036854775807LL
        #error signed maximum
        #endif
        #if ((-9223372036854775807LL - 1LL) / 1) != (-9223372036854775807LL - 1LL)
        #error signed minimum
        #endif
        #if (0xffffffffffffffffULL + 1ULL) != 0
        #error unsigned wrap
        #endif
        #if (1ULL << 63) != 0x8000000000000000ULL
        #error unsigned shift
        #endif
        #if 0 && (9223372036854775807LL + 1LL)
        #error unevaluated overflow
        #endif
        #if 1 ? 0 : (1LL << 64)
        #error unevaluated shift
        #endif
        int main(void) { return 0; }
    ''',
    "preprocessor-integer-conversions": r'''
        #if -1 < 1U || !(-1 > 1U)
        #error signed versus unsigned comparison
        #endif
        #if !(0xffffffff > -1) || (0xffffffff < 0)
        #error unsuffixed hexadecimal constants use intmax_t range
        #endif
        #if (0 ? -1 : 1U) - 2 < 0 || (1 ? -1 : 1U) < 0
        #error conditional operand conversions
        #endif
        #if (0xffffffffffffffffU >> 63) != 1 || (-2 >> 1) != -1
        #error unsigned and signed right shift
        #endif
        #if (0xffffffffffffffffU / 3U) != 6148914691236517205U
        #error unsigned division
        #endif
        #if (0xffffffffffffffffU % 10U) != 5U
        #error unsigned remainder
        #endif
        #if 0 && (1 / 0)
        #error short circuit and
        #endif
        #if 1 || (1 / 0)
        #else
        #error short circuit or
        #endif
        #if (1 ? -1 : 1U / 0) < 0
        #error unchosen conditional operand determines type without evaluating it
        #endif
        #if !((-1 < 1) && (1U > -1) == 0 && (~0U > 0))
        #error signedness of logical and bitwise operations
        #endif
        int main(void) { return 0; }
    ''',
    "preprocessor-unevaluated-comma": r'''
        #if !(1 || (1, 2))
        #error logical short circuit
        #endif
        #if 0 && (1, 2)
        #error logical short circuit
        #endif
        #if (0 ? 1, 2 : 3) != 3
        #error conditional middle expression
        #endif
        #if (1 ? 4 : (1, 2)) != 4
        #error conditional last expression
        #endif
        #if (1 ? -1 : (0, 1U)) < 0
        #error unevaluated comma retains right operand type
        #endif
        #if (1 ? 7 : (1, (1 / 0))) != 7
        #error nested unevaluated expression
        #endif
        int main(void) { return 0; }
    ''',
    "integer-constant-unevaluated-comma": r'''
        _Static_assert(1 || (1, 2), "logical or");
        _Static_assert(!(0 && (1, 2)), "logical and");
        _Static_assert((0 ? (1, 2) : 3) == 3, "middle branch");
        _Static_assert((1 ? 3 : (1, 2)) == 3, "last branch");
        _Static_assert((1 ? 1 : ((int)1.0, 2)) == 1, "cast operand");
        enum E { VALUE = 1 ? 4 : (1, 2) };
        struct S { unsigned field : (1 ? 3 : (1, 2)); };
        _Alignas(1 ? 8 : (1, 2)) static int aligned;
        static int array[1 ? 3 : (1, 2)];
        static int *null = 1 ? 0 : (1, 2);
        int main(void) {
            switch (VALUE) { case 1 ? 4 : (1, 2): break; default: return 1; }
            return sizeof array != 3 * sizeof(int) || _Alignof(struct S) < 1 || null != 0;
        }
    ''',
    "translation-preprocessing": r'''
        #define CAT_(a,b) a ## b
        #define CAT(a,b) CAT_(a,b)
        #define STRING_(x) #x
        #define STRING(x) STRING_(x)
        #define NUMBER 42
        #if !defined(NUMBER) || NUMBER != 42
        #error conditional preprocessing failed
        #endif
        int main(void) {
            int CAT(val,ue) = NUMBER;
            return value != 42 || sizeof STRING(NUMBER) != 3;
        }
    ''',
    "multiline-comment-in-directives": r'''
        #include /* comment across
                    physical lines */ <string.h>
        #define SUM 1 /* comment across
                         physical lines */ + 2
        #if SUM == 3 /* comment across
                        physical lines */ && 1
        #define SELECTED 7
        #else
        #define SELECTED 0
        #endif
        #define STRING(x) #x
        _Static_assert(SUM == 3 && SELECTED == 7, "comments in directives");
        int main(void) {
            const char *s = STRING(first /* comment across
                                            physical lines */ second);
            return strcmp(s, "first second");
        }
        #line 100 "comment-lines.c"
        #define COUNTED 1 /* first physical line
                             second physical line */ + 1
        _Static_assert(COUNTED == 2 && __LINE__ == 102, "physical line numbering");
    ''',
    "macro-stringification-and-placemarkers": r'''
        #include <string.h>
        #define RAW(x) #x
        #define EXPAND(x) RAW(x)
        #define NAME replacement
        #define JOIN3(a,b,c) a ## b ## c
        #define STEP(x) ((x) + 1)
        #define APPLY(f,x) f(x)
        int main(void) {
            int value = 17, alpha = 23;
            const char *lines = RAW(  first
                                      second /* comment */ third  );
            if (strcmp(RAW(NAME), "NAME") || strcmp(EXPAND(NAME), "replacement")) return 1;
            if (strcmp(lines, "first second third") ||
                strcmp(RAW("a\"b\\c"), "\"a\\\"b\\\\c\"")) return 2;
            if (JOIN3(va,,lue) != 17 || JOIN3(,alpha,) != 23 ||
                1 JOIN3(,,) + 2 != 3) return 3;
            return APPLY(STEP, APPLY(STEP, 2)) != 4;
        }
    ''',
    "stringification-other-backslashes": r'''
        #include <string.h>
        #define S(x) #x
        #define E(x) S(x)
        #define BACKSLASH_N \n
        int main(void) {
            if (strcmp(S(\n), "\n") || strcmp(S(\t), "\t") ||
                strcmp(S(\x41), "A") || strcmp(S(\101), "A") ||
                strcmp(S(\n\t), "\n\t") || strcmp(E(BACKSLASH_N), "\n"))
                return 1;
            return strcmp(S("a\\b"), "\"a\\\\b\"") ||
                   strcmp(S('\n'), "'\\n'");
        }
    ''',
    "stringification-universal-characters": r'''
        #include <string.h>
        #define STR(x) #x
        int main(void) {
            return strcmp(STR("\u03B1"), "\"\\u03B1\"") ||
                   strcmp(STR(L"\U00010400"), "L\"\\U00010400\"") ||
                   strcmp(STR('\u00E9'), "'\\u00E9'") ||
                   strcmp(STR(  first   + /* comment */ second  ), "first + second");
        }
    ''',
    "generic-vla-pointer-control": r'''
        static int calls;
        static int size(void) { return ++calls + 2; }
        int main(void) {
            typedef int Row[size()];
            Row row;
            Row *pointer = &row;
            int selected = _Generic(pointer++, int (*)[3]: 1, default: 0);
            return !selected || pointer != &row || calls != 1;
        }
    ''',
    "macro-translation-phase-interactions": r'''
        #include <string.h>
        #include <wchar.h>
        #define RAW(x) #x
        #define EXPAND(x) RAW(x)
        #define JOIN(a,b) a ## b
        #define EXPAND_JOIN(a,b) JOIN(a,b)
        #define PREFIX u8
        #define STEM val\
ue
        #define TRIGRAPH 3 ??/
        + 4
        int main(void) {
            int value = 13;
            const char *space = RAW(alpha /* comment spanning
                                               a physical line */ beta);
            const char *spliced = RAW(alpha\
beta);
            const char *text = EXPAND_JOIN(PREFIX, "text");
            const wchar_t *wide = JOIN(L, "wide");
            double number = JOIN(1, e2);
            return strcmp(space, "alpha beta") || strcmp(spliced, "alphabeta") ||
                   strcmp(EXPAND(STEM), "value") || strcmp(text, "text") ||
                   wcscmp(wide, L"wide") || number != 100.0 ||
                   EXPAND_JOIN(STEM,) != 13 || TRIGRAPH != 7;
        }
    ''',
    "macro-ucn-splice-and-line": r'''
        #define RAW(x) #x
        #define FORWARD(x) x
        #line 300 "logical-ucn.c"
        static const int actual = FORWARD(
        __LINE__);
        static const unsigned char *text = (const unsigned char *)RAW(\u03\
b1);
        int main(void) {
            return actual != 301 || text[0] != 0xce || text[1] != 0xb1 || text[2] != 0;
        }
    ''',
    "macro-line-control-across-physical-lines": r'''
        #include <string.h>
        #define INVOCATION_LINE(x) __LINE__
        #define FORWARD(x) x
        #line 200 "first-virtual.c"
        static int invocation = INVOCATION_LINE(
            ignored
        );
        static int argument = FORWARD(
            __LINE__
        );
        static const char *first_file = FORWARD(__FILE__);
        #line 400 "second-virtual.c"
        static int spliced = INVOCATION_LINE(\
            ignored);
        static int after_splice = __LINE__;
        static const char *second_file = FORWARD(__FILE__);
        int main(void) {
            return invocation != 200 || argument != 204 || spliced != 400 ||
                   after_splice != 402 || strcmp(first_file, "first-virtual.c") ||
                   strcmp(second_file, "second-virtual.c");
        }
    ''',
    "tag-and-enumerator-only-declarations": r'''
        struct S;
        struct S { int value; };
        union U { int value; };
        enum { FIRST = 3, SECOND = 5 };
        int main(void) {
            struct S s = {FIRST};
            union U u = {SECOND};
            return s.value + u.value != 8;
        }
    ''',
    "static-address-constant-initializers": r'''
        struct Item { int a[4]; struct { int n; } nested; };
        static struct Item objects[2] = {{{1, 2, 3, 4}, {5}}, {{6, 7, 8, 9}, {10}}};
        static int *p = &objects[1].a[2];
        static int *q = 2 + objects[0].a;
        static int *r = &objects[1].a[3] - 3;
        static int *n = &objects[1].nested.n;
        static int (*row)[4] = &objects[0].a;
        static const char *text = 2 + "abcdef";
        static int *literal = (int[]){12, 13, 14} + 1;
        static struct Item *compound = &(struct Item){{15, 16, 17, 18}, {19}};
        static int first(int x) { return x + 1; }
        static int second(int x) { return x + 2; }
        static int (*functions[])(int) = {first, &second};
        static void *null_pointer = (void *)0;
        int main(void) {
            return p != &objects[1].a[2] || *p != 8 || q != &objects[0].a[2] || *q != 3 ||
                   r != &objects[1].a[0] || *r != 6 || *n != 10 || (*row)[3] != 4 ||
                   text[0] != 'c' || text[3] != 'f' || literal[0] != 13 || literal[1] != 14 ||
                   compound->a[2] != 17 || compound->nested.n != 19 || functions[0](3) != 4 ||
                   functions[1](3) != 5 || null_pointer != 0;
        }
    ''',
    "overridden-static-constant-initializers": r'''
        static int object;
        static int *pointers[] = {[0] = &object, [0] = 0, [1] = &object};
        static int numbers[] = {[0] = (int)1.0, [0] = 2};
        union U {int x; long y;};
        static union U u = {.x = 3, .y = 4};
        static int calls;
        static int run(void) { ++calls; return 9; }
        int main(void) {
            int automatic[] = {[0] = run(), [0] = 5};
            return pointers[0] != 0 || pointers[1] != &object || numbers[0] != 2 ||
                   u.y != 4 || automatic[0] != 5 || calls > 1;
        }
    ''',
    "tag-shadowing-after-forward-declaration": r'''
        struct S { int outer; };
        union U { int outer; };
        int main(void) {
            struct S;
            union U;
            struct S { int first, second; };
            union U { int pair[2]; };
            struct S s = {3, 5};
            union U u = {.pair = {7, 11}};
            return sizeof s != 2 * sizeof(int) || sizeof u != 2 * sizeof(int) ||
                   s.second != 5 || u.pair[1] != 11;
        }
    ''',
    "tag-shadowing-different-kind": r'''
        union S { int x; };
        struct U { int x; };
        int main(void) {
            struct S;
            union U;
            struct S { int x, y; };
            union U { int pair[2]; };
            struct S s = {2, 3};
            union U u = {.pair = {4, 5}};
            return s.y != 3 || u.pair[1] != 5;
        }
    ''',
    "tag-enum-record-shadowing": r'''
        enum First { FIRST = 3 };
        struct Second { int outer; };
        union Third { int outer; };
        int main(void) {
            struct First;
            struct First { int first, second; } value = {4, 5};
            enum Second { SECOND = 6 } second = SECOND;
            enum Third { THIRD = 7 } third = THIRD;
            return value.second != 5 || second != 6 || third != 7 || FIRST != 3;
        }
    ''',
    "switch-promotions-and-nested-labels": r'''
        #include <limits.h>
        static int narrow(unsigned short value) {
            switch (value) {
            case -1: return 1;
            case USHRT_MAX: return 2;
            default: return 3;
            }
        }
        static int wide(long long value) {
            switch (value) {
            case -1: return 1;
            case 4294967295LL: return 2;
            case LLONG_MIN: return 3;
            default: return 4;
            }
        }
        static int labels(int n) {
            int effects = 0;
            switch (n++) {
                if (++effects) { case 1: return n == 2 && !effects ? 1 : 10; }
                else { case 2: return n == 3 && !effects ? 2 : 20; }
                default: return n == 4 && !effects ? 3 : 30;
            }
        }
        int main(void) {
            if (narrow(USHRT_MAX) != 2 || narrow(1) != 3) return 1;
            if (wide(-1) != 1 || wide(4294967295LL) != 2 ||
                wide(LLONG_MIN) != 3 || wide(9) != 4) return 2;
            if (labels(1) != 1 || labels(2) != 2 || labels(3) != 3) return 3;
            return 0;
        }
    ''',
    "variadic-macro-empty-and-nested": r'''
        #include <string.h>
        #define STRING(...) #__VA_ARGS__
        #define FIRST(a, ...) (a)
        #define APPLY(f, ...) f(__VA_ARGS__)
        #define ADD(a,b) ((a) + (b))
        #define TUPLE (2, 3)
        #define JOIN(a,b) a ## b
        #define FORWARD(...) JOIN(__VA_ARGS__,)
        int main(void) {
            int xy = 7, calls = 0;
            if (strcmp(STRING(), "") || strcmp(STRING(,), ",") ||
                strcmp(STRING(a, b, c), "a, b, c") || strcmp(STRING(TUPLE), "TUPLE")) return 1;
            if (FIRST(4,) != 4 || FIRST(5, 6, 7) != 5 ||
                APPLY(ADD, 2, 3) != 5 || FORWARD(xy) != 7) return 2;
            if (APPLY(FIRST, 8, (calls++, 9)) != 8 || calls) return 3;
            return 0;
        }
    ''',
    "wide-character-implementation-defined": r'''
        #include <stddef.h>
        #include <uchar.h>
        _Static_assert(_Generic(u'a', char16_t: 1, default: 0), "u character type");
        _Static_assert(_Generic(U'a', char32_t: 1, default: 0), "U character type");
        _Static_assert(_Generic(L'a', wchar_t: 1, default: 0), "L character type");
        int main(void) {
            return u'ab' != u'b' || U'ab' != U'b' || L'ab' != L'b' ||
                   u'\U0001f600' != 0xde00;
        }
    ''',
    "multibyte-character-implementation-defined": r'''
        _Static_assert('é' == '\u00e9', "equivalent multibyte characters");
        _Static_assert('😀' == '\U0001f600', "equivalent supplementary characters");
        int main(void) { return (unsigned)'\u00e9' != 0xc3a9U ||
                                (unsigned)'\U0001f600' != 0xf09f9880U; }
    ''',
    "unicode-string-encoding": r'''
        #include <stddef.h>
        #include <uchar.h>
        static const char x[] = "A\u00e9" "B";
        static const char y[] = u8"\U0001f600";
        static const char16_t z[] = u"A" "\U0001f600" u"B";
        static const char32_t w[] = U"\U0001f600" U"!";
        static const wchar_t l[] = L"\U0001f600";
        static const char16_t hex16[] = "\x1234" u"\777";
        static const char32_t hex32[] = U"\x123456" "\xffffffff";
        static const wchar_t hexwide[] = "\x1234" L"\777";
        int main(void) {
            return sizeof x != 5 || x[0] != 'A' || (unsigned char)x[1] != 0xc3 ||
                   (unsigned char)x[2] != 0xa9 || x[3] != 'B' ||
                   sizeof y != 5 || (unsigned char)y[0] != 0xf0 ||
                   (unsigned char)y[1] != 0x9f || (unsigned char)y[2] != 0x98 ||
                   (unsigned char)y[3] != 0x80 ||
                   sizeof z / sizeof *z != 5 || z[0] != 'A' || z[1] != 0xd83d ||
                   z[2] != 0xde00 || z[3] != 'B' || z[4] != 0 ||
                   w[0] != 0x1f600 || w[1] != '!' || w[2] != 0 ||
                   l[0] != 0x1f600 || l[1] != 0 ||
                   hex16[0] != 0x1234 || hex16[1] != 0777 || hex16[2] != 0 ||
                   hex32[0] != 0x123456 || hex32[1] != 0xffffffffU || hex32[2] != 0 ||
                   hexwide[0] != 0x1234 || hexwide[1] != 0777 || hexwide[2] != 0;
        }
    ''',
    "character-escape-values": r'''
        #include <uchar.h>
        #if '\xff' < 0
        #define NEGATIVE 1
        #else
        #define NEGATIVE 0
        #endif
        _Static_assert('\xff' == (char)255, "character conversion");
        int main(void) {
            const char *s = "\xff\377";
            const char16_t *u = u"\xffff";
            const char32_t *v = U"\xffffffff";
            return '\x80' != (char)128 || '\377' != (char)255 ||
                   NEGATIVE != ((char)255 < 0) || (unsigned char)s[0] != 255 ||
                   (unsigned char)s[1] != 255 || u[0] != 65535U || v[0] != 0xffffffffU;
        }
    ''',
    "integer-literal-types": r'''
        #define TYPE(x, t) _Static_assert(_Generic((x), t: 1, default: 0), #x)
        TYPE(0, int);
        TYPE(2147483647, int);
        TYPE(2147483648, long);
        TYPE(0x7fffffff, int);
        TYPE(0x80000000, unsigned int);
        TYPE(0xffffffff, unsigned int);
        TYPE(0x100000000, long);
        TYPE(0x7fffffffffffffff, long);
        TYPE(0x8000000000000000, unsigned long);
        TYPE(0xffffffffffffffff, unsigned long);
        TYPE(0xffffffffffffffffLL, unsigned long long);
        TYPE(1U, unsigned int);
        TYPE(1l, long);
        TYPE(1L, long);
        TYPE(1ll, long long);
        TYPE(1LL, long long);
        TYPE(1uL, unsigned long);
        TYPE(1Lu, unsigned long);
        TYPE(1Ull, unsigned long long);
        TYPE(1LLu, unsigned long long);
        int main(void) { return 0; }
    ''',
    "integer-conversions": r'''
        #include <limits.h>
        _Static_assert(_Generic((unsigned char)1 + (short)1, int: 1, default: 0), "promotions");
        _Static_assert(_Generic(1U + 1L, long: 1, unsigned long: 1, default: 0), "arithmetic conversions");
        int main(void) { unsigned int u = UINT_MAX; return u + 1U != 0 || (int)-7 / 3 != -2 || -7 % 3 != -1; }
    ''',
    "floating-complex": r'''
        #include <complex.h>
        int main(void) {
            double complex z = 2.0 + 3.0 * I, w = 1.0 - 2.0 * I;
            double complex p = z * w;
            return p != 8.0 - 1.0 * I;
        }
    ''',
    "flexible-array-initialization": r'''
        #include <stddef.h>
        struct S { int n; char bytes[]; };
        struct Anonymous { struct { int n; }; int values[]; };
        union U { struct S s; int n; };
        union V { union U u; int n; };
        static union V legal = {.n = 7};
        static struct Anonymous named = {.n = 9};
        static struct S a = {3};
        static struct S b = {.n = 4};
        int main(void) { struct S c = {5}; return a.n != 3 || b.n != 4 || c.n != 5 || legal.n != 7 || named.n != 9 ||
            offsetof(struct S, bytes) != sizeof(int); }
    ''',
    "string-initializer-types": r'''
        #include <stddef.h>
        #include <uchar.h>
        static char a[] = "abc";
        static signed char b[] = "abc";
        static unsigned char c[] = u8"abc";
        static const wchar_t d[] = L"abc";
        static const char16_t e[] = u"abc";
        static char32_t f[] = U"abc";
        enum E { ZERO };
        static enum E g[] = U"abc";
        struct S { char16_t text[4]; };
        int main(void) {
            struct S x = {u"abc"};
            return sizeof a != 4 || b[1] != 'b' || c[2] != 'c' ||
                   d[1] != L'b' || e[2] != u'c' || f[3] != 0 ||
                   g[0] != 97 || x.text[1] != u'b';
        }
    ''',
    "string-initializer-boundaries": r'''
        #include <stddef.h>
        #include <uchar.h>
        static char exact[3] = "abc";
        static unsigned char embedded[5] = {"a\0bc"};
        static signed char padded[5] = "xy";
        static char16_t u16[2] = u"ab";
        static char32_t u32[4] = U"xy";
        static wchar_t wide[1] = L"z";
        static char inferred[] = "a\0b";
        struct S { char text[3]; int tail; };
        static struct S nested = {"abc", 17};
        int main(void) {
            char local[5] = {"a\0bc"};
            char16_t local16[2] = {u"ab"};
            return exact[0] != 'a' || exact[2] != 'c' ||
                   embedded[0] != 'a' || embedded[1] != 0 || embedded[2] != 'b' ||
                   embedded[3] != 'c' || embedded[4] != 0 ||
                   padded[0] != 'x' || padded[1] != 'y' || padded[2] || padded[4] ||
                   u16[0] != u'a' || u16[1] != u'b' || u32[0] != U'x' || u32[1] != U'y' ||
                   u32[2] || u32[3] || wide[0] != L'z' ||
                   sizeof inferred != 4 || inferred[1] || inferred[2] != 'b' || inferred[3] ||
                   nested.text[2] != 'c' || nested.tail != 17 ||
                   local[1] || local[2] != 'b' || local[4] || local16[1] != u'b';
        }
    ''',
    "initialization": r'''
        struct pair { int a, b; };
        static int a[6] = {[4] = 7, [1] = 2};
        static struct pair p = {.b = 4, .a = 3};
        int main(void) {
            int matrix[2][2] = {{1, 2}, {3, 4}};
            return a[0] || a[1] != 2 || a[4] != 7 || p.a + p.b != 7 || matrix[1][0] != 3;
        }
    ''',
    "assignment-conversion-and-value": r'''
        #include <complex.h>
        static int calls;
        static int source(void) { ++calls; return 258; }
        struct S { int x; double y; };
        int main(void) {
            unsigned char a = 0, b = 0, items[2] = {0};
            int result = (a = b = source());
            if (calls != 1 || result != 2 || a != 2 || b != 2) return 1;
            int index = 0;
            if ((items[index++] = source()) != 2 || index != 1 || calls != 2 || items[0] != 2) return 2;
            _Bool flag = 0;
            int *pointer = &result;
            if ((flag = pointer) != 1 || flag != 1 || (flag = 0) != 0) return 3;
            double d = 3.75;
            int integer = 0;
            if ((integer = d) != 3 || (integer += 2.75) != 5 || integer != 5) return 4;
            double _Complex c = CMPLX(2.0, 3.0);
            if ((d = c) != 2.0 || d != 2.0) return 5;
            struct S x = {1, 2.0}, y = {3, 4.0}, z = {0, 0};
            z = x = y;
            return x.x != 3 || x.y != 4.0 || z.x != 3 || z.y != 4.0;
        }
    ''',
    "control-flow": r'''
        int main(void) {
            int sum = 0;
            for (int i = 0; i < 8; ++i) {
                if (i == 2) continue;
                if (i == 6) break;
                switch (i) { case 0: case 1: sum += 2; break; default: sum += i; }
            }
            if (sum != 16) goto fail;
            do { sum--; } while (sum > 15);
            return sum != 15;
        fail: return 1;
        }
    ''',
    "nested-loop-switch-control": r'''
        int main(void) {
            int sum = 0;
            for (int i = 0; i < 5; ++i) {
                switch (i) {
                case 1: continue;
                case 2:
                    for (int j = 0; j < 3; ++j) {
                        if (j == 1) break;
                        sum += 2;
                    }
                    break;
                case 3: break;
                default: ++sum;
                }
                sum += 100;
            }
            int n = 0, visits = 0;
            do { ++n; if (n < 3) continue; ++visits; } while (n < 3);
            return sum != 404 || n != 3 || visits != 1;
        }
    ''',
    "array-parameter-qualifiers": r'''
        static int sum(int n, int a[static restrict const 3]);
        static int sum(int n, int a[static restrict const 3]) {
            int value = 0;
            for (int i = 0; i < n; ++i) value += a[i];
            return value;
        }
        static int old(a) int a[static const 3]; { return a[0]; }
        int f(int [const 3]);
        int f(int a[const 3]) { return a[2]; }
        int main(void) {
            int a[3] = {2, 3, 4};
            int n = 2;
            int variable[(++n, n)];
            return sum(3, a) != 9 || f(a) != 4 || old(a) != 2 || n != 3 ||
                   sizeof variable != 3 * sizeof(int);
        }
    ''',
    "array-parameter-atomic-qualifiers": r'''
        #include <stdatomic.h>
        static int inspect(int a[static _Atomic 2], int b[volatile restrict 2]) {
            _Static_assert(_Generic(&a, _Atomic(int *) *: 1, default: 0), "atomic pointer");
            _Static_assert(_Generic(&b, int *volatile restrict *: 1, default: 0), "qualified pointer");
            int *before = a++;
            return before[0] != 2 || atomic_load(&a)[0] != 3 || b[0] != 5 || b[1] != 7;
        }
        static int variable(int n, int a[_Atomic n]) {
            int *expected = a;
            if (!atomic_compare_exchange_strong(&a, &expected, a + 1)) return 1;
            return n != 2 || atomic_load(&a)[0] != 3;
        }
        static int old(a) int a[_Atomic 2]; {
            int *expected = a;
            if (!atomic_compare_exchange_strong(&a, &expected, a + 1)) return 1;
            return atomic_load(&a)[0] != 3;
        }
        int main(void) {
            int a[2] = {2, 3}, b[2] = {5, 7};
            return inspect(a, b) || variable(2, a) || old(a) || a[0] != 2 || b[1] != 7;
        }
    ''',
    "restrict-object-and-incomplete-pointers": r'''
        #include <stddef.h>
        struct Incomplete;
        typedef int *IntPointer;
        static int is_null(struct Incomplete *restrict p) { return p == 0; }
        static void copy(void *restrict output, const void *restrict input, size_t count) {
            unsigned char *out = output;
            const unsigned char *in = input;
            for (size_t i = 0; i < count; ++i) out[i] = in[i];
        }
        int main(void) {
            int source[3] = {2, 3, 4}, target[3] = {0};
            IntPointer restrict p = source;
            copy(target, p, sizeof source);
            return !is_null(0) || target[0] != 2 || target[1] != 3 || target[2] != 4;
        }
    ''',
    "for-valid-declarations": r'''
        struct Existing { int value; };
        int main(void) {
            int sum = 0;
            for (register int i = 0, j = 1; i < 3; ++i, ++j) sum += i + j;
            for (struct Existing *p = 0; p; ) return 1;
            for (struct { int value; } item = {2}; item.value; --item.value) ++sum;
            return sum != 11;
        }
    ''',
    "for-typedef-shadow-vla-and-tags": r'''
        typedef long Count[7];
        enum Step { ZERO = 0, TWO = 2 };
        struct Node { int value; };
        int main(void) {
            int sum = 0, sizes = 0, steps = 0, nodes = 0;
            for (int Count = 3, row[Count]; Count > 0; --Count) {
                if (sizeof row != 3 * sizeof(int)) return 1;
                row[Count - 1] = Count;
                sum += row[Count - 1];
            }
            for (int Count = sizeof(Count); Count > 0; --Count) ++sizes;
            for (enum Step step = TWO; step > ZERO; --step) ++steps;
            for (struct Node Node = {2}; Node.value; --Node.value) nodes += Node.value;
            return sum != 6 || sizes != sizeof(int) || steps != 2 || nodes != 3 ||
                   sizeof(Count) != 7 * sizeof(long);
        }
    ''',
    "vla-scope": r'''
        static int f(int n, int a[n]) {
            int b[n];
            for (int i = 0; i < n; i++) b[i] = a[i] * 2;
            return sizeof b == (unsigned)n * sizeof(int) && b[n-1] == 6;
        }
        int main(void) { int x[] = {1, 2, 3}; return !f(3, x); }
    ''',
    "anonymous-member-qualifiers": r'''
        struct S { volatile struct { const union { int x; char text[4]; }; }; };
        int main(void) {
            struct S s = {.x = 7};
            _Static_assert(_Generic(&s.x, const volatile int *:1, default:0), "nested member");
            _Static_assert(_Generic(s.text, const volatile char *:1, default:0), "nested array");
            return s.x != 7;
        }
    ''',
    "anonymous-member-scopes": r'''
        struct S {
            struct { int x; union { int y; float z; }; };
            struct { int x; } named;
            union { long a; double b; } other;
        };
        int main(void) {
            struct S s = {.x = 3, .y = 4, .named.x = 5, .other.a = 6};
            return s.x != 3 || s.y != 4 || s.named.x != 5 || s.other.a != 6;
        }
    ''',
    "nested-const-aggregate-values": r'''
        struct S { const int *p; int count; };
        struct T { union { struct { const int a[2]; int b; } inner; long alternative; } u; };
        static struct T identity(struct T value) { return value; }
        int main(void) {
            int x = 1, y = 2;
            struct S a = {&x, 3}, b = {&y, 4};
            a = b;
            struct T t = identity((struct T){.u.inner = {{2, 3}, 4}});
            t.u.inner.b = 9;
            return a.p != &y || a.count != 4 || t.u.inner.a[0] != 2 ||
                   t.u.inner.a[1] != 3 || t.u.inner.b != 9;
        }
    ''',
    "structures-bitfields": r'''
        struct S { unsigned a:3; signed b:5; int x; };
        union U { int n; unsigned char bytes[sizeof(int)]; };
        int main(void) {
            struct S a = {7, -3, 9}, b = a;
            union U u = {.n = 0};
            return b.a != 7 || b.b != -3 || b.x != 9 || u.bytes[0] != 0;
        }
    ''',
    "generic-selection-semantics": r'''
        static int f(void) { return 3; }
        static int take(int x) { return x + 1; }
        #define SELECT(x) _Generic((x), int: 1, int *: 2, int (*)(void): 3, default: 4)
        int main(void) {
            volatile const int x = 4;
            int a[2] = {1, 2};
            int calls = 0;
            if (SELECT(x) != 1 || SELECT(a) != 2 || SELECT(f) != 3 || SELECT(2.0) != 4) return 1;
            if (_Generic(calls++, int: take(4), default: take(9)) != 5 || calls != 0) return 2;
            if (_Generic(*(int *)0, int: 1, default: 0) != 1 ||
                _Generic((void)0, default: 1) != 1 ||
                _Generic(1, int: take, default: take)(4) != 5) return 4;
            _Generic(x, int: a[0], default: a[1]) = 7;
            if (a[0] != 7 || a[1] != 2) return 3;
            _Static_assert(_Generic(1, int[3]: 0, int: 1), "array association is complete");
            _Static_assert(_Generic((char)0, char: 1, int: 0, default: 0), "no integer promotions");
            _Static_assert(_Generic((unsigned char)0, unsigned char: 1, int: 0, default: 0), "unsigned char");
            _Static_assert(_Generic((float)0, float: 1, double: 0, default: 0), "no float promotion");
            return 0;
        }
    ''',
    "generic-alignment": r'''
        #include <stdalign.h>
        #define KIND(x) _Generic((x), int: 1, double: 2, default: 3)
        struct S { alignas(16) char c; int x; };
        _Static_assert(alignof(struct S) >= 16, "alignment");
        int main(void) { int n = 0; return KIND(n++) != 1 || n != 0 || KIND(1.0) != 2; }
    ''',
    "extended-alignment-threads": r'''
        #include <stdint.h>
        #include <stdatomic.h>
        #include <threads.h>
        #define ALIGNMENT 65536
        _Alignas(ALIGNMENT) extern int global;
        _Alignas(ALIGNMENT) int global = 7;
        static _Alignas(ALIGNMENT) _Thread_local int local;
        static atomic_int started, release;
        struct record { int value; uintptr_t address; };
        static int run(void *argument) {
            struct record *record = argument;
            _Alignas(ALIGNMENT) int object = record->value;
            int count = record->value;
            _Alignas(ALIGNMENT) int array[count];
            local = object;
            array[count - 1] = local + 1;
            record->address = (uintptr_t)&local;
            atomic_fetch_add(&started, 1);
            while (!atomic_load(&release)) thrd_yield();
            return (uintptr_t)&object % ALIGNMENT || (uintptr_t)array % ALIGNMENT ||
                   record->address % ALIGNMENT || array[count - 1] != record->value + 1 ||
                   local != record->value;
        }
        int main(void) {
            struct record first = {3, 0}, second = {5, 0};
            thrd_t a, b;
            if ((uintptr_t)&global % ALIGNMENT || global != 7) return 1;
            if (thrd_create(&a, run, &first) != thrd_success) return 2;
            if (thrd_create(&b, run, &second) != thrd_success) {
                atomic_store(&release, 1);
                thrd_join(a, 0);
                return 3;
            }
            while (atomic_load(&started) != 2) thrd_yield();
            atomic_store(&release, 1);
            int ar, br;
            if (thrd_join(a, &ar) != thrd_success || thrd_join(b, &br) != thrd_success) return 4;
            return ar || br || first.address == second.address ||
                   first.address == (uintptr_t)&local || second.address == (uintptr_t)&local;
        }
    ''',
    "volatile-complex-and-aggregate-values": r'''
        #include <complex.h>
        struct Pair { int x, y; };
        union Value { long number; struct Pair pair; };
        struct Outer { struct Pair inner; int values[2]; };
        static volatile double _Complex z;
        static volatile struct Pair p;
        static volatile union Value u;
        static volatile struct Outer outer;
        static double _Complex read_complex(void) { return z; }
        static struct Pair read_pair(void) { return p; }
        static int pair_sum(struct Pair value) { return value.x + value.y; }
        static int complex_match(double _Complex value) { return value == CMPLX(7.0, 8.0); }
        int main(void) {
            z = CMPLX(2.0, -3.0);
            p = (struct Pair){4, 5};
            double _Complex copy = read_complex();
            struct Pair pair = read_pair();
            z = CMPLX(7.0, 8.0);
            p = (struct Pair){9, 10};
            u.number = 21;
            p.x = 11;
            p.y += 2;
            outer.inner = (struct Pair){12, 13};
            outer.values[0] = 14;
            outer.values[1] = 15;
            volatile int *member = &outer.inner.y;
            *member = 16;
            (void)z;
            (void)p;
            (void)u;
            return copy != CMPLX(2.0, -3.0) || pair.x != 4 || pair.y != 5 ||
                   z != CMPLX(7.0, 8.0) || p.x != 11 || p.y != 12 || u.number != 21 ||
                   outer.inner.x != 12 || outer.inner.y != 16 || outer.values[0] != 14 ||
                   outer.values[1] != 15 || pair_sum(outer.inner) != 28 || !complex_match(z);
        }
    ''',
    "atomic-enumeration-operations": r'''
        #include <stdatomic.h>
        enum Signed { NEGATIVE = -1, SIGNED_ZERO, SIGNED_ONE, SIGNED_TWO, SIGNED_FIVE = 5 };
        enum Unsigned { UNSIGNED_ZERO, UNSIGNED_ONE, UNSIGNED_TWO, UNSIGNED_FIVE = 5 };
        #define CHECK_ENUM(type) do { \
            volatile _Atomic(type) object = (type)1; \
            _Static_assert(_Generic(atomic_load(&object), type: 1, default: 0), "load type"); \
            _Static_assert(_Generic(atomic_fetch_add(&object, 1), type: 1, default: 0), "fetch type"); \
            if (atomic_fetch_add_explicit(&object, (type)2, memory_order_relaxed) != 1) return 1; \
            if (atomic_fetch_sub(&object, (type)1) != 3) return 2; \
            if (atomic_fetch_or(&object, (type)4) != 2) return 3; \
            if (atomic_fetch_xor(&object, (type)3) != 6) return 4; \
            if (atomic_fetch_and(&object, (type)3) != 5 || atomic_load(&object) != 1) return 5; \
            type expected = (type)2; \
            if (atomic_compare_exchange_strong(&object, &expected, (type)5) || expected != 1) return 6; \
            if (!atomic_compare_exchange_strong(&object, &expected, (type)5) || \
                atomic_exchange(&object, (type)2) != 5 || atomic_load(&object) != 2) return 7; \
        } while (0)
        int main(void) {
            CHECK_ENUM(enum Signed);
            CHECK_ENUM(enum Unsigned);
            volatile _Atomic(enum Signed) negative = NEGATIVE;
            if (atomic_fetch_add(&negative, 2) != NEGATIVE || atomic_load(&negative) != SIGNED_ONE)
                return 8;
            return 0;
        }
    ''',
    "aggregate-expression-bitfield-string-override": r'''
        struct T { char text[4]; unsigned a:3, b:3; int nums[2]; };
        struct S { struct T t[2]; int tail; };
        static int calls[2];
        static struct T make(int i) {
            ++calls[i];
            return (struct T){"abc", 5, 6, {10 + i, 20 + i}};
        }
        int main(void) {
            struct S value = {
                .t[0] = make(0), .t[0].text[1] = 'Z',
                .t[0].a = 2, .t[0].nums[1] = 99,
                .t[1] = make(1), .t[1].text = "q", .t[1].b = 3
            };
            if (calls[0] != 1 || calls[1] != 1 || value.tail != 0) return 1;
            if (value.t[0].text[0] != 'a' || value.t[0].text[1] != 'Z' ||
                value.t[0].text[2] != 'c' || value.t[0].text[3] != 0 ||
                value.t[0].a != 2 || value.t[0].b != 6 ||
                value.t[0].nums[0] != 10 || value.t[0].nums[1] != 99) return 2;
            if (value.t[1].text[0] != 'q' || value.t[1].text[1] != 0 ||
                value.t[1].text[2] != 0 || value.t[1].text[3] != 0 ||
                value.t[1].a != 5 || value.t[1].b != 3 ||
                value.t[1].nums[0] != 11 || value.t[1].nums[1] != 21) return 3;
            return 0;
        }
    ''',
    "atomic-float-and-aggregate": r'''
        #include <stdatomic.h>
        struct Pair { int first, second; };
        static const volatile atomic_int constant = ATOMIC_VAR_INIT(9);
        int main(void) {
            _Static_assert(_Generic(atomic_load(&constant), int: 1, default: 0), "load type");
            volatile _Atomic(float) f = ATOMIC_VAR_INIT(1.25f);
            float expected = 2.5f;
            if (atomic_compare_exchange_strong(&f, &expected, 4.0f) || expected != 1.25f)
                return 1;
            if (!atomic_compare_exchange_strong(&f, &expected, 4.0f) ||
                atomic_exchange(&f, -3.5f) != 4.0f || atomic_load(&f) != -3.5f)
                return 2;
            _Atomic(struct Pair) pair = ATOMIC_VAR_INIT(((struct Pair){1, 2}));
            struct Pair previous = {0, 0}, desired = {3, 4};
            if (atomic_compare_exchange_strong(&pair, &previous, desired) ||
                previous.first != 1 || previous.second != 2) return 3;
            if (!atomic_compare_exchange_strong(&pair, &previous, desired)) return 4;
            previous = atomic_load(&pair);
            if (previous.first != 3 || previous.second != 4) return 5;
            return atomic_load(&constant) != 9;
        }
    ''',
    "atomic-pointer-fetch-scaling": r'''
        #include <stdatomic.h>
        int main(void) {
            int a[8] = {0};
            _Atomic(int *) p = ATOMIC_VAR_INIT(a + 3);
            return atomic_fetch_add(&p, 2) != a + 3 || atomic_load(&p) != a + 5 ||
                   atomic_fetch_sub(&p, 4) != a + 5 || atomic_load(&p) != a + 1 ||
                   atomic_fetch_add(&p, -1) != a + 1 || atomic_load(&p) != a;
        }
    ''',
    "atomics": r'''
        #include <stdatomic.h>
        int main(void) {
            atomic_int x = ATOMIC_VAR_INIT(2);
            int expected = 5;
            if (atomic_fetch_add(&x, 3) != 2) return 1;
            if (!atomic_compare_exchange_strong(&x, &expected, 8)) return 2;
            return atomic_load(&x) != 8;
        }
    ''',
    "standard-varargs": r'''
        #include <stdarg.h>
        static int sum(int n, ...) {
            va_list a, b; va_start(a, n); va_copy(b, a);
            int x = 0, y = 0;
            for (int i = 0; i < n; ++i) { x += va_arg(a, int); y += va_arg(b, int); }
            va_end(a); va_end(b); return x == y ? x : -1;
        }
        int main(void) { return sum(3, 2, 3, 5) != 10; }
    ''',
    "literals-escapes": r'''
        int main(void) {
            const char *p = "a\n" "b";
            const char *q = "\101\x42";
            return p[0] != 'a' || p[1] != '\n' || p[2] != 'b' || q[0] != 'A' || q[1] != 'B';
        }
    ''',
    "integer-constant-boundaries": r'''
        #include <limits.h>
        _Static_assert(INT_MAX + 0 == INT_MAX, "maximum");
        _Static_assert(INT_MIN - 0 == INT_MIN, "minimum");
        _Static_assert((long long)INT_MAX + 1 == 2147483648LL, "widened addition");
        _Static_assert((-2147483647 - 1) / 1 == INT_MIN, "minimum division");
        _Static_assert((-2147483647 - 1) * 1 == INT_MIN, "minimum multiplication");
        _Static_assert(UINT_MAX + 1U == 0, "unsigned wrap");
        _Static_assert((1U << 31) == 2147483648U, "unsigned shift");
        _Static_assert(1 || (INT_MAX + 1), "unevaluated overflow");
        _Static_assert(0 && (1 << -1) ? 0 : 1, "unevaluated negative shift");
        _Static_assert(1 ? 1 : (INT_MIN / -1), "unevaluated division overflow");
        _Static_assert(0 ? (INT_MIN % -1) : 1, "unevaluated remainder overflow");
        int main(void) { return 0; }
    ''',
    "integer-constant-expression-valid": r'''
        _Static_assert((int)1.5 == 1, "immediate float cast");
        _Static_assert(1 || (1 / 0), "short circuit");
        enum E { A = (int)2.5, B = 0 && (1 / 0) };
        struct S { unsigned a: (int)3.5; };
        _Alignas((int)8.0) int x;
        int values[4] = {[(int)2.5] = 7};
        int main(void) {
            struct S s = {.a = 5};
            int vla[(int)(1.0 + 2.0)];
            vla[0] = 9;
            if (sizeof vla != 3 * sizeof(int) || vla[0] != 9) return 2;
            switch (A) { case (int)2.5: return s.a != 5 || values[2] != 7 || B != 0; }
            return 1;
        }
    ''',
    "static-inline-evaluated-contexts": r'''
        static inline int dimension(void) { return 3; }
        static inline int from_local(void) { return 7; }
        static inline int from_literal(void) { return 11; }
        static inline int from_generic(void) { return 13; }
        static inline int from_block(void) { return 17; }
        static inline int from_return(void) { return 19; }
        static int (*return_pointer(void))(void) { return from_return; }
        int main(void) {
            int n = 0;
            unsigned long bytes = sizeof(int[dimension()]);
            int (*local)(void) = from_local;
            int (**literal)(void) = (int (*[])(void)){from_literal};
            int (*generic)(void) = _Generic(0, int: from_generic, default: from_local);
            { int from_block(void); n += from_block(); }
            return bytes != 3 * sizeof(int) || local() != 7 || (*literal)() != 11 ||
                   generic() != 13 || n != 17 || return_pointer()() != 19;
        }
    ''',
    "static-inline-reachability": r'''
        int unavailable(void);
        static inline int unused_leaf(void) { return unavailable(); }
        static inline int unused_middle(void) { return unused_leaf(); }
        static inline int bound(void) { return 3; }
        static inline int leaf(int n) { return n + 1; }
        static inline int recurse(int n) { return n ? recurse(n - 1) + 1 : 0; }
        static inline int middle(int n) { return leaf(n) + recurse(n); }
        static inline int via_static(void) { return 11; }
        static inline int static_target(void) { return 17; }
        static inline int unused_with_static(void) {
            static int (*saved)(void) = static_target;
            return saved();
        }
        static int (*global_pointer)(void) = via_static;
        static int evaluate(int n, int a[bound()]) {
            int (*local_pointer)(int) = middle;
            int (**literal)(int) = (int (*[])(int)){ local_pointer };
            return (*literal)(n) + a[0];
        }
        int main(void) {
            int a[3] = {5};
            return evaluate(2, a) != 10 || global_pointer() != 11;
        }
    ''',
    "math-evaluation-types": r'''
        #include <math.h>
        #include <float.h>
        #if FLT_EVAL_METHOD == 0
        _Static_assert(_Generic((float_t)0, float: 1, default: 0), "float_t");
        _Static_assert(_Generic((double_t)0, double: 1, default: 0), "double_t");
        #elif FLT_EVAL_METHOD == 1
        _Static_assert(_Generic((float_t)0, double: 1, default: 0), "float_t");
        _Static_assert(_Generic((double_t)0, double: 1, default: 0), "double_t");
        #elif FLT_EVAL_METHOD == 2
        _Static_assert(_Generic((float_t)0, long double: 1, default: 0), "float_t");
        _Static_assert(_Generic((double_t)0, long double: 1, default: 0), "double_t");
        #endif
        int main(void) { float_t x = 1.25f; double_t y = 2.5; return x + y != 3.75; }
    ''',
    "target-integer-and-enum-choices": r'''
        #include <limits.h>
        #include <stdint.h>
        #include <stddef.h>
        enum Positive { ZERO_VALUE, POSITIVE_VALUE = INT_MAX };
        enum Negative { NEGATIVE_VALUE = -1, ALSO_POSITIVE = INT_MAX };
        _Static_assert(CHAR_BIT == 8 && sizeof(short) == 2 && sizeof(int) == 4, "integer widths");
        _Static_assert(sizeof(long) == 8 && sizeof(long long) == 8 && sizeof(void *) == 8, "LP64");
        _Static_assert(_Generic((size_t)0, unsigned long: 1, default: 0), "size_t choice");
        _Static_assert(_Generic((ptrdiff_t)0, long: 1, default: 0), "ptrdiff_t choice");
        _Static_assert(_Generic((enum Positive)0, unsigned int: 1, default: 0), "positive enum");
        _Static_assert(_Generic((enum Negative)0, int: 1, default: 0), "negative enum");
        int main(void) {
            unsigned int value = 0x01020304U;
            const unsigned char *bytes = (const unsigned char *)&value;
            int object = 42;
            uintptr_t bits = (uintptr_t)&object;
            if (bytes[0] != 4 || bytes[1] != 3 || bytes[2] != 2 || bytes[3] != 1) return 1;
            if ((int *)bits != &object || (void *)(uintptr_t)0 != (void *)0) return 2;
            return *(int *)bits != 42;
        }
    ''',
    "enum-boundaries-and-sequencing": r'''
        #include <limits.h>
        enum Limits {
            LOW = INT_MIN, LOW_NEXT, NEGATIVE = -1, ZERO,
            HIGH = INT_MAX, RESET = 5, AFTER_RESET,
            REFERENCE = AFTER_RESET + LOW_NEXT - LOW_NEXT
        };
        _Static_assert(LOW_NEXT == INT_MIN + 1 && ZERO == 0, "implicit values");
        _Static_assert(HIGH == INT_MAX && AFTER_RESET == 6 && REFERENCE == 6, "reset and reference");
        _Static_assert(_Generic(LOW, int: 1, default: 0), "enumerator type");
        _Static_assert(_Generic(HIGH, int: 1, default: 0), "enumerator type at limit");
        int main(void) {
            enum Limits low = LOW, high = HIGH;
            if (low != INT_MIN || high != INT_MAX) return 1;
            { enum Limits { LOW = 7, INNER_NEXT }; if (INNER_NEXT != 8) return 2; }
            return LOW != INT_MIN || AFTER_RESET != 6;
        }
    ''',
    "enum-scopes-and-switch": r'''
        #include <limits.h>
        enum E { NEG = -2, ZERO = 0, THREE = 3, FOUR, ALSO_FOUR = FOUR };
        _Static_assert(_Generic(NEG, int: 1, default: 0), "enumeration constants have type int");
        _Static_assert(NEG == -2 && FOUR == 4 && ALSO_FOUR == 4, "enumerator values");
        static int choose(enum E x) {
            switch (x) {
            case NEG: return 1;
            case ZERO: return 2;
            case (int)3.5: return 3;
            case FOUR: return 4;
            default: return 5;
            }
        }
        int main(void) {
            if (choose(NEG) != 1 || choose(ZERO) != 2 || choose(THREE) != 3 ||
                choose(FOUR) != 4 || choose((enum E)10) != 5) return 1;
            { enum E { NEG = 8 }; if (NEG != 8) return 2; }
            return NEG != -2;
        }
    ''',
    "enum-switch": r'''
        enum E { A = -1, B = 3, C };
        int main(void) { enum E e = C; switch (e) { case A: return 1; case B: return 2; case C: return 0; } return 3; }
    ''',
    "expressions-sequencing": r'''
        int main(void) {
            int n = 0; int x = (n++, n + 3);
            if (x != 4 || n != 1 || (0 && ++n) || !(1 || ++n)) return 1;
            return n != 1 || (n ? 7 : ++n) != 7 || n != 1;
        }
    ''',
    "pointer-array-arithmetic": r'''
        int main(void) {
            int a[] = {1, 2, 3, 4}; int *p = &a[1];
            return p[2] != 4 || (p + 2) - a != 3 || *(3 + a) != 4;
        }
    ''',
    "atomic-pointee-pointer-arithmetic": r'''
        #include <stddef.h>
        #include <stdatomic.h>
        static _Atomic(int) values[] = {2, 3, 5, 7};
        int main(void) {
            _Atomic(int) *first = values;
            const volatile _Atomic(int) *last = values + 3;
            _Static_assert(_Generic(last - first, ptrdiff_t: 1, default: 0), "difference type");
            _Static_assert(_Generic(1 ? first : last,
                                   const volatile _Atomic(int) *: 1, default: 0), "composite type");
            if (last - first != 3 || first - last != -3 || !(first < last) ||
                !(last >= first) || first == last || first != values) return 1;
            return atomic_load(last) != 7 || atomic_load(first + 1) != 3;
        }
    ''',
    "compound-literals": r'''
        struct S { int x, y; };
        static int *p = (int[]){2, 3, 5};
        int main(void) {
            struct S a = (struct S){.y = 7, .x = 4};
            int *q = (int[]){6, 8};
            return p[2] != 5 || q[1] != 8 || a.x + a.y != 11;
        }
    ''',
    "conditional-volatile-aggregate-values": r'''
        #include <complex.h>
        struct Pair { int x, y; };
        union Value { int x; long y; };
        static volatile struct Pair first = {2, 3}, second = {5, 7};
        static volatile union Value one = {.x = 11}, two = {.x = 13};
        static volatile double _Complex z1, z2;
        static int first_calls, second_calls;
        static volatile struct Pair *a(void) { ++first_calls; return &first; }
        static volatile struct Pair *b(void) { ++second_calls; return &second; }
        int main(void) {
            volatile int choose = 1;
            z1 = CMPLX(1.0, 2.0);
            z2 = CMPLX(3.0, 4.0);
            struct Pair snapshot = choose ? *a() : *b();
            if (first_calls != 1 || second_calls || snapshot.x != 2 || snapshot.y != 3) return 1;
            first.x = 20;
            if (snapshot.x != 2 || (choose ? first : second).x != 20) return 2;
            union Value u = choose ? one : two;
            one.x = 17;
            if (u.x != 11 || (choose ? one : two).x != 17) return 3;
            double _Complex c = choose ? z1 : z2;
            z1 = CMPLX(5.0, 6.0);
            if (c != CMPLX(1.0, 2.0) || (choose ? z1 : z2) != CMPLX(5.0, 6.0)) return 4;
            choose = 0;
            snapshot = choose ? *a() : *b();
            if (first_calls != 1 || second_calls != 1 || snapshot.x != 5 || snapshot.y != 7) return 5;
            return (choose ? one : two).x != 13 || (choose ? z1 : z2) != CMPLX(3.0, 4.0);
        }
    ''',
    "conditional-aggregate-values": r'''
        struct S { int x, y; };
        union U { int x; unsigned char bytes[sizeof(int)]; };
        static int calls;
        static struct S make(int x) { ++calls; return (struct S){x, x + 1}; }
        int main(void) {
            volatile int choose = 1;
            const struct S a = {2, 3};
            struct S b = {5, 6};
            union U x = {.x = 7}, y = {.x = 9};
            _Static_assert(_Generic(choose ? a : b, struct S: 1, default: 0), "structure type");
            _Static_assert(_Generic(choose ? x : y, union U: 1, default: 0), "union type");
            struct S result = choose ? a : make(10);
            if (result.x != 2 || result.y != 3 || calls) return 1;
            choose = 0;
            result = choose ? make(20) : b;
            if (result.x != 5 || result.y != 6 || calls) return 2;
            result = choose ? a : make(10);
            if (result.x != 10 || result.y != 11 || calls != 1) return 3;
            union U u = choose ? x : y;
            if (u.x != 9) return 4;
            choose ? (void)++calls : (void)(calls += 2);
            return calls != 3;
        }
    ''',
    "register-pointer-and-address": r'''
        struct S { int *p; };
        static int read_pointer(register int *p) { return *(&*p); }
        static int read_member(register struct S s) { return *(&*s.p); }
        static int modify(register struct S s, register int n) {
            ++*s.p;
            ++n;
            return n + *s.p;
        }
        static int parameter_size(register int a[3]) { return sizeof a == sizeof(int *); }
        int main(void) {
            int value = 23;
            register int array[3];
            int *null = 0;
            return sizeof array != 3 * sizeof(int) || &*null != null ||
                   read_pointer(&value) != 23 || read_member((struct S){&value}) != 23 ||
                   modify((struct S){&value}, 4) != 29 || !parameter_size(&value) || value != 24;
        }
    ''',
    "typedef-shadowing": r'''
        typedef int T;
        int main(void) { T a = 3; { int T = 5; a += T; } T b = 2; return a + b != 10; }
    ''',
    "static-local": r'''
        static int count(void) { static int n = 4; return n++; }
        int main(void) { return count() != 4 || count() != 5; }
    ''',
    "function-pointers": r'''
        static int twice(int x) { return 2 * x; }
        static int call(int (*f)(int), int x) { return f(x); }
        int main(void) { int (*p)(int) = twice; return call(p, 6) != 12; }
    ''',
    "recursive-aggregate": r'''
        struct node { int value; struct node *next; };
        int main(void) { struct node b = {3, 0}, a = {2, &b}; return a.next->value != 3; }
    ''',
    "thread-storage": r'''
        #include <threads.h>
        static _Thread_local int n = 7;
        int main(void) { n += 2; return n != 9; }
    ''',
    "library-string-memory": r'''
        #include <string.h>
        int main(void) {
            char a[10] = "abc", b[10];
            memcpy(b, a, 4); strcat(b, "de");
            return strlen(b) != 5 || strcmp(b, "abcde") != 0;
        }
    ''',
    "library-stddef": r'''
        #include <stddef.h>
        struct S { char c; int n; };
        _Static_assert(offsetof(struct S, c) == 0, "first member");
        int main(void) { ptrdiff_t d; int a[4]; d = &a[3] - &a[0]; return d != 3; }
    ''',
    "generic-constant-and-unevaluated-vla": r'''
        #include <stddef.h>
        static int calls;
        static int runtime(void) { ++calls; return 9; }
        enum { VALUE = _Generic(0, int: 4, default: runtime()) };
        _Static_assert(_Generic(0, int: 7, default: runtime()) == 7, "selected constant");
        static int values[_Generic(0, int: 4, default: runtime())] = {1, 2, 3, 4};
        static int f(void) {
            int n = 3;
            int selected = _Generic(sizeof(int[n++]), size_t: 5, default: runtime());
            int other = _Generic(0, int: 6, default: sizeof(int[n++]));
            return n != 3 || selected != 5 || other != 6;
        }
        int main(void) {
            switch (VALUE) { case _Generic(0, int: 4, default: runtime()): break; default: return 1; }
            return calls || f() || calls || sizeof values != 4 * sizeof(int) || values[3] != 4;
        }
    ''',
    "noreturn-longjmp": r'''
        #include <setjmp.h>
        #include <stdnoreturn.h>
        static jmp_buf saved;
        noreturn static int leave(int value);
        static int leave(int value) { longjmp(saved, value); }
        _Static_assert(_Generic(&leave, int (*)(int): 1, default: 0), "function type");
        int main(void) {
            volatile int phase = 0;
            switch (setjmp(saved)) {
            case 0: phase = 4; (void)leave(4); return 1;
            case 4: {
                if (phase != 4) return 2;
                int (*call)(int) = leave;
                phase = 5;
                (void)call(5);
                return 3;
            }
            case 5: return phase != 5;
            default: return 4;
            }
        }
    ''',
    "repeated-function-specifiers": r'''
        #include <setjmp.h>
        static jmp_buf saved;
        static inline inline int inline add(int x) { return x + 1; }
        inline _Noreturn static inline _Noreturn void leave(void);
        _Noreturn static inline _Noreturn inline void leave(void) { longjmp(saved, 7); }
        int main(void) {
            if (add(3) != 4) return 1;
            switch (setjmp(saved)) {
            case 0: leave(); return 2;
            case 7: return 0;
            default: return 3;
            }
        }
    ''',
    "offsetof-nested-designators": r'''
        #include <stddef.h>
        struct Inner { short pad; int values[3][4]; };
        struct Outer { char tag; union { struct Inner payload; long force; }; char tail; };
        struct Flexible { int count; char data[]; };
        _Static_assert(_Generic(offsetof(struct Outer, payload), size_t: 1, default: 0), "size_t");
        _Static_assert(offsetof(struct Outer, payload.values[1][2]) ==
                       offsetof(struct Outer, payload.values) + 6 * sizeof(int), "nested array");
        _Static_assert(offsetof(struct Flexible, data) >= sizeof(int), "flexible member");
        enum { OFFSET = offsetof(struct Outer, payload.values[2][3]) };
        static int lookup[OFFSET + 1] = {[OFFSET] = 7};
        int main(void) {
            struct Outer object = {0};
            size_t actual = (size_t)((unsigned char *)&object.payload.values[2][3] -
                                     (unsigned char *)&object);
            switch (actual) { case OFFSET: break; default: return 1; }
            return actual != offsetof(struct Outer, payload.values[2][3]) || lookup[OFFSET] != 7 ||
                   (size_t)((unsigned char *)&object.tail - (unsigned char *)&object) !=
                       offsetof(struct Outer, tail);
        }
    ''',
    "old-parameter-order": r'''
        int f(a, b, c) int c; int a, b; { return a * 100 + b * 10 + c; }
        int main(void) { return f(1, 2, 3) != 123; }
    ''',
    "old-promotions": r'''
        double f(a, b, c, d) float a; unsigned char b; short c; _Bool d;
        { return a + b + c + d; }
        int main(void) { return f(1.25f, 250, -4, 1) != 248.25; }
    ''',
    "old-adjusted-parameters": r'''
        int add(int x) { return x + 1; }
        int f(n, a, callback) int n; int a[n]; int callback(int);
        { return callback(a[n-1]); }
        int main(void) { int a[] = {2, 8}; return f(2, a, add) != 9; }
    ''',
    "old-vla-parameter-bound-evaluation": r'''
        #include <stddef.h>
        static int calls;
        static int dimension(int n) { ++calls; return n; }
        static int old(n, a) short n; int a[][dimension(n)]; {
            if (calls != 1 || sizeof *a != 3 * sizeof(int)) return 1;
            n = 6;
            return calls != 1 || sizeof *a != 3 * sizeof(int) || a[1][1] != 8;
        }
        int main(void) {
            int table[2][3] = {{1, 2, 3}, {7, 8, 9}};
            return old(3, table) || calls != 1;
        }
    ''',
    "old-vla-bound-later-parameter": r'''
        #include <stddef.h>
        static int f(a, n) short n; int a[][n]; {
            size_t row_size = sizeof *a;
            n = 4;
            return row_size != 3 * sizeof(int) || sizeof *a != row_size || a[1][2] != 6;
        }
        int main(void) {
            int values[2][3] = {{1, 2, 3}, {4, 5, 6}};
            return f(values, 65539);
        }
    ''',
    "incomplete-declarations-and-array-completion": r'''
        struct Item;
        extern struct Item shared;
        static int check(void) {
            extern struct Item shared;
            typedef struct Item Alias;
            Alias *pointer = &shared;
            int values[] = {2, 3, 5};
            return pointer == 0 || sizeof values != 3 * sizeof(int) || values[2] != 5;
        }
        struct Item { int value; };
        struct Item shared = {7};
        int main(void) { return check() || shared.value != 7; }
    ''',
    "incomplete-prototype-parameters": r'''
        struct Item;
        static int read_item(struct Item value);
        static int follow(struct Item *value);
        struct Item { int value; };
        static int read_item(struct Item value) { return value.value; }
        static int follow(struct Item *value) { return value->value; }
        int main(void) {
            struct Item value = {7};
            return read_item(value) != 7 || follow(&value) != 7;
        }
    ''',
    "parameter-scopes-and-shadowing": r'''
        typedef int T;
        static int bound(int T, int array[T]) { return array[T - 1]; }
        static int scoped(struct Tag { int x; } *value, enum E { ONE = 1 } kind) {
            struct Tag inner = {3};
            enum E choice = kind;
            return !value && inner.x + ONE + choice == 5;
        }
        static int old(p) struct Old { int x; } *p; {
            struct Old local = {7};
            return !p && local.x == 7;
        }
        int main(void) {
            int array[] = {2, 3};
            T value = 4;
            return bound(2, array) != 3 || !scoped(0, 1) || !old(0) || value != 4;
        }
    ''',
    "old-vla-parameter-side-effects": r'''
        static int calls;
        static int square(int value) { calls++; return value * value; }
        int legacy();
        int main(void) {
            int first[1][4] = {{2}}, second[1][5] = {{3}};
            int (*indirect)() = legacy;
            return legacy(4, first, second, square, 1.5f) != 6290 ||
                   indirect(4, first, second, square, 1.5f) != 6290 || calls != 2;
        }
        int legacy(n, first, second, callback, value)
            int n;
            int first[1][n++];
            int second[1][n++];
            int callback(int);
            float value;
        {
            return n * 1000 + first[0][0] * 100 + second[0][0] * 10 +
                   callback(3) + (int)(value * 4) +
                   (int)(sizeof first[0] / sizeof(int)) * 10 +
                   (int)(sizeof second[0] / sizeof(int));
        }
    ''',
    "old-multidimensional-vla-parameter": r'''
        #include <stddef.h>
        static int check(n, m, array)
            int n;
            int m;
            int array[][n++][m++];
        {
            size_t plane = sizeof *array, row = sizeof array[0][0];
            if (n != 4 || m != 5 || plane != 3 * 4 * sizeof(int) ||
                row != 4 * sizeof(int)) return 1;
            n = 1; m = 1;
            return sizeof *array != plane || sizeof array[0][0] != row ||
                   array[1][2][3] != 47;
        }
        int main(void) {
            int array[2][3][4];
            for (int i = 0; i < 2; i++) for (int j = 0; j < 3; j++)
                for (int k = 0; k < 4; k++) array[i][j][k] = i * 24 + j * 8 + k + 4;
            return check(3, 4, array);
        }
    ''',
    "old-compatible-prototype": r'''
        int f(int, double);
        int f(a, b) char a; float b; { return a + (int)b; }
        int main(void) { return f(3, 4.0) != 7; }
    ''',
    "old-prototype-enum-array-function": r'''
        enum Signed { NEG = -7, POS = 4 };
        enum Nonnegative { ZERO, THREE = 3 };
        static int twice(int x) { return 2 * x; }
        static int before(enum Signed, enum Nonnegative, const int *, int (*)(int),
                          int, int, int, int, int, int);
        static int before(a, b, values, callback, p, q, r, s, t, u)
            enum Signed a;
            enum Nonnegative b;
            const int values[const 2];
            int callback(int);
            int p, q, r, s, t, u;
        {
            return a + b + values[0] + values[1] + callback(p) + q + r + s + t + u;
        }
        static int after(a, b, values, callback)
            enum Signed a;
            enum Nonnegative b;
            const int values[2];
            int callback(int);
        {
            return a + b + values[0] + callback(values[1]);
        }
        static int after(enum Signed, enum Nonnegative, const int *, int (*)(int));
        int main(void) {
            int values[] = {5, 6};
            int (*call)(enum Signed, enum Nonnegative, const int *, int (*)(int),
                        int, int, int, int, int, int) = before;
            int (*unspecified)() = before;
            return before(NEG, THREE, values, twice, 1, 2, 3, 4, 5, 6) != 29 ||
                   call(NEG, THREE, values, twice, 1, 2, 3, 4, 5, 6) != 29 ||
                   unspecified(NEG, THREE, values, twice, 1, 2, 3, 4, 5, 6) != 29 ||
                   after(NEG, THREE, values, twice) != 13;
        }
    ''',
    "old-atomic-unpromoted-prototype": r'''
        #include <stdatomic.h>
        static int before(volatile _Atomic int);
        static int before(x) _Atomic int x; { x += 1; return atomic_load(&x); }
        static int after(x) const _Atomic int x; { return atomic_load(&x); }
        static int after(_Atomic int);
        int main(void) { return before(6) != 7 || after(9) != 9; }
    ''',
    "atomic-function-parameter-compatibility": r'''
        #include <stdatomic.h>
        typedef int AtomicFunction(_Atomic int);
        typedef int AtomicFunction(const volatile _Atomic int);
        typedef int PlainFunction(int);
        _Static_assert(_Generic((AtomicFunction *)0, AtomicFunction *: 1,
                                PlainFunction *: 2, default: 0) == 1, "distinct function types");
        static int increment(volatile _Atomic int value);
        static int increment(_Atomic int value) { value += 1; return atomic_load(&value); }
        int main(void) {
            AtomicFunction *call = increment;
            return call(4) != 5;
        }
    ''',
    "typedef-identical-redeclarations": r'''
        typedef int Integer;
        typedef signed int Integer;
        typedef int Array[];
        typedef int Array[];
        typedef int Fixed[3];
        typedef int Fixed[3];
        typedef int Function(const int);
        typedef int Function(int);
        typedef int Adjusted(int [3]);
        typedef int Adjusted(int *);
        struct S;
        typedef struct S Record;
        struct S { int value; };
        typedef struct S Record;
        enum E { ZERO };
        typedef enum E Enumeration;
        typedef enum E Enumeration;
        static int call(int value) { return value + 1; }
        int main(void) {
            Integer x = 2;
            Fixed values = {1, 2, 3};
            Function *f = call;
            Record item = {4};
            return f(x) != 3 || values[2] != 3 || item.value != 4;
        }
    ''',
    "incomplete-array-typedef-independent-completion": r'''
        typedef int Row[];
        typedef int Row[];
        static Row first = {1, 2}, second = {3, 4, 5};
        static Row (*choose(int n)) {
            if (n) return &first;
            return &second;
        }
        int main(void) {
            Row third = {6}, fourth = {7, 8, 9, 10};
            _Static_assert(sizeof first == 2 * sizeof(int), "first");
            _Static_assert(sizeof second == 3 * sizeof(int), "second");
            _Static_assert(sizeof third == sizeof(int), "third");
            _Static_assert(sizeof fourth == 4 * sizeof(int), "fourth");
            return (*choose(1))[1] != 2 || (*choose(0))[2] != 5 ||
                   third[0] != 6 || fourth[3] != 10;
        }
    ''',
    "empty-definition-compatible-prototype": r'''
        int before(void);
        int before() { return 3; }
        int after() { return 4; }
        int after(void);
        int unspecified();
        int unspecified() { return 5; }
        int main(void) { return before() != 3 || after() != 4 || unspecified() != 5; }
    ''',
    "function-definition-returning-typedef-function-pointer": r'''
        typedef int Function(void);
        static int value(void) { return 7; }
        Function *factory(void) { return value; }
        int main(void) { return factory()() != 7; }
    ''',
    "static-pointer-to-vla": r'''
        #include <stddef.h>
        static size_t row_size(int n) {
            static int (*pointer)[n];
            return sizeof *pointer;
        }
        int main(void) {
            return row_size(3) != 3 * sizeof(int) || row_size(7) != 7 * sizeof(int);
        }
    ''',
    "block-extern-shadowing": r'''
        int value = 2;
        static int hidden = 3;
        int main(void) {
            int value = 4;
            {
                extern int value;
                extern int value;
                extern int hidden;
                value = 7;
                if (value != 7 || hidden != 3) return 1;
            }
            return value != 4;
        }
    ''',
    "function-block-extern-and-typedef": r'''
        static int f(int x) { return x + 1; }
        int main(void) {
            extern int f(int);
            typedef int F(int);
            F *p = f;
            auto int n = 3;
            register int m = 4;
            return p(n) != 4 || m != 4;
        }
    ''',
    "function-return-completed-type": r'''
        struct S;
        static struct S make(void);
        static struct S (*factory)(void) = make;
        struct S { int x; };
        static struct S make(void) { return (struct S){7}; }
        int main(void) { struct S value = factory(); return value.x != 7; }
    ''',
    "function-register-parameters": r'''
        static int sum(register int x, register int y);
        static int sum(register int x, register int y) { return x + y; }
        static int invoke(int f(register int, register int)) { return f(4, 5); }
        int main(void) { return invoke(sum) != 9; }
    ''',
    "inline-linkage-and-static-objects": r'''
        static int secret = 5;
        inline int valid_inline(void) { static const int values[2] = {1, 2}; return values[1]; }
        static inline int local(void) { static int calls; return ++calls; }
        extern inline int external(void) { static int calls; return secret + ++calls; }
        inline int declared_later(void) { static int calls; return secret + ++calls; }
        extern int declared_later(void);
        int main(void) {
            return local() != 1 || local() != 2 || external() != 6 ||
                   declared_later() != 6;
        }
    ''',
    "inline-predefined-function-name": r'''
        inline const char *function_name(void) { return __func__; }
        inline int function_name_size(void) { return sizeof __func__; }
        inline char function_name_static_pointer(void) {
            static const char *const name = __func__;
            return name[0];
        }
        int main(void) { return 0; }
    ''',
    "inline-const-pointers": r'''
        int global_value;
        inline int valid(void) {
            static int *const pointer = &global_value;
            static _Thread_local int *const thread_pointer = &global_value;
            return ++*pointer + ++*thread_pointer;
        }
        int main(void) { return global_value != 0; }
    ''',
    "predefined-function-name-lifetime": r'''
        #include <string.h>
        static const char *name(void) {
            _Static_assert(sizeof __func__ == 5, "array length");
            _Static_assert(_Generic(__func__, const char *: 1, default: 0), "const elements");
            { return __func__; }
        }
        static const char *stored(void) {
            static const char *const value = __func__;
            return value;
        }
        int main(void) {
            const char *first = name();
            return strcmp(first, "name") || first != name() || strcmp(stored(), "stored");
        }
    ''',
    "old-register-qualified": r'''
        int f(a) register const unsigned char a; { return a; }
        int main(void) { return f(200) != 200; }
    ''',
}

# The diagnostic substring is required from mcc; the reference must also reject.
CONSTRAINTS = {
    "void-binary-add": ("int f(void) { return (void)0 + 1; }", "invalid binary operands"),
    "void-binary-equality": ("int f(void) { return (void)0 == (void)0; }", "invalid binary operands"),
    "void-binary-logical": ("int f(void) { return 1 && (void)0; }", "invalid binary operands"),
    "void-binary-shift": ("int f(void) { return 1 << (void)0; }", "invalid binary operands"),
    "void-unary-plus": ("int f(void) { return +(void)0; }", "invalid unary operand"),
    "void-unary-not": ("int f(void) { return !(void)0; }", "invalid unary operand"),
    "void-unary-indirection": ("int f(void) { return *(void)0; }", "operand of '*' is not a pointer"),
    "void-conditional-test": ("int f(void) { return (void)0 ? 1 : 2; }", "condition must have scalar type"),
    "void-conditional-value": ("int f(void) { return 1 ? (void)0 : 2; }", "incompatible conditional operands"),
    "void-array-index": ("int f(int *p) { return p[(void)0]; }", "invalid binary operands"),
    "complex-increment": ("_Complex double z = 1.0; void f(void) { z++; }",
                           "increment and decrement require a real or pointer operand"),
    "complex-decrement": ("double _Complex z = 1.0; void f(void) { --z; }",
                           "increment and decrement require a real or pointer operand"),
    "scalar-extra-braces": ("int x = {{1}};", "scalar initializer has too many braces"),
    "array-scalar-extra-braces": ("int a[2] = {{{1}}, {2}};",
                                   "scalar initializer has too many braces"),
    "void-sizeof-expression": ("int f(void) { return sizeof((void)0); }", "operand requires a complete object type"),
    "void-compound-assignment": ("void f(void) { int x = 0; x += (void)0; }", "invalid binary operands"),
    "void-initializer": ("int f(void) { int x = (void)0; return x; }", "invalid conversion"),
    "void-generic-in-arithmetic": ("int f(void) { return _Generic(0, int:(void)0, default:0) + 1; }", "invalid binary operands"),
    "void-static-assert": ('_Static_assert((void)0, "x");', "static assertion requires an integer constant expression"),
    "void-array-bound": ("void f(void) { int a[(void)0]; (void)a; }", "array bound must be an integer expression"),
    "array-bound-overflow": ("void f(void) { int a[2147483647 + 1]; }",
                             "array bound is not a valid integer constant expression"),
    "array-bound-overflow-file": ("int a[2147483647 + 1];",
                                  "array bound is not a valid integer constant expression"),
    "cast-function-to-object-pointer": ("void f(void); void *p = (void *)f;",
                                        "conversion between function and object pointers"),
    "cast-object-to-function-pointer": ("void f(void); void (*p)(void); "
                                        "void g(void) { int *q = 0; p = (void (*)(void))q; }",
                                        "conversion between function and object pointers"),
    "call-incomplete-prototype-argument": (
        "struct S; void f(struct S); void g(struct S *p) { f(*p); }",
        "function argument requires a complete object type"),
    "call-incomplete-unprototyped-argument": (
        "struct S; void f(); void g(struct S *p) { f(*p); }",
        "function argument requires a complete object type"),
    "call-incomplete-variadic-argument": (
        "union U; void f(int, ...); void g(union U *p) { f(1, *p); }",
        "function argument requires a complete object type"),
    "call-incomplete-pointer-argument": (
        "struct S; void g(void (*f)(struct S), struct S *p) { f(*p); }",
        "function argument requires a complete object type"),
    "call-incomplete-unevaluated-argument": (
        "struct S; int f(struct S); int g(struct S *p) { return sizeof f(*p); }",
        "function argument requires a complete object type"),
    "call-incomplete-struct-return": (
        "struct S; struct S f(void); void g(void) { (void)f(); }",
        "function call requires a complete object return type"),
    "call-incomplete-union-return": (
        "union U; union U f(void); void g(void) { (void)f(); }",
        "function call requires a complete object return type"),
    "call-pointer-incomplete-return": (
        "struct S; struct S (*p)(void); void g(void) { (void)p(); }",
        "function call requires a complete object return type"),
    "call-unevaluated-incomplete-return": (
        "struct S; struct S f(void); int g(void) { return sizeof ((void)f(), 0); }",
        "function call requires a complete object return type"),
    "call-unprototyped-void-argument": (
        "int f(); int g(void) { return f((void)0); }",
        "function argument cannot have void type"),
    "call-variadic-void-argument": (
        "int f(int, ...); int g(void) { return f(1, (void)0); }",
        "function argument cannot have void type"),
    "call-function-pointer-void-argument": (
        "void g(void); int f(int (*p)()) { return p(g()); }",
        "function argument cannot have void type"),
    "call-unevaluated-void-argument": (
        "int f(); int g(void) { return sizeof f((void)0); }",
        "function argument cannot have void type"),
    "switch-positive-enum-duplicate-converted": (
        "#include <limits.h>\nenum E { A=0, B=1 }; "
        "int f(enum E e) { switch(e) { case -1: return 1; case UINT_MAX: return 2; } return 0; }",
        "duplicate switch case"),
    "switch-signed-enum-duplicate-converted": (
        "enum E { A=-1, B=0 }; int f(enum E e) { "
        "switch(e) { case -1: return 1; case 4294967295ULL: return 2; } return 0; }",
        "duplicate switch case"),
    "for-static-assert-failure": (
        'void f(void) { for (_Static_assert(0, "failure"); ; ) break; }',
        "static assertion failed"),
    "for-static-assert-nonconstant": (
        'void f(int n) { for (_Static_assert(n, "not constant"); ; ) break; }',
        "static assertion requires an integer constant expression"),
    "for-static-assert-declares-enumerator": (
        'void f(void) { for (_Static_assert(sizeof(enum { A }) > 0, "ok"); ; ) break; }',
        "for declaration"),
    "for-static-assert-declares-tag": (
        'void f(void) { for (_Static_assert(sizeof(struct S { int x; }) > 0, "ok"); ; ) break; }',
        "for declaration"),
    "for-static-assert-declares-incomplete-tag": (
        'void f(void) { for (_Static_assert(sizeof(struct S *) > 0, "ok"); ; ) break; }',
        "for declaration"),
    "for-static-assert-declares-nested-tag": (
        'void f(void) { for (_Static_assert(sizeof(struct { struct T { int x; } a; }) > 0, "ok"); ; ) break; }',
        "for declaration"),
    "for-static-assert-declares-skipped-enumerator": (
        'void f(void) { for (_Static_assert(1 || sizeof(enum { X }), "ok"); ; ) break; }',
        "for declaration"),
    "offsetof-noninteger-index": (
        "#include <stddef.h>\nstruct S { int a[4]; }; int x = offsetof(struct S, a[1.0]);",
        "offsetof requires an integer array subscript"),
    "offsetof-missing-member": (
        "#include <stddef.h>\nstruct S { int a; }; int x = offsetof(struct S, missing);",
        "invalid offsetof member"),
    "c11-void-qualifier-to-array": (
        "void f(const void *p) { const int (*q)[3] = p; (void)q; }",
        "pointer conversion discards qualifiers"),
    "incompatible-nested-array-pointer": (
        "extern int (*matrix)[2][3]; extern int (*matrix)[4][3];",
        "conflicting declaration"),
    "incompatible-nested-array-function": (
        "int read_matrix(int (*)[2][3]); int read_matrix(int (*)[4][3]);",
        "conflicting declaration"),
    "atomic-kill-dependency-address": ("#include <stdatomic.h>\nint f(void) { int x = 1; return *(&kill_dependency(x)); }", "not an lvalue"),
    "atomic-kill-dependency-assignment": ("#include <stdatomic.h>\nvoid f(void) { int x = 1; kill_dependency(x) = 2; }", "modifiable lvalue"),
    "restrict-array-nonpointer-element": ("typedef int A[2]; restrict A a;", "restrict requires"),
    "restrict-array-function-pointer-element": ("typedef int (*F)(void); typedef F A[2]; restrict A a;", "restrict requires"),
    "generic-duplicate-atomic-typedef": ("typedef _Atomic int A; int f(void) { return _Generic(0, A: 1, _Atomic(int): 2, default: 0); }", "duplicate compatible generic"),
    "typedef-incomplete-to-complete-array": ("typedef int T[]; typedef int T[3];", "redeclaration"),
    "typedef-complete-to-incomplete-array": ("typedef int T[3]; typedef int T[];", "redeclaration"),
    "typedef-pointer-to-array-completion": ("typedef int (*T)[]; typedef int (*T)[3];", "redeclaration"),
    "typedef-function-prototype-added": ("typedef int T(); typedef int T(int);", "redeclaration"),
    "typedef-function-prototype-removed": ("typedef int T(void); typedef int T();", "redeclaration"),
    "typedef-nested-function-prototype": ("typedef int (*T())[3]; typedef int (*T(void))[3];", "redeclaration"),
    "typedef-enum-to-underlying": ("enum E { A }; typedef enum E T; typedef unsigned T;", "redeclaration"),
    "typedef-vla-to-constant-array": ("void f(int n) {typedef int T[n]; typedef int T[3];}", "redeclaration"),
    "typedef-constant-to-vla": ("void f(int n) {typedef int T[3]; typedef int T[n];}", "redeclaration"),
    "generic-duplicate-atomic-pointer": ("typedef volatile _Atomic int A; int f(void) { return _Generic(0, A *: 1, _Atomic volatile int *: 2, default: 0); }", "duplicate compatible generic"),
    "atomic-void-discard-return": ("void *f(_Atomic(int) *p) { return p; }", "discards qualifiers"),
    "atomic-void-discard-assignment": ("void f(_Atomic(int) *p) { const void *q = p; }", "discards qualifiers"),
    "atomic-void-discard-argument": ("void g(volatile void *); void f(_Atomic(int) *p) { g(p); }", "discards qualifiers"),
    "atomic-fetch-add-bool": ("#include <stdatomic.h>\nint f(void) { atomic_bool b = 0; return atomic_fetch_add(&b, 1); }",
                              "not applicable to atomic_bool"),
    "atomic-fetch-add-bool-explicit": (
        "#include <stdatomic.h>\nint f(void) { atomic_bool b = 0; "
        "return atomic_fetch_add_explicit(&b, 1, memory_order_relaxed); }",
        "not applicable to atomic_bool"),
    "atomic-compare-exchange-expected-atomic": (
        "#include <stdatomic.h>\nint f(void) { atomic_int x = 1; _Atomic int e = 1; "
        "return atomic_compare_exchange_strong(&x, &e, 2); }",
        "incompatible pointer argument in atomic operation"),
    "atomic-compare-exchange-expected-volatile": (
        "#include <stdatomic.h>\nint f(void) { atomic_int x = 1; volatile int e = 1; "
        "return atomic_compare_exchange_strong(&x, &e, 2); }",
        "incompatible pointer argument in atomic operation"),
    "offsetof-nonconstant-subscript": (
        "#include <stddef.h>\nstruct S { int a[3]; }; "
        "int f(int i) { return (int)offsetof(struct S, a[i]); }",
        "offsetof array subscript must be an integer constant expression"),
    "offsetof-overflow-subscript": (
        "#include <stddef.h>\nstruct S { int a[3]; }; "
        "int f(void) { return (int)offsetof(struct S, a[2147483647 + 1]); }",
        "offsetof array subscript must be an integer constant expression"),
    "atomic-specifier-qualified": ("_Atomic(const int) x;", "_Atomic requires"),
    "atomic-specifier-atomic": ("typedef _Atomic int A; _Atomic(A) x;", "_Atomic requires"),
    "atomic-specifier-array": ("typedef int A[2]; _Atomic(A) x;", "_Atomic requires"),
    "atomic-specifier-function": ("typedef int F(void); _Atomic(F) *p;", "_Atomic requires"),
    "atomic-qualifier-array": ("typedef int A[2]; _Atomic A a;", "_Atomic cannot qualify"),
    "atomic-qualifier-function": ("typedef int F(void); _Atomic F *p;", "_Atomic cannot qualify"),
    "return-void-value": ("void f(void) { return 1; }", "return value does not match"),
    "return-void-expression": ("void g(void); void f(void) { return g(); }", "return value does not match"),
    "return-int-empty": ("int f(void) { return; }", "return value does not match"),
    "return-pointer-empty": ("int *f(void) { return; }", "return value does not match"),
    "return-struct-empty": ("struct S {int x;}; struct S f(void) { return; }", "return value does not match"),
    "return-discard-const": ("int *f(const int *p) { return p; }", "discards qualifiers"),
    "return-incompatible-struct": ("struct A {int a;}; struct B {int b;}; struct A f(void) { return (struct B){1}; }", "invalid conversion"),
    "return-void-as-int": ("int f(void) { return (void)0; }", "invalid conversion"),
    "void-object-address": ("extern void x; void *p = &x;", "not an lvalue"),
    "const-void-object-address": ("extern const void x; const void *p = &x;", "not an lvalue"),
    "atomic-void-object-address": ("extern _Atomic(void) x; _Atomic(void) *p = &x;", "not an lvalue"),
    "void-object-conflicting-int": ("extern void x; extern int x;", "conflicting declaration"),
    "void-object-conflicting-qualifier": ("extern void x; extern const void x;", "conflicting declaration"),
    "void-object-conflicting-pointer": ("extern void x; extern void *x;", "conflicting declaration"),
    "void-object-definition": ("void x;", "cannot have void type"),
    "void-object-internal": ("static void x;", "cannot have void type"),
    "void-object-local": ("void f(void) { void x; }", "cannot have void type"),
    "void-object-extern-initialized": ("extern void x = (void)0;", "cannot have void type"),
    "void-object-extern-block-initialized": ("void f(void) { extern void x = (void)0; }", "block-scope declaration with linkage"),
    "atomic-void-object": ("void f(void) { _Atomic void value; }", "cannot have void type"),
    "thread-local-followed-by-ordinary": ("_Thread_local int x; extern int x;", "conflicting declaration"),
    "ordinary-followed-by-thread-local": ("extern int x; _Thread_local int x;", "conflicting declaration"),
    "thread-local-block-redeclaration": ("_Thread_local int x; void f(void) { extern int x; }", "conflicting declaration"),
    "thread-local-after-block-redeclaration": ("int x; void f(void) { extern _Thread_local int x; }", "conflicting declaration"),
    "thread-local-block-no-storage": ("void f(void) { _Thread_local int x; }", "invalid thread-local declaration"),
    "digraph-macro-redefinition-spelling": ("#define X <:\n#define X [\nint a X 1 ];", "incompatible redefinition"),
    "ucn-macro-redefinition-spelling": ("#define X \\u03b1\n#define X α\nint value;", "incompatible redefinition"),
    "ucn-macro-parameter-spelling": ("#define F(\\u03b1) 1\n#define F(α) 1\nint value;", "incompatible redefinition"),
    "ucn-macro-parameter-hex-case": ("#define F(\\u03b1) 1\n#define F(\\u03B1) 1\nint value;", "incompatible redefinition"),
    "ucn-macro-parameter-duplicate": ("#define F(α, \\u03b1) 1\nint value;", "duplicate macro parameter"),
    "macro-object-no-space-plus": ("#define X+1\nint y = X;", "requires whitespace after its name"),
    "macro-object-no-space-string": ('#define X"text"\nchar *y = X;', "requires whitespace after its name"),
    "macro-object-no-space-bracket": ("#define X[2]\nint x;", "requires whitespace after its name"),
    "macro-object-no-space-splice": ("#define X\\\n+1\nint y = X;", "requires whitespace after its name"),
    "va-args-object-macro": ("#define BAD __VA_ARGS__\nint x;", "only permitted in a variadic macro replacement list"),
    "va-args-fixed-macro": ("#define BAD(x) __VA_ARGS__\nint x;", "only permitted in a variadic macro replacement list"),
    "va-args-parameter": ("#define BAD(__VA_ARGS__) 0\nint x;", "only permitted in a variadic macro replacement list"),
    "va-args-parameter-variadic": ("#define BAD(__VA_ARGS__, ...) 0\nint x;", "only permitted in a variadic macro replacement list"),
    "va-args-macro-name": ("#define __VA_ARGS__ 1\nint x;", "only permitted in a variadic macro replacement list"),
    "va-args-ordinary-identifier": ("int __VA_ARGS__;", "only permitted in a variadic macro replacement list"),
    "variadic-macro-missing-argument": ("#define F(a, ...) a\nint x = F(1);", "expects 2 argument"),
    "variadic-macro-missing-after-two": ("#define F(a, b, ...) a+b\nint x = F(1, 2);", "expects 3 argument"),
    "variadic-macro-missing-after-empty": ("#define F(a, b, ...) 1\nint x = F(,);", "expects 3 argument"),
    "variadic-macro-duplicate-parameter": ("#define F(x, x, ...) 1\nint x;", "duplicate macro parameter"),
    "variadic-macro-ellipsis-not-last": ("#define F(..., x) 1\nint x;", "expected ')'"),
    "pp-else-extra-tokens": ("#if 1\n#else extra\n#endif\nint x;", "unexpected tokens after #else"),
    "pp-else-extra-tokens-false": ("#if 0\n#else extra\n#endif\nint x;", "unexpected tokens after #else"),
    "pp-endif-extra-tokens": ("#if 1\n#endif extra\nint x;", "unexpected tokens after #endif"),
    "pp-evaluated-comma": ("#if (1, 2)\n#endif\nint x;", "evaluated comma"),
    "pp-evaluated-conditional-comma": ("#if 1 ? 1, 2 : 3\n#endif\nint x;", "evaluated comma"),
    "pp-evaluated-nested-comma": ("#if 0 || (1, 2)\n#endif\nint x;", "evaluated comma"),
    "integer-constant-evaluated-comma": ('_Static_assert(1 && (1, 2), "x");', "integer constant expression"),
    "integer-constant-unevaluated-variable": ('int x; _Static_assert(1 || (x, 2), "x");', "integer constant expression"),
    "integer-constant-unevaluated-float": ('_Static_assert(1 || (1.0, 2), "x");', "integer constant expression"),
    "pp-line-extra-tokens": ("#line 10 \"x.c\" extra\nint x;", "invalid #line directive"),
    "pp-error-message": ('#error unique_error_token + 42 "quoted-token"\n', '"quoted-token"'),
    "pp-error-unexpanded-macro": ('#define ERROR_TOKEN expanded_token\n#error ERROR_TOKEN\n', "#error ERROR_TOKEN"),
    "pp-error-percent-token": ('#error 100% FAILURE_MARKER\n', "FAILURE_MARKER"),
    "pp-line-nonstring-filename": ("#line 10 42\nint x;", "invalid #line directive"),
    "pp-line-prefixed-filename": ("#line 10 L\"x.c\"\nint x;", "invalid #line directive"),
    "va-arg-void-type": ("#include <stdarg.h>\nvoid f(int n, ...) { va_list a; va_start(a,n); (void)va_arg(a,void); va_end(a); }", "va_arg requires a supported object type"),
    "alignas-weaker-object": ("_Alignas(2) int x;", "cannot reduce the natural alignment"),
    "alignas-weaker-compound": ("void f(void) { (void)&(_Alignas(2) int){1}; }", "cannot reduce the natural alignment"),
    "alignas-cast-type": ("void f(void) { (void)(_Alignas(16) int)1; }", "_Alignas is not permitted in a type name"),
    "alignas-sizeof-type": ("void f(void) { (void)sizeof(_Alignas(16) int); }", "_Alignas is not permitted in a type name"),
    "alignas-generic-type": ("int f(void) { return _Generic(1, _Alignas(16) int: 1); }", "_Alignas is not permitted in a type name"),
    "alignas-zero-type": ("void f(void) { (void)sizeof(_Alignas(0) int); }", "_Alignas is not permitted in a type name"),
    "alignas-weaker-member": ("struct S { _Alignas(2) int x; };", "cannot reduce the natural alignment"),
    "alignas-invalid-power": ("_Alignas(3) int x;", "alignment must"),
    "alignas-typedef": ("_Alignas(16) typedef int T;", "_Alignas cannot be used"),
    "alignas-function": ("_Alignas(16) int f(void);", "_Alignas cannot be used"),
    "alignas-parameter": ("void f(_Alignas(16) int x);", "alignment cannot be specified"),
    "alignas-register": ("void f(void) { _Alignas(16) register int x; }", "_Alignas cannot be used"),
    "noreturn-object": ("_Noreturn int x;", "_Noreturn is only permitted"),
    "inline-object": ("inline int x;", "inline applies to a function declaration"),
    "inline-typedef-function": ("inline typedef int F(void);", "inline applies to a function declaration"),
    "inline-function-pointer-object": ("inline int (*p)(void);", "inline applies to a function declaration"),
    "thread-local-function": ("_Thread_local int f(void);", "invalid thread-local declaration"),
    "aggregate-function-member": ("struct S { int f(void); };", "incomplete or invalid type"),
    "union-function-member": ("union U { int f(void); };", "incomplete or invalid type"),
    "hosted-main-void-return": ("void main(void) {}", "main in a hosted environment"),
    "hosted-main-unsigned-return": ("unsigned int main(void) {return 0;}", "main in a hosted environment"),
    "hosted-main-long-return": ("long main(void) {return 0;}", "main in a hosted environment"),
    "hosted-main-one-parameter": ("int main(int argc) {return 0;}", "main in a hosted environment"),
    "hosted-main-bad-second-parameter": ("int main(int argc, char argv) {return 0;}", "main in a hosted environment"),
    "hosted-main-variadic": ("int main(int argc, ...) {return 0;}", "main in a hosted environment"),
    "hosted-inline-main-definition": ("inline int main(void) {return 0;}", "function specifier is not permitted on main"),
    "hosted-inline-main-declaration": ("inline int main(void); int main(void) {return 0;}", "function specifier is not permitted on main"),
    "hosted-noreturn-main-definition": ("_Noreturn int main(void) {for (;;) {}}", "function specifier is not permitted on main"),
    "hosted-noreturn-main-declaration": ("_Noreturn int main(void);", "function specifier is not permitted on main"),
    "hosted-inline-main-block": ("void f(void) {inline int main(void);}", "function specifier is not permitted on main"),
    "hosted-noreturn-main-block": ("void f(void) {_Noreturn int main(void);}", "function specifier is not permitted on main"),
    "noreturn-typedef": ("typedef _Noreturn void F(void);", "_Noreturn is only permitted"),
    "noreturn-function-pointer": ("_Noreturn int (*p)(void);", "_Noreturn is only permitted"),
    "noreturn-parameter": ("void f(_Noreturn void (*p)(void));", "_Noreturn is only permitted"),
    "definition-star-array-parameter": ("int f(int n, int a[*]) { return n + a[0]; }", "not permitted in a function definition"),
    "definition-star-pointer-parameter": ("int f(int (*p)[*]) { return p != 0; }", "not permitted in a function definition"),
    "definition-star-function-return-parameter": ("int f(int (*(*p)(void))[*]) { return p != 0; }", "not permitted in a function definition"),
    "definition-star-inner-array": ("int f(int n, int a[][ * ]) { return n + a[0][0]; }", "not permitted in a function definition"),
    "star-array-file-scope": ("int a[*];", "requires function prototype scope"),
    "star-array-block-scope": ("void f(void) { int a[*]; }", "requires function prototype scope"),
    "star-pointer-typedef-file-scope": ("typedef int (*P)[*];", "requires function prototype scope"),
    "vla-extern-linkage": ("void f(int n) { extern int a[n]; }", "variably modified declaration"),
    "vla-function-return-linkage": ("void f(int n) { int (*g(void))[n]; }", "variably modified declaration"),
    "vla-function-pointer-extern": ("void f(int n) { extern int (*(*p)(void))[n]; }", "variably modified declaration"),
    "vla-function-pointer-member": ("void f(int n) { struct S { int (*(*p)(void))[n]; }; }", "variably modified type"),
    "vla-function-pointer-goto": ("void f(int n) { goto label; int (*(*p)(void))[n]; label: ; }", "jump enters"),
    "vla-function-pointer-generic": ("int f(int n) { return _Generic(0, int (*(*)(void))[n]: 1, default: 0); }", "generic association requires"),
    "vla-static-storage": ("void f(int n) { static int a[n]; }", "variable-sized object requires automatic storage"),
    "duplicate-static-storage": ("static static int x;", "duplicate storage-class specifier"),
    "duplicate-extern-storage": ("extern extern int x;", "duplicate storage-class specifier"),
    "duplicate-typedef-storage": ("typedef typedef int T;", "duplicate storage-class specifier"),
    "duplicate-thread-storage": ("_Thread_local _Thread_local int x;", "duplicate storage-class specifier"),
    "thread-local-auto-storage": ("void f(void) { _Thread_local auto int x; }", "conflicting storage classes"),
    "thread-local-register-storage": ("void f(void) { _Thread_local register int x; }", "conflicting storage classes"),
    "duplicate-auto-storage": ("void f(void) { auto auto int x; }", "duplicate storage-class specifier"),
    "duplicate-register-storage": ("void f(void) { register register int x; }", "duplicate storage-class specifier"),
    "duplicate-storage-between-type": ("static int static x;", "duplicate storage-class specifier"),
    "duplicate-storage-after-record": ("static struct S { int n; } static x;", "duplicate storage-class specifier"),
    "duplicate-parameter-storage": ("void f(register register int x);", "duplicate storage-class specifier"),
    "thread-typedef-tag": ("typedef _Thread_local struct S;", "conflicting storage classes"),
    "thread-typedef-enum": ("_Thread_local typedef enum E { A };", "conflicting storage classes"),
    "thread-auto-tag": ("void f(void) { _Thread_local auto struct S; }", "conflicting storage classes"),
    "thread-register-tag": ("void f(void) { register _Thread_local struct S; }", "conflicting storage classes"),
    "thread-typedef-object": ("typedef _Thread_local int T;", "conflicting storage classes"),
    "generic-selected-bitfield-sizeof": ("struct S { unsigned x:3; }; int f(struct S s) { return sizeof _Generic(0, int: s.x); }", "bit-field"),
    "generic-selected-bitfield-address": ("struct S { unsigned x:3; }; void f(struct S s) { (void)&_Generic(0, int: s.x); }", "bit-field"),
    "generic-duplicate-default": ("int f(void) { return _Generic(1, default: 1, default: 2); }", "duplicate generic default"),
    "generic-typedef-compatible": ("typedef unsigned int U; int f(void) { return _Generic(1, U: 1, unsigned: 2, default: 3); }", "duplicate compatible generic"),
    "generic-invalid-unchosen-expression": ("int f(int *p) { return _Generic(1, int: 0, default: (p + 1.0) != 0); }", "invalid pointer operands"),
    "generic-selected-const-lvalue": ("void f(void) { const int x = 1; _Generic(0, int: x) = 2; }", "modifiable lvalue"),
    "sizeof-bit-field": ("struct S { unsigned x:3; }; int f(struct S s) { return sizeof s.x; }", "bit-field"),
    "sizeof-incomplete-object": ("struct S; int f(struct S *p) { return sizeof *p; }", "complete object type"),
    "assignment-incomplete-struct": ("struct S; void f(struct S *a, struct S *b) { *a = *b; }", "modifiable lvalue"),
    "assignment-incomplete-union": ("union U; void f(union U *a, union U *b) { *a = *b; }", "modifiable lvalue"),
    "assignment-incomplete-unevaluated": ("struct S; void f(struct S *a, struct S *b) { (void)sizeof(*a = *b); }", "modifiable lvalue"),
    "conditional-incompatible-structs": ("struct S {int x;}; struct T {int x;}; void f(int c, struct S a, struct T b) { (void)(c ? a : b); }", "incompatible conditional operands"),
    "conditional-composite-function-array-argument": ("int f(int (*)[]); int g(int (*)[3]); void h(int (*p)[4]) { (1 ? f : g)(p); }", "incompatible pointer"),
    "conditional-composite-function-array-argument-reverse": ("int f(int (*)[]); int g(int (*)[3]); void h(int (*p)[4]) { (1 ? g : f)(p); }", "incompatible pointer"),
    "conditional-struct-union": ("struct S {int x;}; union U {int x;}; void f(int c, struct S a, union U b) { (void)(c ? a : b); }", "incompatible conditional operands"),
    "conditional-struct-and-int": ("struct S {int x;}; void f(int c, struct S a) { (void)(c ? a : 0); }", "incompatible conditional operands"),
    "conditional-struct-lvalue-assignment": ("struct S {int x;}; void f(int c, struct S a, struct S b) { (c ? a : b) = a; }", "modifiable lvalue"),
    "conditional-nonscalar-condition": ("struct S {int x;}; void f(struct S s) { (void)(s ? 1 : 0); }", "condition must have scalar type"),
    "conditional-void-and-int": ("void f(int c) { (void)(c ? (void)0 : 1); }", "incompatible conditional operands"),
    "address-register-scalar": ("void f(void) { register int x; (void)&x; }", "address of register variable"),
    "address-register-parameter": ("void f(register int x) { (void)&x; }", "address of register variable"),
    "address-register-array": ("void f(void) { register int x[2]; (void)&x; }", "address of register variable"),
    "address-register-array-parameter": ("void f(register int a[3]) { (void)&a; }", "address of register variable"),
    "address-register-member": ("struct S {int x;}; void f(void) { register struct S s; (void)&s.x; }", "address of register variable"),
    "address-register-nested-member": ("struct S {struct {int x;} s;}; void f(void) { register struct S x; (void)&x.s.x; }", "address of register variable"),
    "sizeof-function-type": ("int f(void); int g(void) { return sizeof f; }", "complete object type"),
    "alignof-incomplete-object": ("struct S; int x = _Alignof(struct S);", "complete object type"),
    "alignof-function-type": ("int x = _Alignof(int(void));", "complete object type"),
    "alignof-void-type": ("int x = _Alignof(void);", "complete object type"),
    "alignof-incomplete-array": ("int x = _Alignof(int[]);", "complete object type"),
    "alignof-incomplete-record-array": ("struct S; int x = _Alignof(struct S[2]);", "invalid array element type"),
    "unary-plus-assignment": ("void f(void) { int x = 1; +x = 2; }", "assignment requires a modifiable lvalue"),
    "unary-plus-address": ("void f(void) { int x = 1; int *p = &+x; (void)p; }", "not an lvalue"),
    "unary-plus-increment": ("void f(void) { int x = 1; ++(+x); }", "assignment requires a modifiable lvalue"),
    "unary-plus-complex-assignment": ("void f(void) { double _Complex z = 0; +z = 1; }", "assignment requires a modifiable lvalue"),
    "if-struct-condition": ("struct S {int x;}; int f(struct S s) { if (s) return 1; return 0; }", "condition must have scalar type"),
    "while-struct-condition": ("struct S {int x;}; void f(struct S s) { while (s) break; }", "condition must have scalar type"),
    "do-struct-condition": ("struct S {int x;}; void f(struct S s) { do ; while (s); }", "condition must have scalar type"),
    "for-struct-condition": ("struct S {int x;}; void f(struct S s) { for (; s; ) break; }", "condition must have scalar type"),
    "if-void-condition": ("void g(void); int f(void) { if (g()) return 1; return 0; }", "condition must have scalar type"),
    "while-void-condition": ("void g(void); void f(void) { while (g()) break; }", "condition must have scalar type"),
    "switch-vla-case-scope": ("int f(int n) { switch(n) { case 0: ; int a[n]; case 1: return 1; } return 0; }", "jump enters the scope"),
    "switch-vla-default-scope": ("int f(int n) { switch(n) { int (*p)[n]; default: return 1; } return 0; }", "jump enters the scope"),
    "unused-static-inline-switch-vla": ("static inline int f(int n) { switch(n) { int a[n]; case 1: return 1; } return 0; }", "jump enters the scope"),
    "inline-definition-switch-vla": ("inline int f(int n) { switch(n) { int a[n]; case 1: return 1; } return 0; }", "jump enters the scope"),
    "if-condition-enum-scope": ("int f(void) { if (sizeof(enum { x = 1 })) ; return x; }", "undeclared"),
    "while-condition-enum-scope": ("int f(void) { while (sizeof(enum { x = 1 })) break; return x; }", "undeclared"),
    "do-condition-enum-scope": ("int f(void) { do ; while (sizeof(enum { x = 1 }) && 0); return x; }", "undeclared"),
    "switch-condition-enum-scope": ("int f(void) { switch (sizeof(enum { x = 1 })) { default: break; } return x; }", "undeclared"),
    "if-else-substatement-scope": ("int f(void) { if (0) (void)sizeof(enum { x = 1 }); else return x; return 0; }", "undeclared"),
    "block-array-type-not-visible": ("void f(void) { extern int x[3]; } void g(void) { extern int x[]; (void)sizeof x; }", "complete object type"),
    "file-array-type-not-visible": ("void f(void) { extern int x[3]; } extern int x[]; int n = sizeof x;", "complete object type"),
    "file-array-type-not-completed-by-block": ("extern int x[]; void f(void) { extern int x[3]; } int n = sizeof x;", "complete object type"),
    "block-extern-not-visible": ("void f(void) { extern int x; } int g(void) { return x; }", "undeclared"),
    "block-function-not-visible": ("void f(void) { int g(void); } int h(void) { return g(); }", "undeclared"),
    "block-extern-initializer": ("void f(void) { extern int x = 3; }", "block-scope declaration with linkage"),
    "scalar-excess-initializers": ("int x = { 1, 2 };", "scalar initializer requires one element"),
    "negative-array-designator": ("int x[2] = { [-1] = 1 };", "invalid array designator"),
    "floating-array-designator": ("int x[2] = { [1.0] = 1 };", "invalid array designator"),
    "unknown-member-designator": ("struct S { int x; }; struct S s = { .y = 1 };", "unknown member designator"),
    "nested-scalar-designator": ("struct S { int a; }; struct S s = { .a.b = 1 };", "unknown member designator"),
    "vla-initializer": ("int f(int n) { int a[n] = { 0 }; return a[0]; }", "variable-sized object may not be initialized"),
    "static-overridden-nonconstant-aggregate": ("struct P {int a,b;}; struct S {struct P p;}; static struct P source; static struct S x = {.p=source, .p.a=7};", "nonconstant static initializer"),
    "static-overridden-nonconstant-int": ("int v; static int a[1] = {[0]=v, [0]=1};", "nonconstant static initializer"),
    "static-overridden-call": ("int f(void); static int a[1] = {[0]=f(), [0]=1};", "nonconstant static initializer"),
    "static-overridden-nonconstant-float": ("double v; static double a[1] = {[0]=v, [0]=1.0};", "nonconstant floating-point initializer"),
    "static-float-comparison-nonconstant": ("double v; static int x = v < 2.0;", "nonconstant static initializer"),
    "static-complex-comparison-nonconstant": ("double _Complex v; static int x = v == 2.0;", "nonconstant static initializer"),
    "static-overridden-nonconstant-pointer": ("int *v; static int *a[1] = {[0]=v, [0]=0};", "nonconstant static initializer"),
    "static-bool-nonconstant-pointer": ("int *p; static _Bool value = p;", "nonconstant static initializer"),
    "static-address-nonconstant-condition": ("int a,b,c; static int *p = c ? &a : &b;", "nonconstant static initializer"),
    "static-address-pointer-condition-variable": ("int a; int *q; static int *p = q ? &a : 0;", "nonconstant static initializer"),
    "static-address-selected-call": ("int a; int *f(void); static int *p = 0 ? &a : f();", "nonconstant static initializer"),
    "static-overridden-whole-aggregate": ("struct P {int x;}; static struct P p; static struct P a[1] = {[0]=p, [0]={1}};", "nonconstant static initializer"),
    "static-overridden-union-member": ("int v; union U {int a; long b;}; static union U u = {.a=v, .b=1};", "nonconstant static initializer"),
    "thread-overridden-nonconstant": ("int v; static _Thread_local int a[1] = {[0]=v, [0]=1};", "nonconstant static initializer"),
    "local-static-overridden-nonconstant": ("int v; void f(void) { static int a[1] = {[0]=v, [0]=1}; }", "nonconstant static initializer"),
    "compound-overridden-nonconstant": ("int v; static int *p = (int[]){[0]=v, [0]=1};", "nonconstant static initializer"),
    "block-extern-internal-initializer": ("static int x; void f(void) { extern int x = 3; }", "block-scope declaration with linkage"),
    "block-thread-extern-initializer": ("void f(void) { extern _Thread_local int x = 3; }", "block-scope declaration with linkage"),
    "internal-incomplete-array": ("static int x[];", "internal tentative definition has incomplete type"),
    "internal-incomplete-then-complete": ("static int x[]; static int x[2];", "internal tentative definition has incomplete type"),
    "function-definition-incomplete-return": ("struct S; struct S f(void) { for (;;) {} }", "complete return type"),
    "function-return-incomplete-expression": ("struct S; struct S f(void) { return *(struct S *)0; }", "complete return type"),
    "old-identifier-list-declaration": ("int f(x);", "identifier list is only permitted"),
    "old-identifier-list-pointer": ("int (*p)(x);", "identifier list is only permitted"),
    "old-identifier-list-typedef": ("typedef int F(x);", "identifier list is only permitted"),
    "old-identifier-list-return-type": ("int (*f(x))(y) int x; { return 0; }", "identifier list is only permitted"),
    "old-identifier-list-parameter": ("int f(int g(x));", "identifier list is only permitted"),
    "block-extern-after-auto": ("void f(void) { int x; extern int x; }", "conflicting declaration"),
    "block-function-after-object": ("void f(void) { int g; int g(void); }", "conflicting declaration"),
    "block-extern-after-typedef": ("void f(void) { typedef int T; extern int T; }", "conflicting declaration"),
    "block-extern-after-static": ("void f(void) { static int x; extern int x; }", "conflicting declaration"),
    "block-incompatible-extern": ("void f(void) { extern int x; extern double x; }", "conflicting declaration"),
    "file-auto-object": ("auto int value;", "not permitted at file scope"),
    "file-auto-function": ("auto int f(void);", "not permitted at file scope"),
    "file-auto-definition": ("auto int f(void) { return 0; }", "invalid function definition"),
    "file-register-definition": ("register int f(void) { return 0; }", "invalid function definition"),
    "block-static-function": ("void g(void) { static int f(int); }", "invalid storage class for function"),
    "block-register-function": ("void g(void) { register int f(int); }", "invalid storage class for function"),
    "block-auto-function": ("void g(void) { auto int f(int); }", "invalid storage class for function"),
    "parameter-const-void": ("void f(const void);", "void parameter cannot"),
    "parameter-volatile-void": ("void f(volatile void);", "void parameter cannot"),
    "parameter-register-void": ("void f(register void);", "void parameter cannot"),
    "parameter-named-void-definition": ("void f(void x) {}", "incomplete type"),
    "parameter-mixed-void": ("void f(void, int);", "parameter cannot have void type"),
    "register-array-decay": ("int f(void) { register int a[3]; int *p = a; return *p; }",
                             "cannot compute address of register variable"),
    "register-array-subscript": ("int f(void) { register int a[3]; return a[0]; }",
                                 "cannot compute address of register variable"),
    "inline-external-declaration-undefined": ("inline int f(void);", "declared but never defined"),
    "inline-extern-declaration-undefined": ("extern inline int f(void);",
                                            "declared but never defined"),
    "parameter-variadic-void": ("void f(void, ...);", "parameter cannot have void type"),
    "parameter-static-storage": ("void f(static int x);", "parameter declaration"),
    "parameter-extern-storage": ("void f(extern int x);", "parameter declaration"),
    "parameter-auto-storage": ("void f(auto int x);", "parameter declaration"),
    "parameter-typedef-storage": ("void f(typedef int x);", "parameter declaration"),
    "definition-incomplete-parameter": ("struct S; int f(struct S x) { return 1; }", "incomplete type"),
    "old-definition-incomplete-parameter": ("struct S; int f(x) struct S x; { return 1; }", "incomplete type"),
    "local-incomplete-completed-later": ("struct S; void f(void) { struct S x; } struct S {int value;};", "incomplete type"),
    "local-static-incomplete-completed-later": ("struct S; void f(void) { static struct S x; } struct S {int value;};", "incomplete type"),
    "unused-inline-incomplete-completed-later": ("struct S; static inline void f(void) { struct S x; } struct S {int value;};", "incomplete type"),
    "definition-incomplete-parameter-completed-later": ("struct S; int f(struct S x) { return 1; } struct S {int value;};", "incomplete type"),
    "parameter-scope-tag-redefinition": ("void f(struct A { int x; } *a, struct A { int y; } *b);", "redefinition of aggregate"),
    "parameter-thread-storage": ("void f(_Thread_local int x);", "parameter declaration"),
    "parameter-inline-function": ("void f(inline int x);", "parameter declaration"),
    "inline-modifiable-static": ("inline int f(void) { static int x; return x; }", "inline definition contains modifiable static"),
    "inline-modifiable-thread": ("inline int f(void) { static _Thread_local int x; return x; }", "inline definition contains modifiable static"),
    "inline-modifiable-pointer-to-const": ("inline int f(void) { static const int *p; return p != 0; }", "inline definition contains modifiable static"),
    "inline-modifiable-thread-pointer-to-const": ("inline int f(void) { static _Thread_local const int *p; return p != 0; }", "inline definition contains modifiable static"),
    "inline-modifiable-aggregate": ("inline int f(void) { static struct S {const int a; int b;} s = {1,2}; return s.b; }", "inline definition contains modifiable static"),
    "inline-static-object-reference": ("static int x; inline int f(void) { return x; }", "inline definition references internal linkage"),
    "inline-static-function-reference": ("static int g(void) { return 1; } inline int f(void) { return g(); }", "inline definition references internal linkage"),
    "inline-static-unevaluated-reference": ("static int x; inline int f(void) { return sizeof x; }", "inline definition references internal linkage"),
    "inline-static-block-extern-reference": ("static int x; inline int f(void) { extern int x; return x; }", "inline definition references internal linkage"),
    "func-name-redeclared-local": ("int f(void) { int __func__ = 1; return __func__; }", "redeclaration"),
    "func-name-redeclared-typedef": ("void f(void) { typedef int __func__; }", "redeclaration"),
    "func-name-redeclared-extern": ("int f(void) { extern int __func__; return __func__; }", "conflicting declaration"),
    "func-name-redeclared-parameter": ("int f(int __func__) { return 0; }", "redeclaration"),
    "empty-int-declaration": ("int;", "declaration must declare"),
    "empty-const-declaration": ("const int;", "declaration must declare"),
    "empty-unsigned-declaration": ("void f(void) { unsigned; }", "declaration must declare"),
    "empty-enum-reference": ("enum E { A }; enum E;", "declaration must declare"),
    "enum-incomplete-self-reference": ("enum E { A = sizeof(enum E *) };", "reference to incomplete enum"),
    "enum-incomplete-nested-reference": ("enum E { A = sizeof(enum F { B = sizeof(enum E *) }) };", "reference to incomplete enum"),
    "empty-enum-reference-inner-scope": ("enum E { A }; void f(void) { enum E; }", "declaration must declare"),
    "empty-qualified-enum-reference": ("enum E { A }; const enum E;", "declaration must declare"),
    "empty-anonymous-struct": ("struct { int x; };", "declaration must declare"),
    "empty-anonymous-union": ("union { int x; };", "declaration must declare"),
    "empty-anonymous-record-inner": ("void f(void) { const struct { int x; }; }", "declaration must declare"),
    "empty-anonymous-record-existing-tag": ("struct S {int x;}; struct {struct S member;};", "declaration must declare"),
    "empty-anonymous-record-existing-enum": ("enum E {A}; struct {enum E member;};", "declaration must declare"),
    "empty-anonymous-record-nested-members": ("struct { struct { int x; } y; };", "declaration must declare"),
    "empty-inline-tag-declaration": ("inline struct S;", "inline is not permitted"),
    "empty-inline-enum-declaration": ("inline enum E { A };", "inline is not permitted"),
    "empty-typedef-int-declaration": ("typedef int T; T;", "declaration must declare"),
    "empty-typedef-record-declaration": ("typedef struct S { int x; } T; T;", "declaration must declare"),
    "empty-typedef-enum-declaration": ("typedef enum { A } T; T;", "declaration must declare"),
    "empty-atomic-int-declaration": ("_Atomic(int);", "declaration must declare"),
    "empty-atomic-bool-declaration": ("_Atomic(_Bool);", "declaration must declare"),
    "empty-atomic-float-declaration": ("_Atomic(double);", "declaration must declare"),
    "empty-atomic-pointer-declaration": ("_Atomic(int *);", "declaration must declare"),
    "empty-atomic-typedef-enum": ("typedef enum {A} T; _Atomic(T);", "declaration must declare"),
    "empty-atomic-existing-struct": ("struct S {int x;}; _Atomic(struct S);", "declaration must declare"),
    "empty-atomic-anonymous-record": ("_Atomic(struct {int x;});", "declaration must declare"),
    "empty-alignas-int-declaration": ("_Alignas(8) int;", "declaration must declare"),
    "empty-alignas-typedef-declaration": ("typedef int T; _Alignas(T) int;", "declaration must declare"),
    "empty-alignas-sizeof-declaration": ("_Alignas(sizeof(int)) int;", "declaration must declare"),
    "empty-alignas-atomic-declaration": ("_Alignas(8) _Atomic(int);", "declaration must declare"),
    "empty-alignas-existing-struct": ("struct S {int x;}; _Alignas(struct S) int;", "declaration must declare"),
    "empty-alignas-existing-enum": ("enum E {X}; _Alignas(sizeof(enum E)) int;", "declaration must declare"),
    "forward-struct-shadows-outer": ("struct S {int x;}; void f(void) { struct S; (void)sizeof(struct S); }", "complete object type"),
    "forward-union-shadows-outer": ("union U {int x;}; void f(void) { union U; (void)sizeof(union U); }", "complete object type"),
    "tag-conflicting-kind-same-scope": ("union S {int x;}; struct S;", "wrong aggregate kind"),
    "tag-conflicting-kind-reference": ("union S {int x;}; void f(void) { struct S *p; (void)p; }", "wrong aggregate kind"),
    "tag-enum-conflicts-struct": ("enum T { A }; struct T *p;", "wrong aggregate kind"),
    "tag-enum-conflicts-union": ("enum T { A }; union T *p;", "wrong aggregate kind"),
    "tag-enum-conflicts-struct-reference": ("enum T { A }; void f(void) { struct T *p; }", "wrong aggregate kind"),
    "tag-struct-conflicts-enum": ("struct T {int x;}; enum T { A };", "conflicting declaration of enum"),
    "tag-union-conflicts-enum": ("union T {int x;}; enum T { A };", "conflicting declaration of enum"),
    "member-inline-specifier": ("struct S { inline int x; };", "not permitted in a member declaration"),
    "member-static-specifier": ("struct S { static int x; };", "not permitted in a member declaration"),
    "member-extern-specifier": ("struct S { extern int x; };", "not permitted in a member declaration"),
    "member-register-specifier": ("struct S { register int x; };", "not permitted in a member declaration"),
    "member-auto-specifier": ("struct S { auto int x; };", "not permitted in a member declaration"),
    "member-typedef-specifier": ("struct S { typedef int x; };", "not permitted in a member declaration"),
    "member-thread-specifier": ("struct S { _Thread_local int x; };", "not permitted in a member declaration"),
    "typename-inline-specifier": ("int x = sizeof(inline int);", "not permitted in a type name"),
    "typename-static-specifier": ("int x = sizeof(static int);", "not permitted in a type name"),
    "typename-extern-specifier": ("int x = sizeof(extern int);", "not permitted in a type name"),
    "typename-register-specifier": ("int x = sizeof(register int);", "not permitted in a type name"),
    "typename-auto-specifier": ("int x = sizeof(auto int);", "not permitted in a type name"),
    "typename-typedef-specifier": ("int x = sizeof(typedef int);", "not permitted in a type name"),
    "typename-thread-specifier": ("int x = sizeof(_Thread_local int);", "not permitted in a type name"),
    "parameter-function-pointer-storage": ("void (*p)(extern int);", "parameter declaration"),
    "parameter-definition-storage": ("int f(static int x) { return x; }", "parameter declaration"),
    "pp-signed-add-overflow": ("#if 9223372036854775807LL + 1LL\n#endif\nint x;", "overflow in preprocessing"),
    "pp-signed-sub-overflow": ("#if (-9223372036854775807LL - 1LL) - 1LL\n#endif\nint x;", "overflow in preprocessing"),
    "pp-signed-mul-overflow": ("#if 3037000500LL * 3037000500LL\n#endif\nint x;", "overflow in preprocessing"),
    "pp-signed-neg-overflow": ("#if -(-9223372036854775807LL - 1LL)\n#endif\nint x;", "overflow in preprocessing"),
    "pp-signed-div-overflow": ("#if (-9223372036854775807LL - 1LL) / -1LL\n#endif\nint x;", "invalid division"),
    "pp-signed-shift-overflow": ("#if 1LL << 63\n#endif\nint x;", "invalid shift"),
    "pp-shift-count-overflow": ("#if 1LL << 64\n#endif\nint x;", "invalid shift"),
    "constant-signed-add-overflow": ('_Static_assert(2147483647 + 1 < 0, "x");', "integer constant expression"),
    "constant-signed-sub-overflow": ('_Static_assert((-2147483647 - 1) - 1 > 0, "x");', "integer constant expression"),
    "constant-signed-mul-overflow": ('_Static_assert(100000 * 100000 > 0, "x");', "integer constant expression"),
    "constant-signed-neg-overflow": ('_Static_assert(-(-2147483647 - 1) < 0, "x");', "integer constant expression"),
    "constant-signed-div-overflow": ('_Static_assert(((-2147483647 - 1) / -1) < 0, "x");', "integer constant expression"),
    "constant-signed-rem-overflow": ('_Static_assert(((-2147483647 - 1) % -1) == 0, "x");', "integer constant expression"),
    "constant-negative-shift-count": ('_Static_assert((1 << -1) == 0, "x");', "integer constant expression"),
    "constant-signed-left-shift-overflow": ('_Static_assert((1 << 31) != 0, "x");', "integer constant expression"),
    "constant-division-by-zero": ('_Static_assert((1 / 0) == 0, "x");', "integer constant expression"),
    "constant-remainder-by-zero": ('_Static_assert((1 % 0) == 0, "x");', "integer constant expression"),
    "constant-long-add-overflow": ('_Static_assert(9223372036854775807L + 1L < 0, "x");', "integer constant expression"),
    "enum-signed-overflow": ("enum E { A = 2147483647 + 1 };", "integer constant expression"),
    "case-signed-overflow": ("int f(int x){switch(x){case 2147483647 + 1: return 1;}return 0;}", "case value must be an integer constant"),
    "switch-pointer-integer-case": ("int f(int x) {switch(x) {case (long)(void *)0: return 1;} return 0;}", "case value must be an integer constant"),
    "switch-float-expression-case": ("int f(int x) {switch(x) {case (int)(1.0+2.0): return 1;} return 0;}", "case value must be an integer constant"),
    "switch-unevaluated-variable-case": ("int f(int x) {switch(x) {case 1 ? 3 : (x++): return 1;} return 0;}", "case value must be an integer constant"),
    "static-assert-floating": ('_Static_assert(1.0, "x");', "integer constant expression"),
    "record-static-assert-failure": ('struct S { int x; _Static_assert(0, "record failure"); };', "record failure"),
    "union-static-assert-failure": ('union U { _Static_assert(0, "union failure"); int x; };', "union failure"),
    "nested-record-static-assert-failure": ('struct S { union { _Static_assert(0, "nested failure"); int x; }; };', "nested failure"),
    "record-static-assert-nonconstant": ('extern int n; struct S { _Static_assert(n, "constant required"); int x; };', "integer constant expression"),
    "record-static-assert-incomplete-type": ('struct S { _Static_assert(sizeof(struct S), "incomplete"); int x; };', "complete object type"),
    "static-assert-message": ('_Static_assert(0, "required diagnostic text");', "required diagnostic text"),
    "static-assert-concatenated-message": ('_Static_assert(0, "combined " "message");', "combined message"),
    "static-assert-percent-message": ('_Static_assert(0, "value %d is wrong");', "value %d is wrong"),
    "static-assert-message-after-nul": (r'_Static_assert(0, "first\0last");', "last"),
    "static-assert-wide-message": ('_Static_assert(0, L"wide message");', "wide message"),
    "static-assert-utf16-message": ('_Static_assert(0, u"utf16 message");', "utf16 message"),
    "static-assert-utf32-message": ('_Static_assert(0, U"utf32 message");', "utf32 message"),
    "static-assert-pointer-cast": ('_Static_assert((long)(void *)0 == 0, "x");', "integer constant expression"),
    "enum-nonconstant-float-expression": ("enum E { A = (int)(1.0 + 2.0) };", "integer constant expression"),
    "bitfield-nonconstant-float-expression": ("struct S { unsigned a: (int)(1.0 + 2.0); };", "invalid bit-field width"),
    "array-nonconstant-file-scope": ("int a[(long)(void*)0 + 1];", "variably modified"),
    "designator-nonconstant": ("int a[4] = {[(int)(1.0 + 1.0)] = 1};", "invalid array designator"),
    "alignas-nonconstant": ("_Alignas((int)(1.0 + 1.0)) int a;", "alignment must"),
    "switch-floating-case": ("int f(int x) {switch(x) {case 1.5: return 1;} return 0;}", "case value must be an integer constant"),
    "switch-pointer-case": ("int f(int x) {switch(x) {case (void *)0: return 1;} return 0;}", "case value must be an integer constant"),
    "switch-variable-case": ("int f(int x) {switch(x) {case x: return 1;} return 0;}", "case value must be an integer constant"),
    "switch-duplicate-converted": ("int f(unsigned x) {switch(x) {case -1: return 1; case 0xffffffffU: return 2;} return 0;}", "duplicate switch case"),
    "switch-duplicate-long-converted": ("int f(unsigned long x) {switch(x) {case -1: return 1; case ~0UL: return 2;} return 0;}", "duplicate switch case"),
    "switch-duplicate-nested-case": ("int f(int x) {switch(x) {case 1: return 1; if (x) {case 1: return 2;}} return 0;}", "duplicate switch case"),
    "switch-duplicate-nested-default": ("int f(int x) {switch(x) {default: return 1; if (x) {default: return 2;}} return 0;}", "duplicate switch case"),
    "unused-static-inline-duplicate-case": ("static inline int f(int x) {switch(x) {case 1: return 1; case 1: return 2;} return 0;}", "duplicate switch case"),
    "inline-definition-duplicate-case": ("inline int f(int x) {switch(x) {case 1: return 1; case 1: return 2;} return 0;}", "duplicate switch case"),
    "switch-case-outside": ("void f(void) { case 1: ; }", "case/default outside of switch"),
    "switch-default-outside": ("void f(void) { default: ; }", "case/default outside of switch"),
    "break-outside-loop-or-switch": ("void f(void) { break; }", "break outside of a valid context"),
    "unused-static-inline-break": ("static inline void f(void) { break; }", "break outside of a valid context"),
    "inline-definition-break": ("inline void f(void) { break; }", "break outside of a valid context"),
    "continue-outside-loop": ("void f(void) { continue; }", "continue outside of a valid context"),
    "continue-switch-without-loop": ("void f(int x) { switch(x) { case 0: continue; } }", "continue outside of a valid context"),
    "goto-undefined-label": ("void f(void) { goto missing; }", "undefined label"),
    "duplicate-function-label": ("void f(void) { name: ; { name: ; } }", "duplicate label"),
    "switch-noninteger-control": ("void f(double x) { switch (x) { default: ; } }", "switch requires integer type"),
    "enum-repeated-enumerator": ("enum E { A = 1, A = 2 };", "redeclaration"),
    "enum-out-of-int-range": ("enum E { A = 2147483648L };", "enumerator value is not representable as an int"),
    "enum-implicit-out-of-int-range": ("enum E { A = 2147483647, B };", "enumerator value is not representable as an int"),
    "enum-negative-out-of-int-range": ("enum E { A = -2147483649L };", "enumerator value is not representable as an int"),
    "enum-nonconstant-value": ("int x; enum E { A = x };", "enumerator requires an integer constant"),
    "generic-void-association": ("int f(void) {return _Generic(1, void: 2, default: 1);}", "generic association requires"),
    "generic-incomplete-struct": ("struct S; int f(void) {return _Generic(1, struct S: 2, default: 1);}", "generic association requires"),
    "generic-incomplete-array": ("int f(void) {return _Generic(1, int[]: 2, default: 1);}", "generic association requires"),
    "generic-vla-association": ("int f(int n) {return _Generic(0, int [n]:1, default:0);}", "generic association requires"),
    "generic-vla-pointer-association": ("int f(int n) {return _Generic(0, int (*)[n]:1, default:0);}", "generic association requires"),
    "generic-vla-array-of-pointers-association": ("int f(int n) {return _Generic(0, int (*[2])[n]:1, default:0);}", "generic association requires"),
    "generic-vla-typedef-association": ("int f(int n) {typedef int T[n]; return _Generic(0,T*:1,default:0);}", "generic association requires"),
    "generic-vla-atomic-association": ("int f(int n) {return _Generic(0, _Atomic(int (*)[n]):1, default:0);}", "generic association requires"),
    "generic-variably-modified": ("int f(int n) {return _Generic(1, int (*)[n]: 2, default: 1);}", "generic association requires"),
    "generic-function-association": ("int f(void) {return _Generic(1, int (void): 2, default: 1);}", "generic association requires"),
    "generic-duplicate-compatible": ("int f(void) {return _Generic(1, signed int: 2, int: 1);}", "duplicate compatible generic"),
    "generic-no-match": ("int f(void) {return _Generic(1, double: 2);}", "no matching generic"),
    "anonymous-const-assignment": ("struct S {const struct {int x;};}; void f(struct S *s) { s->x = 1; }", "modifiable lvalue"),
    "anonymous-const-deep-assignment": ("struct S {const union {struct {int x;};};}; void f(struct S *s) { s->x = 1; }", "modifiable lvalue"),
    "anonymous-const-atomic-assignment": ("struct S {union {struct {_Atomic int x;};};}; void f(const struct S *s) { s->x = 1; }", "modifiable lvalue"),
    "anonymous-const-atomic-array-update": ("struct S {union {struct {_Atomic int a[2];};};}; void f(const struct S *s) { ++s->a[1]; }", "modifiable lvalue"),
    "const-bitfield-aggregate-assignment": ("struct S {const int x:3; int y;}; void f(struct S *a, struct S *b) {*a = *b;}", "modifiable lvalue"),
    "const-union-aggregate-assignment": ("union U {int x; struct {const int a;} s;}; void f(union U *a, union U *b) {*a = *b;}", "modifiable lvalue"),
    "const-pointer-aggregate-assignment": ("struct S {int *const p;}; void f(struct S *a, struct S *b) {*a = *b;}", "modifiable lvalue"),
    "const-nested-array-aggregate-assignment": ("struct S {struct {const int x[2];} a[3];}; void f(struct S *a, struct S *b) {*a = *b;}", "modifiable lvalue"),
    "const-anonymous-union-assignment": ("struct S {union {struct {const int x;}; int y;};}; void f(struct S *a, struct S *b) {*a = *b;}", "modifiable lvalue"),
    "member-tag-reference-without-declarator": ("struct T {int x;}; struct S {struct T; int y;};", "member without a declarator"),
    "member-tag-definition-without-declarator": ("struct S {union U {int x;}; int y;};", "member without a declarator"),
    "member-typedef-without-declarator": ("typedef struct {int x;} T; struct S {T; int y;};", "member without a declarator"),
    "bitfield-negative-width": ("struct S { int a: -1; };", "invalid bit-field width"),
    "bitfield-named-zero": ("struct S { int a: 0; };", "invalid bit-field width"),
    "bitfield-too-wide": ("struct S { unsigned a: 33; };", "invalid bit-field width"),
    "bitfield-bool-too-wide": ("struct S { _Bool a: 2; };", "invalid bit-field width"),
    "bitfield-noninteger": ("struct S { double a: 2; };", "invalid bit-field width"),
    "bitfield-alignment": ("struct S { _Alignas(16) unsigned a: 2; };", "_Alignas cannot"),
    "bitfield-sizeof": ("struct S { unsigned a:3; }; unsigned f(struct S *p) { return sizeof p->a; }", "sizeof cannot"),
    "bitfield-address": ("struct S { unsigned a:3; }; void *f(struct S *p) { return &p->a; }", "cannot take address"),
    "anonymous-duplicate-direct-after": ("struct S { struct {int x;}; int x; };", "duplicate member"),
    "anonymous-duplicate-direct-before": ("struct S { int x; union {int x;}; };", "duplicate member"),
    "anonymous-duplicate-two-records": ("struct S { struct {int x;}; union {int x;}; };", "duplicate member"),
    "anonymous-duplicate-union": ("union U { struct {int x;}; struct {int x;}; };", "duplicate member"),
    "anonymous-duplicate-recursive": ("struct S { union { struct {int x;}; }; int x; };", "duplicate member"),
    "string-incompatible-wide-utf8": ('const void *p = L"a" u8"b";', "incompatible string literal prefixes"),
    "string-incompatible-utf16-utf32": ('const void *p = u"a" U"b";', "incompatible string literal prefixes"),
    "flexible-after-unnamed-bitfield": ("struct S { unsigned : 1; int a[]; };", "incomplete or invalid type"),
    "flexible-in-struct": ("struct F {int n; int a[];}; struct S {struct F f;};", "structure member contains"),
    "flexible-in-array": ("struct F {int n; int a[];}; struct F a[2];", "array element type contains"),
    "flexible-union-in-struct": ("struct F {int n; int a[];}; union U {struct F f; int x;}; struct S {union U u;};", "structure member contains"),
    "flexible-union-in-array": ("struct F {int n; int a[];}; union U {struct F f; int x;}; union U a[2];", "array element type contains"),
    "flexible-qualified-forward-in-array": ("struct F; typedef const struct F CF; struct F {int n; int a[];}; CF a[2];", "array element type contains"),
    "flexible-qualified-forward-union-in-struct": ("union U; typedef const union U CU; struct F {int n; int a[];}; union U {struct F f; int x;}; struct S {CU u;};", "structure member contains"),
    "flexible-positional-initializer": ("struct S {int n; int a[];}; struct S x = {1,{2}};", "too many initializer"),
    "flexible-designated-initializer": ("struct S {int n; int a[];}; struct S x = {.a = {2}};", "flexible array member"),
    "flexible-string-initializer": ('struct S {int n; char a[];}; struct S x = {.a = "a"};', "flexible array member"),
    "compound-literal-void": ("void f(void) { (void){0}; }", "compound literal requires"),
    "compound-literal-function": ("typedef int F(void); void f(void) { (F){0}; }", "compound literal requires"),
    "compound-literal-incomplete-record": ("struct S; void f(void) { (struct S){0}; }", "compound literal requires"),
    "compound-literal-vla": ("void f(int n) { (int[n]){1}; }", "compound literal cannot have variable length"),
    "string-initializer-wrong-utf16": ('short a[] = u"abc";', "array initializer"),
    "string-initializer-too-long": ('char a[2] = "abc";', "string is too long"),
    "string-initializer-too-long-utf16": ('#include <uchar.h>\nchar16_t a[2] = u"abc";', "string is too long"),
    "string-initializer-wrong-utf32": ('int a[] = U"abc";', "array initializer"),
    "string-initializer-wrong-nested": ('struct S { short a[4]; }; struct S s = {u"abc"};', "pointer to integer"),
    "vla-goto-into-scope": ("void f(int n) { goto label; int a[n]; label: a[0] = 1; }", "jump enters"),
    "vla-goto-into-pointer-scope": ("void f(int n) { goto label; int (*p)[n]; label: (void)p; }", "jump enters"),
    "unused-static-inline-goto-vla": ("static inline void f(int n) { goto label; int a[n]; label: a[0] = 1; }", "jump enters"),
    "inline-definition-goto-vla": ("inline void f(int n) { goto label; int a[n]; label: a[0] = 1; }", "jump enters"),
    "array-static-file-scope": ("int a[static 3];", "outermost parameter array"),
    "for-static-declaration": ("void f(void) { for (static int i = 0; i < 1; ++i) {} }", "for declaration"),
    "for-extern-declaration": ("void f(void) { for (extern int i; ; ) break; }", "for declaration"),
    "for-typedef-declaration": ("void f(void) { for (typedef int T; ; ) break; }", "for declaration"),
    "for-tag-declaration": ("void f(void) { for (struct T *p = 0; ; ) break; }", "for declaration"),
    "for-enumerator-declaration": ("void f(void) { for (enum { A } x = 0; ; ) break; }", "for declaration"),
    "for-nested-enumerator": ("void f(void) { for (int x = sizeof(enum { A }); ; ) break; }", "for declaration"),
    "for-function-declaration": ("void f(void) { for (int g(void); ; ) break; }", "for declaration"),
    "array-unparenthesized-comma-block": ("void f(void) { int a[1, 2]; }", "syntax error"),
    "array-unparenthesized-comma-parameter": ("void f(int a[1, 2]);", "syntax error"),
    "array-parameter-noninteger-bound": ("void f(int a[1.2]);", "array bound must be an integer expression"),
    "array-const-file-scope": ("int a[const 3];", "outermost parameter array"),
    "array-restrict-block-scope": ("void f(void) { int a[restrict 3]; }", "outermost parameter array"),
    "array-static-inner-dimension": ("void f(int a[3][static 4]);", "outermost parameter array"),
    "array-const-inner-dimension": ("void f(int a[3][const 4]);", "outermost parameter array"),
    "array-const-nested-type-name": ("void f(int a[sizeof(int [const 3])]);", "outermost parameter array"),
    "array-const-behind-pointer": ("void f(int (*a)[const 4]);", "outermost parameter array"),
    "character-hex-out-of-range": (r"int x = '\x100';", "escape sequence out of range"),
    "character-octal-out-of-range": (r"int x = '\777';", "escape sequence out of range"),
    "string-hex-out-of-range": (r'const char *p = "\x100";', "escape sequence out of range"),
    "string-hex-overflow": (r'const char *p = "\x10000000000000000";', "escape sequence out of range"),
    "utf16-hex-out-of-range": (r'const void *p = u"\x10000";', "escape sequence out of range"),
    "utf16-concatenated-hex-out-of-range": (r'const void *p = u"" "\x10000";', "escape sequence out of range"),
    "utf32-hex-out-of-range": (r'const void *p = U"\x100000000";', "escape sequence out of range"),
    "integer-invalid-mixed-long-suffix": ("long long x = 1lL;", "invalid integer suffix"),
    "integer-invalid-mixed-long-suffix2": ("unsigned long long x = 1ULl;", "invalid integer suffix"),
    "hex-float-missing-exponent": ("double x = 0x1.0;", "invalid floating constant"),
    "hex-float-missing-exponent-float": ("float x = 0x1.fp;", "invalid floating constant"),
    "macro-redefinition-object": ("#define A 1\n#define A 2\nint x;", "redefinition of macro"),
    "macro-redefinition-spacing": ("#define A 1+2\n#define A 1 + 2\nint x;", "redefinition of macro"),
    "macro-redefinition-parameter": ("#define F(x) x\n#define F(y) y\nint x;", "redefinition of macro"),
    "macro-redefinition-kind": ("#define F(x) x\n#define F 1\nint x;", "redefinition of macro"),
    "preprocessor-invalid-mixed-long-suffix": ("#if 1lL\n#endif\nint x;", "invalid token"),
    "preprocessor-invalid-suffix": ("#if 1UU\n#endif\nint x;", "invalid token"),
    "ucn-basic-string": (r'const char *p = "\u0041";', "invalid universal character"),
    "ucn-basic-character": (r"int \u0041;", "invalid universal character"),
    "ucn-disallowed-character": (r"int \u00A0;", "invalid universal character"),
    "utf8-combining-first-0300": ("int \u0300x;", "invalid universal character"),
    "utf8-combining-first-1dc0": ("int \u1dc0x;", "invalid universal character"),
    "utf8-combining-first-20d0": ("int \u20d0x;", "invalid universal character"),
    "utf8-combining-first-fe20": ("int \ufe20x;", "invalid universal character"),
    "utf8-disallowed-character": ("int \u00a0x;", "invalid universal character"),
    "utf8-disallowed-plane": ("int \U000f0000x;", "invalid universal character"),
    "ucn-combining-first": (r"int \u0300x;", "invalid universal character"),
    "ucn-combining-first-1dc0": (r"int \u1dc0x;", "invalid universal character"),
    "ucn-combining-first-20d0": (r"int \u20d0x;", "invalid universal character"),
    "ucn-combining-first-fe20": (r"int \ufe20x;", "invalid universal character"),
    "ucn-surrogate": (r"int \uD800;", "invalid universal character"),
    "ucn-string-surrogate-last": (r'const char *p = "\uDFFF";', "invalid universal character"),
    "ucn-string-out-of-range": (r'const char *p = "\U00110000";', "invalid universal character"),
    "ucn-string-disallowed-control": (r'const char *p = "\u009F";', "invalid universal character"),
    "atomic-pointee-pointer-difference": ("long f(_Atomic(int) *p, int *q) { return p - q; }", "invalid pointer operands"),
    "atomic-pointee-pointer-equality": ("int f(_Atomic(int) *p, int *q) { return p == q; }", "incompatible pointer operands"),
    "atomic-pointee-pointer-order": ("int f(_Atomic(int) *p, int *q) { return p < q; }", "incompatible pointer operands"),
    "incomplete-pointer-addition": ("struct S; struct S *f(struct S *p) { return p + 1; }", "arithmetic requires a complete"),
    "incomplete-pointer-subtraction": ("struct S; long f(struct S *p, struct S *q) { return p - q; }", "arithmetic requires a complete"),
    "old-duplicate-name": ("int f(a,a) int a; {return a;}", "duplicate parameter"),
    "old-parameter-undeclared-in-earlier-bound": ("int f(n,a) int a[][n]; int n; {return n;}", "undeclared identifier"),
    "old-duplicate-declaration": ("int f(a) int a; int a; {return a;}", "duplicate parameter"),
    "old-unknown-declaration": ("int f(a) int a; int b; {return a;}", "parameter declaration"),
    "old-missing-declaration": ("int f(a) {return a;}", "has no declaration"),
    "old-incompatible-prototype": ("int f(int); int f(a) long a; {return 0;}", "conflicting parameter"),
    "old-incompatible-float-prototype": ("int f(float); int f(a) float a; {return 0;}", "conflicting"),
    "old-variadic-prototype": ("int f(int, ...); int f(a) int a; {return a;}", "conflicting"),
    "old-alignas-parameter": ("int f(a) _Alignas(16) int a; {return a;}", "alignment cannot be specified"),
    "old-atomic-int-plain-prototype": ("int f(int); int f(x) _Atomic int x; {return x;}", "conflicting parameter"),
    "old-plain-int-atomic-prototype": ("int f(_Atomic int); int f(x) int x; {return x;}", "conflicting parameter"),
    "old-atomic-int-later-prototype": ("int f(x) _Atomic int x; {return x;} int f(int);", "conflicting parameter"),
    "old-atomic-pointer-plain-prototype": ("int f(int *); int f(x) _Atomic(int *) x; {return x != 0;}", "conflicting parameter"),
    "old-atomic-short-plain-promotion": ("int f(int); int f(x) _Atomic short x; {return x;}", "conflicting parameter"),
    "old-atomic-float-plain-promotion": ("int f(double); int f(x) _Atomic float x; {return (int)x;}", "conflicting parameter"),
    "old-atomic-short-unpromoted-prototype": ("int f(_Atomic short); int f(x) _Atomic short x; {return x;}", "conflicting"),
    "old-atomic-float-unpromoted-prototype": ("int f(_Atomic float); int f(x) _Atomic float x; {return (int)x;}", "conflicting"),
    "prototype-atomic-int-mismatch": ("int f(_Atomic int); int f(int);", "conflicting declaration"),
    "prototype-atomic-float-mismatch": ("int f(_Atomic double); int f(double);", "conflicting declaration"),
    "prototype-atomic-pointer-mismatch": ("int f(_Atomic(int *)); int f(int *);", "conflicting declaration"),
    "prototype-atomic-array-adjustment-mismatch": ("int f(int a[_Atomic 2]); int f(int *a);", "conflicting declaration"),
    "old-atomic-array-adjustment-mismatch": ("int f(int a[_Atomic 2]); int f(a) int *a; {return a != 0;}", "conflicting parameter"),
    "typedef-atomic-parameter-mismatch": ("typedef int F(_Atomic int); typedef int F(int);", "redeclaration"),
    "old-later-incompatible-prototype": ("int f(a) long a; {return 0;} int f(int);", "conflicting parameter"),
    "empty-definition-earlier-prototype": ("int f(int); int f() {return 0;}", "conflicting declaration"),
    "empty-definition-later-prototype": ("int f() {return 0;} int f(int);", "conflicting declaration"),
    "empty-definition-retains-prototype": ("int f(void); int f() {return 0;} int main(void) {return f(1);}", "argument"),
    "function-definition-typedef-prototype": ("typedef int F(void); F f {return 1;}", "invalid function definition"),
    "function-definition-typedef-unspecified": ("typedef int F(); F f {return 1;}", "invalid function definition"),
    "inner-array-parameter-qualifier": ("void f(int a[2][const 3]);", "outermost parameter array"),
    "pointer-array-parameter-static": ("void f(int (*a)[static 3]);", "outermost parameter array"),
    "flexible-member-direct-union": ("union U {int n; int a[];};", "incomplete or invalid type"),
    "flexible-member-array-element": ("struct S {int x; int a[];}; struct S a[2];", "array element type contains"),
    "bitfield-pointer-type": ("struct S {int *p : 2;};", "invalid bit-field"),
    "bitfield-atomic-type": ("struct S {_Atomic int p : 2;};", "invalid bit-field"),
    "array-of-functions": ("int a[2](void);", "invalid array element type"),
    "function-return-array": ("int f(void)[3];", "function cannot return"),
    "function-return-function": ("int f(void)(void);", "function cannot return"),
    "alignment-negative": ("_Alignas(-1) int x;", "alignment must be"),
    "alignment-non-power-of-two": ("_Alignas(3) int x;", "alignment must be"),
    "alignment-bitfield": ("struct S {_Alignas(8) int x : 3;};", "_Alignas cannot be specified"),
    "initialized-variable-length-array": ("void f(int n) {int a[n] = {1};}", "variable-sized object"),
    "extern-variable-length-array": ("void f(int n) {extern int a[n];}", "variably modified declaration"),
    "old-forbidden-storage": ("int f(a) static int a; {return a;}", "storage class"),
    "old-auto-storage": ("int f(a) auto int a; {return a;}", "storage class"),
    "old-extern-storage": ("int f(a) extern int a; {return a;}", "storage class"),
    "old-typedef-storage": ("int f(a) typedef int a; {return a;}", "storage class"),
    "old-inline-parameter": ("int f(a) inline int a; {return a;}", "function specifier"),
    "old-thread-local-parameter": ("int f(a) _Thread_local int a; {return a;}", "storage class"),
    "array-void-element": ("void a[2];", "invalid array element type"),
    "array-incomplete-element": ("struct S; struct S a[2];", "invalid array element type"),
    "array-recursive-record-element": ("struct S {struct S a[1];};", "invalid array element type"),
    "atomic-specifier-qualified-typedef": ("typedef volatile int I; _Atomic(I) x;", "_Atomic requires"),
    "atomic-specifier-qualified-pointer-typedef": ("typedef int *restrict P; _Atomic(P) x;", "_Atomic requires"),
}
