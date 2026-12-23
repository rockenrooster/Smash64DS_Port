/* The sum of a file's words, and the N64's words turned to ours with it
 * (nds_word_sum.h). Some 700 KB go through here while a match loads: four words at
 * a time, so that a cache line comes and goes in bursts. */

#include <nds/nds_word_sum.h>

#if defined(__arm__)
#define NDS_WORD_SUM_ARM __attribute__((target("arm")))
#else
#define NDS_WORD_SUM_ARM
#endif

NDS_WORD_SUM_ARM uint64_t ndsWordSumAdd(uint64_t sum, const void *words, uint32_t count)
{
    const uint32_t *at = words;
    uint32_t a = (uint32_t)sum;
    uint32_t b = (uint32_t)(sum >> 32);

#if defined(__arm__)
    for (; count >= 4u; count -= 4u)
    {
        __asm__ volatile(
            "ldmia %0!, {r3, r4, r5, r6}\n\t"
            "add   %1, %1, r3\n\t"
            "add   %2, %2, %1\n\t"
            "add   %1, %1, r4\n\t"
            "add   %2, %2, %1\n\t"
            "add   %1, %1, r5\n\t"
            "add   %2, %2, %1\n\t"
            "add   %1, %1, r6\n\t"
            "add   %2, %2, %1"
            : "+r"(at), "+r"(a), "+r"(b) : : "r3", "r4", "r5", "r6", "memory");
    }
#endif
    for (; count != 0u; count--)
    {
        a += *at++;
        b += a;
    }
    return ((uint64_t)b << 32) | a;
}

/* r3 to r6 turned round in place, one by one, and added up. */
#define NDS_WORD_SUM_TURN(word_) \
            "eor   ip, " word_ ", " word_ ", ror #16\n\t" \
            "bic   ip, ip, #0x00ff0000\n\t" \
            "mov   " word_ ", " word_ ", ror #8\n\t" \
            "eor   " word_ ", " word_ ", ip, lsr #8\n\t" \
            "add   %1, %1, " word_ "\n\t" \
            "add   %2, %2, %1\n\t"

NDS_WORD_SUM_ARM uint64_t ndsWordSumTurn(uint64_t sum, void *words, uint32_t count)
{
    uint8_t *at = words;
    uint32_t a = (uint32_t)sum;
    uint32_t b = (uint32_t)(sum >> 32);

#if defined(__arm__)
    if ((((uintptr_t)at) & 3u) == 0u)
    {
        for (; count >= 4u; count -= 4u)
        {
            __asm__ volatile(
                "ldmia %0, {r3, r4, r5, r6}\n\t"
                NDS_WORD_SUM_TURN("r3")
                NDS_WORD_SUM_TURN("r4")
                NDS_WORD_SUM_TURN("r5")
                NDS_WORD_SUM_TURN("r6")
                "stmia %0!, {r3, r4, r5, r6}"
                : "+r"(at), "+r"(a), "+r"(b) : : "r3", "r4", "r5", "r6", "ip", "memory");
        }
    }
#endif
    for (; count != 0u; count--, at += 4u)
    {
        const uint32_t word = ((uint32_t)at[0] << 24) | ((uint32_t)at[1] << 16) |
                              ((uint32_t)at[2] << 8) | at[3];

        at[0] = (uint8_t)word;
        at[1] = (uint8_t)(word >> 8);
        at[2] = (uint8_t)(word >> 16);
        at[3] = (uint8_t)(word >> 24);
        a += word;
        b += a;
    }
    return ((uint64_t)b << 32) | a;
}
