#include "types.h"
#include "fp-round.h"
#include "../int128_float.h"

_Noreturn void abort(void);

int __popcountdi2(uint64_t);
void __mcc_int128_binary(Integer128 *, const Integer128 *, const Integer128 *, unsigned, bool);
void __mcc_int128_to_float(void *, const Integer128 *, unsigned, bool);
void __mcc_int128_from_float(Integer128 *, const void *, unsigned, bool);

int __popcountdi2(uint64_t value)
{
    int count = 0;
    for (; value; value &= value - 1)
        count++;
    return count;
}

void __mcc_int128_binary(Integer128 *out, const Integer128 *a, const Integer128 *b,
                         unsigned op, bool uns)
{
    if ((op == WIDE_DIV || op == WIDE_REM) && !wide_nonzero(*b))
        abort();
    *out = wide_binary(*a, *b, (WideOperation)op, uns);
}

void __mcc_int128_to_float(void *out, const Integer128 *a, unsigned format, bool uns)
{
    unsigned flags = 0;
    Integer128 bits = round_wide_float_bits(*a, format, uns, fp_rounding_mode(), &flags);
    memcpy(out, &bits, format >= 10 ? 16 : format);
    if (flags)
        mcc_raise_fp(flags);
}

void __mcc_int128_from_float(Integer128 *out, const void *a, unsigned format, bool uns)
{
    Integer128 bits = {0, 0};
    memcpy(&bits, a, format);
    wide_integer_bits(bits, format, uns, out);
}
