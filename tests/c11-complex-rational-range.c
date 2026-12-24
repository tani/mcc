#include <complex.h>
#include <fenv.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON
#pragma STDC CX_LIMITED_RANGE OFF

struct operands { uint64_t bits[4]; };
struct result { double components[4]; unsigned int flags[2]; };
_Static_assert(sizeof(struct result) == 40, "unexpected result layout");

int main(void)
{
    static const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    struct operands input;
    while (fread(&input, sizeof input, 1, stdin) == 1) {
        double parts[4];
        memcpy(parts, input.bits, sizeof parts);
        volatile double complex left = CMPLX(parts[0], parts[1]);
        volatile double complex right = CMPLX(parts[2], parts[3]);
        for (size_t i = 0; i < sizeof modes / sizeof *modes; ++i) {
            if (fesetround(modes[i])) return 3;
            if (feclearexcept(FE_ALL_EXCEPT)) return 4;
            double complex product = left * right;
            unsigned int product_flags = (unsigned int)fetestexcept(FE_INVALID | FE_DIVBYZERO);
            if (feclearexcept(FE_ALL_EXCEPT)) return 4;
            double complex quotient = left / right;
            unsigned int quotient_flags = (unsigned int)fetestexcept(FE_INVALID | FE_DIVBYZERO);
            struct result output = {{creal(product), cimag(product), creal(quotient), cimag(quotient)},
                                    {product_flags, quotient_flags}};
            if (fwrite(&output, sizeof output, 1, stdout) != 1) return 2;
        }
    }
    return ferror(stdin) != 0;
}
