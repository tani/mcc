#include <complex.h>
#include <tgmath.h>

/* Integer arguments select double; complex arguments select the complex
   function with the widest corresponding real type. */
#define CHECK(a, b, expected_type) do { \
    _Static_assert(_Generic(pow((a), (b)), expected_type: 1, default: 0), \
                   "pow result type: " #a ", " #b); \
    int left_calls = 0, right_calls = 0; \
    long double _Complex value = pow((++left_calls, (a)), (++right_calls, (b))); \
    if (left_calls != 1 || right_calls != 1 || \
        creall(value) != 1.0L || cimagl(value) != 0.0L) return 1; \
} while (0)

#define ROW(a, integer_type, float_type, double_type, long_type, \
            float_complex_type, double_complex_type, long_complex_type) do { \
    CHECK(a, 1, integer_type); \
    CHECK(a, 1.0f, float_type); \
    CHECK(a, 1.0, double_type); \
    CHECK(a, 1.0L, long_type); \
    CHECK(a, (float _Complex)1, float_complex_type); \
    CHECK(a, (double _Complex)1, double_complex_type); \
    CHECK(a, (long double _Complex)1, long_complex_type); \
} while (0)

int main(void)
{
    ROW(1, double, double, double, long double,
        double _Complex, double _Complex, long double _Complex);
    ROW(1.0f, double, float, double, long double,
        float _Complex, double _Complex, long double _Complex);
    ROW(1.0, double, double, double, long double,
        double _Complex, double _Complex, long double _Complex);
    ROW(1.0L, long double, long double, long double, long double,
        long double _Complex, long double _Complex, long double _Complex);
    ROW((float _Complex)1, double _Complex, float _Complex, double _Complex, long double _Complex,
        float _Complex, double _Complex, long double _Complex);
    ROW((double _Complex)1, double _Complex, double _Complex, double _Complex, long double _Complex,
        double _Complex, double _Complex, long double _Complex);
    ROW((long double _Complex)1, long double _Complex, long double _Complex,
        long double _Complex, long double _Complex,
        long double _Complex, long double _Complex, long double _Complex);
    return 0;
}
