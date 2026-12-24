/* P3 net session and lockstep (src/nds/net/nds_net_session.c).
 *
 * Every console runs the whole match from the same descriptor, seed and
 * input stream. A console records its own player's pad once a tick for a tick
 * a little ahead (gNdsNetDelay), broadcasts its recent records twice a tick,
 * and runs a tick only when it holds that tick's record for every human port
 * (docs/P3_Multiplayer/Smash64DS_Multiplayer_Plan.md sections 5-8). */
#ifndef NDS_NET_SESSION_H
#define NDS_NET_SESSION_H

#include <stdint.h>

#define NDS_NET_PORTS            4u
/* A console's input delay in ticks: it starts at the least, 17 ms, and is each
 * console's own affair ("This console's input delay", nds_net_session.c). */
#define NDS_NET_DELAY_LEAST      1u
#define NDS_NET_DELAY_MOST       4u
extern volatile uint32_t gNdsNetDelay;

/* Session state (gNdsNetSessionState). */
#define NDS_NET_SESSION_OFF      0u
#define NDS_NET_SESSION_RUNNING  2u   /* a lockstep match is in progress */
#define NDS_NET_SESSION_ABORTED  4u

/* The host's port in a lockstep match, NDS_NET_PORTS otherwise. Every console
 * holds the same value, so a rule keyed on it stays in lockstep (only the
 * host can pause: battleship_ftmanager.c ndsFTManagerLowDetailOnly). */
uint32_t ndsNetSessionHostPort(void);

/* Leave lockstep after a match (the character select calls it when no room
 * is open, so a finished lab match does not gate the next offline battle). */
void ndsNetLockstepDisarm(void);

/* VS battle scene start (src/import/battleship_scvsbattle.c), before the
 * source's setup runs: installs the agreed seed once per match. */
void ndsNetBattleSceneStart(void);

/* THE MEMORY OF A WIRELESS MATCH (2026-12-24). The game's heap is what libc has left when
 * it starts, and that goes by the card: the map of where the ROM's pieces lie on it, what
 * reading its file system takes, a second card in a DSi. The source looks at the heap that
 * is left (ifCommonSetMaxNumGObj), so consoles with different heaps must not play on; the
 * first digest saw it, and two DS with different cards could not play together at all.
 * Now each says how much it has as it joins, START tells the least of all, in units of 256
 * bytes, and every console's battle takes that. `own`: this console's. */
#define NDS_NET_ARENA_SHIFT 8u
uint32_t ndsNetBattleArenaBytes(uint32_t own);
/* What a battle has left of it, for a load that goes by that (Sudden Death's letters).
 * `own`, what is free on this console, goes by its pictures: a fighter's spare list,
 * 17,680 bytes of the battle's heap, comes with the first picture that needs one, and a
 * console at 60 a second draws others than one at 30. With room for the letters on one
 * and not on another their heaps were 32 KB apart, which ends a match at the first
 * digest. So in a lockstep match it is what was free at the battle's own first digest,
 * the same on all, less what a battle takes after it. */
uint32_t ndsNetBattleHeapLeft(uint32_t own);

/* Battle loop seams (src/nds/nds_battle.c). */
void ndsNetBattleBegin(void);
void ndsNetBattleGate(void);                  /* blocks until the tick can run */
void ndsNetBattleInstallTick(void);           /* its pads, before it runs */
void ndsNetBattleTickDone(void);              /* it ran and the match goes on */
void ndsNetBattleEnd(void);
/* How many VBlanks more the next picture is shown, 0 or 1: this console is ahead
 * of the others ("In step", nds_net_session.c). Asked once a picture. */
uint32_t ndsNetBattleHold(void);


#endif
