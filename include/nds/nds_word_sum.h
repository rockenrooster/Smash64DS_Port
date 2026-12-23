/* Did a file come from the card as it was built? Whoever made it wrote the sum of
 * its 32-bit words into it (scripts/nds_word_sum.py), and whoever reads it adds
 * them up again.
 *
 * A running sum holds two: the sum of the words (its low half), and the sum of that
 * after every word (its high half), so that a word that changed, moved or fell out
 * shows. It starts at 0; ndsWordSumValue is what a file holds.
 *
 * 256 KB take 8 ms. FNV-1a over their bytes took 55. */
#ifndef NDS_WORD_SUM_H
#define NDS_WORD_SUM_H

#include <stdint.h>

/* `words` lies on a word's address. */
uint64_t ndsWordSumAdd(uint64_t sum, const void *words, uint32_t count);
/* The same for words of the N64's byte order, which are turned to ours in place. */
uint64_t ndsWordSumTurn(uint64_t sum, void *words, uint32_t count);

static inline uint64_t ndsWordSumOne(uint64_t sum, uint32_t word)
{
    const uint32_t a = (uint32_t)sum + word;

    return ((uint64_t)((uint32_t)(sum >> 32) + a) << 32) | a;
}

static inline uint32_t ndsWordSumValue(uint64_t sum)
{
    const uint32_t b = (uint32_t)(sum >> 32);

    return (uint32_t)sum ^ ((b << 7) | (b >> 25));
}

#endif
