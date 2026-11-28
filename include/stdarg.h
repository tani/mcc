#ifndef MCC_GNUC_VA_LIST
#define MCC_GNUC_VA_LIST
typedef __mcc_va_list __gnuc_va_list;
#endif

#ifdef __need___va_list
#undef __need___va_list
#elif !defined(MCC_STDARG_H)
#define MCC_STDARG_H

typedef __gnuc_va_list va_list;
#define va_start(ap, last) __mcc_va_start(ap, last)
#define va_arg(ap, type) __mcc_va_arg(ap, type)
#define va_end(ap) __mcc_va_end(ap)
#define va_copy(dest, src) __mcc_va_copy(dest, src)

#endif
