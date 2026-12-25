/* P3 net session and deterministic input lockstep (include/nds/nds_net_session.h).
 *
 * WIRE FORMAT (protocol version 2, nds_net_internal.h). Every payload starts
 * with an 8-byte header: 'S', '6', version, kind, then the session id
 * (little-endian u32). Fields are serialized byte by byte; no struct is ever
 * sent as-is. This file owns INPUT (and the lab's HELLO/START); the lobby's
 * messages are nds_net_lobby.c's.
 *
 *   INPUT      twice a tick: port, record count, the tick the sender is at
 *              (its low 16 bits), first tick, its receive horizon for every
 *              port, its newest digest, and up to NDS_NET_INPUT_MAX records
 *              from first tick on
 *
 * A record is one tick of one port's pad: buttons (u16, source button bits),
 * stick x, stick y. Records are produced once and never rewritten; a
 * different value for an accepted (port, tick) is counted as a conflict and
 * ignored.
 *
 * LOCKSTEP. Ticks are what the consoles agree on. At the gate of tick t a
 * console samples its pad for tick t + gNdsNetDelay (the first ticks are
 * neutral on every console), broadcasts, then waits until it holds tick t
 * of every human port. How many ticks a console puts in a frame is its own
 * affair: in a lockstep match a tick computes the same whether or not a draw
 * follows it (gNdsBattleExactTicks, taskman_seam_battle_host.c), so one that
 * is short of time may show 30 frames a second while the others show 60.
 *
 * Every packet repeats all records a peer has not acknowledged. One goes out at
 * the gate and one behind the tick, some milliseconds later, and a record
 * travels gNdsNetDelay ticks before it is needed: a lost packet, or a dropout
 * shorter than that, costs nobody a wait. A wait runs no gameplay: the last
 * frame stays on screen and the radio keeps being serviced. It ends the moment
 * the record is in, not at the next retrace.
 *
 * After every second tick the net digest (the replay digest plus the battle
 * state's results fields, ndsNetDigest) is folded and carried by the next
 * INPUT packets; a different digest from a peer for the same tick is a desync
 * (gNdsNetDesyncBatch). When the battle ends, every console compares its
 * terminal tick's digest with every peer's before Results publish a winner
 * (ndsNetBattleEnd).
 *
 * LEAVING. A guest leaves a running match by holding START (START is the
 * host's alone otherwise, plan section 10); its LEAVE, like the host closing
 * the room, ends the match for everyone as NO CONTEST. */
#include <string.h>
#include <nds/bios.h>
#include <nds/interrupts.h>
#include <nds/input.h>
#include <nds/timers.h>

#include <PR/os.h>
#include <ssb_types.h>
#include <ft/fighter.h>
#include <gr/ground.h>
#include <it/item.h>
#include <sc/scene.h>
#include <sys/malloc.h>
#include <wp/weapon.h>

#include <nds/nds_battle.h>
#include <nds/nds_controller.h>
#include <nds/nds_match_config.h>
#include <nds/nds_net.h>
#include <nds/nds_net_link.h>
#include <nds/nds_net_lobby.h>
#include <nds/nds_net_session.h>
#include <nds/nds_freeze_diagnostics.h>
#include <nds/nds_platform.h>
#include <nds/nds_net_ui.h>

#include "nds_net_internal.h"

#define NDS_NET_RING_TICKS        256u      /* per port, power of two */
#define NDS_NET_INPUT_MAX         24u       /* records per INPUT packet */
#define NDS_NET_DIGEST_RING       64u       /* tick pairs, power of two */
/* A stall ends the match after 30 s without progress (owner, 2026-10-18:
 * recovering from a freeze or lag was unreliable; in the two-console harness
 * dropouts of 2-9 s and game freezes of 3-7 s all resumed in step, and the
 * old 10 s bound ended anything longer). Anyone waiting may leave sooner by
 * holding START (ndsNetHoldsLeave). */
#define NDS_NET_STALL_ABORT_VBLANKS (60u * 30u)
/* The first tick also absorbs the consoles' different battle load times. */
#define NDS_NET_STALL_ABORT_FIRST   (60u * 30u)
#define NDS_NET_STALL_NOTICE        20u
/* A record that is only a moment late costs that moment: for this many
 * VBlanks a wait looks for it every few scanlines, then once a VBlank. */
#define NDS_NET_STALL_FINE          3u
#define NDS_NET_STALL_LOOK_TICKS    8000u     /* cpuGetTiming: 0.24 ms */
/* The buttons a pad sample that makes no record hands to the next one. */
#define NDS_NET_TAP_KEYS (KEY_A | KEY_B | KEY_X | KEY_Y | KEY_L | KEY_R)
/* A guest leaves a running match by holding START this long. */
#define NDS_NET_LEAVE_HOLD_VBLANKS  (60u * 2u)
/* Battle end: how long to wait for the peers' terminal digests, how long to go
 * on sending ours for a peer that has not said it has everybody's, and how long
 * once all of them have. */
#define NDS_NET_TERMINAL_WAIT       (60u * 3u)
#define NDS_NET_TERMINAL_HOLD       (60u * 2u)
#define NDS_NET_TERMINAL_LINGER     12u
/* An INPUT packet's count byte: the records (up to NDS_NET_INPUT_MAX), "my
 * terminal digest is in this packet and I have compared everybody's", and "this
 * tick is overdue". */
#define NDS_NET_COUNT_MASK          0x3Fu
#define NDS_NET_COUNT_DONE          0x40u
#define NDS_NET_COUNT_OVERDUE_SHIFT 7u

extern void syTaskmanSetLoadScene(void);
extern SYMallocRegion gSYTaskmanGeneralHeap;

extern void syUtilsSetRandomSeed(s32 seed);
extern u32 ndsReplayDigestTick(void);
extern void ndsControllerMapKeys(u32 keys, u16 *button, s8 *stick_x, s8 *stick_y);
extern sb32 ftCommonSleepCheckIgnorePauseMenu(GObj *fighter_gobj);

volatile u32 gNdsNetSessionState;
volatile u32 gNdsNetLocalPort;
volatile u32 gNdsNetHumanMask;
volatile u32 gNdsNetBatch;
volatile u32 gNdsNetStallBatches;
volatile u32 gNdsNetStallVBlanks;
volatile u32 gNdsNetStallMaxVBlanks;
volatile u32 gNdsNetPacketsSent;
volatile u32 gNdsNetPacketsRecv;
volatile u32 gNdsNetPacketsBad;
volatile u32 gNdsNetRecordConflicts;
volatile u32 gNdsNetDigestCompares;
volatile u32 gNdsNetDesyncs;
volatile u32 gNdsNetDesyncBatch = 0xFFFFFFFFu;
volatile u32 gNdsNetAborted;
/* Ticks that found a record missing, and how long all of them waited
 * (cpuGetTiming ticks): most waits are shorter than a VBlank. */
volatile u32 gNdsNetWaits;
volatile u32 gNdsNetWaitTicks;

static u32 sNetSession;
static u32 sNetHostPort;
static u32 sNetArenaUnits;
static u32 sNetSetupFree;               /* of the heap, at the battle's first digest */
/* Records: one u32 per (port, tick): buttons | stick_x << 16 | stick_y << 24. */
static u32 sNetRecords[NDS_NET_PORTS][NDS_NET_RING_TICKS];
/* Next tick whose record this console does not hold, per port. */
static u32 sNetHave[NDS_NET_PORTS];
/* Per port: the receive horizon its owner last reported for our records. */
static u32 sNetPeerHaveMine[NDS_NET_PORTS];
static u32 sNetDigests[NDS_NET_DIGEST_RING];
static u32 sNetDigestValid[NDS_NET_DIGEST_RING];          /* pair + 1 */
static u32 sNetPeerDigests[NDS_NET_PORTS][NDS_NET_DIGEST_RING];
static u32 sNetPeerDigestValid[NDS_NET_PORTS][NDS_NET_DIGEST_RING];
static u32 sNetLastDigestPair = 0xFFFFFFFFu;
/* Digests are of tick pairs: pair n is folded after tick 2n + 1, or after the
 * terminal tick if that is one of the two. */
/* Per port: the last pair whose digest was compared with ours, + 1. */
static u32 sNetCompared[NDS_NET_PORTS];
/* Battle end: this console has compared every peer's terminal digest, and per
 * port the last digest its owner said the same with (pair + 1, digest). */
static u32 sNetDone;
static u32 sNetPeerDonePair[NDS_NET_PORTS];
static u32 sNetPeerDoneDigest[NDS_NET_PORTS];
static u32 sNetTick;                    /* the next tick to run */
/* VBlank count + 1 since a guest started holding START, 0 when released. */
static u32 sNetLeaveHeldSince;

static u32 ndsNetHeader(u8 *buf, u32 kind)
{
    return ndsNetHeaderWrite(buf, kind, sNetSession);
}

uint32_t ndsNetSessionHostPort(void)
{
    return (gNdsNetSessionState == NDS_NET_SESSION_RUNNING) ?
        sNetHostPort : NDS_NET_PORTS;
}

/* --- Records ------------------------------------------------------------- */

static void ndsNetStoreRecord(u32 port, u32 tick, u32 value)
{
    u32 *slot;

    if (port >= NDS_NET_PORTS)
        return;
    if (tick < sNetHave[port])
    {
        /* Already held: identical is a redundant copy, different a fault. */
        if (tick + NDS_NET_RING_TICKS > sNetHave[port] &&
            sNetRecords[port][tick & (NDS_NET_RING_TICKS - 1u)] != value)
            gNdsNetRecordConflicts++;
        return;
    }
    if (tick != sNetHave[port])
        return; /* a hole before it: the sender resends from our horizon */
    slot = &sNetRecords[port][tick & (NDS_NET_RING_TICKS - 1u)];
    *slot = value;
    sNetHave[port] = tick + 1u;
}

/* --- This console's input delay ------------------------------------------- *
 *
 * The pad is sampled for the tick gNdsNetDelay ahead. No peer needs to know
 * that number: it only waits for the record of the tick it has reached. So
 * each console keeps its own, as short as its link allows. It starts at the
 * least, and a peer's packets say how it does: the tick the peer is at, how many
 * of this console's records it holds, and whether its frame is late if the tick
 * does not begin now. A peer sends once at a gate and again at every VBlank it
 * still waits there. Most waits cost it nothing: 2 ms, or a VBlank that a frame
 * waiting in its queue covers (nds_platform.c). One that costs a frame, for a
 * record that went out at an earlier gate (its packets were lost, or came late),
 * counts, and two in ten seconds make the delay a tick longer. A record made
 * only just now is this console's pace, which no delay cures.
 * After a minute without one the delay tries a tick less; the time doubles
 * with every rise, so that a poor link settles, and the room's next match
 * begins with what this one has found. */
#define NDS_NET_DELAY_LATE_MAX      2u
#define NDS_NET_DELAY_LATE_TICKS    600u
#define NDS_NET_DELAY_CALM_TICKS    3600u
#define NDS_NET_DELAY_RISES_MAX     6u

volatile u32 gNdsNetDelay = NDS_NET_DELAY_LEAST;
volatile u32 gNdsNetDelayRises;         /* in this room, NDS_NET_DELAY_RISES_MAX at most */
static struct
{
    u32 late;           /* frames our records cost a peer since late_from */
    u32 late_from;
    u32 late_tick;      /* the last one's tick + 1 */
    u32 calm_from;      /* the last late frame, or change of the delay */
    u32 keys;           /* buttons of a pad sample that made no record */
} sNetDelay;
#if NDS_NET_LAB_LOBBY
volatile u32 gNdsNetLabDelay __attribute__((used)); /* poke: a fixed delay */
#endif

static void ndsNetDelayNewRoom(void)
{
    gNdsNetDelay = NDS_NET_DELAY_LEAST;
    gNdsNetDelayRises = 0u;
}

static void ndsNetDelayBegin(void)
{
    memset(&sNetDelay, 0, sizeof(sNetDelay));
}

/* A peer was at the gate of tick `at`, held our records below `have`, and its
 * frame was `overdue`. */
static void ndsNetDelayHeard(u32 at, u32 have, u32 overdue)
{
    if ((overdue == 0u) || (have > at) ||
        (sNetHave[gNdsNetLocalPort] <= at + 1u) ||
        (sNetDelay.late_tick == at + 1u))
        return;
    sNetDelay.late_tick = at + 1u;
    sNetDelay.calm_from = sNetTick;
    if ((at - sNetDelay.late_from) > NDS_NET_DELAY_LATE_TICKS)
    {
        sNetDelay.late_from = at;
        sNetDelay.late = 0u;
    }
    sNetDelay.late++;
}

/* Once a gate, before the pad's record. */
static void ndsNetDelayAdapt(void)
{
#if NDS_NET_LAB_LOBBY
    if (gNdsNetLabDelay != 0u)
    {
        gNdsNetDelay = gNdsNetLabDelay;
        return;
    }
#endif
    if ((sNetDelay.late >= NDS_NET_DELAY_LATE_MAX) &&
        (gNdsNetDelay < NDS_NET_DELAY_MOST))
    {
        gNdsNetDelay++;
        if (gNdsNetDelayRises < NDS_NET_DELAY_RISES_MAX)
            gNdsNetDelayRises++;
        sNetDelay.late = 0u;
        /* The longer delay reaches the peers only now. */
        sNetDelay.late_from = sNetTick;
        sNetDelay.calm_from = sNetTick;
    }
    else if ((gNdsNetDelay > NDS_NET_DELAY_LEAST) &&
             ((sNetTick - sNetDelay.calm_from) >=
              (NDS_NET_DELAY_CALM_TICKS << (gNdsNetDelayRises - 1u))))
    {
        gNdsNetDelay--;
        sNetDelay.calm_from = sNetTick;
    }
}

/* --- In step ------------------------------------------------------------- *
 *
 * The console that loads faster is at the first tick first and waits there for the
 * others' records. From then on it was as far ahead of them as the input delay lets
 * it, found the next record missing at every gate, and so had half of a frame's time
 * less than they (two linked consoles, 2026-12-23: 4,049 of 4,086 gates, 7 ms each);
 * and a lost packet always cost it a wait.
 * Every packet says which tick its sender is at. One that is two ticks or more ahead
 * of the slowest at every gate of a fifth of a second shows one picture a VBlank
 * longer (ndsNetBattleHold), and again while it still is. Then the others' records
 * are here before it needs them. A smaller lead is left alone, so that two consoles
 * never take turns at it. */
#define NDS_NET_LEAD_TICKS          2u
#define NDS_NET_LEAD_GATES          12u

volatile u32 gNdsNetHolds;              /* this match */
/* Per port: the latest tick its owner was at, as its packets say. */
static u32 sNetPeerTick[NDS_NET_PORTS];
static u32 sNetLeadLeast;               /* over the gates counted so far */
static u32 sNetLeadGates;
static u32 sNetHold;

static void ndsNetLeadBegin(void)
{
    memset(sNetPeerTick, 0, sizeof(sNetPeerTick));
    sNetLeadLeast = 0xFFFFFFFFu;
    sNetLeadGates = 0u;
    sNetHold = 0u;
    gNdsNetHolds = 0u;
}

/* Once a gate, behind the packets that have come. */
static void ndsNetLeadNote(void)
{
    u32 lead = 0u;
    u32 p;

    /* (The first ticks need nobody's records.) */
    if (sNetTick < NDS_NET_DELAY_LEAST)
        return;
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if ((p != gNdsNetLocalPort) && (((gNdsNetHumanMask >> p) & 1u) != 0u) &&
            (sNetTick > sNetPeerTick[p]) && ((sNetTick - sNetPeerTick[p]) > lead))
            lead = sNetTick - sNetPeerTick[p];
    }
    if (lead < sNetLeadLeast)
        sNetLeadLeast = lead;
    if (++sNetLeadGates < NDS_NET_LEAD_GATES)
        return;
    if (sNetLeadLeast >= NDS_NET_LEAD_TICKS)
    {
        sNetHold = 1u;
        gNdsNetHolds++;
    }
    sNetLeadLeast = 0xFFFFFFFFu;
    sNetLeadGates = 0u;
}

u32 ndsNetBattleHold(void)
{
    const u32 hold = sNetHold;

    sNetHold = 0u;
    return hold;
}

/* --- INPUT packets ------------------------------------------------------- */

static void ndsNetSendInput(void)
{
    u8 buf[NDS_NET_MAX_PAYLOAD];
    const u32 me = gNdsNetLocalPort;
    u32 first = sNetHave[me];
    u32 count;
    u32 n;
    u32 p;

    /* Resend from the oldest horizon any human peer has reported. */
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if (p != me && ((gNdsNetHumanMask >> p) & 1u) != 0u &&
            sNetPeerHaveMine[p] < first)
            first = sNetPeerHaveMine[p];
    }
    if (sNetHave[me] - first > NDS_NET_RING_TICKS)
        first = sNetHave[me] - NDS_NET_RING_TICKS;
    count = sNetHave[me] - first;
    if (count > NDS_NET_INPUT_MAX)
        count = NDS_NET_INPUT_MAX;

    n = ndsNetHeader(buf, NDS_NET_KIND_INPUT);
    buf[n++] = (u8)me;
    buf[n++] = (u8)(count | ((sNetDone != 0u) ? NDS_NET_COUNT_DONE : 0u) |
                    (ndsHostBattleTickOverdue() << NDS_NET_COUNT_OVERDUE_SHIFT));
    buf[n++] = (u8)sNetTick;
    buf[n++] = (u8)(sNetTick >> 8);
    ndsNetPut32(buf + n, first);
    n += 4u;
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        ndsNetPut32(buf + n, sNetHave[p]);
        n += 4u;
    }
    ndsNetPut32(buf + n, sNetLastDigestPair);
    n += 4u;
    ndsNetPut32(buf + n, (sNetLastDigestPair != 0xFFFFFFFFu) ?
                sNetDigests[sNetLastDigestPair & (NDS_NET_DIGEST_RING - 1u)] : 0u);
    n += 4u;
    for (p = 0u; p < count; p++)
    {
        ndsNetPut32(buf + n, sNetRecords[me][(first + p) & (NDS_NET_RING_TICKS - 1u)]);
        n += 4u;
    }
    if (ndsNetLinkSendPacket(buf, n) == NDS_NET_OK)
        gNdsNetPacketsSent++;
}

static void ndsNetCompareDigest(u32 port, u32 pair)
{
    const u32 slot = pair & (NDS_NET_DIGEST_RING - 1u);

    if (sNetDigestValid[slot] != pair + 1u ||
        sNetPeerDigestValid[port][slot] != pair + 1u)
        return;
    gNdsNetDigestCompares++;
    sNetCompared[port] = pair + 1u;
    if (sNetDigests[slot] != sNetPeerDigests[port][slot])
    {
        gNdsNetDesyncs++;
        if (gNdsNetDesyncBatch == 0xFFFFFFFFu)
            gNdsNetDesyncBatch = pair;
    }
    /* Compared once: retire the peer's copy. */
    sNetPeerDigestValid[port][slot] = 0u;
}

static void ndsNetHandleInput(const u8 *buf, u32 len)
{
    u32 port;
    u32 count;
    u32 first;
    u32 digest_pair;
    u32 digest;
    u32 at;
    u32 i;
    const u8 *rec;

    if (len < NDS_NET_HDR_BYTES + 4u + 4u + 16u + 8u)
    {
        gNdsNetPacketsBad++;
        return;
    }
    port = buf[8];
    count = buf[9] & NDS_NET_COUNT_MASK;
    first = ndsNetGet32(buf + 12);
    if (port >= NDS_NET_PORTS || port == gNdsNetLocalPort ||
        ((gNdsNetHumanMask >> port) & 1u) == 0u ||
        len < NDS_NET_HDR_BYTES + 4u + 4u + 16u + 8u + count * 4u)
    {
        gNdsNetPacketsBad++;
        return;
    }
    sNetPeerHaveMine[port] = ndsNetGet32(buf + 16 + gNdsNetLocalPort * 4u);
    at = sNetTick + (u32)(s32)(s16)((buf[10] | (buf[11] << 8)) - sNetTick);
    /* It needs our records as we need its: a tick past them is of the battle
     * before a sudden death. */
    if ((at > sNetPeerTick[port]) && (at <= sNetHave[gNdsNetLocalPort]))
        sNetPeerTick[port] = at;
    ndsNetDelayHeard(at, sNetPeerHaveMine[port],
                     buf[9] >> NDS_NET_COUNT_OVERDUE_SHIFT);
    digest_pair = ndsNetGet32(buf + 32);
    digest = ndsNetGet32(buf + 36);
    if ((buf[9] & NDS_NET_COUNT_DONE) != 0u)
    {
        sNetPeerDonePair[port] = digest_pair + 1u;
        sNetPeerDoneDigest[port] = digest;
    }
    rec = buf + 40;
    for (i = 0u; i < count; i++)
        ndsNetStoreRecord(port, first + i, ndsNetGet32(rec + i * 4u));
    /* (Two packets or more carry each digest; one comparison is enough.) */
    if ((digest_pair != 0xFFFFFFFFu) && (digest_pair + 1u > sNetCompared[port]))
    {
        const u32 slot = digest_pair & (NDS_NET_DIGEST_RING - 1u);

        if (sNetPeerDigestValid[port][slot] != digest_pair + 1u)
        {
            sNetPeerDigests[port][slot] = digest;
            sNetPeerDigestValid[port][slot] = digest_pair + 1u;
            ndsNetCompareDigest(port, digest_pair);
        }
    }
}

static void ndsNetLockstepAbort(void);

/* A LEAVE during a match -- a guest holding START, or the host closing the
 * room -- ends it for everyone: the leaver's records stop, and the source
 * cannot play on without them. It ends as NO CONTEST like any abort, and the
 * lobby drops the player. */
static void ndsNetHandleLeave(const u8 *src, u32 port)
{
    const u32 who = (port == 0xFFu) ? sNetHostPort : port;
    char name[NDS_NET_NAME_LEN + 1u];

    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING || who >= NDS_NET_PORTS ||
        who == gNdsNetLocalPort || ((gNdsNetHumanMask >> who) & 1u) == 0u)
        return;
    strncpy(name, ndsNetLobbyMemberName(who), NDS_NET_NAME_LEN);
    name[NDS_NET_NAME_LEN] = '\0';
    if (ndsNetLobbyMemberLeft(src, port) == 0u)
        return;
    if (name[0] != '\0')
        ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " %s left the match.", name);
    else
        ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Player %lu left the match.",
                     (unsigned long)(who + 1u));
    ndsNetLockstepAbort();
}

static void ndsNetPump(void)
{
    u8 buf[NDS_NET_MAX_PAYLOAD + 2u];
    u8 src[6];
    u32 len;

    while ((len = ndsNetLinkRecvPacket(src, buf, sizeof(buf))) != 0u)
    {
        u32 kind;
        u32 session;

        if (ndsNetHeaderRead(buf, len, &kind, &session) == 0u ||
            session != sNetSession)
        {
            gNdsNetPacketsBad++;
            continue;
        }
        gNdsNetPacketsRecv++;
        if (kind == NDS_NET_KIND_INPUT)
            ndsNetHandleInput(buf, len);
        else if (kind == NDS_NET_KIND_LEAVE && len > NDS_NET_HDR_BYTES)
            ndsNetHandleLeave(src, buf[NDS_NET_HDR_BYTES]);
    }
}

#if NDS_NET_LAB_LOBBY && NDS_NET_LAB_INPUT
/* Lab: a scripted pad per port, so an unattended two-console match exchanges
 * real, different input. A new action every twelve ticks. */
static u32 ndsNetLocalKeys(u32 tick)
{
    /* Every source control the pad maps: moves, jumps, attacks, specials in
     * all four directions, shield (R), grab and shield (L = Z), and the
     * taunt (SELECT = L), so grabs, throws and Kirby's inhale/copy run too. */
    static const u32 kActions[] = {
        0u, KEY_LEFT, KEY_RIGHT, KEY_A, KEY_B, KEY_X, KEY_LEFT | KEY_A,
        KEY_RIGHT | KEY_B, KEY_R, KEY_DOWN | KEY_A, KEY_UP | KEY_B, KEY_RIGHT,
        KEY_LEFT | KEY_X, KEY_DOWN, KEY_UP | KEY_A, KEY_RIGHT | KEY_A,
        KEY_L, KEY_L | KEY_RIGHT, KEY_R | KEY_A, KEY_DOWN | KEY_B,
        KEY_SELECT, KEY_LEFT | KEY_B, KEY_B, KEY_RIGHT | KEY_L,
        KEY_L | KEY_LEFT, KEY_X | KEY_A, KEY_DOWN | KEY_R, KEY_L | KEY_DOWN,
        KEY_B, KEY_RIGHT | KEY_X, KEY_L | KEY_UP, KEY_A,
    };
    u32 h = ((tick / 12u) * 2654435761u) ^ (gNdsNetLocalPort * 0x9E3779B9u);
    u32 keys;

    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    keys = kActions[h & 31u];
    return keys;
}
#else
static u32 ndsNetLocalKeys(u32 tick)
{
    (void)tick;
    return ndsPlatformHeldKeys();
}
#endif

static u32 sNetSeed;
static u32 sNetSeedPending;

void ndsNetLockstepSetSeed(uint32_t seed)
{
    sNetSeed = seed;
    sNetSeedPending = 1u;
}

void ndsNetLockstepDisarm(void)
{
    if (gNdsNetSessionState != NDS_NET_SESSION_OFF)
    {
        gNdsNetSessionState = NDS_NET_SESSION_OFF;
        sNetSeedPending = 0u;
        ndsControllerPlaybackSetEnabled(FALSE);
    }
}

void ndsNetBattleSceneStart(void)
{
    if (gNdsNetSessionState == NDS_NET_SESSION_RUNNING && sNetSeedPending != 0u)
    {
        syUtilsSetRandomSeed((s32)sNetSeed);
        sNetSeedPending = 0u;
    }
}

void ndsNetLockstepConfigure(uint32_t session, uint32_t local_port,
                             uint32_t host_port, uint32_t human_mask)
{
    if (session != sNetSession)
        ndsNetDelayNewRoom();
    sNetSession = session;
    sNetHostPort = host_port;
    gNdsNetLocalPort = local_port;
    gNdsNetHumanMask = human_mask & ((1u << NDS_NET_PORTS) - 1u);
    gNdsNetDesyncBatch = 0xFFFFFFFFu;
    gNdsNetSessionState = NDS_NET_SESSION_RUNNING;
}

void ndsNetLockstepSetArena(uint32_t units)
{
    sNetArenaUnits = units;
}

uint32_t ndsNetBattleArenaBytes(uint32_t own)
{
    const u32 least = sNetArenaUnits << NDS_NET_ARENA_SHIFT;

    return ((gNdsNetSessionState == NDS_NET_SESSION_RUNNING) && (least != 0u) &&
            (least < own)) ? least : own;
}

/* What a battle is reckoned to take after its first digest: a spare list for each of
 * four fighters (NDS_FTR_LEAN_HALF_WORDS, 17,680 B), and the 24 KB that the spares leave
 * to the source's pools (NDS_FTR_LEAN_SPARE_KEEP_FREE; they took 19,800 B in five
 * minutes at the most). The stage's program, 57,400 B at the most, is in that digest
 * where it lies in this heap: every console's first picture stands before it
 * (ndsHostBattleFirstLockstepPicture). */
#define NDS_NET_BATTLE_TAKES ((4u * 17680u) + 24576u)

uint32_t ndsNetBattleHeapLeft(uint32_t own)
{
    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return own;
    return (sNetSetupFree > NDS_NET_BATTLE_TAKES) ?
        (sNetSetupFree - NDS_NET_BATTLE_TAKES) : 0u;
}

/* --- Battle loop seams ---------------------------------------------------- */


void ndsNetBattleBegin(void)
{
    u32 p;

    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return;
    memset(sNetRecords, 0, sizeof(sNetRecords));
    memset(sNetDigestValid, 0, sizeof(sNetDigestValid));
    memset(sNetPeerDigestValid, 0, sizeof(sNetPeerDigestValid));
    memset(sNetCompared, 0, sizeof(sNetCompared));
    memset(sNetPeerDonePair, 0, sizeof(sNetPeerDonePair));
    sNetDone = 0u;
    sNetLeaveHeldSince = 0u;
    sNetLastDigestPair = 0xFFFFFFFFu;
    sNetTick = 0u;
    gNdsNetBatch = 0u;
    ndsNetDelayBegin();
    ndsNetLeadBegin();
    /* The first NDS_NET_DELAY_LEAST ticks are neutral on every console: their
     * records are the zeros above. */
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        sNetHave[p] = (((gNdsNetHumanMask >> p) & 1u) != 0u) ?
            NDS_NET_DELAY_LEAST : 0u;
        sNetPeerHaveMine[p] = NDS_NET_DELAY_LEAST;
    }
    ndsControllerPlaybackReset();
    ndsControllerPlaybackSetEnabled(TRUE);
    ndsControllerPlaybackSetConnectedMask(gNdsNetHumanMask);
}

static u32 ndsNetTickReady(u32 tick)
{
    u32 p;

    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if (((gNdsNetHumanMask >> p) & 1u) != 0u && sNetHave[p] <= tick)
            return 0u;
    }
    return 1u;
}

/* The wait notice names the first player whose record for `tick` is missing,
 * as the leave notice names the player who left. */
static void ndsNetWaitNotice(u32 tick)
{
    u32 p;

    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if ((p != gNdsNetLocalPort) && (((gNdsNetHumanMask >> p) & 1u) != 0u) &&
            (sNetHave[p] <= tick))
        {
            char name[NDS_NET_NAME_LEN + 1u];

            strncpy(name, ndsNetLobbyMemberName(p), NDS_NET_NAME_LEN);
            name[NDS_NET_NAME_LEN] = '\0';
            if (name[0] != '\0')
                ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Waiting for %s...", name);
            else
                ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Waiting for player %lu...",
                             (unsigned long)(p + 1u));
            return;
        }
    }
    ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Waiting for the other players...");
}

/* Ends the match without inventing a result. As the source's pause quit
 * (ifcommon.c, A+B+R+Z) does, it ends as a reset, which Results shows as NO
 * CONTEST; the scene exit is requested directly so it works in any phase (the
 * countdown ignores the interface's Set status). */
static void ndsNetLockstepAbort(void)
{
    gNdsNetAborted++;
    gNdsNetSessionState = NDS_NET_SESSION_ABORTED;
    ndsControllerPlaybackSetEnabled(FALSE);
    gSCManagerSceneData.is_reset = TRUE;
    syTaskmanSetLoadScene();
}

/* The keys a guest's Leave hold reads: the live pad. */
static u32 ndsNetLeaveKeys(void)
{
    u32 keys = ndsPlatformHeldKeys();

    return keys;
}

/* Plan section 10: START pauses for the host alone, so a guest's held START
 * is its Leave command; its first press says so on the lower screen. While
 * the lockstep waits (`stalled`) no pause can open, so the host may leave the
 * same way: its leaving closes the room, the match NO CONTEST for everyone. */
static u32 ndsNetHoldsLeave(u32 stalled)
{
    const u32 now = ndsPlatformVBlankCount() + 1u;

    if ((gNdsNetLocalPort == sNetHostPort) && (stalled == 0u))
    {
        /* Out of the stall START is the host's pause again. */
        if (sNetLeaveHeldSince != 0u)
        {
            sNetLeaveHeldSince = 0u;
            ndsNetUiLine(NDS_NET_UI_MATCH_HINT, "");
        }
        return 0u;
    }
    if ((ndsNetLeaveKeys() & KEY_START) == 0u)
    {
        if (sNetLeaveHeldSince != 0u)
        {
            sNetLeaveHeldSince = 0u;
            ndsNetUiLine(NDS_NET_UI_MATCH_HINT, "");
        }
        return 0u;
    }
    if (sNetLeaveHeldSince == 0u)
    {
        sNetLeaveHeldSince = now;
        ndsNetUiLine(NDS_NET_UI_MATCH_HINT, " Hold START to leave the match.");
    }
    return ((now - sNetLeaveHeldSince) >= NDS_NET_LEAVE_HOLD_VBLANKS) ? 1u : 0u;
}

static void ndsNetLeaveMatch(void)
{
    sNetLeaveHeldSince = 0u;
    ndsNetUiLine(NDS_NET_UI_MATCH_HINT, "");
    ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " You left the match.");
    ndsNetLockstepAbort();
    /* LEAVE to the room, then the radio stops: this console is out of it. */
    ndsNetSessionClose();
}

/* The pause between two looks for a missing record. */
static void ndsNetWaitABit(u32 waited)
{
    if (waited < NDS_NET_STALL_FINE)
    {
        const u32 from = cpuGetTiming();

        while ((cpuGetTiming() - from) < NDS_NET_STALL_LOOK_TICKS)
        {
        }
    }
    else
    {
        swiWaitForVBlank();
    }
}

/* Tick sNetTick's records are not all here. Returns when they are, or when the
 * match has ended. */
static void __attribute__((noinline)) ndsNetWaitForTick(void)
{
    const u32 from = cpuGetTiming();
    const u32 start = ndsPlatformVBlankCount();
    u32 waited = 0u;            /* VBlanks */
    u32 noticed = 0u;

    gNdsNetWaits++;
    while (ndsNetTickReady(sNetTick) == 0u)
    {
        u32 now;

        ndsNetWaitABit(waited);
        ndsNetPump();
        if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
            return;
        now = ndsPlatformVBlankCount() - start;
        if (now == waited)
            continue;
        /* Once a VBlank from here on. */
        waited = now;
        NDS_FREEZE_DIAGNOSTICS_NET_WAIT();
        /* A peer that waits as well may have missed ours. */
        if ((waited < NDS_NET_STALL_NOTICE) || ((waited & 3u) == 0u))
            ndsNetSendInput();
        /* Anyone may leave while waiting. */
        (void)ndsPlatformReadInput();
        if (ndsNetHoldsLeave(1u) != 0u)
        {
            ndsNetLeaveMatch();
            return;
        }
        if ((waited >= NDS_NET_STALL_NOTICE) && (noticed == 0u))
        {
            noticed = 1u;
            ndsNetWaitNotice(sNetTick);
            if (sNetLeaveHeldSince == 0u)
                ndsNetUiLine(NDS_NET_UI_MATCH_HINT, " Hold START to leave.");
        }
#if NDS_FREEZE_DIAGNOSTICS
        /* Diagnostic playtests: the radio's own counters (frames sent and
         * received, TX buffer stalls, RX ring overflows) and the tick it
         * waits on, refreshed twice a second while it waits. */
        if (waited >= NDS_NET_STALL_NOTICE && ((waited - NDS_NET_STALL_NOTICE) % 30u) == 0u)
            ndsNetUiLine(NDS_NET_UI_MATCH_RADIO, " T%lu R%lu N%lu F%lu B%lu",
                         (unsigned long)ndsNetLinkStat(NDS_NET_STAT_TX_SENT),
                         (unsigned long)ndsNetLinkStat(NDS_NET_STAT_RX_FRAMES),
                         (unsigned long)ndsNetLinkStat(NDS_NET_STAT_TX_NO_BUFFER),
                         (unsigned long)ndsNetLinkStat(NDS_NET_STAT_RX_RING_FULL),
                         (unsigned long)sNetTick);
#endif
        if (waited >= ((sNetTick == 0u) ? NDS_NET_STALL_ABORT_FIRST :
                                          NDS_NET_STALL_ABORT_VBLANKS))
        {
            /* No progress: end the match rather than invent input. The stall
             * still counts (it is the longest a match saw). */
            gNdsNetStallBatches++;
            gNdsNetStallVBlanks += waited;
            if (waited > gNdsNetStallMaxVBlanks)
                gNdsNetStallMaxVBlanks = waited;
            ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Connection lost.");
            if (sNetLeaveHeldSince == 0u)
                ndsNetUiLine(NDS_NET_UI_MATCH_HINT, "");
            ndsNetLockstepAbort();
            return;
        }
    }
    if (noticed != 0u)
    {
        ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, "");
        if (sNetLeaveHeldSince == 0u)
            ndsNetUiLine(NDS_NET_UI_MATCH_HINT, "");
#if NDS_FREEZE_DIAGNOSTICS
        ndsNetUiLine(NDS_NET_UI_MATCH_RADIO, "");
#endif
    }
    if (waited != 0u)
    {
        gNdsNetStallBatches++;
        gNdsNetStallVBlanks += waited;
        if (waited > gNdsNetStallMaxVBlanks)
            gNdsNetStallMaxVBlanks = waited;
    }
    gNdsNetWaitTicks += cpuGetTiming() - from;
}

void ndsNetBattleGate(void)
{
    const u32 me = gNdsNetLocalPort;

    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return;
    if (gNdsNetDesyncBatch != 0xFFFFFFFFu)
    {
        /* Plan 7.3: a divergence ends the match, naming the first tick whose
         * digests differ; state is never copied to repair it. */
        if (gNdsNetDesyncBatch == 0u)
            ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " The consoles' setups differ.");
        else
            ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Out of sync at tick %lu.",
                         (unsigned long)(2u * gNdsNetDesyncBatch + 1u));
        ndsNetLockstepAbort();
        return;
    }
    /* This console's records up to the tick gNdsNetDelay ahead: one, or two or
     * none where the delay has just changed. */
    (void)ndsPlatformReadInput();
    ndsNetDelayAdapt();
    if (sNetHave[me] > sNetTick + gNdsNetDelay)
    {
        /* No record for this sample: a button tapped just now still counts. */
        sNetDelay.keys |= ndsNetLocalKeys(sNetHave[me]) & NDS_NET_TAP_KEYS;
    }
    while (sNetHave[me] <= sNetTick + gNdsNetDelay)
    {
        u16 button;
        s8 sx;
        s8 sy;

        ndsControllerMapKeys(ndsNetLocalKeys(sNetHave[me]) | sNetDelay.keys,
                             &button, &sx, &sy);
        sNetDelay.keys = 0u;
        ndsNetStoreRecord(me, sNetHave[me],
                          (u32)button | ((u32)(u8)sx << 16) |
                              ((u32)(u8)sy << 24));
    }
    if (ndsNetHoldsLeave(0u) != 0u)
    {
        ndsNetLeaveMatch();
        return;
    }
    ndsNetPump();
    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return; /* a player left */
    ndsNetLeadNote();
    ndsNetSendInput();
    if (ndsNetTickReady(sNetTick) == 0u)
        ndsNetWaitForTick();
}

/* A KO'd fighter in a team Stock match takes a stock from a teammate with
 * START (ftCommonSleepProcUpdate, ftcommonsleep.c:77), and the source's
 * pause trigger skips exactly that fighter (ifcommon.c:2920), so that START
 * is a steal, never a pause, and passes on any port. The trigger runs ahead of
 * the tick's fighters (ifCommonBattleGoUpdateInterface, before its gcRunAll),
 * so the state read here, before the tick, is the state it reads. */
static u32 ndsNetStartIsStockSteal(u32 p)
{
    GObj *fighter_gobj;

    if (gSCManagerBattleState->game_status != nSCBattleGameStatusGo)
        return FALSE;
    fighter_gobj = gSCManagerBattleState->players[p].fighter_gobj;
    if (fighter_gobj == NULL)
        return FALSE;
    return ((ftGetStruct(fighter_gobj)->status_id == nFTCommonStatusSleep) &&
            (ftCommonSleepCheckIgnorePauseMenu(fighter_gobj) != FALSE)) ?
        TRUE : FALSE;
}

void ndsNetBattleInstallTick(void)
{
    u32 p;

    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return;
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        u32 value;
        u16 button;

        if (((gNdsNetHumanMask >> p) & 1u) == 0u)
            continue;
        value = sNetRecords[p][sNetTick & (NDS_NET_RING_TICKS - 1u)];
        button = (u16)value;
        /* Host-only pause (plan section 10): START from any other port is
         * dropped identically on every console, except where the source's
         * pause trigger passes that port over (ndsNetStartIsStockSteal). */
        if ((p != sNetHostPort) && ((button & START_BUTTON) != 0u) &&
            (ndsNetStartIsStockSteal(p) == FALSE))
            button &= (u16)~START_BUTTON;
        ndsControllerPlaybackSetPad(p, button, (s8)(value >> 16), (s8)(value >> 24));
    }
}

/* Plan 7.1's setup check: the general heap's size and how much of it setup
 * used decide the source's GObj latch (ifCommonSetMaxNumGObj, 25 KiB free),
 * so consoles whose arenas differ must not play on. Folded into the first
 * digest, a difference ends the match at once like any divergence.
 * The arena's address is not compared: it still varies with the boot
 * environment (plan 7.2 item 4). */
static u32 ndsNetSetupDigest(void)      /* (all have the least one's: ndsNetBattleArenaBytes) */
{
    const u32 size = (u32)((uintptr_t)gSYTaskmanGeneralHeap.end -
                           (uintptr_t)gSYTaskmanGeneralHeap.start);
    const u32 used = (u32)((uintptr_t)gSYTaskmanGeneralHeap.ptr -
                           (uintptr_t)gSYTaskmanGeneralHeap.start);

    sNetSetupFree = size - used;
    return (size * 2654435761u) ^ (used * 2246822519u) ^ 0x5E7u;
}

static u32 ndsNetMix(u32 hash, u32 value)
{
    hash ^= value;
    hash *= 16777619u;
    return hash ^ (hash >> 15);
}

static u32 ndsNetMixF32(u32 hash, f32 value)
{
    union
    {
        f32 f;
        u32 u;
    } bits;

    bits.f = value;
    return ndsNetMix(hash, bits.u);
}

static u32 ndsNetMixVec3(u32 hash, const Vec3f *v)
{
    hash = ndsNetMixF32(hash, v->x);
    hash = ndsNetMixF32(hash, v->y);
    return ndsNetMixF32(hash, v->z);
}

/* Plan 7.3's wider coverage folds values only, never a pointer: the arena's
 * address may differ between consoles (plan 7.2 item 4). The stage: every
 * moving collision object's transform and speed (what mpcollision reads), and
 * the hazard state each venue's ground update keys on -- Whispy's wind, the
 * clouds, the bumper, the barrel, the acid, the tornado, the Pokemon door,
 * the Arwing, the scales, the POW block. Cosmetic timers stay out. */
#if NDS_P5
#define NDS_P5_DIGEST_GKIND_BOWSERST 42
u32 ndsP5StageDigest(u32 hash, u32 (*mix)(u32, u32));
#endif

static u32 ndsNetDigestStage(u32 hash)
{
    const GRStruct *gr = &gGRCommonStruct;
    s32 i;

    if (gMPCollisionYakumonoDObjs != NULL)
    {
        for (i = 0; (i < gMPCollisionYakumonosNum) &&
                    (i < NDS_MP_YAKUMONO_DOBJ_SLOTS); i++)
        {
            const DObj *dobj = gMPCollisionYakumonoDObjs->dobjs[i];

            if (dobj != NULL)
                hash = ndsNetMixVec3(hash, &dobj->translate.vec.f);
            if (gMPCollisionSpeeds != NULL)
                hash = ndsNetMixVec3(hash, &gMPCollisionSpeeds[i]);
        }
    }
    switch (gSCManagerBattleState->gkind)
    {
    case nGRKindPupupu:
        hash = ndsNetMix(hash, (u32)gr->pupupu.whispy_wind_wait |
                               ((u32)gr->pupupu.whispy_wind_duration << 16));
        hash = ndsNetMix(hash, (u32)gr->pupupu.whispy_status |
                               ((u32)(u8)gr->pupupu.lr_players << 8));
        break;
    case nGRKindYoster:
        for (i = 0; i < 3; i++)
        {
            const GRYosterCloud *cloud = &gr->yoster.clouds[i];

            hash = ndsNetMixF32(hash, cloud->altitude);
            hash = ndsNetMixF32(hash, cloud->pressure);
            hash = ndsNetMix(hash, (u32)cloud->status |
                                   ((u32)cloud->is_cloud_line_active << 8) |
                                   ((u32)cloud->evaporate_wait << 16) |
                                   ((u32)(u8)cloud->pressure_timer << 24));
        }
        break;
    case nGRKindCastle:
        hash = ndsNetMixVec3(hash, &gr->castle.bumper_pos);
        break;
    case nGRKindJungle:
        hash = ndsNetMix(hash, (u32)gr->jungle.tarucann_status |
                               ((u32)gr->jungle.tarucann_wait << 16));
        hash = ndsNetMixF32(hash, gr->jungle.tarucann_rotate_step);
        break;
    case nGRKindZebes:
        hash = ndsNetMixF32(hash, gr->zebes.acid_level_curr);
        hash = ndsNetMixF32(hash, gr->zebes.acid_level_step);
        hash = ndsNetMix(hash, (u32)gr->zebes.acid_level_wait |
                               ((u32)gr->zebes.acid_status << 16) |
                               ((u32)gr->zebes.acid_attr_id << 24));
        break;
    case nGRKindHyrule:
        hash = ndsNetMixF32(hash, gr->hyrule.twister_vel);
        hash = ndsNetMix(hash, (u32)gr->hyrule.twister_wait |
                               ((u32)gr->hyrule.twister_speed_wait << 16));
        hash = ndsNetMix(hash, (u32)gr->hyrule.twister_turn_wait |
                               ((u32)gr->hyrule.twister_line_id << 16));
        hash = ndsNetMix(hash, (u32)gr->hyrule.twister_status);
        break;
    case nGRKindYamabuki:
        hash = ndsNetMix(hash, (u32)gr->yamabuki.gate_status |
                               ((u32)gr->yamabuki.gate_noentry << 8) |
                               ((u32)gr->yamabuki.monster_id_prev << 16));
        hash = ndsNetMix(hash, (u32)gr->yamabuki.monster_wait |
                               ((u32)gr->yamabuki.gate_wait << 16));
        break;
    case nGRKindSector:
        hash = ndsNetMixF32(hash, gr->sector.arwing_target_x);
        hash = ndsNetMix(hash, (u32)gr->sector.arwing_appear_timer |
                               ((u32)gr->sector.arwing_state_timer << 16));
        hash = ndsNetMix(hash, (u32)gr->sector.arwing_status |
                               ((u32)(u8)gr->sector.arwing_flight_pattern << 8) |
                               ((u32)gr->sector.arwing_laser_ammo << 16) |
                               ((u32)gr->sector.arwing_laser_count << 24));
        hash = ndsNetMix(hash, (u32)gr->sector.arwing_laser_timer);
        break;
#if NDS_P5
    case NDS_P5_DIGEST_GKIND_BOWSERST:
        /* P5: Bowser's Stadium's bomb sides (src/port/nds_p5_stages.c). */
        hash = ndsP5StageDigest(hash, ndsNetMix);
        break;
#endif
    case nGRKindInishie:
        hash = ndsNetMixF32(hash, gr->inishie.splat_alt);
        hash = ndsNetMix(hash, (u32)gr->inishie.splat_wait |
                               ((u32)gr->inishie.splat_status << 16) |
                               ((u32)gr->inishie.pblock_status << 24));
        hash = ndsNetMix(hash, (u32)gr->inishie.pblock_appear_wait);
        break;
    default:
        break;
    }
    return hash;
}

/* The item fields the source's rules read beyond the replay digest's kind and
 * position: owner, team, facing, ground state, damage taken, lifetime, ammo,
 * hold/throw/pickup state and velocity. */
static u32 ndsNetDigestItems(u32 hash)
{
    GObj *gobj;

    for (gobj = gGCCommonLinks[nGCCommonLinkIDItem]; gobj != NULL;
         gobj = gobj->link_next)
    {
        const ITStruct *ip = (const ITStruct *)gobj->user_data.p;

        if (ip == NULL)
            continue;
        hash = ndsNetMix(hash, (u32)ip->player | ((u32)ip->team << 8) |
                               ((u32)(ip->ga != 0) << 16) |
                               ((ip->owner_gobj != NULL) ? (1u << 17) : 0u));
        hash = ndsNetMix(hash, (u32)ip->percent_damage);
        hash = ndsNetMix(hash, (u32)ip->lifetime);
        hash = ndsNetMix(hash, (u32)ip->lr);
        hash = ndsNetMix(hash, ip->hitlag_tics);
        hash = ndsNetMix(hash, (u32)ip->multi | ((u32)ip->attach_line_id << 16));
        hash = ndsNetMix(hash, (u32)ip->is_hold | ((u32)ip->is_thrown << 1) |
                               ((u32)ip->is_allow_pickup << 2) |
                               ((u32)ip->is_attach_surface << 3) |
                               ((u32)ip->times_landed << 4) |
                               ((u32)ip->times_thrown << 6) |
                               ((u32)ip->pickup_wait << 9));
        hash = ndsNetMixVec3(hash, &ip->physics.vel_air);
        hash = ndsNetMixF32(hash, ip->physics.vel_ground);
    }
    return hash;
}

/* Weapons likewise: owner, team, facing, ground state, damage and velocity --
 * only fields wpManagerMakeWeapon sets for every weapon. The weapon structs
 * come from a pool that is never cleared, and `lifetime` is set only by the
 * kinds that use it, so for the others it holds the slot's previous owner's
 * count, which differs between consoles with different histories. */
static u32 ndsNetDigestWeapons(u32 hash)
{
    GObj *gobj;

    for (gobj = gGCCommonLinks[nGCCommonLinkIDWeapon]; gobj != NULL;
         gobj = gobj->link_next)
    {
        const WPStruct *wp = (const WPStruct *)gobj->user_data.p;

        if (wp == NULL)
            continue;
        hash = ndsNetMix(hash, (u32)wp->player | ((u32)wp->team << 8) |
                               ((u32)(wp->ga != 0) << 16));
        hash = ndsNetMix(hash, (u32)wp->lr);
        hash = ndsNetMix(hash, (u32)wp->hit_normal_damage);
        hash = ndsNetMixVec3(hash, &wp->physics.vel_air);
        hash = ndsNetMixF32(hash, wp->physics.vel_ground);
    }
    return hash;
}

/* Plan 7.3's net digest: the replay digest plus the battle state that the
 * match's end and Results read -- game status, the timer, and each player's
 * stocks, place, KOs, falls, self-destructs, damage tallies, combo counts and
 * stale-move queue (stale moves scale damage). Net matches only: the replay
 * digest itself, and every gate that compares it, is unchanged. */
#define NDS_NET_LAB_PART(k, h) ((void)0)

static u32 ndsNetDigest(void)
{
    const SCBattleState *bs = gSCManagerBattleState;
    u32 hash = ndsReplayDigestTick();
    u32 p;
    u32 i;

    NDS_NET_LAB_PART(0u, hash);

    hash = ndsNetMix(hash, bs->game_status);
    hash = ndsNetMix(hash, bs->time_remain);
    hash = ndsNetMix(hash, bs->time_passed);
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        const SCPlayerData *pl = &bs->players[p];

        if (pl->pkind == nFTPlayerKindNot)
            continue;
        hash = ndsNetMix(hash, (u32)(u8)pl->stock_count | ((u32)pl->place << 8));
        hash = ndsNetMix(hash, (u32)pl->falls);
        hash = ndsNetMix(hash, (u32)pl->score);
        hash = ndsNetMix(hash, (u32)pl->total_selfdestructs);
        hash = ndsNetMix(hash, (u32)pl->total_damage_given);
        hash = ndsNetMix(hash, (u32)pl->total_damage_all);
        hash = ndsNetMix(hash, (u32)pl->stock_damage_all);
        hash = ndsNetMix(hash, (u32)pl->combo_damage_foe);
        hash = ndsNetMix(hash, (u32)pl->combo_count_foe);
        for (i = 0u; i < NDS_NET_PORTS; i++)
        {
            hash = ndsNetMix(hash, (u32)pl->total_kos_players[i]);
            hash = ndsNetMix(hash, (u32)pl->total_damage_players[i]);
        }
        hash = ndsNetMix(hash, pl->stale_id);
        for (i = 0u; i < 5u; i++)
        {
            hash = ndsNetMix(hash, (u32)pl->stale_info[i].attack_id |
                                   ((u32)pl->stale_info[i].motion_count << 16));
        }
    }
    NDS_NET_LAB_PART(1u, hash);
    hash = ndsNetDigestStage(hash);
    NDS_NET_LAB_PART(2u, hash);
    hash = ndsNetDigestItems(hash);
    NDS_NET_LAB_PART(3u, hash);
    hash = ndsNetDigestWeapons(hash);
    NDS_NET_LAB_PART(4u, hash);
    return hash;
}

void ndsNetBattleTickDone(void)
{
    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return;
    if ((sNetTick & 1u) != 0u)
    {
        const u32 pair = sNetTick >> 1;
        const u32 slot = pair & (NDS_NET_DIGEST_RING - 1u);
        u32 p;

        sNetDigests[slot] = ndsNetDigest();
        if (pair == 0u)
            sNetDigests[slot] ^= ndsNetSetupDigest();
        sNetDigestValid[slot] = pair + 1u;
        sNetLastDigestPair = pair;
        for (p = 0u; p < NDS_NET_PORTS; p++)
        {
            if (p != gNdsNetLocalPort && ((gNdsNetHumanMask >> p) & 1u) != 0u)
                ndsNetCompareDigest(p, pair);
        }
    }
    /* The gate's packet again, some milliseconds later, with this tick's digest:
     * where one is lost the other nearly always gets through. */
    ndsNetSendInput();
    sNetTick++;
    gNdsNetBatch = sNetTick >> 1;
}

void ndsNetBattleEnd(void)
{
    const u32 pair = sNetTick >> 1;
    const u32 slot = pair & (NDS_NET_DIGEST_RING - 1u);
    u32 waited = 0u;
    u32 held = 0u;
    u32 linger = 0u;
    u32 pending;
    u32 p;

    if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
        return;
    /* Plan 7.3: Results come from the simulation every console ran, so the
     * terminal tick's digest is compared with every peer's before they
     * publish a winner. The scene ended in tick sNetTick on every console
     * alike (the loop leaves before that tick's TickDone, so its pair has no
     * digest yet).
     * Once every peer's has been compared, this console says so with its own
     * and keeps sending until every peer has said the same of itself: a dropout
     * of two seconds here must not turn a finished match into NO CONTEST. The
     * flag counts only with this tick's digest beside it, not from a packet of
     * the battle before a sudden death. A difference, or a peer that never
     * sends one, ends the match as NO CONTEST like any divergence. */
    sNetDigests[slot] = ndsNetDigest();
    sNetDigestValid[slot] = pair + 1u;
    sNetLastDigestPair = pair;
    for (;;)
    {
        u32 unsure = 0u;

        pending = 0u;
        ndsNetPump();
        if (gNdsNetSessionState != NDS_NET_SESSION_RUNNING)
            return; /* a player left */
        for (p = 0u; p < NDS_NET_PORTS; p++)
        {
            if ((p == gNdsNetLocalPort) || (((gNdsNetHumanMask >> p) & 1u) == 0u))
                continue;
            ndsNetCompareDigest(p, pair);
            if (sNetCompared[p] != pair + 1u)
                pending++;
            if ((sNetPeerDonePair[p] != pair + 1u) ||
                (sNetPeerDoneDigest[p] != sNetDigests[slot]))
                unsure++;
        }
        sNetDone = (pending == 0u) ? 1u : 0u;
        if ((waited & 1u) == 0u)
            ndsNetSendInput();
        waited++;
        if (pending != 0u)
        {
            if (waited >= NDS_NET_TERMINAL_WAIT)
                break;
        }
        else if (unsure != 0u)      /* (or its digest is another one) */
        {
            if (++held >= NDS_NET_TERMINAL_HOLD)
                break;
        }
        else if (++linger >= NDS_NET_TERMINAL_LINGER)
        {
            break;
        }
        swiWaitForVBlank();
        /* Up to 5 s for the peers, longer than the watchdog's window. */
        NDS_FREEZE_DIAGNOSTICS_NET_WAIT();
    }
    sNetDone = 0u;
    if ((gNdsNetDesyncBatch != 0xFFFFFFFFu) || (pending != 0u))
    {
        if (gNdsNetDesyncBatch != 0xFFFFFFFFu)
            ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Out of sync at tick %lu.",
                         (unsigned long)(2u * gNdsNetDesyncBatch + 1u));
        else
            ndsNetUiLine(NDS_NET_UI_MATCH_NOTICE, " Connection lost.");
        ndsNetLockstepAbort();
        return;
    }
    /* The lockstep stays armed: sudden death is another battle scene of the
     * same match. The live keypad comes back for Results; the lobby disarms
     * after the match. */
    ndsControllerPlaybackSetEnabled(FALSE);
}

/* --- Lab: two consoles, fixed match ------------------------------------- */

