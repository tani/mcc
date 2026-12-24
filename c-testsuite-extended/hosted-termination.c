#include <stdlib.h>

static int order;
static int repeated;
static void unexpected(void) { _Exit(90); }
static void check(void) { if (order != 321 || repeated != 28) _Exit(91); }
static void mark(void) { if (order != 321) _Exit(92); ++repeated; }
static void first(void) { order = order * 10 + 1; }
static void second(void) { order = order * 10 + 2; }
static void third(void) { order = order * 10 + 3; }

int main(int argc, char **argv)
{
    int quick = argc > 1 && argv[1][0] == 'q';
    if (quick) {
        if (atexit(unexpected) || at_quick_exit(check)) return 1;
        for (int i = 0; i < 28; ++i)
            if (at_quick_exit(mark)) return 1;
        if (at_quick_exit(first) ||
            at_quick_exit(second) || at_quick_exit(third)) return 1;
        quick_exit(23);
    }
    if (at_quick_exit(unexpected) || atexit(check)) return 2;
    for (int i = 0; i < 28; ++i)
        if (atexit(mark)) return 2;
    if (atexit(first) ||
        atexit(second) || atexit(third)) return 2;
    exit(17);
}
