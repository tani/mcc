#include <stdio.h>

/* Encode the result type, rather than assuming which type char promotes to. */
#define TYPE_CODE(x) _Generic((x), \
    int: 1, unsigned int: 2, long: 3, unsigned long: 4, \
    long long: 5, unsigned long long: 6, float: 7, double: 8, long double: 9)

#define CHECK_PAIR(A, B) do { \
    A a = (A)-1; \
    B b = (B)2; \
    printf("%d,%d,%d,%d,%llu,%llu;", TYPE_CODE(a + b), \
           TYPE_CODE(1 ? a : b), a < b, a == b, \
           (unsigned long long)(a + b), (unsigned long long)(a / b)); \
} while (0)

#define CHECK_ROW(A) do { \
    CHECK_PAIR(A, _Bool); \
    CHECK_PAIR(A, char); \
    CHECK_PAIR(A, signed char); \
    CHECK_PAIR(A, unsigned char); \
    CHECK_PAIR(A, short); \
    CHECK_PAIR(A, unsigned short); \
    CHECK_PAIR(A, int); \
    CHECK_PAIR(A, unsigned int); \
    CHECK_PAIR(A, long); \
    CHECK_PAIR(A, unsigned long); \
    CHECK_PAIR(A, long long); \
    CHECK_PAIR(A, unsigned long long); \
} while (0)

int main(void)
{
    CHECK_ROW(_Bool);
    CHECK_ROW(char);
    CHECK_ROW(signed char);
    CHECK_ROW(unsigned char);
    CHECK_ROW(short);
    CHECK_ROW(unsigned short);
    CHECK_ROW(int);
    CHECK_ROW(unsigned int);
    CHECK_ROW(long);
    CHECK_ROW(unsigned long);
    CHECK_ROW(long long);
    CHECK_ROW(unsigned long long);

    _Static_assert(TYPE_CODE((float)1 + (long long)1) == 7, "float and integer");
    _Static_assert(TYPE_CODE((float)1 + (double)1) == 8, "float and double");
    _Static_assert(TYPE_CODE((double)1 + (long double)1) == 9, "double and long double");
    _Static_assert(TYPE_CODE(1 ? (float)1 : (unsigned long long)1) == 7, "conditional float");
    return 0;
}
