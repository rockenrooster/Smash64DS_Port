/* What stands behind the lower screen's text and damage meters: a picture of the
 * game's own (src/nds/nds_lower_screen.c). NDS_LOWER_PICTURE=0 leaves it black. */
#ifndef NDS_LOWER_SCREEN_H
#define NDS_LOWER_SCREEN_H

#include <stdint.h>

/* Who has something on it that must be seen at once. */
#define NDS_LOWER_NOTICE_CARD 1u
#define NDS_LOWER_NOTICE_NET 2u
#define NDS_LOWER_NOTICE_ENGINE 4u      /* nds_gx_engine.c */

#if NDS_LOWER_PICTURE

/* Once, when the card can be read: the game's letters for the text. */
void ndsLowerScreenInit(void);
/* A scene is entered: the picture it has, if it has one. A battle's comes at the end of
 * its load, by its backdrop, and the Results' with theirs, which is the winner's colour
 * (its darkest is given as RGB555). */
void ndsLowerScreenEnterScene(uint32_t kind);
void ndsLowerScreenShowStage(void);
void ndsLowerScreenShowResults(uint32_t darkest);
/* A notice stands on it, or not any more: as dark as letters need it anywhere, and for
 * a card's error black. */
void ndsLowerScreenNotice(uint32_t who, uint32_t stands);
/* The tile of the card error's letter in this column: the program's own letter, as in
 * a report; `tile` where the text has those anyway. */
uint32_t ndsLowerScreenCardLetter(uint32_t column, uint32_t tile);
/* The colour of letters that are written there. */
#define NDS_LOWER_INK_WHITE 0u
#define NDS_LOWER_INK_SOFT 1u
#define NDS_LOWER_INK_PLAYER 2u         /* and the next three */
#define NDS_LOWER_INK_HEAD 4u           /* the third player's yellow */
void ndsLowerScreenInk(uint32_t row, uint32_t column, uint32_t count, uint32_t ink);
/* Black, and the letters that the program brings along where they were: for a
 * report, whatever has happened before. The next picture ends it. */
void ndsLowerScreenPlain(void);
/* The debug text has come or gone (gNdsDebugText, nds_platform.h). */
void ndsLowerScreenDebugText(void);
/* A playtest ROM's, to compare: with `turn` the picture goes off, or on again. TRUE: it
 * is off. */
uint32_t ndsLowerScreenPlaytestTurn(uint32_t turn);

#else

#define ndsLowerScreenInit() ((void)0)
#define ndsLowerScreenEnterScene(kind_) ((void)0)
#define ndsLowerScreenShowStage() ((void)0)
#define ndsLowerScreenShowResults(darkest_) ((void)0)
#define ndsLowerScreenNotice(who_, stands_) ((void)0)
#define ndsLowerScreenCardLetter(column_, tile_) (tile_)
#define ndsLowerScreenInk(row_, column_, count_, ink_) ((void)0)
#define ndsLowerScreenPlain() ((void)0)
#define ndsLowerScreenDebugText() ((void)0)

#endif

#endif
