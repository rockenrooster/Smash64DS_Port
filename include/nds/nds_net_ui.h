/* P3 wireless status on the lower screen (src/nds/net/nds_net_ui.c): text
 * lines and the lobby rows on the character and stage selects. */

#ifndef NDS_NET_UI_H
#define NDS_NET_UI_H

#include <stdint.h>

void ndsNetUiClear(void);
void ndsNetUiLine(uint32_t row, const char *fmt, ...);
/* A match's notices, in what its lower screen has free: between the card errors'
 * row (12, nds_card_errors.c) and the stocks and damage meters, whose sprites lie
 * over the text from row 18 on. */
#define NDS_NET_UI_MATCH_RADIO 13u      /* a diagnostic build's counters */
#define NDS_NET_UI_MATCH_NOTICE 14u
#define NDS_NET_UI_MATCH_HINT 16u       /* what START does */
/* Lobby rows on the character select and stage select; redraws on change. */
void ndsNetUiLobbyStatus(void);
void ndsNetUiLobbyReset(void);

#endif
