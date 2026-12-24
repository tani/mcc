#include <string.h>

#define ALPHA alpha
#define BETA beta
#define EMPTY()
#define RAW(...) #__VA_ARGS__
#define EXPAND(...) RAW(__VA_ARGS__)
#define TAIL(first, ...) #__VA_ARGS__
#define JOIN(first, ...) first ## __VA_ARGS__
#define ID(...) __VA_ARGS__
#define CALL(first, ...) first(__VA_ARGS__)
#define SUM(a, b) ((a) + (b))

int main(void)
{
    int prefix = 12, zero = 5;
    const char *multiline = RAW( alpha,
                                 beta /* comment */ gamma );
    if (strcmp(RAW(), "") || strcmp(RAW( alpha, beta ), "alpha, beta") ||
        strcmp(multiline, "alpha, beta gamma")) return 1;
    if (strcmp(EXPAND(ALPHA, BETA), "alpha, beta") || strcmp(EXPAND(EMPTY()), "")) return 2;
    if (strcmp(TAIL(unused,), "") || strcmp(TAIL(unused, ALPHA, BETA), "ALPHA, BETA")) return 3;
    if (JOIN(pre, fix) != 12 || JOIN(zero,) != 5) return 4;
    if (CALL(SUM, 2, 3) != 5 || ID(2 + 3) != 5) return 5;
    return 0;
}
