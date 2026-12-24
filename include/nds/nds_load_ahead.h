/* A load's files, read ahead of it by the ARM7 while this CPU works on the
 * last ones (src/nds/nds_load_ahead.c). */
#ifndef NDS_LOAD_AHEAD_H
#define NDS_LOAD_AHEAD_H

#include <stdint.h>

/* Whose list it is, as loads.bin files it (scripts/nds_load_lists.py): what
 * every load of a scene reads, what a stage adds, and what a fighter does, one
 * of the game's own kinds or a content; and what one of those kinds has loaded
 * besides when at most two different fighters are there: motions
 * (ndsAnimCacheRosterIsPair). */
#define NDS_LOAD_AHEAD_SCENE(kind_) (0x100u + (uint32_t)(kind_))
#define NDS_LOAD_AHEAD_STAGE(gkind_) (0x200u + (uint32_t)(gkind_))
#define NDS_LOAD_AHEAD_KIND(fkind_) (0x300u + (uint32_t)(fkind_))
#define NDS_LOAD_AHEAD_CONTENT(content_) (0x400u + (uint32_t)(content_))
#define NDS_LOAD_AHEAD_PAIR(fkind_) (0x500u + (uint32_t)(fkind_))
/* A scene, a stage, four fighters, each of them in a pair. */
#define NDS_LOAD_AHEAD_KEYS 10u

/* A load begins: the lists of these, a key that is there twice only once. */
void ndsLoadAheadBegin(const uint16_t *keys, uint32_t count);
/* It is over, or its bytes are needed: when this returns, the ARM7 writes no
 * more of them. Any time, and with nothing begun. */
void ndsLoadAheadEnd(void);
/* The card's own reads (nds_audio_storage.c). How many of these bytes were
 * there; 0: they have to be asked for. */
uint32_t ndsLoadAheadTake(uint32_t offset, void *to, uint32_t bytes);
/* How many of these are not: up to where the buffer has them again. */
uint32_t ndsLoadAheadMissing(uint32_t offset, uint32_t bytes);

/* The buffer's memory: the top of the general heap, lent
 * (src/import/battleship_sys_malloc.c). `yield` gives back what lies below its
 * argument and says where the rest begins, NULL if there is none. */
void *ndsTaskmanElasticTopLend(uint32_t bytes, uint32_t keep,
                               uint8_t *(*yield)(uint8_t *need_top));
void ndsTaskmanElasticTopReturn(void);
#if NDS_LOWER_PICTURE
/* So many of the heap's bytes that nobody has, on a line of the cache: a file goes by
 * way of them. Only until the next allocation; NULL: there are not so many. */
void *ndsTaskmanFreeBytes(uint32_t bytes);
#endif

#endif
