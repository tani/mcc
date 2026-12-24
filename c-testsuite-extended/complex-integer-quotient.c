#include <complex.h>
#include <fenv.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC CX_LIMITED_RANGE OFF

/* Construct the dividend in integer arithmetic, independently of the complex
   implementation. Every expected component is an exactly representable int. */
#define DEFINE_CHECK(suffix, type, make, real, imag) \
static int check_##suffix(void) { \
    for (int x = -4; x <= 4; ++x) \
        for (int y = -4; y <= 4; ++y) \
            for (int u = -4; u <= 4; ++u) \
                for (int v = -4; v <= 4; ++v) { \
                    if (!u && !v) continue; \
                    volatile type ar = (type)(x * u - y * v); \
                    volatile type ai = (type)(x * v + y * u); \
                    volatile type br = (type)u, bi = (type)v; \
                    type complex result = make(ar, ai) / make(br, bi); \
                    if (real(result) != (type)x || imag(result) != (type)y) return 1; \
                } \
    return 0; \
}

DEFINE_CHECK(f, float, CMPLXF, crealf, cimagf)
DEFINE_CHECK(d, double, CMPLX, creal, cimag)
DEFINE_CHECK(l, long double, CMPLXL, creall, cimagl)

int main(void)
{
    fenv_t saved;
    if (fegetenv(&saved)) return 1;
    const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    int failed = 0;
    for (unsigned i = 0; i < sizeof modes / sizeof *modes; ++i) {
        if (fesetround(modes[i])) { failed = 2; break; }
        if (check_f()) { failed = 3; break; }
        if (check_d()) { failed = 4; break; }
        if (check_l()) { failed = 5; break; }
    }
    if (fesetenv(&saved)) return 6;
    return failed;
}
