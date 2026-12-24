/* Test-only Linux static ELF startup. The program headers describe the
   initial TLS image; no TLS object is accessed before installing the pointer. */
#include <stddef.h>
#include <stdint.h>
struct program_header {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};
_Alignas(4096) static unsigned char region[32768];
extern int set_thread_pointer(void *);
extern int test_thread_locals(void);
int freestanding_start(uintptr_t *stack)
{
    uintptr_t argc = *stack++;
    stack += argc + 1;
    while (*stack++) {}
    const struct program_header *headers = 0;
    size_t count = 0, entry_size = 0;
    for (; stack[0]; stack += 2) {
        if (stack[0] == 3) headers = (const struct program_header *)stack[1];
        if (stack[0] == 4) entry_size = stack[1];
        if (stack[0] == 5) count = stack[1];
    }
    if (!headers || entry_size != sizeof *headers) return 101;
    const struct program_header *tls = 0;
    for (size_t i=0; i<count; ++i) if (headers[i].type == 7) tls=&headers[i];
    if (!tls || !tls->align || (tls->align & (tls->align - 1)) || tls->align > 4096 ||
        tls->filesz > tls->memsz || tls->memsz > 16384) return 102;
    if (tls->align < 4096) return 104;
    for (size_t i=0; i<sizeof region; ++i) region[i]=0xa5;
    size_t align = tls->align;
    size_t rounded = (tls->memsz + align - 1) & ~(align - 1);
#if defined(__aarch64__)
    unsigned char *tp = region;
    unsigned char *image = region + ((16 + align - 1) & ~(align - 1));
#else
    unsigned char *tp = region + rounded;
    unsigned char *image = region;
    *(void **)tp = tp;
#endif
    const unsigned char *initial = (const unsigned char *)tls->vaddr;
    for (size_t i=0; i<tls->filesz; ++i) image[i]=initial[i];
    for (size_t i=tls->filesz; i<tls->memsz; ++i) image[i]=0;
    if (set_thread_pointer(tp)) return 103;
    return test_thread_locals();
}
