#include <stdatomic.h>
#include <stdint.h>
#include <stddef.h>
#include <threads.h>

struct small { const uint32_t key; uint32_t check; };
struct large { const uint64_t key; uint64_t check; uint64_t extra; };
/* The compare-exchange cases compare fully initialized, padding-free values. */
_Static_assert(sizeof(struct small) == 8 && offsetof(struct small, check) == 4, "small layout");
_Static_assert(sizeof(struct large) == 24 && offsetof(struct large, check) == 8 &&
               offsetof(struct large, extra) == 16, "large layout");
static _Atomic(struct small) small;
static _Atomic(struct large) large;
static atomic_int go = ATOMIC_VAR_INIT(0);

enum { ROUNDS = 8000 };
static int writer(void *unused)
{
    (void)unused;
    while (!atomic_load_explicit(&go, memory_order_acquire)) thrd_yield();
    for (unsigned i=1; i<=ROUNDS; ++i) {
        struct small a={i, i ^ UINT32_C(0xa55a5aa5)};
        struct large b={i, ~(uint64_t)i, (uint64_t)i ^ UINT64_C(0x96a539c37e80bd1f)};
        atomic_store_explicit(&small,a,memory_order_relaxed);
        atomic_store_explicit(&large,b,memory_order_relaxed);
    }
    return 0;
}
static int reader(void *unused)
{
    (void)unused;
    const volatile _Atomic(struct small) *a=&small;
    const volatile _Atomic(struct large) *b=&large;
    while (!atomic_load_explicit(&go, memory_order_acquire)) thrd_yield();
    for (unsigned i=0; i<ROUNDS; ++i) {
        struct small x=atomic_load_explicit(a,memory_order_relaxed);
        struct large y=atomic_load_explicit(b,memory_order_relaxed);
        if (x.check != (x.key ^ UINT32_C(0xa55a5aa5)) ||
            y.check != ~y.key || y.extra != (y.key ^ UINT64_C(0x96a539c37e80bd1f))) return 1;
    }
    return 0;
}
int main(void)
{
    struct small z=atomic_load(&small);
    struct large zz=atomic_load(&large);
    if(z.key || z.check || zz.key || zz.check || zz.extra) return 1;
    struct small first={0, UINT32_C(0xa55a5aa5)};
    struct large first_big={0, UINT64_MAX, UINT64_C(0x96a539c37e80bd1f)};
    atomic_init(&small, first);
    atomic_init(&large, first_big);
    struct small new_small={1, UINT32_C(0xa55a5aa4)};
    struct small old=atomic_exchange(&small,new_small);
    if(old.key || old.check!=UINT32_C(0xa55a5aa5)) return 2;
    struct small expected={1,UINT32_C(0xa55a5aa4)};
    if(!atomic_compare_exchange_strong(&small,&expected,first)) return 3;
    struct large new_big={1, UINT64_MAX-1, UINT64_C(0x96a539c37e80bd1e)};
    struct large old_big=atomic_exchange(&large,new_big);
    if(old_big.key || old_big.check!=UINT64_MAX || old_big.extra!=UINT64_C(0x96a539c37e80bd1f)) return 4;
    struct large expected_big={1,UINT64_MAX-1,UINT64_C(0x96a539c37e80bd1e)};
    if(!atomic_compare_exchange_strong(&large,&expected_big,first_big)) return 5;
    if (!atomic_is_lock_free((const volatile _Atomic(struct small) *)&small)) return 6;
    if (atomic_is_lock_free((const volatile _Atomic(struct large) *)&large)) return 7;
    thrd_t a,b,c;
    if(thrd_create(&a,writer,0)!=thrd_success || thrd_create(&b,reader,0)!=thrd_success ||
       thrd_create(&c,reader,0)!=thrd_success) return 8;
    atomic_store_explicit(&go,1,memory_order_release);
    int x,y,zr;
    if(thrd_join(a,&x)!=thrd_success || thrd_join(b,&y)!=thrd_success ||
       thrd_join(c,&zr)!=thrd_success || x || y || zr) return 9;
    return 0;
}
