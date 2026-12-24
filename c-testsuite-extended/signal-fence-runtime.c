#include <signal.h>
#include <stdatomic.h>

static atomic_int payload = ATOMIC_VAR_INIT(0);
static volatile sig_atomic_t received;

static void handler(int number)
{
    atomic_signal_fence(memory_order_acquire);
    if (number == SIGTERM)
        received = atomic_load_explicit(&payload, memory_order_relaxed);
}

static atomic_uint counter = ATOMIC_VAR_INIT(0);
static atomic_flag guard = ATOMIC_FLAG_INIT;
static volatile sig_atomic_t failed;

static void rmw_handler(int number)
{
    if (number != SIGTERM || atomic_flag_test_and_set_explicit(&guard, memory_order_acquire)) {
        failed = 1;
        return;
    }
    unsigned before = atomic_fetch_add_explicit(&counter, 1, memory_order_relaxed);
    unsigned expected = before + 1;
    if (!atomic_compare_exchange_strong_explicit(&counter, &expected, before + 2,
            memory_order_release, memory_order_relaxed)) failed = 1;
    atomic_signal_fence(memory_order_release);
    atomic_flag_clear_explicit(&guard, memory_order_release);
}

static int check_rmw_handler(void)
{
    if (!atomic_is_lock_free(&counter)) return 1;
    void (*previous)(int) = signal(SIGTERM, rmw_handler);
    if (previous == SIG_ERR) return 2;
    for (unsigned i = 0; i < 100; ++i) {
        /* C permits signal() to reset the disposition on delivery. */
        if (signal(SIGTERM, rmw_handler) == SIG_ERR || raise(SIGTERM)) return 3;
        atomic_signal_fence(memory_order_acquire);
        if (failed || atomic_load_explicit(&counter, memory_order_relaxed) != 2 * (i + 1)) return 4;
    }
    return signal(SIGTERM, previous) == SIG_ERR;
}

int main(void)
{
    if (!atomic_is_lock_free(&payload)) return 1;
    void (*previous)(int) = signal(SIGTERM, handler);
    if (previous == SIG_ERR) return 2;
    atomic_store_explicit(&payload, 37, memory_order_relaxed);
    atomic_signal_fence(memory_order_release);
    if (raise(SIGTERM)) return 3;
    int ok = received == 37;
    if (signal(SIGTERM, previous) == SIG_ERR) return 4;
    return !ok || check_rmw_handler();
}
