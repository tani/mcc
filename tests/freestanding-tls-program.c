#include <stdint.h>
_Thread_local int initialized=19;
_Thread_local int zero;
_Alignas(64) _Thread_local unsigned char aligned[130]={5,7};
static _Thread_local long private_value=23;
extern _Thread_local int external_value;
extern _Thread_local unsigned char external_zero[200];
extern _Thread_local unsigned char external_aligned[3];
extern int check_external(int *, unsigned char *);
int test_thread_locals(void)
{
    if(initialized!=19 || zero || aligned[0]!=5 || aligned[1]!=7 || aligned[129] || private_value!=23) return 1;
    if ((uintptr_t)aligned % 64) return 2;
    if ((uintptr_t)external_aligned % 4096 || external_value != 41 ||
        external_zero[0] || external_zero[199] ||
        check_external(&external_value, external_zero)) return 3;
    initialized += 5; zero=7; aligned[129]=9; private_value++;
    return initialized!=24 || zero!=7 || aligned[129]!=9 || private_value!=24 ||
           external_value!=42 || external_zero[199]!=11 || external_aligned[2]!=29;
}
