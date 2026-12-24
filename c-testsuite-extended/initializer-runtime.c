#include <complex.h>
#include <float.h>

struct S { int a[4]; int b; };
struct T { union { int n; int arr[3]; } u; int b; };
struct P { int a, b; };
struct A { struct P x[2]; int c; };
struct Text { char text[6]; int number; };
union NestedUnion { struct { int a, b; } pair; int items[2]; };
static struct S s = {.a[1] = 2, 3, 4, 5};
static struct T t = {.u.arr[1] = 2, 3, 4};
static struct A a = {.x[0].b = 2, 3, 4, 5};
static int matrix[2][3] = {{1, 2, 3}, {4, 5, 6}};
static int (*row)[3] = &matrix[1];
static int *element = &matrix[1][2];
static int *member = &s.a[2];
static const char *word = "hello" + 2;
static int *row_end = &matrix[1][3];
static int (*matrix_end)[3] = matrix + 2;
static int *row_back = &matrix[1][3] - 2;
static int *member_end = s.a + 4;
static const char *string_end = "end" + 4;
static unsigned char *object_end = (unsigned char *)&s + sizeof s;
static int *compound_end = (int[]){7, 8, 9} + 3;
static const char *reversed_sum = 2 + "hello";
static int *cancel_deref = &*(matrix[1] + 2);
static int *cancel_null_deref = &*(int *)0;
static int add(int x) { return x + 1; }
static int other(int x) { return x - 1; }
static int calls;
static int *unused_pointer(void) { ++calls; return matrix[0]; }
static int (*function)(int) = add;
static int *compound = &((int[]){7, 8})[1];
static const struct P *file_literal = &(const struct P){.a = 11, .b = 13};
static int *conditional_element = 1 ? &matrix[1][2] : &matrix[0][0];
static int *conditional_offset = (0 ? matrix[0] : matrix[1]) + 1;
static int *conditional_unselected = 1 ? matrix[0] : unused_pointer();
static int *conditional_float = 0.0 ? matrix[0] : matrix[1];
static int *conditional_address = &matrix[0][0] ? matrix[1] : matrix[0];
static int *conditional_null_address = (void *)0 ? matrix[0] : matrix[1];
static int (*conditional_function_test)(int) = add ? add : other;
static int *conditional_overwritten[] = {[0] = 1 ? matrix[1] : matrix[0], [0] = matrix[0]};
static int *conditional_literal = 0 ? 0 : (int[]){17, 19};
static int (*conditional_function)(int) = 0 ? other : add;
static const char *conditional_string = 1 ? "hello" + 1 : "wrong";
static struct Text partial[] = {{"abc", 1}, [0].text[0] = 'q'};
static struct Text replaced[] = {{"abc", 1}, [0] = {.text[0] = 'q'}};
static union NestedUnion union_first = {.pair = {1, 2}, .items[0] = 3};
static union NestedUnion union_second = {.pair.a = 1, .items[1] = 4};
static union NestedUnion union_third = {.pair = {1, 2}, .items = {3, 4}, .pair.a = 5};
static union NestedUnion union_same = {.items = {1, 2}, .items[0] = 3};
static int floating_comparisons[] = {
    1.0f < 2.0f, 2.0 <= 2.0, 3.0L > 2.0L, 2.0 >= 2.0,
    -0.0 == 0.0, 1.0 != 2.0, 2.0 < 1.0, 1.0 > 2.0
};
static double floating_conditional = (1.0 < 2.0) ? 3.0 : 4.0;
static int floating_logical = (1.0 < 2.0) && (3.0 != 4.0);
static int *floating_address = (1.0f >= 2.0f) ? matrix[0] : matrix[1];
static int complex_comparisons[] = {
    (1.0f + 2.0f * I) == (1.0f + 2.0f * I),
    (1.0 + 2.0 * I) != (1.0 + 3.0 * I),
    (1.0L + 2.0L * I) != (2.0L + 2.0L * I),
    (double _Complex)1.0 == 1.0,
    1.0 == (double _Complex)1.0,
    (1.0 + 2.0 * I) == (1.0 + 3.0 * I)
};
static int complex_conditional = ((1.0 + 2.0 * I) == (1.0 + 2.0 * I)) ? 11 : 13;
static int complex_tiny_real = (long double _Complex)LDBL_TRUE_MIN ? 1 : 0;
static int complex_tiny_imaginary = (LDBL_TRUE_MIN * I) ? 1 : 0;
static int complex_signed_zero = ((long double _Complex)-0.0L) ? 0 : 1;
static _Bool complex_bool_imaginary = (_Bool)(2.0 * I);
static _Bool complex_bool_zero = (_Bool)(0.0 * I);
static float _Complex complex_product_f = (2.0f + 3.0f * I) * (4.0f + 5.0f * I);
static double _Complex complex_quotient_d = (3.0 + 4.0 * I) / (1.0 + 1.0 * I);
static long double _Complex complex_difference_l = 1.0L - (3.0L + 4.0L * I);
static double _Complex complex_values[3] = {
    [2] = 2.0 * (3.0 + 4.0 * I), [0] = (1 ? (2.0 + 3.0 * I) : 0.0)
};
#if LDBL_MANT_DIG >= 113
static int complex_precision = (long double _Complex)0x1p0L !=
                               (long double _Complex)0x1.0000000000000000000000000001p0L;
#else
static int complex_precision = 1;
#endif

static int compound_lifetime(void)
{
    struct P *previous = 0;
    int i = 0;
again:
    ;
    struct P *current = &(struct P){i, i + 1};
    if (i && (current != previous || previous->a != i || previous->b != i + 1)) return 1;
    previous = current;
    if (++i < 3) goto again;
    current->a = 17;
    if (previous->a != 17) return 2;
    return file_literal->a != 11 || file_literal->b != 13;
}

static int compound_calls;
static int compound_next(void) { return ++compound_calls; }

static int compound_updates(void)
{
    int result = ((struct P){.a = compound_next(), .b = 7}).a += 10;
    if (result != 11 || compound_calls != 1) return 1;
    int previous = ((struct P){.a = compound_next(), .b = 7}).a++;
    if (previous != 2 || compound_calls != 2) return 2;
    int index = 0;
    result = ((struct P[]){{.a = compound_next()}, {.a = 4}})[index++].a += 10;
    if (result != 13 || index != 1 || compound_calls != 3) return 3;
    struct P *p = &(struct P){.a = compound_next(), .b = 8};
    if (compound_calls != 4 || p->a != 4) return 4;
    if ((p->a += 5) != 9 || p->a != 9 || p->b != 8 || compound_calls != 4) return 5;
    if (sizeof ((struct P){.a = compound_next()}) != sizeof(struct P) || compound_calls != 4) return 6;
    return 0;
}

/* Initializer-list expressions are indeterminately sequenced, so their order
   may vary but each increment must complete before another begins. */
static int initializer_sequence(void)
{
    int counter = 0;
    int values[4] = {[3] = counter++, [1] = counter++,
                     [0] = counter++, [2] = counter++};
    unsigned seen = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (values[i] < 0 || values[i] >= 4) return 1;
        seen |= 1u << values[i];
    }
    if (counter != 4 || seen != 15) return 2;
    counter = 0;
    struct A nested = {.x[1].b = counter++, .x[0].a = counter++,
                       .c = counter++, .x[0].b = counter++, .x[1].a = counter++};
    int result[] = {nested.x[0].a, nested.x[0].b, nested.x[1].a,
                    nested.x[1].b, nested.c};
    seen = 0;
    for (unsigned i = 0; i < 5; ++i) {
        if (result[i] < 0 || result[i] >= 5) return 3;
        seen |= 1u << result[i];
    }
    return counter != 5 || seen != 31;
}

static int verify(struct S x, struct T y, struct A z)
{
    return x.a[0] != 0 || x.a[1] != 2 || x.a[2] != 3 || x.a[3] != 4 || x.b != 5 ||
           y.u.arr[0] != 0 || y.u.arr[1] != 2 || y.u.arr[2] != 3 || y.b != 4 ||
           z.x[0].a != 0 || z.x[0].b != 2 || z.x[1].a != 3 || z.x[1].b != 4 || z.c != 5;
}

int main(void)
{
    struct S local_s = {.a[1] = 2, 3, 4, 5};
    struct T local_t = {.u.arr[1] = 2, 3, 4};
    struct A local_a = {.x[0].b = 2, 3, 4, 5};
    union NestedUnion local_first = {.pair = {1, 2}, .items[0] = 3};
    union NestedUnion local_second = {.pair.a = 1, .items[1] = 4};
    union NestedUnion local_third = {.pair = {1, 2}, .items = {3, 4}, .pair.a = 5};
    union NestedUnion local_same = {.items = {1, 2}, .items[0] = 3};
    return union_first.items[0] != 3 || union_first.items[1] != 0 ||
           union_second.items[0] != 0 || union_second.items[1] != 4 ||
           union_third.pair.a != 5 || union_third.pair.b != 0 ||
           union_same.items[0] != 3 || union_same.items[1] != 2 ||
           local_first.items[0] != 3 || local_first.items[1] != 0 ||
           local_second.items[0] != 0 || local_second.items[1] != 4 ||
           local_third.pair.a != 5 || local_third.pair.b != 0 ||
           local_same.items[0] != 3 || local_same.items[1] != 2 ||
           !complex_comparisons[0] || !complex_comparisons[1] || !complex_comparisons[2] ||
           !complex_comparisons[3] || !complex_comparisons[4] || complex_comparisons[5] ||
           complex_conditional != 11 || !complex_precision || !complex_tiny_real ||
           !complex_tiny_imaginary || !complex_signed_zero || !complex_bool_imaginary || complex_bool_zero ||
           complex_product_f != (-7.0f + 22.0f * I) ||
           complex_quotient_d != (3.5 + 0.5 * I) ||
           complex_difference_l != (-2.0L - 4.0L * I) ||
           complex_values[0] != (2.0 + 3.0 * I) || complex_values[1] != 0.0 ||
           complex_values[2] != (6.0 + 8.0 * I) ||
           !floating_comparisons[0] || !floating_comparisons[1] || !floating_comparisons[2] ||
           !floating_comparisons[3] || !floating_comparisons[4] || !floating_comparisons[5] ||
           floating_comparisons[6] || floating_comparisons[7] || floating_conditional != 3.0 ||
           !floating_logical || *floating_address != 4 ||
           verify(s, t, a) || verify(local_s, local_t, local_a) || (*row)[0] != 4 ||
           *element != 6 || *member != 3 || *word != 'l' || function(2) != 3 || *compound != 8 ||
           row_end != matrix[1] + 3 || matrix_end != &matrix[2] || *row_back != 5 ||
           member_end != &s.a[4] || string_end[-1] != '\0' ||
           object_end != (unsigned char *)&s + sizeof s || compound_end[-1] != 9 ||
           *reversed_sum != 'l' || cancel_deref != &matrix[1][2] || cancel_null_deref != 0 ||
           *conditional_element != 6 || *conditional_offset != 5 || *conditional_unselected != 1 ||
           *conditional_float != 4 || *conditional_overwritten[0] != 1 ||
           *conditional_address != 4 || *conditional_null_address != 4 || conditional_function_test(2) != 3 ||
           conditional_literal[1] != 19 || conditional_function(2) != 3 || *conditional_string != 'e' || calls ||
           compound_lifetime() || compound_updates() || initializer_sequence() ||
           partial[0].text[0] != 'q' || partial[0].text[1] != 'b' ||
           partial[0].text[2] != 'c' || partial[0].number != 1 ||
           replaced[0].text[0] != 'q' || replaced[0].text[1] != 0 || replaced[0].number != 0;
}
