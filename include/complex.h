#ifndef MCC_COMPLEX_H
#define MCC_COMPLEX_H

#define complex _Complex
#define _Complex_I (__mcc_complex(0.0f, 1.0f))
#undef I
#define I _Complex_I

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define CMPLX(real, imaginary) __mcc_complex((double)(real), (double)(imaginary))
#define CMPLXF(real, imaginary) __mcc_complex((float)(real), (float)(imaginary))
#define CMPLXL(real, imaginary) __mcc_complex((long double)(real), (long double)(imaginary))
#endif

#define __MCC_DECLARE_COMPLEX(type, suffix)                  \
    type complex cacos##suffix(type complex);                \
    type complex casin##suffix(type complex);                \
    type complex catan##suffix(type complex);                \
    type complex ccos##suffix(type complex);                 \
    type complex csin##suffix(type complex);                 \
    type complex ctan##suffix(type complex);                 \
    type complex cacosh##suffix(type complex);               \
    type complex casinh##suffix(type complex);               \
    type complex catanh##suffix(type complex);               \
    type complex ccosh##suffix(type complex);                \
    type complex csinh##suffix(type complex);                \
    type complex ctanh##suffix(type complex);                \
    type complex cexp##suffix(type complex);                 \
    type complex clog##suffix(type complex);                 \
    type complex cpow##suffix(type complex, type complex);   \
    type complex csqrt##suffix(type complex);                \
    type complex conj##suffix(type complex);                 \
    type complex cproj##suffix(type complex);                \
    type cabs##suffix(type complex);                        \
    type carg##suffix(type complex);                        \
    type cimag##suffix(type complex);                       \
    type creal##suffix(type complex)

__MCC_DECLARE_COMPLEX(double, );
__MCC_DECLARE_COMPLEX(float, f);
__MCC_DECLARE_COMPLEX(long double, l);

#undef __MCC_DECLARE_COMPLEX

#endif
