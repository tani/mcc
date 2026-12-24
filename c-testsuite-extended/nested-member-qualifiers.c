typedef int *IntPointer;

struct Root {
    struct {
        union {
            struct { int value; int values[2]; IntPointer pointer; };
            long alternative;
        };
    };
};

#define CHECK(name, qualifier, scalar_pointer, array_pointer, pointer_pointer) \
static int name(qualifier struct Root *p) { \
    _Static_assert(_Generic(&p->value, scalar_pointer: 1, default: 0), "scalar member"); \
    _Static_assert(_Generic(p->values, scalar_pointer: 1, default: 0), "array decay"); \
    _Static_assert(_Generic(&p->values, array_pointer: 1, default: 0), "array address"); \
    _Static_assert(_Generic(&p->pointer, pointer_pointer: 1, default: 0), "pointer member"); \
    return p->value + p->values[1] + *p->pointer; \
}

CHECK(plain, , int *, int (*)[2], IntPointer *)
CHECK(constant, const, const int *, const int (*)[2], const IntPointer *)
CHECK(observed, volatile, volatile int *, volatile int (*)[2], volatile IntPointer *)
CHECK(both, const volatile, const volatile int *, const volatile int (*)[2],
      const volatile IntPointer *)

static struct Root identity(struct Root value) { return value; }
static int pointer_calls;
static struct Root *get(struct Root *p) { ++pointer_calls; return p; }

int main(void)
{
    int target = 7;
    struct Root value = {.value = 2, .values = {3, 5}, .pointer = &target};
    _Static_assert(_Generic(&get(&value)->value, int *: 1, default: 0), "unevaluated selection");
    if (pointer_calls || plain(&value) != 14 || constant(&value) != 14 ||
        observed(&value) != 14 || both(&value) != 14) return 1;
    struct Root copy = identity(value);
    copy.value += 1;
    copy.values[1] += 2;
    if (value.value != 2 || value.values[1] != 5 || copy.value != 3 ||
        copy.values[1] != 7 || copy.pointer != &target) return 2;
    return 0;
}
