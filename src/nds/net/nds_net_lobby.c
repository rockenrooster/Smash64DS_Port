/* P3 lobby (include/nds/nds_net_lobby.h). Messages, after the common header
 * (nds_net_internal.h), all fields little-endian and serialized by hand:
 *
 *   LOBBY     host -> all, every 2 frames: revision u16, phase u8, team
 *             battle u8, human mask u8, accepting u8, host name (10 bytes),
 *             four 16-byte slots (pkind, fkind, team, level, handicap,
 *             selected, costume, cursor state, puck x s16, puck y s16, cursor
 *             x s16, cursor y s16), the host's build id (8 bytes) and its
 *             stage-select cursor cell (u8). Doubles as the room beacon.
 *   JOIN_REQ  guest -> host: nonce u32, name (10 bytes), build id (8 bytes),
 *             its heap u16 (ndsNetBattleArenaBytes)
 *   JOIN_ACK  host -> all: target MAC (6), port u8, result u8 (0 = in,
 *             1 = full or closed, 2 = a different build)
 *   PROPOSE   guest -> host, every 2 frames: port u8, pad, its 16-byte slot
 *   LEAVE     guest -> host: port u8; host -> all with port 0xFF: room closed
 *   START     host -> all: seed u32, delay u8, host port u8, human mask u8,
 *             pad, four transfer-state handicaps, then the descriptor and
 *             the least heap u16
 *   START_ACK guest -> host: port u8
 *
 * The transport's sender MAC, never a self-asserted port, identifies a guest:
 * a PROPOSE whose MAC is not that port's member is ignored. */
#include <stdio.h>
#include <string.h>
#include <nds/bios.h>
#include <nds/interrupts.h>
#include <nds/timers.h>

#include <PR/os.h>
#include <ssb_types.h>
#include <ft/fighter.h>
#include <sc/scene.h>

#include <nds/nds_freeze_diagnostics.h>
#include <nds/nds_match_config.h>
#include <nds/nds_p7.h>
#include <nds/nds_net.h>
#include <nds/nds_net_link.h>
#include <nds/nds_net_lobby.h>
#include <nds/nds_net_session.h>
#include <nds/nds_net_ui.h>
#include <nds/nds_p4.h>

#include "nds_net_internal.h"

/* Snapshots and proposals carry the cursors, so they go out at 30 Hz. */
#define NDS_NET_LOBBY_SEND_EVERY   2u
#define NDS_NET_LOBBY_TIMEOUT      240u   /* frames without a word: gone */
#define NDS_NET_ROOM_EXPIRE        120u
#define NDS_NET_JOIN_TIMEOUT       180u
/* A lost request or answer only delays a join: the request goes out again
 * this often while it waits (the host answers a known MAC again). */
#define NDS_NET_JOIN_RESEND        30u
/* The match start is two-phase (ndsNetLobbyHostStartMatch): the host offers
 * START until every guest ACKs it, then commits with GO, or withdraws with
 * CANCEL. A guest that ACKed waits for the verdict; it never enters a match
 * the host has abandoned. */
#define NDS_NET_START_TIMEOUT      300u   /* host: offer window, frames */
#define NDS_NET_START_VERDICT_SENDS 12u   /* GO / CANCEL repeats, one a frame */
#define NDS_NET_START_PENDING_TIMEOUT 1200u /* guest: no verdict in 20 s */
#define NDS_NET_SLOT_BYTES         16u
#define NDS_NET_DESC_BYTES         50u
#define NDS_NET_BUILD_ID_BYTES     8u
#define NDS_NET_ARENA_BYTES        2u
#define NDS_NET_BUILD_ID_PATH      "nitro:/net/build.id"
/* After the slots and the build identity: the host's stage-select cursor
 * cell, its save's unlock mask (plan 7.1: the host's unlocks govern the room),
 * the rules its VS menu set (ndsNetLobbyRulesText), and the guests' names
 * (ports 1-3; the host's own is in the header), so every console lists every
 * player. */
#define NDS_NET_LOBBY_STAGE_AT \
    (16u + NDS_NET_PORTS * NDS_NET_SLOT_BYTES + NDS_NET_BUILD_ID_BYTES)
#define NDS_NET_LOBBY_RULES_AT (NDS_NET_LOBBY_STAGE_AT + 2u)
#define NDS_NET_LOBBY_RULES_BYTES 5u
#define NDS_NET_LOBBY_NAMES_AT \
    (NDS_NET_LOBBY_RULES_AT + NDS_NET_LOBBY_RULES_BYTES)
/* Then the host's P7 masks (docs/P7/P7_Implementation_Plan.md U7, A1: the
 * host's save decides fighters and stages on every console): the new
 * fighters' two words and the new stages', little-endian. */
#define NDS_NET_LOBBY_P7_AT \
    (NDS_NET_LOBBY_NAMES_AT + (NDS_NET_PORTS - 1u) * NDS_NET_NAME_LEN)
#define NDS_NET_LOBBY_P7_BYTES 12u
#define NDS_NET_LOBBY_BODY_BYTES (NDS_NET_LOBBY_P7_AT + NDS_NET_LOBBY_P7_BYTES)

extern void ndsNetLinkGetUserName(char out[NDS_NET_NAME_LEN + 1u]);
extern size_t ndsTaskmanArenaSize(void);

typedef struct NdsNetMember
{
    u8 active;
    u8 has_proposal;
    u8 start_acked;
    u8 present;          /* proposing from the lobby since the last match */
    u16 arena;           /* its heap, in units of ndsNetBattleArenaBytes */
    u8 mac[6];
    char name[NDS_NET_NAME_LEN + 1u];
    u32 last_heard;
    NdsNetLobbySlot proposal;
} NdsNetMember;

static u32 sRole;
static u32 sSession;
static u32 sLocalPort;
static u32 sHumanMask;
static u32 sPhase;
static u32 sLost;
static u32 sFrame;
static u8 sMyMac[6];
static char sMyName[NDS_NET_NAME_LEN + 1u];
/* Plan 7.1: the build identity scripts/nds_net_build_id.py writes at ROM
 * build time (all zero if the file is missing). */
static u8 sBuildId[NDS_NET_BUILD_ID_BYTES] __attribute__((aligned(4)));
static u32 sBuildIdRead;
/* Host: the stage-select cursor cell it publishes; guest: the last heard. */
static u32 sStageCursor;

/* Host. */
static NdsNetMember sMembers[NDS_NET_PORTS];
static NdsNetLobbySlot sHostSlots[NDS_NET_PORTS];
static u32 sHostTeamBattle;
static u32 sRevision;
/* After a match the consoles leave Results at their own pace: no lobby
 * timeouts until this frame. */
static u32 sGraceUntil;

/* Guest. */
static u8 sHostMac[6];
static u32 sHostLastHeard;
static NdsNetLobbySlot sSnapSlots[NDS_NET_PORTS];
static u32 sSnapTeamBattle;
static u32 sSnapFresh;
/* A whole snapshot has arrived since the join. */
static u32 sSnapHeard;
/* The host's save unlock mask and rules from the latest snapshot. */
static u32 sHostUnlockMask;
/* The host's P7 masks: fighters (two words), stages. */
static u32 sHostP7[3];
static u8 sHostRules[NDS_NET_LOBBY_RULES_BYTES];
static char sSnapNames[NDS_NET_PORTS][NDS_NET_NAME_LEN + 1u];
static char sHostName[NDS_NET_NAME_LEN + 1u];
static NdsNetLobbySlot sMyProposal;
static u32 sHaveProposal;
static u32 sStartReady;
static u32 sStartAckLeft;
/* Guest: START accepted and ACKed, waiting for the host's GO or CANCEL. */
static u32 sStartPending;
static u32 sStartPendingFrame;
/* The start round: the START's seed, echoed by every ACK, GO and CANCEL, so a
 * message from a withdrawn round never decides the next one (host: the round
 * on offer; guest: the round it accepted). */
static u32 sStartRound;

/* Scanning / joining. */
static u32 sScanning;
static NdsNetRoom sRooms[NDS_NET_MAX_ROOMS];
static u32 sRoomSeen[NDS_NET_MAX_ROOMS];
/* Frames the search still remembers a match of a room it does not know, and
 * packets of another protocol (another build). */
static u32 sMatchHold;
static u32 sOtherHold;
static u32 sJoinState;        /* 0 idle, 1 waiting, 2 in, 3 refused */
static u32 sJoinSession;
static u32 sJoinNonce;
static u32 sJoinSentFrame;
static u32 sJoinResentFrame;

volatile u32 gNdsNetLobbyJoins;
volatile u32 gNdsNetLobbyDrops;
volatile u32 gNdsNetLobbyStarts;
volatile u32 gNdsNetLobbyStartFailures;
/* Guest: starts withdrawn by the host (CANCEL, or the room back in the lobby)
 * or unanswered for NDS_NET_START_PENDING_TIMEOUT. */
volatile u32 gNdsNetLobbyStartCancels;

uint32_t ndsNetRole(void) { return sRole; }
uint32_t ndsNetInSession(void) { return (sRole != NDS_NET_ROLE_NONE) ? 1u : 0u; }
uint32_t ndsNetLobbyLocalPort(void) { return sLocalPort; }
uint32_t ndsNetLobbyHumanMask(void) { return sHumanMask; }
uint32_t ndsNetLobbyPhase(void) { return sPhase; }
uint32_t ndsNetLobbyLost(void) { return sLost; }

const char *ndsNetLobbyMemberName(uint32_t port)
{
    if (port >= NDS_NET_PORTS)
        return "";
    if (sRole == NDS_NET_ROLE_HOST)
        return (sMembers[port].active != 0u) ? sMembers[port].name : "";
    if (port == 0u)
        return sHostName;
    return (port == sLocalPort) ? sMyName : sSnapNames[port];
}

uint32_t ndsNetLobbyReadyMask(void)
{
    const NdsNetLobbySlot *slots =
        (sRole == NDS_NET_ROLE_HOST) ? sHostSlots : sSnapSlots;
    uint32_t mask = 0u;
    u32 p;

    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if (slots[p].selected != 0u)
            mask |= 1u << p;
    }
    return mask;
}

static u32 ndsNetPopCount(u32 v)
{
    u32 n = 0u;

    while (v != 0u)
    {
        n += v & 1u;
        v >>= 1;
    }
    return n;
}

static void ndsNetSend(const u8 *buf, u32 len)
{
    (void)ndsNetLinkSendPacket(buf, len);
}

static void ndsNetSlotWrite(u8 *p, const NdsNetLobbySlot *s)
{
    p[0] = s->pkind;
    p[1] = s->fkind;
    p[2] = s->team;
    p[3] = s->level;
    p[4] = s->handicap;
    p[5] = s->selected;
    p[6] = s->costume;
    p[7] = s->cursor;
    ndsNetPut16(p + 8, (u32)(u16)s->puck_x);
    ndsNetPut16(p + 10, (u32)(u16)s->puck_y);
    ndsNetPut16(p + 12, (u32)(u16)s->cursor_x);
    ndsNetPut16(p + 14, (u32)(u16)s->cursor_y);
}

static void ndsNetSlotRead(const u8 *p, NdsNetLobbySlot *s)
{
    s->pkind = p[0];
    s->fkind = p[1];
    s->team = p[2];
    s->level = p[3];
    s->handicap = p[4];
    s->selected = p[5];
    s->costume = p[6];
    s->cursor = p[7];
    s->puck_x = (s16)ndsNetGet16(p + 8);
    s->puck_y = (s16)ndsNetGet16(p + 10);
    s->cursor_x = (s16)ndsNetGet16(p + 12);
    s->cursor_y = (s16)ndsNetGet16(p + 14);
}

static void ndsNetLoadBuildId(void)
{
    FILE *file;

    if (sBuildIdRead != 0u)
        return;
    sBuildIdRead = 1u;
    file = fopen(NDS_NET_BUILD_ID_PATH, "rb");
    if (file == NULL)
        return;
    if (fread(sBuildId, 1, NDS_NET_BUILD_ID_BYTES, file) != NDS_NET_BUILD_ID_BYTES)
        memset(sBuildId, 0, sizeof(sBuildId));
    fclose(file);
}

/* --- The match descriptor ------------------------------------------------- */

static void ndsNetDescriptorWrite(u8 *p, const NdsMatchConfig *cfg)
{
    u32 i;

    for (i = 0u; i < NDS_NET_PORTS; i++)
    {
        const NdsMatchFighterConfig *f = &cfg->fighters[i];

        p[0] = f->fkind;
        p[1] = f->pkind;
        p[2] = f->level;
        p[3] = f->handicap;
        p[4] = f->team;
        p[5] = f->costume;
        p[6] = f->shade;
        p[7] = f->color;
        p += 8;
    }
    p[0] = cfg->gkind;
    p[1] = cfg->game_rules;
    p[2] = cfg->game_type;
    p[3] = cfg->spgame_stage;
    p[4] = cfg->time_limit;
    p[5] = cfg->stocks;
    p[6] = cfg->handicap_mode;
    p[7] = cfg->item_appearance_rate;
    p[8] = cfg->damage_ratio;
    p[9] = (u8)((cfg->is_team_battle ? 1u : 0u) | (cfg->is_team_attack ? 2u : 0u) |
                (cfg->is_stage_select ? 4u : 0u) | (cfg->is_reset_players ? 8u : 0u));
    ndsNetPut32(p + 10, cfg->item_toggles);
    /* P4: each port's Remix content (0 = the original cast on fkind). */
    for (i = 0u; i < NDS_NET_PORTS; i++)
    {
        p[14 + i] = cfg->fighters[i].p4_content;
    }
    /* 32 + 14 + 4 = 50 bytes; NDS_NET_DESC_BYTES leaves room to grow. */
}

static void ndsNetDescriptorRead(const u8 *p, NdsMatchConfig *cfg)
{
    u32 i;

    ndsMatchConfigLoadMarioFoxDreamLand(cfg);
    for (i = 0u; i < NDS_NET_PORTS; i++)
    {
        NdsMatchFighterConfig *f = &cfg->fighters[i];

        f->fkind = p[0];
        f->pkind = p[1];
        f->level = p[2];
        f->handicap = p[3];
        f->team = p[4];
        f->costume = p[5];
        f->shade = p[6];
        f->color = p[7];
        f->stock_count = 0;
        f->is_spgame_enemy = FALSE;
        f->copy_kind = NDS_MATCH_NO_COPY_KIND;
        p += 8;
    }
    cfg->gkind = p[0];
    cfg->game_rules = p[1];
    cfg->game_type = p[2];
    cfg->spgame_stage = p[3];
    cfg->time_limit = p[4];
    cfg->stocks = p[5];
    cfg->handicap_mode = p[6];
    cfg->item_appearance_rate = p[7];
    cfg->damage_ratio = p[8];
    cfg->is_team_battle = (p[9] & 1u) ? TRUE : FALSE;
    cfg->is_team_attack = (p[9] & 2u) ? TRUE : FALSE;
    cfg->is_stage_select = (p[9] & 4u) ? TRUE : FALSE;
    cfg->is_reset_players = (p[9] & 8u) ? TRUE : FALSE;
    cfg->item_toggles = ndsNetGet32(p + 10);
    for (i = 0u; i < NDS_NET_PORTS; i++)
    {
        cfg->fighters[i].p4_content = p[14 + i];
    }
}

/* --- Session lifecycle ---------------------------------------------------- */

static void ndsNetLobbyReset(void)
{
    sRole = NDS_NET_ROLE_NONE;
    sSession = 0u;
    sLocalPort = 0u;
    sHumanMask = 0u;
    sPhase = NDS_NET_PHASE_CSS;
    sLost = 0u;
    sScanning = 0u;
    sJoinState = 0u;
    sStartReady = 0u;
    sStartAckLeft = 0u;
    sStartPending = 0u;
    sSnapFresh = 0u;
    sSnapHeard = 0u;
    sHaveProposal = 0u;
    sRevision = 0u;
    memset(sMembers, 0, sizeof(sMembers));
    memset(sRooms, 0, sizeof(sRooms));
    memset(sRoomSeen, 0, sizeof(sRoomSeen));
    sMatchHold = 0u;
    sOtherHold = 0u;
    memset(sHostName, 0, sizeof(sHostName));
    sHostUnlockMask = 0u;
    memset(sHostP7, 0, sizeof(sHostP7));
    memset(sHostRules, 0, sizeof(sHostRules));
    memset(sSnapNames, 0, sizeof(sSnapNames));
}

static int ndsNetRadioUp(void)
{
    if (ndsNetLinkStart(NDS_NET_DEFAULT_CHANNEL) != NDS_NET_OK)
        return -1;
    ndsNetLinkGetMac(sMyMac);
    ndsNetLinkGetUserName(sMyName);
    ndsNetLoadBuildId();
    return 0;
}

int ndsNetHostOpen(void)
{
    ndsNetLobbyReset();
    if (ndsNetRadioUp() != 0)
        return -1;
    sRole = NDS_NET_ROLE_HOST;
    sSession = ((u32)cpuGetTiming() * 2654435761u) ^ ((u32)sMyMac[4] << 8) ^ sMyMac[5];
    if (sSession == 0u)
        sSession = 1u;
    sLocalPort = 0u;
    sHumanMask = 1u;
    sMembers[0].active = 1u;
    memcpy(sMembers[0].mac, sMyMac, 6);
    memcpy(sMembers[0].name, sMyName, sizeof(sMyName));
    sMembers[0].last_heard = sFrame;
    return 0;
}

int ndsNetJoinScanOpen(void)
{
    ndsNetLobbyReset();
    if (ndsNetRadioUp() != 0)
        return -1;
    sScanning = 1u;
    return 0;
}

uint32_t ndsNetJoinRooms(NdsNetRoom *rooms, uint32_t max)
{
    u32 n = 0u;
    u32 i;

    for (i = 0u; i < NDS_NET_MAX_ROOMS && n < max; i++)
    {
        if (sRooms[i].session != 0u)
            rooms[n++] = sRooms[i];
    }
    return n;
}

uint32_t ndsNetJoinSees(void)
{
    u32 best = (sMatchHold != 0u) ? NDS_NET_SEES_MATCH :
               ((sOtherHold != 0u) ? NDS_NET_SEES_OTHER : NDS_NET_SEES_NOTHING);
    u32 i;

    for (i = 0u; i < NDS_NET_MAX_ROOMS; i++)
    {
        u32 sees;

        if (sRooms[i].session == 0u)
            continue;
        if (sRooms[i].same_build == 0u)
            sees = NDS_NET_SEES_OTHER;
        else if (sRooms[i].phase != NDS_NET_PHASE_CSS)
            sees = NDS_NET_SEES_MATCH;
        else if (sRooms[i].humans >= NDS_NET_PORTS)
            sees = NDS_NET_SEES_FULL;
        else
            return NDS_NET_SEES_NOTHING;
        if (sees > best)
            best = sees;
    }
    return best;
}

static u32 ndsNetArenaUnits(void)
{
    return (u32)ndsTaskmanArenaSize() >> NDS_NET_ARENA_SHIFT;
}

static void ndsNetJoinSend(void)
{
    u8 buf[NDS_NET_HDR_BYTES + 4u + NDS_NET_NAME_LEN + NDS_NET_BUILD_ID_BYTES +
           NDS_NET_ARENA_BYTES];
    u32 n;

    sJoinResentFrame = sFrame;
    n = ndsNetHeaderWrite(buf, NDS_NET_KIND_JOIN_REQ, sJoinSession);
    ndsNetPut32(buf + n, sJoinNonce);
    n += 4u;
    memcpy(buf + n, sMyName, NDS_NET_NAME_LEN);
    n += NDS_NET_NAME_LEN;
    memcpy(buf + n, sBuildId, NDS_NET_BUILD_ID_BYTES);
    n += NDS_NET_BUILD_ID_BYTES;
    ndsNetPut16(buf + n, ndsNetArenaUnits());
    n += NDS_NET_ARENA_BYTES;
    ndsNetSend(buf, n);
}

int ndsNetJoinRequest(const NdsNetRoom *room)
{
    if (room == NULL || room->session == 0u)
        return -1;
    if (room->same_build == 0u)
    {
        sJoinState = 4u;
        return -3;
    }
    sJoinSession = room->session;
    memcpy(sHostMac, room->host_mac, 6);
    sJoinNonce = (u32)cpuGetTiming() ^ sFrame;
    sJoinState = 1u;
    sJoinSentFrame = sFrame;
    ndsNetJoinSend();
    return 0;
}

int ndsNetJoinPoll(void)
{
    if (sJoinState == 2u)
        return 1;
    if (sJoinState == 3u)
        return -1;
    if (sJoinState == 4u)
        return -3;
    if (sJoinState == 1u && (sFrame - sJoinSentFrame) > NDS_NET_JOIN_TIMEOUT)
    {
        sJoinState = 0u;
        return -2;
    }
    if (sJoinState == 1u && (sFrame - sJoinResentFrame) >= NDS_NET_JOIN_RESEND)
        ndsNetJoinSend();
    return 0;
}

void ndsNetSessionClose(void)
{
    u8 buf[NDS_NET_HDR_BYTES + 2u];
    u32 n;
    u32 k;

    if (sRole != NDS_NET_ROLE_NONE && ndsNetLinkRunning() != 0u)
    {
        n = ndsNetHeaderWrite(buf, NDS_NET_KIND_LEAVE, sSession);
        buf[n++] = (sRole == NDS_NET_ROLE_HOST) ? 0xFFu : (u8)sLocalPort;
        buf[n++] = 0u;
        /* Said a few times: there is no acknowledgment for a goodbye. */
        for (k = 0u; k < 4u; k++)
        {
            ndsNetSend(buf, n);
            swiWaitForVBlank();
        }
    }
    ndsNetLobbyReset();
    ndsNetLinkStop();
}

/* --- Receive ------------------------------------------------------------- */

static void ndsNetHostUpdateMask(void)
{
    u32 p;

    sHumanMask = 0u;
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        if (sMembers[p].active != 0u)
            sHumanMask |= 1u << p;
    }
}

static void ndsNetHostJoin(const u8 *src, const u8 *body, u32 len)
{
    u8 buf[NDS_NET_HDR_BYTES + 8u];
    u32 port = NDS_NET_PORTS;
    u32 result = 1u;
    u32 p;
    u32 n;

    if (len < 4u + NDS_NET_NAME_LEN)
        return;
    if (len < 4u + NDS_NET_NAME_LEN + NDS_NET_BUILD_ID_BYTES + NDS_NET_ARENA_BYTES ||
        memcmp(body + 4u + NDS_NET_NAME_LEN, sBuildId, NDS_NET_BUILD_ID_BYTES) != 0)
    {
        /* Plan 7.1: a different build never joins (it would desync). */
        result = 2u;
        goto answer;
    }
    for (p = 1u; p < NDS_NET_PORTS; p++)
    {
        if (sMembers[p].active != 0u && memcmp(sMembers[p].mac, src, 6) == 0)
        {
            port = p;          /* a repeated request: answer it again */
            result = 0u;
            break;
        }
    }
    if (port == NDS_NET_PORTS && sPhase == NDS_NET_PHASE_CSS)
    {
        for (p = 1u; p < NDS_NET_PORTS; p++)
        {
            if (sMembers[p].active == 0u)
            {
                port = p;
                result = 0u;
                memset(&sMembers[p], 0, sizeof(sMembers[p]));
                sMembers[p].active = 1u;
                memcpy(sMembers[p].mac, src, 6);
                memcpy(sMembers[p].name, body + 4, NDS_NET_NAME_LEN);
                sMembers[p].name[NDS_NET_NAME_LEN] = '\0';
                sMembers[p].last_heard = sFrame;
                sMembers[p].present = 1u;
                gNdsNetLobbyJoins++;
                ndsNetHostUpdateMask();
                break;
            }
        }
    }
    if (port < NDS_NET_PORTS)
        sMembers[port].arena = (u16)ndsNetGet16(
            body + 4u + NDS_NET_NAME_LEN + NDS_NET_BUILD_ID_BYTES);
answer:
    n = ndsNetHeaderWrite(buf, NDS_NET_KIND_JOIN_ACK, sSession);
    memcpy(buf + n, src, 6);
    n += 6u;
    buf[n++] = (u8)((port < NDS_NET_PORTS) ? port : 0xFFu);
    buf[n++] = (u8)result;
    ndsNetSend(buf, n);
}

static void ndsNetRoomSeen(const u8 *src, u32 session, const u8 *body)
{
    u32 slot = NDS_NET_MAX_ROOMS;
    u32 i;

    for (i = 0u; i < NDS_NET_MAX_ROOMS; i++)
    {
        if (sRooms[i].session == session)
        {
            slot = i;
            break;
        }
    }
    if (slot == NDS_NET_MAX_ROOMS)
    {
        for (i = 0u; i < NDS_NET_MAX_ROOMS; i++)
        {
            if (sRooms[i].session == 0u)
            {
                slot = i;
                break;
            }
        }
    }
    if (slot == NDS_NET_MAX_ROOMS)
        return;
    sRooms[slot].session = session;
    memcpy(sRooms[slot].host_mac, src, 6);
    sRooms[slot].phase = body[2];
    sRooms[slot].humans = (u8)ndsNetPopCount(body[4]);
    sRooms[slot].same_build =
        (memcmp(body + 16u + NDS_NET_PORTS * NDS_NET_SLOT_BYTES, sBuildId,
                NDS_NET_BUILD_ID_BYTES) == 0) ? 1u : 0u;
    memcpy(sRooms[slot].name, body + 6, NDS_NET_NAME_LEN);
    sRooms[slot].name[NDS_NET_NAME_LEN] = '\0';
    sRoomSeen[slot] = sFrame;
}

/* A lockstep packet: its room plays, and sends no snapshot until the match is
 * over. A room the search has listed stays listed; of any other it only knows
 * that there is a match. */
static void ndsNetRoomPlays(u32 session)
{
    u32 i;

    for (i = 0u; i < NDS_NET_MAX_ROOMS; i++)
    {
        if (sRooms[i].session == session)
        {
            sRooms[i].phase = NDS_NET_PHASE_MATCH;
            sRoomSeen[i] = sFrame;
            return;
        }
    }
    sMatchHold = NDS_NET_ROOM_EXPIRE;
}

/* Every port that plays has a fighter. The host's character select sees to it
 * (ndsMenuShellCssCheckReady); a match without one crashes all consoles while they
 * load it, so nobody offers or takes one. */
static u32 ndsNetConfigPlayable(const NdsMatchConfig *cfg)
{
    u32 i;

    for (i = 0u; i < NDS_NET_PORTS; i++)
    {
        if ((cfg->fighters[i].pkind != (u8)nFTPlayerKindNot) &&
            (cfg->fighters[i].fkind > (u8)nFTKindPlayableEnd))
            return 0u;
    }
    return 1u;
}

static void ndsNetGuestStart(const u8 *body, u32 len)
{
    NdsMatchConfig cfg;
    u32 seed;
    u32 host_port;
    u32 mask;
    u32 i;

    if (len < 8u + 4u + NDS_NET_DESC_BYTES + NDS_NET_ARENA_BYTES)
        return;
    seed = ndsNetGet32(body);
    if ((sStartReady != 0u) ||
        ((sStartPending != 0u) && (seed == sStartRound)))
    {
        sStartAckLeft = 8u;   /* the host has not heard us yet */
        return;
    }
    host_port = body[5];
    mask = body[6];
    if (((mask >> sLocalPort) & 1u) == 0u)
        return;
    ndsNetDescriptorRead(body + 12, &cfg);
    if (ndsNetConfigPlayable(&cfg) == 0u)
        return;
    gNdsMatchConfig = cfg;
    ndsMatchConfigApply(&gNdsMatchConfig);
    for (i = 0u; i < NDS_NET_PORTS; i++)
        gSCManagerTransferBattleState.players[i].handicap = body[8 + i];
    ndsNetLockstepConfigure(sSession, sLocalPort, host_port, mask);
    ndsNetLockstepSetSeed(seed);
    ndsNetLockstepSetArena(ndsNetGet16(body + 12u + NDS_NET_DESC_BYTES));
    sPhase = NDS_NET_PHASE_MATCH;
    /* Accepted, not yet committed: the host may still withdraw the start if
     * another guest (or this one's ACKs) never reaches it. */
    sStartPending = 1u;
    sStartPendingFrame = sFrame;
    sStartRound = seed;
    sStartAckLeft = 8u;
    ndsNetUiLine(21, " Starting the match...");
    /* No proposals until this console is back in the lobby: the host counts
     * a proposing player as present (ready for the next match). */
    sHaveProposal = 0u;
}

/* The host's verdict on a pending start. */
static void ndsNetGuestStartGo(void)
{
    if (sStartPending == 0u)
        return;
    sStartPending = 0u;
    sStartReady = 1u;
}

static void ndsNetGuestStartCancel(void)
{
    if (sStartPending == 0u)
        return;
    sStartPending = 0u;
    sStartReady = 0u;
    sStartAckLeft = 0u;
    sPhase = NDS_NET_PHASE_CSS;
    sHostLastHeard = sFrame;
    ndsNetLockstepDisarm();
    gNdsNetLobbyStartCancels++;
    ndsNetUiLine(21, " A player did not answer.");
}

static void ndsNetLobbyReceive(void)
{
    u8 buf[NDS_NET_MAX_PAYLOAD + 2u];
    u8 src[6];
    u32 len;

    while ((len = ndsNetLinkRecvPacket(src, buf, sizeof(buf))) != 0u)
    {
        u32 kind;
        u32 session;
        const u8 *body = buf + NDS_NET_HDR_BYTES;
        const u32 blen = (len > NDS_NET_HDR_BYTES) ? len - NDS_NET_HDR_BYTES : 0u;

        if (ndsNetHeaderRead(buf, len, &kind, &session) == 0u)
        {
            /* The game's packets, but of another protocol. */
            if (len >= NDS_NET_HDR_BYTES && buf[0] == 'S' && buf[1] == '6')
                sOtherHold = NDS_NET_ROOM_EXPIRE;
            continue;
        }
        if (sScanning != 0u && kind == NDS_NET_KIND_INPUT)
        {
            ndsNetRoomPlays(session);
            continue;
        }

        /* Any snapshot long enough for the build identity lists the room
         * (another build's shows as such); only a full one updates a guest. */
        if (kind == NDS_NET_KIND_LOBBY && blen >= NDS_NET_LOBBY_STAGE_AT)
        {
            if (sScanning != 0u)
                ndsNetRoomSeen(src, session, body);
            if (sRole == NDS_NET_ROLE_GUEST && session == sSession &&
                blen >= NDS_NET_LOBBY_BODY_BYTES && memcmp(src, sHostMac, 6) == 0)
            {
                u32 p;

                sHostLastHeard = sFrame;
                sPhase = body[2] & 3u;
                /* The host only snapshots from the lobby: a pending start
                 * it is no longer running was withdrawn. */
                if ((sStartPending != 0u) && (sPhase != NDS_NET_PHASE_MATCH))
                    ndsNetGuestStartCancel();
                sSnapTeamBattle = body[3];
                sHumanMask = body[4];
                memcpy(sHostName, body + 6, NDS_NET_NAME_LEN);
                sHostName[NDS_NET_NAME_LEN] = '\0';
                for (p = 0u; p < NDS_NET_PORTS; p++)
                    ndsNetSlotRead(body + 16 + p * NDS_NET_SLOT_BYTES, &sSnapSlots[p]);
                sStageCursor = body[NDS_NET_LOBBY_STAGE_AT];
                sHostUnlockMask = body[NDS_NET_LOBBY_STAGE_AT + 1u];
                memcpy(sHostRules, body + NDS_NET_LOBBY_RULES_AT,
                       NDS_NET_LOBBY_RULES_BYTES);
                for (p = 1u; p < NDS_NET_PORTS; p++)
                {
                    memcpy(sSnapNames[p], body + NDS_NET_LOBBY_NAMES_AT +
                                              (p - 1u) * NDS_NET_NAME_LEN,
                           NDS_NET_NAME_LEN);
                    sSnapNames[p][NDS_NET_NAME_LEN] = '\0';
                }
                for (p = 0u; p < 3u; p++)
                {
                    const u8 *w = body + NDS_NET_LOBBY_P7_AT + (p * 4u);

                    sHostP7[p] = (u32)w[0] | ((u32)w[1] << 8) |
                                 ((u32)w[2] << 16) | ((u32)w[3] << 24);
                }
                sSnapFresh = 1u;
                sSnapHeard = 1u;
                if (((sHumanMask >> sLocalPort) & 1u) == 0u)
                    sLost = 1u;   /* the host dropped us */
            }
            continue;
        }
        if (sRole == NDS_NET_ROLE_HOST && session == sSession)
        {
            u32 p;

            switch (kind)
            {
            case NDS_NET_KIND_JOIN_REQ:
                ndsNetHostJoin(src, body, blen);
                break;
            case NDS_NET_KIND_PROPOSE:
                p = (blen >= 2u + NDS_NET_SLOT_BYTES) ? body[0] : NDS_NET_PORTS;
                if (p > 0u && p < NDS_NET_PORTS && sMembers[p].active != 0u &&
                    memcmp(sMembers[p].mac, src, 6) == 0)
                {
                    ndsNetSlotRead(body + 2, &sMembers[p].proposal);
                    sMembers[p].has_proposal = 1u;
                    sMembers[p].present = 1u;
                    sMembers[p].last_heard = sFrame;
                }
                break;
            case NDS_NET_KIND_LEAVE:
                p = (blen >= 1u) ? body[0] : NDS_NET_PORTS;
                if (p > 0u && p < NDS_NET_PORTS && sMembers[p].active != 0u &&
                    memcmp(sMembers[p].mac, src, 6) == 0)
                {
                    sMembers[p].active = 0u;
                    gNdsNetLobbyDrops++;
                    ndsNetHostUpdateMask();
                }
                break;
            case NDS_NET_KIND_START_ACK:
                p = (blen >= 6u) ? body[0] : NDS_NET_PORTS;
                if (p > 0u && p < NDS_NET_PORTS && sMembers[p].active != 0u &&
                    memcmp(sMembers[p].mac, src, 6) == 0)
                {
                    /* An ACK of a withdrawn round still proves the member is
                     * there; only the round on offer counts as an answer. */
                    if (ndsNetGet32(body + 2) == sStartRound)
                        sMembers[p].start_acked = 1u;
                    sMembers[p].last_heard = sFrame;
                }
                break;
            default:
                break;
            }
            continue;
        }
        if (kind == NDS_NET_KIND_JOIN_ACK && sJoinState == 1u &&
            session == sJoinSession && blen >= 8u && memcmp(body, sMyMac, 6) == 0)
        {
            if (body[7] == 2u)
            {
                sJoinState = 4u;
            }
            else if (body[7] == 0u && body[6] < NDS_NET_PORTS)
            {
                sRole = NDS_NET_ROLE_GUEST;
                sSession = session;
                sLocalPort = body[6];
                sHostLastHeard = sFrame;
                sScanning = 0u;
                sPhase = NDS_NET_PHASE_CSS;
                sJoinState = 2u;
            }
            else
            {
                sJoinState = 3u;
            }
            continue;
        }
        /* The host's own messages, from the host's MAC as the guests' are
         * from theirs: the session id alone rides every packet in the clear. */
        if (sRole == NDS_NET_ROLE_GUEST && session == sSession &&
            memcmp(src, sHostMac, 6) == 0)
        {
            if (kind == NDS_NET_KIND_START)
                ndsNetGuestStart(body, blen);
            else if (kind == NDS_NET_KIND_START_GO && blen >= 4u &&
                     ndsNetGet32(body) == sStartRound)
                ndsNetGuestStartGo();
            else if (kind == NDS_NET_KIND_START_CANCEL && blen >= 4u &&
                     ndsNetGet32(body) == sStartRound)
                ndsNetGuestStartCancel();
            else if (kind == NDS_NET_KIND_INPUT)
                ndsNetGuestStartGo(); /* the host is already playing */
            else if (kind == NDS_NET_KIND_LEAVE && blen >= 1u && body[0] == 0xFFu)
                sLost = 1u;
        }
    }
}

/* --- Send ---------------------------------------------------------------- */

/* The rules the host's VS menu committed to gNdsMatchConfig: rule, time,
 * stocks, item rate, and whether any item and team attack are on. */
static void ndsNetRulesWrite(u8 *p)
{
    p[0] = gNdsMatchConfig.game_rules;
    p[1] = gNdsMatchConfig.time_limit;
    p[2] = gNdsMatchConfig.stocks;
    p[3] = gNdsMatchConfig.item_appearance_rate;
    p[4] = (u8)(((gNdsMatchConfig.item_toggles != 0u) ? 1u : 0u) |
                ((gNdsMatchConfig.is_team_attack != FALSE) ? 2u : 0u));
}

static void ndsNetHostSendLobby(void)
{
    u8 buf[NDS_NET_HDR_BYTES + NDS_NET_LOBBY_BODY_BYTES];
    u32 n = ndsNetHeaderWrite(buf, NDS_NET_KIND_LOBBY, sSession);
    u32 p;

    ndsNetPut16(buf + n, sRevision);
    buf[n + 2] = (u8)sPhase;
    buf[n + 3] = (u8)sHostTeamBattle;
    buf[n + 4] = (u8)sHumanMask;
    buf[n + 5] = (sPhase == NDS_NET_PHASE_CSS &&
                  ndsNetPopCount(sHumanMask) < NDS_NET_PORTS) ? 1u : 0u;
    memcpy(buf + n + 6, sMyName, NDS_NET_NAME_LEN);
    n += 16u;
    for (p = 0u; p < NDS_NET_PORTS; p++)
    {
        ndsNetSlotWrite(buf + n, &sHostSlots[p]);
        n += NDS_NET_SLOT_BYTES;
    }
    memcpy(buf + n, sBuildId, NDS_NET_BUILD_ID_BYTES);
    n += NDS_NET_BUILD_ID_BYTES;
    buf[n++] = (u8)sStageCursor;
    buf[n++] = gSCManagerBackupData.unlock_mask;
    ndsNetRulesWrite(buf + n);
    n += NDS_NET_LOBBY_RULES_BYTES;
    for (p = 1u; p < NDS_NET_PORTS; p++)
    {
        if (sMembers[p].active != 0u)
            memcpy(buf + n, sMembers[p].name, NDS_NET_NAME_LEN);
        else
            memset(buf + n, 0, NDS_NET_NAME_LEN);
        n += NDS_NET_NAME_LEN;
    }
    {
        u32 words[3];
        u32 w;

        ndsP7Masks(words, &words[2]);
        for (w = 0u; w < 3u; w++)
        {
            buf[n++] = (u8)words[w];
            buf[n++] = (u8)(words[w] >> 8);
            buf[n++] = (u8)(words[w] >> 16);
            buf[n++] = (u8)(words[w] >> 24);
        }
    }
    ndsNetSend(buf, n);
}

static void ndsNetGuestSendProposal(void)
{
    u8 buf[NDS_NET_HDR_BYTES + 2u + NDS_NET_SLOT_BYTES];
    u32 n = ndsNetHeaderWrite(buf, NDS_NET_KIND_PROPOSE, sSession);

    buf[n++] = (u8)sLocalPort;
    buf[n++] = 0u;
    ndsNetSlotWrite(buf + n, &sMyProposal);
    n += NDS_NET_SLOT_BYTES;
    ndsNetSend(buf, n);
}

static void ndsNetGuestSendStartAck(void)
{
    u8 buf[NDS_NET_HDR_BYTES + 6u];
    u32 n = ndsNetHeaderWrite(buf, NDS_NET_KIND_START_ACK, sSession);

    buf[n++] = (u8)sLocalPort;
    buf[n++] = 0u;
    ndsNetPut32(buf + n, sStartRound);
    n += 4u;
    ndsNetSend(buf, n);
}

void ndsNetLobbyPump(void)
{
    u32 p;

    sFrame++;
    if (ndsNetLinkRunning() == 0u)
        return;
    ndsNetLobbyReceive();

    if (sScanning != 0u)
    {
        for (p = 0u; p < NDS_NET_MAX_ROOMS; p++)
        {
            if (sRooms[p].session != 0u && (sFrame - sRoomSeen[p]) > NDS_NET_ROOM_EXPIRE)
                sRooms[p].session = 0u;
        }
        if (sMatchHold != 0u)
            sMatchHold--;
        if (sOtherHold != 0u)
            sOtherHold--;
    }
    if (sRole == NDS_NET_ROLE_HOST)
    {
        for (p = 1u; p < NDS_NET_PORTS; p++)
        {
            if (sMembers[p].active != 0u && sPhase != NDS_NET_PHASE_MATCH &&
                (s32)(sFrame - sGraceUntil) > 0 &&
                (sFrame - sMembers[p].last_heard) > NDS_NET_LOBBY_TIMEOUT)
            {
                sMembers[p].active = 0u;
                gNdsNetLobbyDrops++;
                ndsNetHostUpdateMask();
            }
        }
        if ((sFrame % NDS_NET_LOBBY_SEND_EVERY) == 0u)
            ndsNetHostSendLobby();
    }
    else if (sRole == NDS_NET_ROLE_GUEST)
    {
        if (sPhase != NDS_NET_PHASE_MATCH && (s32)(sFrame - sGraceUntil) > 0 &&
            (sFrame - sHostLastHeard) > NDS_NET_LOBBY_TIMEOUT)
            sLost = 1u;
        if (sStartPending != 0u)
        {
            if ((sFrame - sStartPendingFrame) > NDS_NET_START_PENDING_TIMEOUT)
                ndsNetGuestStartCancel();
            else if (sStartAckLeft != 0u || (sFrame & 1u) == 0u)
            {
                if (sStartAckLeft != 0u)
                    sStartAckLeft--;
                ndsNetGuestSendStartAck();
            }
        }
        else if (sStartAckLeft != 0u)
        {
            sStartAckLeft--;
            ndsNetGuestSendStartAck();
        }
        else if (sHaveProposal != 0u && (sFrame % NDS_NET_LOBBY_SEND_EVERY) == 1u)
        {
            ndsNetGuestSendProposal();
        }
    }
}

/* --- Host API ------------------------------------------------------------ */

void ndsNetLobbyHostPublish(const NdsNetLobbySlot slots[4], uint32_t team_battle)
{
    if (memcmp(sHostSlots, slots, sizeof(sHostSlots)) != 0 ||
        sHostTeamBattle != team_battle)
    {
        memcpy(sHostSlots, slots, sizeof(sHostSlots));
        sHostTeamBattle = team_battle;
        sRevision++;
    }
}

void ndsNetLobbyHostSetStageCursor(uint32_t slot)
{
    if (sRole == NDS_NET_ROLE_HOST)
        sStageCursor = slot;
}

uint32_t ndsNetLobbyStageCursor(void)
{
    return sStageCursor;
}

uint32_t ndsNetLobbyHostMemberPresent(uint32_t port)
{
    if (sRole != NDS_NET_ROLE_HOST || port >= NDS_NET_PORTS)
        return 0u;
    return (port == 0u) ? 1u : sMembers[port].present;
}

uint32_t ndsNetLobbyHostTakeProposal(uint32_t port, NdsNetLobbySlot *slot)
{
    if (sRole != NDS_NET_ROLE_HOST || port == 0u || port >= NDS_NET_PORTS ||
        sMembers[port].active == 0u || sMembers[port].has_proposal == 0u)
        return 0u;
    *slot = sMembers[port].proposal;
    sMembers[port].has_proposal = 0u;
    return 1u;
}

void ndsNetLobbyHostSetPhase(uint32_t phase)
{
    if (sRole == NDS_NET_ROLE_HOST && sPhase != phase)
    {
        sPhase = phase;
        sRevision++;
        ndsNetHostSendLobby();
    }
}

#if NDS_NET_LAB_SWEEP
extern s32 ftParamGetCostumeCommonID(s32 fkind, s32 color);

volatile u32 gNdsNetLabSweepMatches;
/* Nonzero replays one reported setup instead of the sweep
 * (ndsNetLabSweepDescriptor): built in (NDS_NET_LAB_SWEEP_REPRO) or poked by
 * a harness. */
volatile u32 gNdsNetLabSweepRepro = NDS_NET_LAB_SWEEP_REPRO;


/* Lab sweep (plan 7.4): the host's descriptor walks the nine VS stages and
 * the roster, adding two level-9 CPUs (Kirby among them, for copies) and
 * every item at the highest rate, in one-minute time matches (ties go to
 * sudden death). The guest receives it like any other descriptor. */
static void ndsNetLabSweepDescriptor(NdsMatchConfig *cfg)
{
    static const u8 kStages[9] = {
        nGRKindPupupu, nGRKindCastle, nGRKindSector, nGRKindJungle,
        nGRKindZebes, nGRKindHyrule, nGRKindYoster, nGRKindYamabuki,
        nGRKindInishie,
    };
    static const u8 kRoster[12] = {
        nFTKindKirby, nFTKindSamus, nFTKindLink, nFTKindYoshi,
        nFTKindCaptain, nFTKindPikachu, nFTKindPurin, nFTKindNess,
        nFTKindKirby, nFTKindFox, nFTKindDonkey, nFTKindLuigi,
    };
    static const u8 kAllRows[NDS_ITEM_SWITCH_TOGGLE_COUNT] = {
        1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u,
    };
    const u32 m = gNdsNetLabSweepMatches++;
    u32 i;

    if (gNdsNetLabSweepRepro == 3u)
    {
        /* Owner, 2026-10-11: four-player matches froze on Hyrule and Sector
         * Z, and a two-player Hyrule match ran at 3 FPS. Four heavy content
         * mixes in turn -- a human on every console's port (two or more) and
         * level-9 CPUs on the rest, Kirby in one for copies -- on those two
         * stages, every item at the highest rate, five-minute time. */
        static const u8 kStressStages[2] = { nGRKindHyrule, nGRKindSector };
        static const u8 kStressContent[4][NDS_NET_PORTS] = {
            { 4u, 9u, 19u, 14u },  /* Bowser, Crash, Ike, Dedede (Banjo, 12, retired) */
            { 13u, 10u, 16u, 3u }, /* Sonic, Lanky, Meta Knight, Wolf */
            { 2u, 8u, 18u, 0u },   /* Ganondorf, Peach, Snake, Kirby */
            { 5u, 6u, 11u, 17u },  /* Marth, Roy, Sheik, MRGAW */
        };
        const u8 *row = kStressContent[m % 4u];

        cfg->gkind = kStressStages[m % 2u];
        for (i = 0u; i < NDS_NET_PORTS; i++)
        {
            NdsMatchFighterConfig *f = &cfg->fighters[i];
            const NDSP4Fighter *p4 = (row[i] != 0u) ? ndsP4Fighter(row[i]) : NULL;

            /* A console in the room keeps its port human: the character
             * select reopens on these picks after the match, and a member's
             * port made a CPU is one the host resets and that console's
             * autopilot never picks again (three consoles stalled there). */
            f->pkind = ((i < 2u) || (sMembers[i].active != 0u)) ?
                nFTPlayerKindMan : nFTPlayerKindCom;
            f->fkind = (p4 != NULL) ? (u8)p4->parent_kind : (u8)nFTKindKirby;
            f->p4_content = (p4 != NULL) ? row[i] : 0u;
            f->level = 9u;
            f->team = (u8)i;
            f->costume = 0u;
            f->shade = 0u;
        }
        cfg->is_team_battle = FALSE;
        cfg->is_team_attack = FALSE;
        cfg->game_rules = SCBATTLE_GAMERULE_TIME;
        cfg->time_limit = 5u;
        cfg->item_toggles = ndsMatchConfigItemTogglesFromRows(kAllRows);
        cfg->item_appearance_rate = nSCBattleItemSwitchVeryHigh;
        ndsMatchConfigApply(cfg);
        return;
    }
    if (gNdsNetLabSweepRepro == 4u)
    {
        /* Owner, 2026-10-12 (play-1012y on two consoles): freezes with these
         * pairs on Hyrule, Peach's Castle, Sector Z and Kongo Jungle, and a
         * capsule one console showed as a Poke Ball. The two humans (host,
         * guest) and, in the three-player row, a level-9 CPU; a content of
         * 0 is the original cast on the row's kind. Every item at Medium,
         * the shipped default, in two-minute time. */
        static const struct
        {
            u8 gkind;
            u8 content[3];
            u8 fkind[3];
        } kOwner[7] = {
            { nGRKindHyrule, { 9u, 0u, 0u }, { 0u, nFTKindMMario, nFTKindNull } },
            { nGRKindHyrule, { 17u, 15u, 0u }, { 0u, 0u, nFTKindNull } },
            { nGRKindCastle, { 0u, 4u, 0u }, { nFTKindKirby, 0u, nFTKindNull } },
            { nGRKindHyrule, { 6u, 8u, 0u }, { 0u, 0u, nFTKindNull } },
            { nGRKindSector, { 15u, 16u, 0u }, { 0u, 0u, nFTKindNess } },
            { nGRKindJungle, { 4u, 17u, 0u }, { 0u, 0u, nFTKindNull } },
            { nGRKindJungle, { 18u, 14u, 0u }, { 0u, 0u, nFTKindNull } },
        };
        const u32 row = m % 7u;

        cfg->gkind = kOwner[row].gkind;
        for (i = 0u; i < NDS_NET_PORTS; i++)
        {
            NdsMatchFighterConfig *f = &cfg->fighters[i];
            const u32 content = (i < 3u) ? kOwner[row].content[i] : 0u;
            const NDSP4Fighter *p4 = (content != 0u) ? ndsP4Fighter(content) : NULL;
            const u32 fkind = (p4 != NULL) ? (u32)p4->parent_kind :
                              (i < 3u) ? kOwner[row].fkind[i] : (u32)nFTKindNull;

            f->pkind = (fkind == nFTKindNull) ? nFTPlayerKindNot :
                       (i < 2u) ? nFTPlayerKindMan : nFTPlayerKindCom;
            f->fkind = (u8)fkind;
            f->p4_content = (p4 != NULL) ? (u8)content : 0u;
            f->level = 9u;
            f->team = (u8)i;
            f->costume = ((p4 == NULL) && (fkind != nFTKindNull)) ?
                (u8)ftParamGetCostumeCommonID((s32)fkind, (s32)i) : 0u;
            f->shade = 0u;
        }
        cfg->is_team_battle = FALSE;
        cfg->is_team_attack = FALSE;
        cfg->game_rules = SCBATTLE_GAMERULE_TIME;
        cfg->time_limit = 2u;
        cfg->item_toggles = ~0u;
        cfg->item_appearance_rate = nSCBattleItemSwitchMiddle;
        ndsMatchConfigApply(cfg);
        return;
    }
    if (gNdsNetLabSweepRepro != 0u)
    {
        /* Reported two-human setups, no CPUs, every item on. 1: Kirby (host)
         * against Yoshi (guest) on Hyrule, two-minute time, items at Medium.
         * 2 (owner, 2026-10-07: a freeze in some match): Donkey Kong (host)
         * against Luigi (guest), each VS stage in turn, one-minute time,
         * items at the highest rate. */
        const u32 dk = (gNdsNetLabSweepRepro == 2u) ? 1u : 0u;

        cfg->gkind = (dk != 0u) ? kStages[m % 9u] : nGRKindHyrule;
        for (i = 0u; i < NDS_NET_PORTS; i++)
        {
            NdsMatchFighterConfig *f = &cfg->fighters[i];

            f->pkind = (i < 2u) ? nFTPlayerKindMan : nFTPlayerKindNot;
            f->fkind = (i == 0u) ? ((dk != 0u) ? nFTKindDonkey : nFTKindKirby) :
                       (i == 1u) ? ((dk != 0u) ? nFTKindLuigi : nFTKindYoshi) :
                       nFTKindNull;
            f->team = (u8)i;
            f->costume = (i < 2u) ?
                (u8)ftParamGetCostumeCommonID((s32)f->fkind, (s32)i) : 0u;
            f->shade = 0u;
        }
        cfg->is_team_battle = FALSE;
        cfg->is_team_attack = FALSE;
        cfg->game_rules = SCBATTLE_GAMERULE_TIME;
        cfg->time_limit = (dk != 0u) ? 1u : 2u;
        cfg->item_toggles = ndsMatchConfigItemTogglesFromRows(kAllRows);
        cfg->item_appearance_rate = (dk != 0u) ? nSCBattleItemSwitchVeryHigh :
                                                 nSCBattleItemSwitchMiddle;
        ndsMatchConfigApply(cfg);
        return;
    }
    cfg->gkind = kStages[m % 9u];
    for (i = 2u; i < NDS_NET_PORTS; i++)
    {
        NdsMatchFighterConfig *f = &cfg->fighters[i];

        if (sMembers[i].active != 0u)
            continue; /* a console in the room keeps its own pick */
        f->pkind = nFTPlayerKindCom;
        f->fkind = kRoster[(2u * m + i) % 12u];
        f->level = 9u;
        f->team = (u8)((i == 2u) ? nSCBattleTeamIDGreen : nSCBattleTeamIDBlue);
        f->costume = (u8)ftParamGetCostumeCommonID((s32)f->fkind, (s32)i);
        f->shade = 0u;
    }
    cfg->is_team_battle = FALSE;
    cfg->is_team_attack = FALSE;
    cfg->game_rules = SCBATTLE_GAMERULE_TIME;
    cfg->time_limit = 1u;
    cfg->item_toggles = ndsMatchConfigItemTogglesFromRows(kAllRows);
    cfg->item_appearance_rate = nSCBattleItemSwitchVeryHigh;
    ndsMatchConfigApply(cfg);
}
#endif

int ndsNetLobbyHostStartMatch(void)
{
    u8 buf[NDS_NET_HDR_BYTES + 12u + NDS_NET_DESC_BYTES + NDS_NET_ARENA_BYTES];
    u32 arena = ndsNetArenaUnits();
    const u32 seed = ((u32)cpuGetTiming() * 2246822519u) ^ (sFrame * 3266489917u) ^ sSession;
    u32 n;
    u32 p;
    u32 f;
    u32 waiting = 0u;

    if (sRole != NDS_NET_ROLE_HOST)
        return -1;
    for (p = 1u; p < NDS_NET_PORTS; p++)
    {
        sMembers[p].start_acked = 0u;
        if ((sMembers[p].active != 0u) && (sMembers[p].arena < arena))
            arena = sMembers[p].arena;
    }
    sStartRound = seed;
    sPhase = NDS_NET_PHASE_MATCH;
    memset(buf, 0, sizeof(buf));
    n = ndsNetHeaderWrite(buf, NDS_NET_KIND_START, sSession);
    ndsNetPut32(buf + n, seed);
    buf[n + 4] = (u8)NDS_NET_DELAY_LEAST;
    buf[n + 5] = 0u; /* host port */
    buf[n + 6] = (u8)sHumanMask;
    buf[n + 7] = 0u;
    for (p = 0u; p < NDS_NET_PORTS; p++)
        buf[n + 8 + p] = gSCManagerTransferBattleState.players[p].handicap;
#if NDS_NET_LAB_SWEEP
    ndsNetLabSweepDescriptor(&gNdsMatchConfig);
#endif
    if (ndsNetConfigPlayable(&gNdsMatchConfig) == 0u)
    {
        gNdsNetLobbyStartFailures++;
        sPhase = NDS_NET_PHASE_CSS;
        return -1;
    }
    ndsNetDescriptorWrite(buf + n + 12, &gNdsMatchConfig);
    n += 12u + NDS_NET_DESC_BYTES;
    ndsNetPut16(buf + n, arena);
    n += NDS_NET_ARENA_BYTES;

    for (f = 0u; f < NDS_NET_START_TIMEOUT; f++)
    {
        if ((f % 3u) == 0u)
            ndsNetSend(buf, n);
        sFrame++;
        ndsNetLobbyReceive();
        waiting = 0u;
        for (p = 1u; p < NDS_NET_PORTS; p++)
        {
            if (sMembers[p].active != 0u && sMembers[p].start_acked == 0u)
                waiting++;
        }
        if (waiting == 0u)
            break;
        swiWaitForVBlank();
        /* Up to 5 s for a guest's answer (a slow card's load): alive. */
        NDS_FREEZE_DIAGNOSTICS_NET_WAIT();
    }
    /* The verdict, repeated: a guest that misses every GO still sees this
     * console's first lockstep packet; one that misses every CANCEL sees the
     * next lobby snapshot. */
    n = ndsNetHeaderWrite(buf, (waiting != 0u) ? NDS_NET_KIND_START_CANCEL :
                                                 NDS_NET_KIND_START_GO, sSession);
    ndsNetPut32(buf + n, seed);
    n += 4u;
    for (f = 0u; f < NDS_NET_START_VERDICT_SENDS; f++)
    {
        ndsNetSend(buf, n);
        sFrame++;
        swiWaitForVBlank();
        NDS_FREEZE_DIAGNOSTICS_NET_WAIT();
    }
    if (waiting != 0u)
    {
        gNdsNetLobbyStartFailures++;
        sPhase = NDS_NET_PHASE_CSS;
        return -1;
    }
    gNdsNetLobbyStarts++;
    ndsNetLockstepConfigure(sSession, 0u, 0u, sHumanMask);
    ndsNetLockstepSetSeed(seed);
    ndsNetLockstepSetArena(arena);
    return 0;
}

/* --- Guest API ----------------------------------------------------------- */

uint32_t ndsNetLobbyGuestHeardHost(void)
{
    return (sRole == NDS_NET_ROLE_GUEST) ? sSnapHeard : 0u;
}

uint32_t ndsNetLobbyGuestSnapshot(NdsNetLobbySlot slots[4], uint32_t *team_battle)
{
    if (sRole != NDS_NET_ROLE_GUEST || sSnapFresh == 0u)
        return 0u;
    memcpy(slots, sSnapSlots, sizeof(sSnapSlots));
    *team_battle = sSnapTeamBattle;
    sSnapFresh = 0u;
    return 1u;
}

void ndsNetLobbyGuestPropose(const NdsNetLobbySlot *mine)
{
    sMyProposal = *mine;
    sHaveProposal = 1u;
}

uint32_t ndsNetLobbyGuestStartReady(void)
{
    return (sRole == NDS_NET_ROLE_GUEST) ? sStartReady : 0u;
}

void ndsNetLobbyMatchOver(void)
{
    ndsNetLockstepDisarm();
    sStartReady = 0u;
    sStartAckLeft = 0u;
    sStartPending = 0u;
    sGraceUntil = sFrame + 60u * 60u;
    if (sRole == NDS_NET_ROLE_HOST)
    {
        u32 p;

        /* Everyone was busy fighting: nobody timed out meanwhile, and nobody
         * counts as ready until they propose from the lobby again. */
        for (p = 1u; p < NDS_NET_PORTS; p++)
        {
            sMembers[p].last_heard = sFrame;
            sMembers[p].present = 0u;
            sMembers[p].has_proposal = 0u;
        }
        sPhase = NDS_NET_PHASE_CSS;
        sRevision++;
    }
    else if (sRole == NDS_NET_ROLE_GUEST)
    {
        sHostLastHeard = sFrame;
        sPhase = NDS_NET_PHASE_CSS;
    }
}

uint32_t ndsNetLobbyUnlockMask(void)
{
    return (sRole == NDS_NET_ROLE_GUEST) ? sHostUnlockMask :
        (u32)gSCManagerBackupData.unlock_mask;
}

static void ndsNetLobbyP7Words(u32 words[3])
{
    if (sRole == NDS_NET_ROLE_GUEST)
    {
        words[0] = sHostP7[0];
        words[1] = sHostP7[1];
        words[2] = sHostP7[2];
        return;
    }
    ndsP7Masks(words, &words[2]);
}

uint32_t ndsNetLobbyP7FighterOpen(uint32_t sel)
{
    u32 words[3];

    if (sel >= 64u)
    {
        return FALSE;
    }
    ndsNetLobbyP7Words(words);
    return ((words[sel >> 5] >> (sel & 31u)) & 1u) ? TRUE : FALSE;
}

uint32_t ndsNetLobbyP7StageOpen(uint32_t stage)
{
    u32 words[3];

    if (stage >= 32u)
    {
        return FALSE;
    }
    ndsNetLobbyP7Words(words);
    return ((words[2] >> stage) & 1u) ? TRUE : FALSE;
}

uint32_t ndsNetLobbyGuestRules(uint8_t rules[3])
{
    if ((sRole != NDS_NET_ROLE_GUEST) ||
        ((sHostRules[0] & (SCBATTLE_GAMERULE_TIME | SCBATTLE_GAMERULE_STOCK)) == 0u))
        return 0u;
    rules[0] = sHostRules[0];
    rules[1] = sHostRules[1];
    rules[2] = sHostRules[2];
    return 1u;
}

void ndsNetLobbyRulesText(char out[NDS_NET_RULES_TEXT_LEN + 1u])
{
    static const char *const kRates[] = {
        "off", "very low", "low", "medium", "high", "very high",
    };
    u8 rules[NDS_NET_LOBBY_RULES_BYTES];
    const char *items;
    char rule[16];

    if (sRole == NDS_NET_ROLE_GUEST)
        memcpy(rules, sHostRules, sizeof(rules));
    else
        ndsNetRulesWrite(rules);
    if ((rules[0] & (SCBATTLE_GAMERULE_TIME | SCBATTLE_GAMERULE_STOCK)) == 0u)
    {
        out[0] = '\0'; /* no snapshot yet */
        return;
    }
    items =(((rules[4] & 1u) == 0u) || (rules[3] == 0u) ||
             (rules[3] >= (u8)nSCBattleItemSwitchEnumCount)) ?
        "off" : kRates[rules[3]];
    if ((rules[0] & SCBATTLE_GAMERULE_STOCK) != 0u)
        sniprintf(rule, sizeof(rule), "Stock %u", (unsigned)rules[2] + 1u);
    else if (rules[1] == SCBATTLE_TIMELIMIT_INFINITE)
        sniprintf(rule, sizeof(rule), "No time limit");
    else
        sniprintf(rule, sizeof(rule), "Time %u:00", (unsigned)rules[1]);
    sniprintf(out, NDS_NET_RULES_TEXT_LEN + 1u, " %s, items %s%s", rule, items,
              ((rules[4] & 2u) != 0u) ? ", TA" : "");
}

uint32_t ndsNetLobbyMemberLeft(const uint8_t mac[6], uint32_t port)
{
    if (sRole == NDS_NET_ROLE_HOST)
    {
        if (port == 0u || port >= NDS_NET_PORTS || sMembers[port].active == 0u ||
            memcmp(sMembers[port].mac, mac, 6) != 0)
            return 0u;
        sMembers[port].active = 0u;
        gNdsNetLobbyDrops++;
        ndsNetHostUpdateMask();
        return 1u;
    }
    if (sRole == NDS_NET_ROLE_GUEST)
    {
        if (port == 0xFFu)
        {
            if (memcmp(sHostMac, mac, 6) != 0)
                return 0u;
            sLost = 1u;
            return 1u;
        }
        /* Another guest: the host drops it and publishes the new room. */
        return (port < NDS_NET_PORTS && port != sLocalPort) ? 1u : 0u;
    }
    return 0u;
}
