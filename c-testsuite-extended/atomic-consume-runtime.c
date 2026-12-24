#include <stdatomic.h>
#include <threads.h>

enum { rounds = 2000 };
struct leaf { int value, inverse; };
struct node { struct leaf *child; int index; };
static struct leaf leaves[2];
static struct node nodes[2];
static _Atomic(struct node *) published;
static atomic_int acknowledged;

static int consume(void *unused)
{
    int method = *(int *)unused;
    int failed = 0;
    for (int i = 1; i <= rounds; ++i) {
        struct node *p;
        do {
            if (!method) {
                p = atomic_load_explicit(&published, memory_order_consume);
            } else {
                p = 0;
                if (method == 1)
                    (void)atomic_compare_exchange_strong_explicit(
                        &published, &p, 0, memory_order_acquire, memory_order_consume);
                else
                    (void)atomic_compare_exchange_weak_explicit(
                        &published, &p, 0, memory_order_acquire, memory_order_consume);
            }
            if (p != &nodes[i & 1]) thrd_yield();
        } while (p != &nodes[i & 1]);
        /* Both the node and its child are reached through the consumed value. */
        struct leaf *child = p->child;
        if (p->index != i || child->value != i || child->inverse != ~i) failed = 1;
        atomic_store_explicit(&acknowledged, i, memory_order_release);
    }
    return failed;
}

static int run(int method)
{
    atomic_init(&published, 0);
    atomic_init(&acknowledged, 0);
    thrd_t worker;
    if (thrd_create(&worker, consume, &method) != thrd_success) return 1;
    for (int i = 1; i <= rounds; ++i) {
        while (atomic_load_explicit(&acknowledged, memory_order_acquire) != i - 1)
            thrd_yield();
        struct node *p = &nodes[i & 1];
        struct leaf *child = &leaves[i & 1];
        child->value = i;
        child->inverse = ~i;
        p->child = child;
        p->index = i;
        atomic_store_explicit(&published, p, memory_order_release);
    }
    int result;
    return thrd_join(worker, &result) != thrd_success || result;
}

int main(void)
{
    return run(0) || run(1) || run(2);
}
