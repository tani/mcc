#include <string.h>

#define RAW(x) #x
#define EXPANDED(x) RAW(x)
#define NUMBER 42
#define EMPTY
#define JOIN_RAW(a, b) a ## b
#define JOIN(a, b) JOIN_RAW(a, b)
#define THREE(a, b, c) a ## b ## c
#define PREFIX 1
#define SUFFIX 7
#define PREFIXSUFFIX 33
#define VALUE17 29
#define VSTRING(...) #__VA_ARGS__
#define FORWARD(...) EXPANDED(__VA_ARGS__)
#define BAD_ARGUMENT(a, b) (a + b)
#define IGNORE(x) 91
#define INDIRECT(x) x
#define MAKE_CALL(f, x) f(x)

int main(void)
{
    if (strcmp(RAW(NUMBER), "NUMBER") || strcmp(EXPANDED(NUMBER), "42")) return 1;
    if (strcmp(RAW( a /* comment */ b ), "a b") || strcmp(RAW(), "")) return 2;
    if (strcmp(RAW("a\\b"), "\"a\\\\b\"")) return 3;
    if (strcmp(RAW((a,b)), "(a,b)") || strcmp(VSTRING(a, b), "a, b")) return 4;
    if (strcmp(VSTRING(), "") || strcmp(FORWARD(NUMBER), "42")) return 5;
    if (JOIN_RAW(PREFIX, SUFFIX) != 33 || JOIN(PREFIX, SUFFIX) != 17 ||
        JOIN(VALUE, JOIN(PREFIX, SUFFIX)) != 29) return 6;
    if (THREE(,4,2) != 42 || THREE(4,,2) != 42 || THREE(4,2,) != 42 ||
        THREE(,,42) != 42 || THREE(42,,) != 42) return 7;
    if (IGNORE(BAD_ARGUMENT(1)) != 91 || MAKE_CALL(INDIRECT, NUMBER) != 42) return 8;
    return 0;
}
