/* An SD card that does not give its bytes: what is asked for again, and when,
 * and what the player is told (nds_card_errors.c). */
#ifndef NDS_CARD_ERRORS_H
#define NDS_CARD_ERRORS_H

#include <stdint.h>

/* Places of the ROM that were refused and are not forgotten yet: 0 on a card
 * that is well, and every question below ends there. */
extern volatile uint32_t gNdsCardPlaces;
/* Not 0: a scene has not shown a picture of its own yet, or the line is on the
 * lower screen. */
extern volatile uint32_t gNdsCardBusy;
/* How often the card has refused something. */
extern volatile uint32_t gNdsCardRefusals;
/* What the player reads; at most 32 columns. */
#define NDS_CARD_LINE "CARD READ ERROR: CHECK CARD/ROM"
/* Not 0 around a read that a loading scene can do without. */
extern uint32_t gNdsCardOptional;

uint32_t ndsCardPlaceRests(uint32_t offset, uint32_t bytes);
uint32_t ndsCardPlaceKnown(uint32_t offset, uint32_t bytes);
void ndsCardPlaceGave(uint32_t offset, uint32_t bytes);
void ndsCardPicture(void);

/* These bytes were refused and their pause is not over: a read that nobody
 * waits for is not sent. */
static inline uint32_t ndsCardRests(uint32_t offset, uint32_t bytes)
{
    return (gNdsCardPlaces != 0u) ? ndsCardPlaceRests(offset, bytes) : 0u;
}

/* These bytes were refused before, whether or not their pause is over: nothing
 * is thrown away to make room for them. */
static inline uint32_t ndsCardSuspects(uint32_t offset, uint32_t bytes)
{
    return (gNdsCardPlaces != 0u) ? ndsCardPlaceKnown(offset, bytes) : 0u;
}

/* These bytes came. */
static inline void ndsCardGave(uint32_t offset, uint32_t bytes)
{
    if (gNdsCardPlaces != 0u)
    {
        ndsCardPlaceGave(offset, bytes);
    }
}

/* The scene has presented a picture of its own. */
static inline void ndsCardPictureShown(void)
{
    if (gNdsCardBusy != 0u)
    {
        ndsCardPicture();
    }
}

/* How often a read that the game waits for may ask for these bytes; 0: it fails
 * at once. */
uint32_t ndsCardTries(uint32_t offset, uint32_t bytes);
/* The card refused them. `took`: how long the game stood still for it, in
 * tickGetCount units; 0 if nobody waited. */
void ndsCardRefused(uint32_t offset, uint32_t bytes, uint32_t took);
/* A scene begins to load. */
void ndsCardSceneLoads(void);
/* A read failed for good. A scene that loads cannot go on without it: tells the
 * player, waits a second, and says 1 (ask again). 0: go on without it. */
uint32_t ndsCardWaitForFile(void);
/* A file that was read holds what cannot be used: tells the player and stays. */
void ndsCardStop(void) __attribute__((noreturn));
/* A file is not what was built: it is read once more, and from the card, not
 * from what was read ahead or kept of it (nds_audio_storage.c). */
void ndsAudioStorageForget(void);
/* A file was read twice and is not what was built: a scene that loads ends here
 * (ndsCardStop), any other goes on without it, and the player is told. */
void ndsCardWrong(void);
/* The line on the lower screen: now, and for some seconds from the next picture. */
void ndsCardNotice(void);

#endif
