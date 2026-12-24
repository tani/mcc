#include <limits.h>

/* Conversion truncates toward zero before representability is checked. */
static signed char min_char = (signed char)-128.75;
static signed char max_char = (signed char)127.75;
static unsigned char max_uchar = (unsigned char)255.75;
static unsigned int negative_fraction = (unsigned int)-0.75;
static int min_int = (int)-2147483648.75;
static int max_int = (int)2147483647.75;
static unsigned int max_uint = (unsigned int)4294967295.75;
static long long min_long = (long long)-9223372036854775808.0L;
static long long max_long = (long long)9223372036854775807.0L;
static unsigned long long max_ulong = (unsigned long long)18446744073709551615.0L;

int main(void)
{
    volatile double low = -128.75, high = 127.75, umax = 255.75, fraction = -0.75;
    volatile double ilow = -2147483648.75, ihigh = 2147483647.75, uhigh = 4294967295.75;
    volatile long double llow = -9223372036854775808.0L;
    volatile long double lhigh = 9223372036854775807.0L;
    volatile long double ulhigh = 18446744073709551615.0L;
    return min_char != SCHAR_MIN || max_char != SCHAR_MAX || max_uchar != UCHAR_MAX ||
           negative_fraction != 0 || min_int != INT_MIN || max_int != INT_MAX ||
           max_uint != UINT_MAX || min_long != LLONG_MIN || max_long != LLONG_MAX ||
           max_ulong != ULLONG_MAX ||
           (signed char)low != min_char || (signed char)high != max_char ||
           (unsigned char)umax != max_uchar || (unsigned int)fraction != negative_fraction ||
           (int)ilow != min_int || (int)ihigh != max_int || (unsigned int)uhigh != max_uint ||
           (long long)llow != min_long || (long long)lhigh != max_long ||
           (unsigned long long)ulhigh != max_ulong;
}
