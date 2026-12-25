/* The freeze report: a heartbeat every presented frame beats -- any scene's
 * present (ndsPlatformEndFrame, the loads' held presents too) and each battle
 * frame's end -- and a frame unfinished for three to four seconds trips it,
 * from boot on; the boot and each scene's load get twenty seconds until the
 * scene's first frame. The game's storage requests and the lockstep's and the
 * lobby's waits for another console count as beats. Then the exception handlers, breadcrumbs, and the
 * lower-screen report of where the game thread and the interrupted code
 * stood, with the build id, scene, stage, roster and heap. Built into the
 * ship target (NDS_FREEZE_DIAGNOSTICS, Makefile) and wired in through the
 * NDS_FREEZE_DIAGNOSTICS_* macros, no-ops elsewhere. The report's drawing is
 * cold code (it runs only on a freeze). */

#include <nds.h>
#include <stdio.h>

#include <calico/system/tick.h>

#include <nds/nds_audio_bgm.h>
#include <nds/nds_audio_fgm.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_cold.h>
#include <nds/nds_freeze_diagnostics.h>
#include <nds/nds_lower_screen.h>
#include <nds/nds_startup.h>
#include <nds/nds_video.h>

#define NDS_FREEZE_DIAGNOSTICS_REPORT_STALL 0x5354414cu /* STAL */
#define NDS_FREEZE_DIAGNOSTICS_REPORT_EXCEPTION 0x45584350u /* EXCP */
#define NDS_FREEZE_DIAGNOSTICS_WATCHDOG_HZ 1u
/* From the boot (video setup) or a scene's entry to its first frame: a
 * scene's load presents nothing for seconds -- on the emulator's card timing
 * a VS battle's 2.4 s, the 1P Polygon Team stage's 3.4 s; at 1 MB/s (the S2
 * slow-card lab) the VS battle's 11.2 s -- so it gets this many samples
 * without a beat; once the scene presents a frame
 * (NDS_FREEZE_DIAGNOSTICS_FRAME), NDS_FREEZE_DIAGNOSTICS_STALE_SAMPLES (the
 * header) do. */
#define NDS_FREEZE_DIAGNOSTICS_LOAD_SAMPLES 20u
#define NDS_FREEZE_DIAGNOSTICS_VISIBLE_ROWS 24u
#define NDS_FREEZE_DIAGNOSTICS_COLUMNS 32u
/* scripts/nds_net_build_id.py: the first eight bytes of the hash of the
 * loadable code and every NitroFS file, which the build log prints. */
#define NDS_FREEZE_DIAGNOSTICS_BUILD_ID_PATH "nitro:/net/build.id"

volatile u32 gNdsFreezeDiagnosticsHeartbeat;
volatile u32 gNdsFreezeDiagnosticsLastBreadcrumb;
volatile u32 gNdsFreezeDiagnosticsBreadcrumbWriteCount;
volatile u32 gNdsFreezeDiagnosticsBreadcrumbs[
    NDS_FREEZE_DIAGNOSTICS_BREADCRUMB_COUNT];
volatile u32 gNdsFreezeDiagnosticsInterruptedPC;
volatile u32 gNdsFreezeDiagnosticsInterruptedLR;
volatile u32 gNdsFreezeDiagnosticsWatchdogTripCount;
volatile u32 gNdsFreezeDiagnosticsFgmEnterCount;
volatile u32 gNdsFreezeDiagnosticsFgmReturnCount;
volatile u32 gNdsFreezeDiagnosticsLastFgmID;
volatile s32 gNdsFreezeDiagnosticsLastFgmChannel = -1;
volatile u32 gNdsFreezeDiagnosticsSwapPending;
volatile u32 gNdsFreezeDiagnosticsForceTrip;
volatile u32 gNdsFreezeDiagnosticsReportKind;
volatile u32 gNdsFreezeDiagnosticsReportGXStatus;
volatile u32 gNdsFreezeDiagnosticsReportPolygonCount;
volatile u32 gNdsFreezeDiagnosticsReportVertexCount;
volatile u32 gNdsFreezeDiagnosticsReportIpcFifo;
volatile u32 gNdsFreezeDiagnosticsReportIpcSync;
volatile u32 gNdsFreezeDiagnosticsReportPresentedFrames;
volatile u32 gNdsFreezeDiagnosticsReportLogicFrames;
/* Samples without a beat that trip the report: the load budget from the boot
 * or a scene's entry until the scene's first frame, then the frame budget. */
volatile u32 gNdsFreezeDiagnosticsStaleLimit;

VoidFn gNdsFreezeDiagnosticsOriginalIrqVector;
void ndsFreezeDiagnosticsIrqVector(void);

static TickTask sNdsFreezeDiagnosticsWatchdogTask;
static u16 *sNdsFreezeDiagnosticsConsoleMap;
static u16 sNdsFreezeDiagnosticsFontBase;
static u16 sNdsFreezeDiagnosticsFontPalette;
static u16 sNdsFreezeDiagnosticsAsciiOffset;
static u16 sNdsFreezeDiagnosticsCharacterCount;
static u32 sNdsFreezeDiagnosticsLastHeartbeat;
static u32 sNdsFreezeDiagnosticsLastRequests;
static u32 sNdsFreezeDiagnosticsStaleSamples;
static u32 sNdsFreezeDiagnosticsInitialized;
/* net/build.id's eight bytes as two big-endian words (0 when unread). */
static u32 sNdsFreezeDiagnosticsBuildId[2];
/* The game's thread, so a report can show where it waits when it is blocked
 * (the interrupted PC is then the idle thread's). */
static Thread *sNdsFreezeDiagnosticsMainThread;
static u32 sNdsFreezeDiagnosticsReporting;
/* The lower screen's sprite enable before a report hid it (the battle HUD's
 * timer and damage meters are sprites over the text). */
static u32 sNdsFreezeDiagnosticsSubSprites;

static void ndsFreezeDiagnosticsShowSubSprites(void)
{
    REG_DISPCNT_SUB |= sNdsFreezeDiagnosticsSubSprites;
    sNdsFreezeDiagnosticsSubSprites = 0u;
}

/* Counters the report shows when their owners are linked (the net session,
 * the ARM9 storage client, the radio link, the BGM client). */
extern volatile u32 gNdsNetSessionState __attribute__((weak));
extern volatile u32 gNdsNetBatch __attribute__((weak));
extern volatile u32 gNdsNetStallMaxVBlanks __attribute__((weak));
extern volatile u32 gNdsNetPacketsSent __attribute__((weak));
extern volatile u32 gNdsNetPacketsRecv __attribute__((weak));
extern volatile uint32_t gNdsAudioStorageRequests __attribute__((weak));
extern volatile uint32_t gNdsAudioStorageFailures __attribute__((weak));
extern u32 ndsNetLinkStat(u32 index) __attribute__((weak));
extern u32 ndsAudioBgmReportSequence(void) __attribute__((weak));
/* The ARM7 storage service's health line and the ARM9's resends
 * (nds_audio_storage.c); the last DMA0 / geometry-FIFO stall the renderer
 * cleared (ndsGxDma0WaitSlow). */
extern const NdsAudioStorageHealth *ndsAudioStorageHealth(void)
    __attribute__((weak));
extern volatile uint32_t gNdsAudioStorageResends __attribute__((weak));
extern volatile u32 gNdsGxStallCount __attribute__((weak));
extern volatile u32 gNdsGxStallSite __attribute__((weak));
extern volatile u32 gNdsGxStallGxstat __attribute__((weak));
extern volatile u32 gNdsGxStallDmaCnt __attribute__((weak));
extern volatile u32 gNdsGxStallPowcnt __attribute__((weak));
extern volatile u32 gNdsGxStallDisp3dcnt __attribute__((weak));
extern volatile u32 gNdsGxStallDispcnt __attribute__((weak));
extern volatile u32 gNdsGxStallVcount __attribute__((weak));
extern volatile u32 gNdsGxStallWay __attribute__((weak));
/* What the last out-of-memory halt published (battleship_sys_malloc.c). */
extern volatile u32 gNdsSyMallocOverflowCount __attribute__((weak));
extern volatile u32 gNdsSyMallocOverflowArenaID __attribute__((weak));
extern volatile u32 gNdsSyMallocOverflowRequest __attribute__((weak));
extern volatile u32 gNdsSyMallocOverflowHeadroom __attribute__((weak));
extern volatile u32 gNdsSyMallocOverflowCallerLR __attribute__((weak));
/* The scene, stage, roster and heap words (nds_scene_manager.c). */
extern void ndsSceneManagerFreezeIdentity(u32 words[4]) __attribute__((weak));

static NDS_COLD u16 ndsFreezeDiagnosticsCharacterTile(char value)
{
    u32 character = (u8)value;

    if ((character < sNdsFreezeDiagnosticsAsciiOffset) ||
        (character >= (u32)sNdsFreezeDiagnosticsAsciiOffset +
                          sNdsFreezeDiagnosticsCharacterCount))
    {
        character = '?';
    }
    return sNdsFreezeDiagnosticsFontPalette |
           (sNdsFreezeDiagnosticsFontBase +
            (u16)(character - sNdsFreezeDiagnosticsAsciiOffset));
}

static NDS_COLD void ndsFreezeDiagnosticsPutCharacter(u32 row, u32 column,
                                                      char value)
{
    if ((sNdsFreezeDiagnosticsConsoleMap == NULL) ||
        (row >= NDS_FREEZE_DIAGNOSTICS_VISIBLE_ROWS) ||
        (column >= NDS_FREEZE_DIAGNOSTICS_COLUMNS))
    {
        return;
    }
    sNdsFreezeDiagnosticsConsoleMap[
        row * NDS_FREEZE_DIAGNOSTICS_COLUMNS + column] =
            ndsFreezeDiagnosticsCharacterTile(value);
}

static NDS_COLD u32 ndsFreezeDiagnosticsPutText(u32 row, u32 column,
                                                const char *text)
{
    while ((*text != '\0') && (column < NDS_FREEZE_DIAGNOSTICS_COLUMNS))
    {
        ndsFreezeDiagnosticsPutCharacter(row, column++, *text++);
    }
    return column;
}

static NDS_COLD u32 ndsFreezeDiagnosticsPutHex(u32 row, u32 column, u32 value,
                                               u32 digits)
{
    static const char hex[] = "0123456789ABCDEF";
    u32 shift = digits * 4u;

    while ((digits-- != 0u) && (column < NDS_FREEZE_DIAGNOSTICS_COLUMNS))
    {
        shift -= 4u;
        ndsFreezeDiagnosticsPutCharacter(
            row, column++, hex[(value >> shift) & 0xfu]);
    }
    return column;
}

static NDS_COLD u32 ndsFreezeDiagnosticsPutFourCC(u32 row, u32 column,
                                                  u32 value)
{
    u32 shift;

    for (shift = 32u; shift != 0u; shift -= 8u)
    {
        const char c = (char)((value >> (shift - 8u)) & 0xffu);

        ndsFreezeDiagnosticsPutCharacter(row, column++,
                                         ((c >= ' ') && (c <= '~')) ? c : '.');
    }
    return column;
}

static u32 ndsFreezeDiagnosticsWeak(const volatile u32 *word)
{
    return (word != NULL) ? *word : 0xffffffffu;
}

static u32 ndsFreezeDiagnosticsLinkStat(u32 index)
{
    return (ndsNetLinkStat != NULL) ? ndsNetLinkStat(index) : 0xffffffffu;
}

/* A stacked return address: Thumb code in main RAM (bit 0 set) or any word
 * in ITCM. */
static u32 ndsFreezeDiagnosticsIsCodeWord(u32 value)
{
    if ((value >= 0x01ff8000u) && (value < 0x02000000u))
    {
        return 1u;
    }
    return (((value & 1u) != 0u) && (value >= 0x02000000u) &&
            (value < 0x02400000u)) ? 1u : 0u;
}

static NDS_COLD void ndsFreezeDiagnosticsClearReport(void)
{
    u32 row;
    u32 column;

    /* A load keeps the lower screen black: the report of a crash in one was
     * drawn where nobody saw it. */
    ndsVideoLightLowerScreen();
    ndsLowerScreenPlain();
    for (row = 0u; row < NDS_FREEZE_DIAGNOSTICS_VISIBLE_ROWS; row++)
    {
        for (column = 0u; column < NDS_FREEZE_DIAGNOSTICS_COLUMNS; column++)
        {
            ndsFreezeDiagnosticsPutCharacter(row, column, ' ');
        }
    }
}

/* Rows 22 and 23, on both reports: which build (net/build.id), the scene,
 * the one before it and the stage; each player's fighter kind and P4
 * content, players 1-4 left to right; the general heap's free bytes. */
static NDS_COLD void ndsFreezeDiagnosticsPutIdentity(void)
{
    u32 words[4] = { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu };

    if (ndsSceneManagerFreezeIdentity != NULL)
    {
        ndsSceneManagerFreezeIdentity(words);
    }
    ndsFreezeDiagnosticsPutText(22u, 0u, "ID ");
    ndsFreezeDiagnosticsPutHex(22u, 3u, sNdsFreezeDiagnosticsBuildId[0], 8u);
    ndsFreezeDiagnosticsPutHex(22u, 11u, sNdsFreezeDiagnosticsBuildId[1], 8u);
    ndsFreezeDiagnosticsPutText(22u, 20u, "SC ");
    ndsFreezeDiagnosticsPutHex(22u, 23u, words[0], 6u);
    ndsFreezeDiagnosticsPutText(23u, 0u, "FK ");
    ndsFreezeDiagnosticsPutHex(23u, 3u, words[1], 8u);
    ndsFreezeDiagnosticsPutText(23u, 12u, "C ");
    ndsFreezeDiagnosticsPutHex(23u, 14u, words[2], 8u);
    ndsFreezeDiagnosticsPutText(23u, 23u, "H ");
    ndsFreezeDiagnosticsPutHex(23u, 25u, words[3], 6u);
}

static void ndsFreezeDiagnosticsSnapshotReportState(void)
{
    gNdsFreezeDiagnosticsReportGXStatus = GFX_STATUS;
    gNdsFreezeDiagnosticsReportPolygonCount = GFX_POLYGON_RAM_USAGE;
    gNdsFreezeDiagnosticsReportVertexCount = GFX_VERTEX_RAM_USAGE;
    gNdsFreezeDiagnosticsReportIpcFifo = REG_IPC_FIFO_CR;
    gNdsFreezeDiagnosticsReportIpcSync = REG_IPC_SYNC;
    gNdsFreezeDiagnosticsReportPresentedFrames =
        gNdsBattlePlayablePacingPresentedFrames;
    gNdsFreezeDiagnosticsReportLogicFrames =
        gNdsBattlePlayablePacingLogicFrames;
}

static NDS_COLD void ndsFreezeDiagnosticsRenderStall(u32 resumed)
{
    const u32 write_count = gNdsFreezeDiagnosticsBreadcrumbWriteCount;
    Thread *const main_thread = sNdsFreezeDiagnosticsMainThread;
    u32 main_pc = gNdsFreezeDiagnosticsInterruptedPC;
    u32 main_lr = gNdsFreezeDiagnosticsInterruptedLR;
    u32 main_sp = 0u;
    u32 main_status = 0xfu;
    u32 found = 0u;
    u32 row;

    /* Running when the timer fired: the interrupted PC is the game's own.
     * Blocked: its saved context says where it waits. */
    if (main_thread != NULL)
    {
        main_status = (u32)main_thread->status;
        if (main_thread != threadGetSelf())
        {
            main_pc = main_thread->ctx.r[15];
            main_lr = main_thread->ctx.r[14];
            main_sp = main_thread->ctx.r[13];
        }
    }

    ndsFreezeDiagnosticsClearReport();
    ndsFreezeDiagnosticsPutText(0u, 0u, (resumed != 0u) ?
        "FREEZE REPORT (RESUMED)" : "FREEZE REPORT: STALL");
    ndsFreezeDiagnosticsPutText(1u, 0u, "PC ");
    ndsFreezeDiagnosticsPutHex(1u, 3u, gNdsFreezeDiagnosticsInterruptedPC, 8u);
    ndsFreezeDiagnosticsPutText(1u, 12u, "LR ");
    ndsFreezeDiagnosticsPutHex(1u, 15u, gNdsFreezeDiagnosticsInterruptedLR, 8u);
    ndsFreezeDiagnosticsPutText(2u, 0u, "MAIN ");
    ndsFreezeDiagnosticsPutHex(2u, 5u, main_status, 1u);
    ndsFreezeDiagnosticsPutText(2u, 7u, "PC ");
    ndsFreezeDiagnosticsPutHex(2u, 10u, main_pc, 8u);
    ndsFreezeDiagnosticsPutText(2u, 19u, "LR ");
    ndsFreezeDiagnosticsPutHex(2u, 22u, main_lr, 8u);
    ndsFreezeDiagnosticsPutText(3u, 0u, "SP ");
    ndsFreezeDiagnosticsPutHex(3u, 3u, main_sp, 8u);
    ndsFreezeDiagnosticsPutText(3u, 12u, "HB ");
    ndsFreezeDiagnosticsPutHex(3u, 15u, gNdsFreezeDiagnosticsHeartbeat, 8u);
    /* Up to six return addresses on the blocked thread's stack. */
    ndsFreezeDiagnosticsPutText(4u, 0u, "STK");
    if ((main_sp >= 0x02000000u) && (main_sp < 0x03000000u) &&
        ((main_sp & 3u) == 0u))
    {
        const u32 *stack = (const u32 *)main_sp;
        u32 i;

        for (i = 0u; (i < 96u) && (found < 6u); i++)
        {
            const u32 value = stack[i];

            if (ndsFreezeDiagnosticsIsCodeWord(value) == 0u)
            {
                continue;
            }
            ndsFreezeDiagnosticsPutHex(4u + found / 3u, (found % 3u) * 9u + 4u,
                                       value, 8u);
            found++;
        }
    }
    ndsFreezeDiagnosticsPutText(6u, 0u, "BGM H");
    ndsFreezeDiagnosticsPutHex(6u, 5u, gNdsAudioBgmArm7Failure, 1u);
    ndsFreezeDiagnosticsPutText(6u, 7u, "ES ");
    ndsFreezeDiagnosticsPutHex(6u, 10u, gNdsAudioBgmErrorStopCount, 2u);
    ndsFreezeDiagnosticsPutText(6u, 13u, "ER ");
    ndsFreezeDiagnosticsPutHex(6u, 16u, gNdsAudioBgmLastError, 1u);
    ndsFreezeDiagnosticsPutText(6u, 18u, "RC ");
    ndsFreezeDiagnosticsPutHex(6u, 21u, gNdsAudioBgmRecoveries, 2u);
    ndsFreezeDiagnosticsPutText(6u, 24u, "RF ");
    ndsFreezeDiagnosticsPutHex(6u, 27u, gNdsAudioBgmCommandRefusals, 2u);
    /* Live: the ARM7 rewrites its report at every seam of a playing track. */
    ndsFreezeDiagnosticsPutText(7u, 0u, "BGM SEQ ");
    ndsFreezeDiagnosticsPutHex(7u, 8u, (ndsAudioBgmReportSequence != NULL) ?
                               ndsAudioBgmReportSequence() : 0xffffffffu, 8u);
    ndsFreezeDiagnosticsPutText(7u, 17u, "STO ");
    ndsFreezeDiagnosticsPutHex(7u, 21u,
        ndsFreezeDiagnosticsWeak(&gNdsAudioStorageRequests), 6u);
    ndsFreezeDiagnosticsPutText(7u, 28u, "F");
    ndsFreezeDiagnosticsPutHex(7u, 29u,
        ndsFreezeDiagnosticsWeak(&gNdsAudioStorageFailures), 2u);
    ndsFreezeDiagnosticsPutText(8u, 0u, "NET ");
    ndsFreezeDiagnosticsPutHex(8u, 4u,
        ndsFreezeDiagnosticsWeak(&gNdsNetSessionState), 1u);
    ndsFreezeDiagnosticsPutText(8u, 6u, "B ");
    ndsFreezeDiagnosticsPutHex(8u, 8u, ndsFreezeDiagnosticsWeak(&gNdsNetBatch), 6u);
    ndsFreezeDiagnosticsPutText(8u, 15u, "STALL ");
    ndsFreezeDiagnosticsPutHex(8u, 21u,
        ndsFreezeDiagnosticsWeak(&gNdsNetStallMaxVBlanks), 4u);
    ndsFreezeDiagnosticsPutText(9u, 0u, "PKT TX ");
    ndsFreezeDiagnosticsPutHex(9u, 7u,
        ndsFreezeDiagnosticsWeak(&gNdsNetPacketsSent), 6u);
    ndsFreezeDiagnosticsPutText(9u, 14u, "RX ");
    ndsFreezeDiagnosticsPutHex(9u, 17u,
        ndsFreezeDiagnosticsWeak(&gNdsNetPacketsRecv), 6u);
    /* Live, from the ARM7 radio module: frames sent and received
     * (NDS_NET_STAT_TX_SENT, _RX_FRAMES, _TX_NO_BUFFER, _RX_RING_FULL). */
    ndsFreezeDiagnosticsPutText(10u, 0u, "RADIO TX ");
    ndsFreezeDiagnosticsPutHex(10u, 9u, ndsFreezeDiagnosticsLinkStat(0u), 6u);
    ndsFreezeDiagnosticsPutText(10u, 16u, "RX ");
    ndsFreezeDiagnosticsPutHex(10u, 19u, ndsFreezeDiagnosticsLinkStat(3u), 6u);
    ndsFreezeDiagnosticsPutText(11u, 0u, "NOBUF ");
    ndsFreezeDiagnosticsPutHex(11u, 6u, ndsFreezeDiagnosticsLinkStat(6u), 4u);
    ndsFreezeDiagnosticsPutText(11u, 11u, "RXFULL ");
    ndsFreezeDiagnosticsPutHex(11u, 18u, ndsFreezeDiagnosticsLinkStat(4u), 4u);
    ndsFreezeDiagnosticsPutText(12u, 0u, "IPC ");
    ndsFreezeDiagnosticsPutHex(12u, 4u, REG_IPC_FIFO_CR, 4u);
    ndsFreezeDiagnosticsPutText(12u, 9u, "GX ");
    ndsFreezeDiagnosticsPutHex(12u, 12u, gNdsFreezeDiagnosticsReportGXStatus, 8u);
    ndsFreezeDiagnosticsPutText(12u, 21u, "FGM ");
    ndsFreezeDiagnosticsPutHex(12u, 25u,
        gNdsFreezeDiagnosticsFgmEnterCount - gNdsFreezeDiagnosticsFgmReturnCount, 2u);
    ndsFreezeDiagnosticsPutText(13u, 0u, "FRAME ");
    ndsFreezeDiagnosticsPutHex(13u, 6u, gNdsFreezeDiagnosticsReportPresentedFrames, 8u);
    ndsFreezeDiagnosticsPutText(13u, 15u, "UPD ");
    ndsFreezeDiagnosticsPutHex(13u, 19u, gNdsFreezeDiagnosticsReportLogicFrames, 8u);
    /* The last breadcrumbs, newest first, as their four letters. */
    for (row = 0u; row < NDS_FREEZE_DIAGNOSTICS_BREADCRUMB_COUNT; row++)
    {
        const u32 index = (write_count - 1u - row) &
                          (NDS_FREEZE_DIAGNOSTICS_BREADCRUMB_COUNT - 1u);

        ndsFreezeDiagnosticsPutFourCC(15u + row / 4u, (row % 4u) * 6u,
                                      gNdsFreezeDiagnosticsBreadcrumbs[index]);
    }
    /* Row 14: the ARM7 storage service -- requests taken and answered, the
     * most it saw queued, its main loop's VBlanks (stops when the ARM7 is
     * starved) -- and the ARM9's resends of unanswered reads. */
    if (ndsAudioStorageHealth != NULL)
    {
        const NdsAudioStorageHealth *health = ndsAudioStorageHealth();

        ndsFreezeDiagnosticsPutText(14u, 0u, "A7 R");
        ndsFreezeDiagnosticsPutHex(14u, 4u, health->received, 4u);
        ndsFreezeDiagnosticsPutText(14u, 9u, "C");
        ndsFreezeDiagnosticsPutHex(14u, 10u, health->completed, 4u);
        ndsFreezeDiagnosticsPutText(14u, 15u, "Q");
        ndsFreezeDiagnosticsPutHex(14u, 16u, health->pending_max, 2u);
        ndsFreezeDiagnosticsPutText(14u, 19u, "V");
        ndsFreezeDiagnosticsPutHex(14u, 20u, health->vblanks, 4u);
        ndsFreezeDiagnosticsPutText(14u, 25u, "RS");
        ndsFreezeDiagnosticsPutHex(14u, 27u,
            ndsFreezeDiagnosticsWeak(&gNdsAudioStorageResends), 2u);
    }
    /* Row 17 and 20: an out-of-memory halt (ndsSyMallocOverflowHalt spins
     * with these published): the arena, the request and what it had left,
     * and the caller. */
    if (ndsFreezeDiagnosticsWeak(&gNdsSyMallocOverflowCount) != 0u)
    {
        ndsFreezeDiagnosticsPutText(17u, 0u, "OOM A");
        ndsFreezeDiagnosticsPutHex(17u, 5u,
            ndsFreezeDiagnosticsWeak(&gNdsSyMallocOverflowArenaID), 8u);
        ndsFreezeDiagnosticsPutText(17u, 14u, "REQ ");
        ndsFreezeDiagnosticsPutHex(17u, 18u,
            ndsFreezeDiagnosticsWeak(&gNdsSyMallocOverflowRequest), 6u);
        ndsFreezeDiagnosticsPutText(20u, 0u, "FREE ");
        ndsFreezeDiagnosticsPutHex(20u, 5u,
            ndsFreezeDiagnosticsWeak(&gNdsSyMallocOverflowHeadroom), 6u);
        ndsFreezeDiagnosticsPutText(20u, 12u, "BY ");
        ndsFreezeDiagnosticsPutHex(20u, 15u,
            ndsFreezeDiagnosticsWeak(&gNdsSyMallocOverflowCallerLR), 8u);
    }
    else if (gNdsCardRefusals != 0u)
    {
        ndsFreezeDiagnosticsPutText(20u, 0u, NDS_CARD_LINE);
    }
    ndsFreezeDiagnosticsPutText(18u, 0u, "Please photo this screen.");
    /* Rows 19 and 21: the 3D engine's last stop (nds_gx_engine.c) -- how many
     * so far, GXSTAT, DMA0CNT, what brought it back ('-': nothing), POWCNT1,
     * DISP3DCNT, DISPCNT, VCOUNT and who waited. */
    ndsFreezeDiagnosticsPutText(19u, 0u, "GXST");
    ndsFreezeDiagnosticsPutHex(19u, 4u, ndsFreezeDiagnosticsWeak(&gNdsGxStallCount), 2u);
    ndsFreezeDiagnosticsPutText(19u, 7u, "G");
    ndsFreezeDiagnosticsPutHex(19u, 8u, ndsFreezeDiagnosticsWeak(&gNdsGxStallGxstat), 8u);
    ndsFreezeDiagnosticsPutText(19u, 17u, "D");
    ndsFreezeDiagnosticsPutHex(19u, 18u, ndsFreezeDiagnosticsWeak(&gNdsGxStallDmaCnt), 8u);
    ndsFreezeDiagnosticsPutText(19u, 27u, "BY");
    ndsFreezeDiagnosticsPutCharacter(19u, 30u,
        (char)ndsFreezeDiagnosticsWeak(&gNdsGxStallWay));
    ndsFreezeDiagnosticsPutText(21u, 0u, "PW");
    ndsFreezeDiagnosticsPutHex(21u, 2u, ndsFreezeDiagnosticsWeak(&gNdsGxStallPowcnt), 4u);
    ndsFreezeDiagnosticsPutText(21u, 7u, "3D");
    ndsFreezeDiagnosticsPutHex(21u, 9u, ndsFreezeDiagnosticsWeak(&gNdsGxStallDisp3dcnt), 4u);
    ndsFreezeDiagnosticsPutText(21u, 14u, "DC");
    ndsFreezeDiagnosticsPutHex(21u, 16u, ndsFreezeDiagnosticsWeak(&gNdsGxStallDispcnt), 8u);
    ndsFreezeDiagnosticsPutText(21u, 25u, "V");
    ndsFreezeDiagnosticsPutHex(21u, 26u, ndsFreezeDiagnosticsWeak(&gNdsGxStallVcount), 3u);
    ndsFreezeDiagnosticsPutText(21u, 30u, "S");
    ndsFreezeDiagnosticsPutHex(21u, 31u, ndsFreezeDiagnosticsWeak(&gNdsGxStallSite), 1u);
    ndsFreezeDiagnosticsPutIdentity();
}

static NDS_COLD void ndsFreezeDiagnosticsRenderException(ExcptContext *context,
                                                         unsigned flags)
{
    u32 row;
    u32 fault_address = getExceptionAddress(context, context->r[15]);

    ndsFreezeDiagnosticsClearReport();
    ndsFreezeDiagnosticsPutText(0u, 0u, "FREEZE DIAGNOSTICS: EXCEPTION");
    ndsFreezeDiagnosticsPutText(1u, 0u, "FLAGS ");
    ndsFreezeDiagnosticsPutHex(1u, 6u, flags, 8u);
    ndsFreezeDiagnosticsPutText(2u, 0u, "PC ");
    ndsFreezeDiagnosticsPutHex(2u, 3u, context->r[15], 8u);
    ndsFreezeDiagnosticsPutText(2u, 12u, "LR ");
    ndsFreezeDiagnosticsPutHex(2u, 15u, context->r[14], 8u);
    ndsFreezeDiagnosticsPutText(3u, 0u, "FAR ");
    ndsFreezeDiagnosticsPutHex(3u, 4u, fault_address, 8u);
    ndsFreezeDiagnosticsPutText(3u, 13u, "CPSR ");
    ndsFreezeDiagnosticsPutHex(3u, 18u, context->cpsr, 8u);
    ndsFreezeDiagnosticsPutText(4u, 0u, "LAST ");
    ndsFreezeDiagnosticsPutHex(4u, 5u,
                               gNdsFreezeDiagnosticsLastBreadcrumb, 8u);
    for (row = 0u; row < 7u; row++)
    {
        u32 first = row * 2u;
        u32 second = first + 1u;
        u32 report_row = 6u + row;

        ndsFreezeDiagnosticsPutText(report_row, 0u, "R");
        ndsFreezeDiagnosticsPutHex(report_row, 1u, first, 1u);
        ndsFreezeDiagnosticsPutText(report_row, 2u, " ");
        ndsFreezeDiagnosticsPutHex(report_row, 3u, context->r[first], 8u);
        ndsFreezeDiagnosticsPutText(report_row, 12u, "R");
        ndsFreezeDiagnosticsPutHex(report_row, 13u, second, 1u);
        ndsFreezeDiagnosticsPutText(report_row, 14u, " ");
        ndsFreezeDiagnosticsPutHex(report_row, 15u, context->r[second], 8u);
    }
    if (gNdsCardRefusals != 0u)
    {
        ndsFreezeDiagnosticsPutText(14u, 0u, NDS_CARD_LINE);
    }
    ndsFreezeDiagnosticsPutIdentity();
}

static void ndsFreezeDiagnosticsExceptionHandler(ExcptContext *context,
                                                 unsigned flags)
{
    gNdsFreezeDiagnosticsReportKind =
        NDS_FREEZE_DIAGNOSTICS_REPORT_EXCEPTION;
    ndsFreezeDiagnosticsSnapshotReportState();
    ndsFreezeDiagnosticsRenderException(context, flags);
    for (;;)
    {
        __asm__ volatile("nop");
    }
}

void __attribute__((noinline, used)) ndsFreezeDiagnosticsStallMarker(void)
{
    __asm__ volatile("" ::: "memory");
}

static void ndsFreezeDiagnosticsWatchdog(TickTask *task)
{
    u32 heartbeat = gNdsFreezeDiagnosticsHeartbeat;
    /* A game that keeps reading is alive however slow the card (a load, the
     * Results podium's files): its storage requests count as beats. They all
     * come from the game thread, one each time it moves on (a stuck read's
     * retries do not count), so a hung thread issues none. */
    const u32 requests = ndsFreezeDiagnosticsWeak(&gNdsAudioStorageRequests);
    const u32 reading = (requests != sNdsFreezeDiagnosticsLastRequests);

    (void)task;
    sNdsFreezeDiagnosticsLastRequests = requests;
    if (gNdsFreezeDiagnosticsForceTrip == 0u)
    {
        if ((heartbeat != sNdsFreezeDiagnosticsLastHeartbeat) || reading)
        {
            sNdsFreezeDiagnosticsLastHeartbeat = heartbeat;
            sNdsFreezeDiagnosticsStaleSamples = 0u;
            if (sNdsFreezeDiagnosticsReporting != 0u)
            {
                /* The game moved again: say so and stop redrawing. */
                sNdsFreezeDiagnosticsReporting = 0u;
                ndsFreezeDiagnosticsShowSubSprites();
                ndsFreezeDiagnosticsRenderStall(1u);
            }
            return;
        }
        sNdsFreezeDiagnosticsStaleSamples++;
        if (sNdsFreezeDiagnosticsStaleSamples < gNdsFreezeDiagnosticsStaleLimit)
        {
            return;
        }
    }

    /* Redrawn every second while the game stays stuck, so the live rows (BGM
     * SEQ, RADIO) show whether the ARM7 still runs. No halt: a frame that
     * does finish resumes the game. */
    if (sNdsFreezeDiagnosticsReporting == 0u)
    {
        sNdsFreezeDiagnosticsReporting = 1u;
        sNdsFreezeDiagnosticsSubSprites = REG_DISPCNT_SUB & DISPLAY_SPR_ACTIVE;
        REG_DISPCNT_SUB &= ~DISPLAY_SPR_ACTIVE;
        gNdsFreezeDiagnosticsWatchdogTripCount++;
        gNdsFreezeDiagnosticsReportKind = NDS_FREEZE_DIAGNOSTICS_REPORT_STALL;
        ndsFreezeDiagnosticsSnapshotReportState();
        ndsFreezeDiagnosticsStallMarker();
    }
    gNdsFreezeDiagnosticsForceTrip = 0u;
    ndsFreezeDiagnosticsRenderStall(0u);
}

void ndsFreezeDiagnosticsSceneLoad(void)
{
    gNdsFreezeDiagnosticsStaleLimit = NDS_FREEZE_DIAGNOSTICS_LOAD_SAMPLES;
    sNdsFreezeDiagnosticsStaleSamples = 0u;
}

void ndsFreezeDiagnosticsNetWait(void)
{
    gNdsFreezeDiagnosticsHeartbeat++;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_NET_WAIT);
}

void ndsFreezeDiagnosticsInit(void)
{
    /* The live console (the platform's consoleInit(NULL, ...)): libnds's
     * consoleGetDefault() is only the template it was copied from, whose map
     * pointer is NULL, so a report drawn through it never showed. */
    PrintConsole *console = consoleSelect(NULL);

    consoleSelect(console);
    if (console == NULL)
    {
        console = consoleGetDefault();
    }

    if (sNdsFreezeDiagnosticsInitialized != 0u)
    {
        return;
    }
    sNdsFreezeDiagnosticsConsoleMap = console->fontBgMap;
    sNdsFreezeDiagnosticsFontBase = console->fontCharOffset;
    /* consoleInit stores the palette already shifted into map-entry bits;
     * shift only a bare palette number. */
    sNdsFreezeDiagnosticsFontPalette = (console->fontCurPal < 16u) ?
        (u16)(console->fontCurPal << 12) : (u16)console->fontCurPal;
    sNdsFreezeDiagnosticsAsciiOffset = console->font.asciiOffset;
    sNdsFreezeDiagnosticsCharacterCount = console->font.numChars;
    sNdsFreezeDiagnosticsLastHeartbeat = gNdsFreezeDiagnosticsHeartbeat;
    sNdsFreezeDiagnosticsStaleSamples = 0u;
    gNdsFreezeDiagnosticsStaleLimit = NDS_FREEZE_DIAGNOSTICS_LOAD_SAMPLES;
    sNdsFreezeDiagnosticsMainThread = threadGetSelf();
    gNdsFreezeDiagnosticsOriginalIrqVector = SystemVectors.irq;
    SystemVectors.irq = ndsFreezeDiagnosticsIrqVector;
    setExceptionHandler(ndsFreezeDiagnosticsExceptionHandler);
    tickTaskStart(&sNdsFreezeDiagnosticsWatchdogTask,
                  ndsFreezeDiagnosticsWatchdog,
                  ticksFromHz(NDS_FREEZE_DIAGNOSTICS_WATCHDOG_HZ),
                  ticksFromHz(NDS_FREEZE_DIAGNOSTICS_WATCHDOG_HZ));
    sNdsFreezeDiagnosticsInitialized = 1u;
}

NDS_COLD void ndsFreezeDiagnosticsLoadBuildId(void)
{
    u8 id[8];
    FILE *file = fopen(NDS_FREEZE_DIAGNOSTICS_BUILD_ID_PATH, "rb");

    if (file == NULL)
    {
        return;
    }
    if (fread(id, 1u, sizeof(id), file) == sizeof(id))
    {
        sNdsFreezeDiagnosticsBuildId[0] = ((u32)id[0] << 24) | ((u32)id[1] << 16) |
                                          ((u32)id[2] << 8) | id[3];
        sNdsFreezeDiagnosticsBuildId[1] = ((u32)id[4] << 24) | ((u32)id[5] << 16) |
                                          ((u32)id[6] << 8) | id[7];
    }
    fclose(file);
}

void ndsFreezeDiagnosticsBreadcrumb(u32 marker)
{
    u32 write_count = gNdsFreezeDiagnosticsBreadcrumbWriteCount;

    gNdsFreezeDiagnosticsLastBreadcrumb = marker;
    gNdsFreezeDiagnosticsBreadcrumbs[
        write_count & (NDS_FREEZE_DIAGNOSTICS_BREADCRUMB_COUNT - 1u)] = marker;
    gNdsFreezeDiagnosticsBreadcrumbWriteCount = write_count + 1u;
}

void ndsFreezeDiagnosticsFgmEnter(u16 fgm_id)
{
    gNdsFreezeDiagnosticsLastFgmID = fgm_id;
    gNdsFreezeDiagnosticsFgmEnterCount++;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_FGM_ENTER);
}

void ndsFreezeDiagnosticsFgmReturn(s32 channel)
{
    gNdsFreezeDiagnosticsLastFgmChannel = channel;
    gNdsFreezeDiagnosticsFgmReturnCount++;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_FGM_RETURN);
}

void ndsFreezeDiagnosticsFlush(void)
{
    gNdsFreezeDiagnosticsSwapPending = 1u;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_FLUSH);
}

void ndsFreezeDiagnosticsVBlankWait(void)
{
    gNdsFreezeDiagnosticsSwapPending = 1u;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_VBLANK_WAIT);
}

void ndsFreezeDiagnosticsHeartbeat(void)
{
    gNdsFreezeDiagnosticsSwapPending = 0u;
    gNdsFreezeDiagnosticsHeartbeat++;
    ndsFreezeDiagnosticsBreadcrumb(NDS_FREEZE_BREADCRUMB_PRESENT_DONE);
}
