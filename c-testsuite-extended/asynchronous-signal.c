#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>

static volatile sig_atomic_t received;
static volatile sig_atomic_t failed;
static atomic_int count = ATOMIC_VAR_INIT(0);
static atomic_flag guard = ATOMIC_FLAG_INIT;

static void handler(int number)
{
    if (number != SIGINT || atomic_flag_test_and_set_explicit(&guard, memory_order_acquire)) {
        failed = 1;
    } else {
        atomic_fetch_add_explicit(&count, 1, memory_order_relaxed);
        atomic_flag_clear_explicit(&guard, memory_order_release);
    }
    atomic_signal_fence(memory_order_release);
    received = 1;
}

int main(void)
{
    if (!atomic_is_lock_free(&count)) return 1;
    for (int i = 1; i <= 8; ++i) {
        received = 0;
        if (signal(SIGINT, handler) == SIG_ERR) return 2;
        if (puts("ready") < 0 || fflush(stdout)) return 3;
        while (!received)
            atomic_signal_fence(memory_order_acquire);
        if (failed || atomic_load_explicit(&count, memory_order_relaxed) != i) return 4;
    }
    return 0;
}
