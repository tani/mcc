#include <stdlib.h>
#include <string.h>
struct Payload { int count; double value; int elements[3]; };
struct First { int tag; short count; float x; };
struct Second { int tag; short count; char text[8]; };
union Shared { struct First first; struct Second second; };
static int check(void) {
    struct Payload original = {7, 1.25, {3, 5, 8}};
    struct Payload *first = malloc(sizeof *first);
    struct Payload *copy = malloc(sizeof *copy);
    if (!first || !copy) { free(first); free(copy); return 1; }
    *first = original;
    memcpy(copy, first, sizeof *copy);
    int invalid = copy->count != 7 || copy->value != 1.25 || copy->elements[2] != 8;
    copy->elements[0] = 11;
    invalid |= first->elements[0] != 3 || copy->elements[0] != 11;
    free(first); free(copy);
    int signed_value = 123;
    unsigned int *unsigned_alias = (unsigned int *)&signed_value;
    if (*unsigned_alias != 123U) return 2;
    *unsigned_alias = 321U;
    if (signed_value != 321) return 3;
    int expected = 678, actual = 0;
    unsigned char representation[sizeof expected];
    memcpy(representation, &expected, sizeof expected);
    unsigned char *bytes = (unsigned char *)&actual;
    for (size_t i = 0; i < sizeof expected; ++i) bytes[i] = representation[i];
    if (actual != expected) return 4;
    union Shared overlay = {.first = {29, 17, 1.5f}};
    return invalid || overlay.second.tag != 29 || overlay.second.count != 17;
}
int main(void) { return check(); }
