/* Sound effects (FGM) on the DS sound hardware: the FGM pack (the source's
 * cues rendered offline; the P4 contents' own pack, nds_p4_fgm.generated.h)
 * is read through a ring cache filled asynchronously from the card, and
 * cues play on the hardware channels. ndsAudioFgmLendTail lends the cache's
 * tail to the VS select. Called through the source's audio API
 * (ndsAudioFgmPlay and family). */

#include <nds.h>
#include <calico/nds/nitrorom.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <gm/gmsound.h>
#include <nds/nds_audio_fgm.h>
#include <nds/nds_bgm_ipc.h>
#include <nds/nds_audio_storage.h>
#include <nds/nds_card_errors.h>
#include <nds/nds_freeze_diagnostics.h>

#define NDS_AUDIO_FGM_PATH "nitro:/audio/fgm_phase_pack_ima.bin"
#define NDS_AUDIO_FGM_ROM_PATH "audio/fgm_phase_pack_ima.bin"
#define NDS_AUDIO_FGM_PACK_HEADER_BYTES 16u
#define NDS_AUDIO_FGM_PACK_ENTRY_BYTES 32u
#define NDS_AUDIO_FGM_ENVELOPE_POINT_BYTES 4u
#define NDS_AUDIO_FGM_PACK_DATA_OFFSET \
    (NDS_AUDIO_FGM_PACK_HEADER_BYTES + \
     (NDS_AUDIO_FGM_ENTRY_COUNT * NDS_AUDIO_FGM_PACK_ENTRY_BYTES))
#define NDS_AUDIO_FGM_HANDLE_COUNT NDS_AUDIO_FGM_HANDLE_CAPACITY
#define NDS_AUDIO_FGM_CHANNEL_COUNT 16u
#define NDS_AUDIO_FGM_TIMER_MICROSECONDS 5750u
/* How long a finished note takes to fall silent. ONE CONSTANT, and it is
 * standing in for data the pack does not carry yet: the N64 release comes from
 * each sound's ADSR in the bank, which the FGM pack generator reads but does
 * not emit. Ten FGM ticks is 57.5 ms, chosen as the shortest window that is
 * unambiguously a fade rather than a click while staying well under the
 * smallest tail it has to cover (PublicFox, 129 ms). Replace it with the
 * per-cue release when the pack carries one; the shape here is already right,
 * only the length is generic. Extending a handle by 57.5 ms is affordable:
 * the measured peak is six of eight handles with PoolExhaustCount 0. */
#define NDS_AUDIO_FGM_RELEASE_MICROSECONDS (NDS_AUDIO_FGM_TIMER_MICROSECONDS * 10u)
/* Cue entries in the ring arena (NDS_AUDIO_FGM_CACHE_BYTES). Eight handles pin
 * at most eight; the rest keep recently played cues for hits. */
#define NDS_AUDIO_FGM_CACHE_SLOT_COUNT 16u
#define NDS_AUDIO_FGM_CACHE_MAX_ENVELOPE_POINTS 32u
#define NDS_AUDIO_FGM_EVENT_RESTART_SAMPLE (1u << 0)
#define NDS_AUDIO_FGM_FLAG_LOOP (1u << 0)
#define NDS_AUDIO_FGM_FLAG_PAUSE_WITH_GAME (1u << 1)
/* P4: the Remix contents' sounds (scripts/p4/p4_audio.py), a second pack in
 * the vanilla layout under its own magic. Its entries carry this runtime
 * flag, so their bodies are read from that file. */
#define NDS_AUDIO_FGM_P4_ROM_PATH "p4/audio/fgm_p4.bin"
/* The build's pack decides the table: every enabled content's cues. */
#include <nds_p4_fgm.generated.h>
#define NDS_AUDIO_FGM_P4_ENTRY_MAX NDS_P4_FGM_ENTRY_COUNT
#define NDS_AUDIO_FGM_FLAG_P4 (1u << 2)
#define NDS_AUDIO_FGM_SAMUS_CHARGE_FIRST nSYAudioFGMSamusSpecialNCharge0
#define NDS_AUDIO_FGM_SAMUS_CHARGE_LAST nSYAudioFGMSamusSpecialNCharge6
#define NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID 673u

#define NDS_AUDIO_FGM_MASK_PACK_LOADED (1u << 0)
#define NDS_AUDIO_FGM_MASK_SUPPORTED_PLAY (1u << 1)
#define NDS_AUDIO_FGM_MASK_LOOP_PLAY (1u << 2)
#define NDS_AUDIO_FGM_MASK_PHASE_COMPLETE (1u << 3)

#define NDS_AUDIO_FGM_ACK_RELEASE_PARAMS
#define NDS_AUDIO_FGM_ACK_RELEASE_ARGS(reason, service_tick)

typedef struct NDSAudioFgmPackEntry {
    u16 id;
    u16 flags;
    u32 data_offset;
    u32 data_bytes;
    u32 sample_count;
    u16 frequency;
    u16 duration_ticks;
    u8 volume;
    u8 pan;
    u16 source_sound_index;
    u32 envelope_offset;
    u16 envelope_count;
    u16 loop_point_words;
} NDSAudioFgmPackEntry;

/* What stays of it: half its size, for 1,100 cues that is 17 KB of main RAM. A
 * pack whose numbers have outgrown a field is refused (ndsAudioFgmKeepEntry; the
 * tests say so before a build does). */
typedef struct NDSAudioFgmEntry {
    u32 data_offset : 24;
    u32 volume : 7;
    u32 : 1;
    u32 sample_count : 18;
    u32 duration_ticks : 12;
    u32 loop_point_words : 2;
    u32 data_bytes : 17;
    u32 id : 11;
    u32 flags : 3;              /* the pack's two, NDS_AUDIO_FGM_FLAG_P4 */
    u32 : 1;
    u32 frequency : 16;
    u32 envelope_offset : 10;   /* in the resident table */
    u32 envelope_count : 5;
    u32 : 1;
} NDSAudioFgmEntry;

typedef struct NDSAudioFgmHandle {
    alSoundEffect effect;
    u32 generation;
    u32 start_tick;
    u32 end_tick;
    /* end_tick is the SOURCE note's length; audible_end_tick is when this DS
     * sample actually stops making sound (sample_count / frequency).  They are
     * not close: baking net_pitch_cents into the playback rate shortens every
     * cue, and all 88 finish before their note does -- FGM 433 declares 760
     * ticks for a 165-tick sample.  Anything asking "was this cut off?" must
     * use audible_end_tick; end_tick answers yes for every cue, always. */
    u32 audible_end_tick;
    const u8 *envelope_points;      /* into the resident envelope table */
    u16 envelope_count;
    u16 envelope_index;
    u16 fgm_id;
    s8 channel;
    s8 cache_slot;
    u8 allocated;
    u8 live;
    u8 ever_allocated;
    /* Whether the hardware voice was started looping. A looping voice never
     * reaches audible_end_tick, so only the note duration can bound it; a
     * one-shot must be allowed to reach it. See the release below. */
    u8 loops;
    /* The level this cue is currently sounding at, so the release below has
     * something to ramp down FROM. Seeded with the pack entry's volume and
     * followed along the envelope, because an envelope point changes it. */
    u8 volume;
    /* BattleShip's D9 fork_voice creates a child voice whose lifetime is owned
     * by the root handle. Samus Charge0-6 use exactly one such child (program
     * 673). Keep generation pairs on both sides so a naturally completed child
     * can never alias a later recycled pool slot when the root is stopped. */
    struct NDSAudioFgmHandle *child_handle;
    u32 child_generation;
    struct NDSAudioFgmHandle *parent_handle;
    u32 parent_generation;
    /* UCD set_unk1F bit 7 is the source game-pause membership bit. The packed
     * Charge0-6 roots carry it; their fork 673 deliberately does not. */
    u32 pause_tick;
    u8 pause_with_game;
    u8 paused;
    u8 pause_hardware;
    /* Live but not yet sounding: its sample is still being read into the cache
     * slot. ndsAudioFgmUpdate starts the voice once the fill lands. */
    u8 pending;
    /* Pending, and not even looked up: ndsAudioFgmAnswer does it all. Until then
     * start_tick is when it was asked for. */
    u8 asked;
    /* How long it waited for that. Its clock starts as if it had not: the voice
     * ends, and its handle is free, when they would have been. */
    u32 lag;
} NDSAudioFgmHandle;

/* A miss no longer blocks the game thread on the ROM read (66K ticks a miss,
 * 342 misses in the four-CPU match): the ARM7 media service reads the sample
 * into the slot while the game runs on, and the voice starts at the first
 * update after the fill lands -- at most a frame late (A8). */
enum
{
    NDS_AUDIO_FGM_FILL_READY = 0u,
    NDS_AUDIO_FGM_FILL_PENDING = 1u,
    NDS_AUDIO_FGM_FILL_FAILED = 2u
};
#define NDS_AUDIO_FGM_FILL_PARTS 2u     /* 59,344 B largest cue, 32 KiB reads */

typedef struct NDSAudioFgmCacheSlot {
    u8 *data;
    u32 capacity;
    u32 data_bytes;
    u16 fgm_id;
    u16 references;
    u32 last_use;               /* acquire serial of the latest hit or fill */
    u8 fill_state;              /* NDS_AUDIO_FGM_FILL_* */
    u8 fill_parts;              /* async reads still in flight */
} NDSAudioFgmCacheSlot;

volatile u32 gNdsAudioFgmResult;
volatile u32 gNdsAudioFgmMask;
volatile u32 gNdsAudioFgmLoaded;
volatile u32 gNdsAudioFgmResidentBytes;
volatile u32 gNdsAudioFgmSupportedCount;
volatile u32 gNdsAudioFgmOpenFailCount;
volatile u32 gNdsAudioFgmReadFailCount;
volatile u32 gNdsAudioFgmFormatFailCount;
volatile u32 gNdsAudioFgmPlayCalls;
volatile u32 gNdsAudioFgmSupportedPlayCount;
volatile u32 gNdsAudioFgmUnsupportedCallCount;
volatile u32 gNdsAudioFgmMissRingCount;
volatile u32 gNdsAudioFgmMissRingNext;
volatile u16 gNdsAudioFgmMissRingIDs[NDS_AUDIO_FGM_MISS_RING_CAPACITY];
volatile u32 gNdsAudioFgmMissRingCounts[NDS_AUDIO_FGM_MISS_RING_CAPACITY];
volatile u32 gNdsAudioFgmIncludedLookupFailCount;
volatile u32 gNdsAudioFgmPlayFailCount;
volatile u32 gNdsAudioFgmPhasePlayMask;
volatile u32 gNdsAudioFgmPhasePlayCounts[NDS_AUDIO_FGM_PHASE_COUNT];
volatile u32 gNdsAudioFgmKoPlayMask;
volatile u32 gNdsAudioFgmKoPlayCounts[NDS_AUDIO_FGM_KO_COUNT];
volatile u32 gNdsAudioFgmKoTraceCount;
volatile u32 gNdsAudioFgmKoTrace[NDS_AUDIO_FGM_KO_TRACE_CAPACITY];
volatile u32 gNdsAudioFgmLoopPlayCount;
volatile u32 gNdsAudioFgmStopCalls;
volatile u32 gNdsAudioFgmStopAllCalls;
volatile u32 gNdsAudioFgmDurationStopCount;
volatile u32 gNdsAudioFgmReleaseRampCount;
volatile u32 gNdsAudioFgmStaleStopCount;
volatile u32 gNdsAudioFgmGenerationMismatchCount;
volatile u32 gNdsAudioFgmActiveHandles;
volatile u32 gNdsAudioFgmMaxActiveHandles;
volatile u32 gNdsAudioFgmChannelMask;
volatile u32 gNdsAudioFgmLastChannel;
volatile u32 gNdsAudioFgmLastID;
volatile u32 gNdsAudioFgmLastGeneration;
volatile u32 gNdsAudioFgmLastInstanceToken;
volatile u32 gNdsAudioFgmInstanceTokenWrapCount;
volatile u32 gNdsAudioFgmPoolExhaustCount;

/* BUGS.md crowd cut-off. Counts channel retires taken while the previous owner's
 * own expected end was still in the future -- i.e. a cue that was still sounding.
 * Non-zero proves channel contention is the mechanism; zero clears it. */
volatile u32 gNdsAudioFgmPrematureRetireCount;
volatile u32 gNdsAudioFgmPrematureRetireLastID;
volatile u32 gNdsAudioFgmHandleAcquireCount;
volatile u32 gNdsAudioFgmHandleReleaseCount;
volatile u32 gNdsAudioFgmHandleRecycleCount;
volatile u32 gNdsAudioFgmHandleCapacity;
volatile u32 gNdsAudioFgmEnvelopeStepCount;
volatile u32 gNdsAudioFgmFidelityDebtMask;
volatile u32 gNdsAudioFgmPauseCalls;
volatile u32 gNdsAudioFgmResumeCalls;
volatile u32 gNdsAudioFgmPauseHandleCount;
volatile u32 gNdsAudioFgmResumeHandleCount;
volatile u32 gNdsAudioFgmChildStartCount;
volatile u32 gNdsAudioFgmChildStartFailCount;
volatile u32 gNdsAudioFgmBlockNewStartCalls;
volatile u32 gNdsAudioFgmBlockedPlayCount;
__attribute__((used)) volatile u32 gNdsAudioFgmDirectReadCount;
/* ARM9 time (/64 system ticks) and bytes of the direct pack reads. */
__attribute__((used)) volatile u32 gNdsAudioFgmReadTicks64;
__attribute__((used)) volatile u32 gNdsAudioFgmReadBytes;
__attribute__((used)) volatile u32 gNdsAudioFgmDirectFallbackCount;
__attribute__((used)) volatile u32 gNdsAudioFgmStdioRangeReadCount;

/* The cue ring arena. Line-aligned, and every span is a whole number of lines,
 * so a fill is one direct ROM read, not a bounced head, body and tail. */
static u8 sNdsAudioFgmCache[NDS_AUDIO_FGM_CACHE_BYTES]
    __attribute__((aligned(32)));
static u32 sNdsAudioFgmArenaHead;
/* Async read parts queued on the ARM7 and not yet collected (<= 16 of its 20
 * mailbox messages; the rest stay free for synchronous requests). */
#define NDS_AUDIO_FGM_FILL_PARTS_MAX 16u
static u32 sNdsAudioFgmFillPartsInFlight;
/* Lab sizing word (boot poke): the arena bytes actually used, <= the array. */
__attribute__((used)) volatile u32 gNdsAudioFgmArenaLimit =
    NDS_AUDIO_FGM_CACHE_BYTES;
/* Every envelope in the pack, read once at load: 24 cues, 448 B. A play used
 * to re-read its envelope from ROM on the game thread. */
#define NDS_AUDIO_FGM_ENVELOPE_TABLE_BYTES 512u
static u8 sNdsAudioFgmEnvelopes[NDS_AUDIO_FGM_ENVELOPE_TABLE_BYTES]
    __attribute__((aligned(4)));
/* Each slot's async read lines; the ARM7 writes each reply into its own. */
static NdsAudioStorageRequest
    sNdsAudioFgmFillRequests[NDS_AUDIO_FGM_CACHE_SLOT_COUNT]
                            [NDS_AUDIO_FGM_FILL_PARTS];
/* Arena margin: the largest byte total of cues pinned by live handles at any
 * acquire, and misses the arena could not place (each one a dropped sound). */
volatile u32 gNdsAudioFgmPinnedBytesMax;
volatile u32 gNdsAudioFgmNoFitCount;
volatile u32 gNdsAudioFgmAsyncFillCount;
volatile u32 gNdsAudioFgmAsyncFillFailCount;
volatile u32 gNdsAudioFgmDeferredStartCount;
volatile u32 gNdsAudioFgmDeferredFailCount;
static NDSAudioFgmCacheSlot
    sNdsAudioFgmCacheSlots[NDS_AUDIO_FGM_CACHE_SLOT_COUNT];
static FILE *sNdsAudioFgmFile;
static NitroRom *sNdsAudioFgmRom;
static u16 sNdsAudioFgmRomFileId;
static u8 sNdsAudioFgmRomReady;
static u16 sNdsAudioFgmNewStartLimit = 0xffffu;
static NDSAudioFgmEntry sNdsAudioFgmEntries[NDS_AUDIO_FGM_ENTRY_COUNT];
static NDSAudioFgmHandle sNdsAudioFgmHandles[NDS_AUDIO_FGM_HANDLE_COUNT];
static NDSAudioFgmHandle *sNdsAudioFgmChannelOwners[NDS_AUDIO_FGM_CHANNEL_COUNT];
static u32 sNdsAudioFgmChannelGenerations[NDS_AUDIO_FGM_CHANNEL_COUNT];
/* Channels this side started inside the auto-update grace (see
 * ndsAudioFgmActiveChannels), and when. */
static u32 sNdsAudioFgmChannelStartTicks[NDS_AUDIO_FGM_CHANNEL_COUNT];
static u32 sNdsAudioFgmRecentStartMask;
static u32 sNdsAudioFgmNextGeneration = 1u;
static u16 sNdsAudioFgmInstanceToken;

/* 16-byte header + N * 32-byte entries. The header and entry SIZES are the
 * layout and are what this pins; the entry count is data. It used to pin the
 * product against the literal 2032, so adding one cue failed the build with
 * "FGM pack header layout changed" -- a true statement about nothing that had
 * changed. Assert the relation instead: a real layout move still trips it,
 * a new cue does not. */
_Static_assert(NDS_AUDIO_FGM_PACK_HEADER_BYTES == 16u,
               "FGM pack header layout changed");
_Static_assert(NDS_AUDIO_FGM_PACK_ENTRY_BYTES == 32u,
               "FGM pack entry layout changed");
/* The DS reads the little-endian pack's rows as they are. Pin every field. */
_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ &&
               sizeof(NDSAudioFgmPackEntry) == 32u &&
               offsetof(NDSAudioFgmPackEntry, id) == 0u &&
               offsetof(NDSAudioFgmPackEntry, flags) == 2u &&
               offsetof(NDSAudioFgmPackEntry, data_offset) == 4u &&
               offsetof(NDSAudioFgmPackEntry, data_bytes) == 8u &&
               offsetof(NDSAudioFgmPackEntry, sample_count) == 12u &&
               offsetof(NDSAudioFgmPackEntry, frequency) == 16u &&
               offsetof(NDSAudioFgmPackEntry, duration_ticks) == 18u &&
               offsetof(NDSAudioFgmPackEntry, volume) == 20u &&
               offsetof(NDSAudioFgmPackEntry, pan) == 21u &&
               offsetof(NDSAudioFgmPackEntry, source_sound_index) == 22u &&
               offsetof(NDSAudioFgmPackEntry, envelope_offset) == 24u &&
               offsetof(NDSAudioFgmPackEntry, envelope_count) == 28u &&
               offsetof(NDSAudioFgmPackEntry, loop_point_words) == 30u,
               "FGM entry must match the little-endian pack layout");
_Static_assert(sizeof(NDSAudioFgmEntry) == 16u, "FGM resident entry grew");
/* The rows are read where the first cue will be: nothing sounds before. */
_Static_assert(((NDS_AUDIO_FGM_ENTRY_COUNT * NDS_AUDIO_FGM_PACK_ENTRY_BYTES) <=
                NDS_AUDIO_FGM_CACHE_BYTES) &&
               ((NDS_AUDIO_FGM_P4_ENTRY_MAX * NDS_AUDIO_FGM_PACK_ENTRY_BYTES) <=
                NDS_AUDIO_FGM_CACHE_BYTES),
               "a pack's rows must fit the arena");
_Static_assert(NDS_AUDIO_FGM_PACK_DATA_OFFSET ==
                   (16u + (NDS_AUDIO_FGM_ENTRY_COUNT * 32u)),
               "FGM pack header layout changed");
_Static_assert(((NDS_AUDIO_FGM_CACHE_BYTES & 31u) == 0u) &&
               (NDS_AUDIO_FGM_CACHE_BYTES >= 59392u),
               "FGM arena must be line-sized and hold the largest cue (59,344 B)");
_Static_assert(offsetof(NDSAudioFgmHandle, effect) == 0u,
               "BattleShip audio handle must be the backend handle prefix");
_Static_assert(offsetof(alSoundEffect, sfx_id) == 0x26u,
               "BattleShip FGM instance-token field moved");
_Static_assert(NDS_AUDIO_FGM_HANDLE_COUNT >= 3u,
               "FGM pool must support the source KO call burst");
_Static_assert(NDS_AUDIO_FGM_CHANNEL_COUNT == SOUND_NUM_CHANNELS,
               "FGM channel count must match the Calico mixer");

/* The release window in CPU ticks, derived the same way the duration is so the
 * two cannot drift apart. */
static u32 ndsAudioFgmReleaseCpuTicks(void)
{
    return (u32)(((u64)BUS_CLOCK * NDS_AUDIO_FGM_RELEASE_MICROSECONDS) /
                 1000000u);
}

static u16 ndsAudioFgmReadLe16(const u8 *data)
{
    return (u16)(((u16)data[1] << 8) | data[0]);
}

static u32 ndsAudioFgmReadLe32(const u8 *data)
{
    return ((u32)data[3] << 24) | ((u32)data[2] << 16) |
           ((u32)data[1] << 8) | data[0];
}

static s32 ndsAudioFgmIDIsIncluded(u16 id)
{
    switch (id)
    {
    case nSYAudioVoicePublicExcited:
    case nSYAudioVoiceAnnounceThree:
    case nSYAudioVoiceAnnounceTwo:
    case nSYAudioVoiceAnnounceOne:
    case nSYAudioVoiceAnnounceGo:
    case nSYAudioFGMFoxLanding:
    case nSYAudioVoiceFoxJumpAerial:
    case nSYAudioVoiceFoxEscape:
    case nSYAudioVoiceFoxSmash1:
    case nSYAudioVoiceFoxSmash2:
    case nSYAudioVoiceFoxSmash3:
    case nSYAudioVoiceMarioSmash2:
    case nSYAudioVoiceMarioDead:
    case nSYAudioFGMMarioDeadSlam:
    case nSYAudioVoiceFoxDead:
    case nSYAudioFGMFoxDeadSlam:
    case nSYAudioFGMFoxDownBounce:
    case nSYAudioFGMMarioDownBounce:
    case nSYAudioFGMDeadExplodeL:
    case nSYAudioFGMMarioLanding:
    case nSYAudioFGMMarioSpecialN:
    case nSYAudioFGMPunchS:
    case nSYAudioFGMPunchM:
    case nSYAudioFGMPunchL:
    case nSYAudioFGMKickS:
    case nSYAudioFGMKickM:
    case nSYAudioFGMKickL:
    case nSYAudioVoiceFoxDamage:
    case nSYAudioVoiceMarioSmash1:
    case nSYAudioVoiceMarioSmash3:
    case 435u: /* Mario jump voice */
    case nSYAudioVoiceMarioDamage:
    case nSYAudioFGMCatch:
    case nSYAudioFGMLightSwingL:
    case nSYAudioFGMLightSwingM:
    case nSYAudioFGMLightSwingS:
    case nSYAudioFGMFoxSpecialN:
    case nSYAudioFGMFoxSpecialHiStart:
    case nSYAudioFGMFoxSpecialHiFly:
    case nSYAudioFGMFoxSpecialLwStart:
    case nSYAudioFGMFoxAttackAirLw:
    case nSYAudioFGMMarioSpecialHiJump:
    case nSYAudioFGMMarioUnkSwing1:
    case nSYAudioFGMMarioUnkSwing2:
    case nSYAudioFGMMarioSpecialHiCoin:
    case nSYAudioFGMBurnS:
    case nSYAudioFGMFireShoot1:
    case nSYAudioFGMExplodeS:
    case 188u: /* Fox reflector-hit cue */
    /* BUGS.md #4/#6/#8. Each of these was requested by live battle code and
     * failed closed for want of a pack entry: 436 by the JumpAerial motion
     * script (435, the grounded jump, was packed, so only the double jump was
     * silent), 432/362 by the Mario down-B and Fox up-B scripts, and 12/433/360
     * by the star-KO path in ftcommondead.c. */
    case nSYAudioFGMDeadUpStar:
    case nSYAudioVoiceFoxDeadUp:
    case nSYAudioVoiceFoxSpecialHi:
    case nSYAudioVoiceMarioSpecialLw:
    case nSYAudioVoiceMarioDeadUp:
    case nSYAudioVoiceMarioJumpAerial:
    /* BUGS.md #3: Whispy's wind gust, requested by the Pupupu ground loop. */
    case nSYAudioFGMPupupuWhispyWind:
    /* The announcer. Every one of these is already requested by live P1 code
     * and was failing closed for want of a pack entry, which is why the match
     * ended in silence: ifCommonAnnounceTimeUpMakeInterface plays 527, the
     * GAME SET path plays 488, and the Results scene plays "this game's winner
     * is" followed by the winner's own name. */
    case nSYAudioVoiceAnnounceTimeUp:
    case nSYAudioVoiceAnnounceGameSet:
    case nSYAudioVoiceAnnounceWinnerIs:
    case nSYAudioVoiceAnnounceNoContest:
    case nSYAudioVoiceAnnounceMario:
    case nSYAudioVoiceAnnounceFox:
    case nSYAudioVoiceAnnounceLuigi:
    case nSYAudioVoiceLuigiFuraFura:
    /* P2-3 Donkey Kong production bank. These are the exact BattleShip IDs
     * reachable from DonkeyMain/MainMotion, DK's CSS selected clip, the CSS
     * announcer table and ftpublic's fighter-call table. Keep the complete
     * fighter bank together so newly admitted source states do not silently
     * become audio stubs. */
    case nSYAudioVoiceDonkeyFuraSleep:
    case nSYAudioVoiceDonkeyAppeal:
    case nSYAudioVoiceDonkeySmash1:
    case nSYAudioVoiceDonkeySmash2:
    case nSYAudioVoiceDonkeySmash3:
    case nSYAudioVoiceDonkeySpecialN:
    case nSYAudioVoiceDonkeyDeadUp:
    case nSYAudioVoiceDonkeyFuraFura:
    case nSYAudioVoiceDonkeyDamage:
    case nSYAudioVoiceDonkeyDead1:
    case nSYAudioVoiceDonkeyHeavyGet:
    case nSYAudioVoiceDonkeyHeavyUnk:
    case nSYAudioVoiceDonkeyDead2:
    case nSYAudioVoiceAnnounceDonkey:
    case nSYAudioVoicePublicDonkey:
    /* And the two the miss ring surfaced only once the five above stopped
     * filling it: the countdown announces FIVE and FOUR before the THREE that
     * was already here. */
    case nSYAudioVoiceAnnounceFive:
    case nSYAudioVoiceAnnounceFour:
    /* The crowd's win roar, queued at Results scene start 81 ticks ahead of
     * "this game's winner is". Second cue on PublicExcited's wave. */
    case nSYAudioVoicePublicWin:
    /* No Contest Results has its own source crowd response at tic 71. It is the
     * same articulation/wave family as PublicWin/PublicExcited and is packed by
     * the same finite AOT loop renderer. */
    case nSYAudioVoicePublicNoContest:
    /* BUGS.md crowd row. Every one of these is requested by ft/ftpublic.c --
     * the chant for whichever fighter is being called, and the reaction its
     * knockback thresholds select. Silent until now because the actor was a
     * stub AND the pack had no entries; both halves land together. */
    case nSYAudioVoicePublicFox:
    case nSYAudioVoicePublicMario:
    case nSYAudioVoicePublicGaspL:
    case nSYAudioVoicePublicGaspM:
    case nSYAudioVoicePublicGaspS:
    case nSYAudioVoicePublicCheer:
    case nSYAudioVoicePublicAmazed:
    case nSYAudioVoicePublicGaspClap:
    case nSYAudioVoicePublicDamageL:
    case nSYAudioVoicePublicDamageM:
    case nSYAudioVoicePublicDamageS:
    /* The two loudest survivors of the natural-match miss ring: the ground
     * grind a match requests six times a minute, and the altitude warning --
     * the second cue in the pack to ship as a DS hardware repeat, because its
     * 300-tick schedule outlives its 0.757 s sample. And the third, whose
     * first note asks for 90,510 Hz -- past the u16 `frequency` field above,
     * so it renders its whole note schedule AOT and stores 32,000 like every
     * other full-program cue. */
    case nSYAudioFGMGroundGrind2:
    case nSYAudioFGMAltitudeWarn:
    case nSYAudioFGMUnkGrind4:
    /* The five only a BOTH-CPU stress match reaches, all core P1 gameplay:
     * the dodge, the shield going up and down, the pause, and the noise Fox
     * makes teetering on a ledge. Same full-program AOT render as 85. */
    case nSYAudioFGMEscape:
    case nSYAudioFGMGuardOn:
    case nSYAudioFGMGuardOff:
    case nSYAudioFGMGamePause:
    case nSYAudioVoiceFoxOttotto:
    /* And the last two the miss ring named: the zoom pulse and Fox's win
     * voice at Results. */
    case nSYAudioFGMMagnify:
    case nSYAudioVoiceFoxWin:
    /* And three the ring only reached once every fireball spawned and the
     * match went to Sudden Death. */
    case nSYAudioFGMLightSwingLw1:
    case nSYAudioVoiceFoxSelected:
    case nSYAudioVoiceAnnounceSuddenDeath:
    /* P2-1c-1: the UI kit's SFX seam (ndsUiKitSfx, nds_ui_kit.c) already asks
     * for 164/158/165 with the source's own ids -- move/confirm/back -- and
     * missed for want of a pack entry, same as every case above. 163 has no
     * live caller yet; packed and declared together with the other three. */
    case nSYAudioFGMMenuSelect:
    case nSYAudioFGMMenuScroll1:
    case nSYAudioFGMMenuScroll2:
    case nSYAudioFGMMenuDenied:
    /* P2-1e-1: the character select's own audio seam (nds_menu_shell.c,
     * NDS_CSS_FGM_ANNOUNCE_WHOOSH/_GRAB/_SLOT_WHOOSH/NDS_CSS_VOICE_FREE_FOR_ALL)
     * already asks for these four with the source's own ids and missed for
     * want of a pack entry, same as every case above. */
    case nSYAudioFGMMarioDash:
    case nSYAudioFGMSamusDash:
    case nSYAudioFGMPlayerSlotWhoosh:
    case nSYAudioVoiceAnnounceFreeForAll:
    /* P2-1f-1 closing a residual P2-1e-1 recorded: 157 nSYAudioFGMTitlePressStart
     * (the title screen's own confirm cue) joined the pack at P2-1d-1 but never
     * gained its case here -- harmless (this switch is diagnostic-only
     * consistency bookkeeping, not a playback gate), but out of step with every
     * other packed id. And the stage select's own confirm cue (nds_menu_shell.c,
     * NDS_SSS_FGM_CONFIRM), already asking for it with the source's own id and
     * missing for want of a pack entry, same as every case above. */
    case nSYAudioFGMTitlePressStart:
    case nSYAudioFGMStageSelect:
    /* P2-1N (3)+(4): the shutter's arrival cue and the mode toggle's
     * announcer line, packed 2026-08-19 with the shell already asking. */
    case nSYAudioFGMPlayerSlotClose:
    case nSYAudioVoiceAnnounceTeamBattle:
    /* P2-3 Samus CSS: the announcer line and the selected-pose BladeDraw
     * motion command are both source-owned and both live in the shell. */
    case nSYAudioVoiceAnnounceSamus:
    case nSYAudioFGMBladeDraw:
    /* P2-3 Samus bounded gameplay bank. These are the exact source IDs from
     * SamusMainMotion/SamusMain, the shared DownBounce/public tables and the
     * Charge Shot/Bomb weapon code. The generator bakes their complete bounded
     * source programs AOT; the harder unbounded Charge0..7 sequencer remains
     * deliberately absent until its DS-native representation is source-
     * equivalent. Full-charge ShootF is exact now: the cache grew by 8 KiB
     * rather than truncating its 57,596-byte AOT body. Screw Attack / SpecialHi
     * is in the bounded set now that its n_env active-modulator target is
     * reproduced. */
    case nSYAudioFGMHeavySwing1:
    case nSYAudioFGMShockL:
    case nSYAudioFGMShockM:
    case nSYAudioFGMShockS:
    case nSYAudioFGMSamusLanding:
    case nSYAudioFGMSamusJumpAerial:
    case nSYAudioFGMGroundGrind4:
    case nSYAudioFGMSamusFoot:
    case nSYAudioFGMGroundBrakeGrind:
    case nSYAudioFGMSamusSpecialNShootF:
    case nSYAudioFGMSamusSpecialNShootL:
    case nSYAudioFGMSamusSpecialNShootM:
    case nSYAudioFGMSamusSpecialNShootS:
    case nSYAudioFGMSamusSpecialNCharge0:
    case nSYAudioFGMSamusSpecialNCharge1:
    case nSYAudioFGMSamusSpecialNCharge2:
    case nSYAudioFGMSamusSpecialNCharge3:
    case nSYAudioFGMSamusSpecialNCharge4:
    case nSYAudioFGMSamusSpecialNCharge5:
    case nSYAudioFGMSamusSpecialNCharge6:
    /* Samus Charge0-6 fork voice, packed as its own program id so the root
     * keeps its pause ownership while the child does not. */
    case NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID: /* 673 */
    case nSYAudioFGMSamusSpecialLw:
    case nSYAudioFGMSamusCatchGrappleBeam:
    case nSYAudioFGMSamusSpecialHi:
    case nSYAudioFGMSamusUnkSwing:
    case nSYAudioFGMSamusUnkCharge:
    case nSYAudioFGMSamusDeadSlam:
    case nSYAudioFGMSamusDownBounce:
    case nSYAudioVoiceSamusSmash1:
    case nSYAudioVoiceSamusSmash2:
    case nSYAudioVoiceSamusSmash3:
    case nSYAudioVoiceSamusDeadUp:
    case nSYAudioVoiceSamusFura:
    case nSYAudioVoiceSamusAttackHi4:
    case nSYAudioVoiceSamusUnkSlash:
    case nSYAudioVoiceSamusAppeal:
    case nSYAudioVoiceSamusDamage:
    case nSYAudioVoiceSamusDead:
    case nSYAudioVoicePublicSamus:
    case nSYAudioFGMCharacterUnkZip10:
    /* P2-3 Pikachu's bank: gm/gmsound.h's complete nSYAudio{FGM,Voice}Pikachu*
     * run (230 ElectricLoop, the grounded Thunder Jolt's crawl, as a
     * lifetime-bounded prefix of its infinite source sequencer), plus the
     * four shared cues his motion scripts are the first to request, his
     * announcer line and his crowd chant. */
    case nSYAudioFGMPikachuLanding:
    case nSYAudioFGMPikachuFoot:
    case nSYAudioFGMPikachuDash:
    case nSYAudioFGMPikachuElectric1:
    case nSYAudioFGMPikachuElectric2:
    case nSYAudioFGMPikachuElectric3:
    case nSYAudioFGMPikachuElectric4:
    case nSYAudioFGMPikachuElectric5:
    case nSYAudioFGMPikachuElectricLoop:
    case nSYAudioFGMPikachuSpecialHiStart:
    case nSYAudioFGMPikachuSpecialLwThunder:
    case nSYAudioFGMPikachuDeadSlam:
    case nSYAudioFGMPikachuDownBounce:
    case nSYAudioFGMInflateJump2:
    case nSYAudioFGMInflateJump7:
    case nSYAudioFGMMBallOpen:
    case nSYAudioFGMCharacterUnkZip8:
    case nSYAudioVoiceAnnouncePikachu:
    case nSYAudioVoicePikachuAppeal:
    case nSYAudioVoicePikachuSmash1:
    case nSYAudioVoicePikachuSmash2:
    case nSYAudioVoicePikachuSmash3:
    case nSYAudioVoicePikachuSpecialN:
    case nSYAudioVoicePikachuSpecialLw:
    case nSYAudioVoicePikachuDeadUp:
    case nSYAudioVoicePikachuFuraFura:
    case nSYAudioVoicePikachuDamage:
    case nSYAudioVoicePikachuFinalPika:
    case nSYAudioVoicePikachuFinalChu:
    case nSYAudioVoicePikachuSpecialHi:
    case nSYAudioVoicePikachuHeavyGet:
    case nSYAudioVoicePikachuOttotto:
    case nSYAudioVoicePikachuDead:
    case nSYAudioVoicePikachuFuraSleep:
    case nSYAudioVoicePublicPikachu:
    /* P2-3 Yoshi's bank: gm/gmsound.h's complete nSYAudio{FGM,Voice}Yoshi*
     * run, the two shared cues his motion scripts are the first to request
     * (ShellHit, UnkZip11), his announcer line and his crowd chant. */
    case nSYAudioFGMYoshiLanding:
    case nSYAudioFGMYoshiFoot:
    case nSYAudioFGMYoshiDash:
    case nSYAudioFGMYoshiEggShatter1:
    case nSYAudioFGMYoshiEggShatter2:
    case nSYAudioFGMYoshiSpecialNTongue:
    case nSYAudioFGMYoshiEggShatter3:
    case nSYAudioFGMYoshiSpecialHiThrow:
    case nSYAudioFGMYoshiEggLayShatter:
    case nSYAudioFGMYoshiDeadSlam:
    case nSYAudioFGMYoshiDownBounce:
    case nSYAudioFGMShellHit:
    case nSYAudioFGMCharacterUnkZip11:
    case nSYAudioVoiceYoshiAppeal:
    case nSYAudioVoiceYoshiSmash1:
    case nSYAudioVoiceYoshiSmash2:
    case nSYAudioVoiceYoshiSmash3:
    case nSYAudioVoiceYoshiCatch:
    case nSYAudioVoiceYoshiDeadUp:
    case nSYAudioVoiceYoshiFuraFura:
    case nSYAudioVoiceYoshiDamage:
    case nSYAudioVoiceYoshiJump:
    case nSYAudioVoiceYoshiJumpAerial:
    case nSYAudioVoiceYoshiHeavyGet:
    case nSYAudioVoiceYoshiOttotto:
    case nSYAudioVoiceYoshiDead:
    case nSYAudioVoiceYoshiFuraSleep:
    case nSYAudioVoiceYoshiUnkGrunt1:
    case nSYAudioVoiceYoshiSpecialLwJump:
    case nSYAudioVoiceYoshiSpecialLwFall:
    case nSYAudioVoiceYoshiUnkGrunt2:
    case nSYAudioVoiceYoshiThrow:
    case nSYAudioVoiceYoshiUnkVocalize:
    case nSYAudioVoiceAnnounceYoshi:
    case nSYAudioVoicePublicYoshi:
    /* P2-3 Link CSS announcer. Mirrors Yoshi's AnnounceYoshi row: the same
     * B1_sounds2 source bank, same fighter-bank composite AOT render, same
     * single-case allow-list shape. Only the announcer line is packed. */
    case nSYAudioVoiceAnnounceLink:
    /* P2-3 Ness's bank (admit_fighter.py). */
    case nSYAudioFGMNessLanding:
    case nSYAudioFGMNessJump:
    case nSYAudioFGMNessFoot:
    case nSYAudioFGMNessDash:
    case nSYAudioFGMNessPKThunderLoop:
    case nSYAudioFGMNessPSI:
    case nSYAudioFGMNessPSIAgain:
    case nSYAudioFGMNessSpecialLwStart:
    case nSYAudioFGMNessDeadSlam:
    case nSYAudioFGMNessDownBounce:
    case nSYAudioVoiceNessAppeal:
    case nSYAudioVoiceNessSmash1:
    case nSYAudioVoiceNessSmash2:
    case nSYAudioVoiceNessSmash3:
    case nSYAudioVoiceNessUnkGrunt:
    case nSYAudioVoiceNessDeadUp:
    case nSYAudioVoiceNessFuraFura:
    case nSYAudioVoiceNessDamage:
    case nSYAudioVoiceNessUnkPing:
    case nSYAudioVoiceNessHeavyGet:
    case nSYAudioVoiceNessOttotto:
    case nSYAudioVoiceNessSpecialN:
    case nSYAudioVoiceNessFinalPK:
    case nSYAudioVoiceNessFinalStarstorm:
    case nSYAudioVoiceNessSpecialHi:
    case nSYAudioVoiceNessDead:
    case nSYAudioVoiceNessFuraSleep:
    case nSYAudioVoiceAnnounceNess:
    case nSYAudioVoicePublicNess:
    /* P2-3 Purin's bank (admit_fighter.py). */
    case nSYAudioFGMPurinLanding:
    case nSYAudioFGMPurinFoot:
    case nSYAudioFGMPurinDash:
    case nSYAudioFGMPurinDeadSlam:
    case nSYAudioFGMPurinDownBounce:
    case nSYAudioVoiceAnnouncePurin:
    case nSYAudioVoicePurinAppeal:
    case nSYAudioVoicePurinSmash1:
    case nSYAudioVoicePurinSmash2:
    case nSYAudioVoicePurinSmash3:
    case nSYAudioVoicePurinSpecialN:
    case nSYAudioVoicePurinDeadUp:
    case nSYAudioVoicePurinFuraFura:
    case nSYAudioVoicePurinDamage:
    case nSYAudioVoicePurinUnkGrunt1:
    case nSYAudioVoicePurinUnkGrunt2:
    case nSYAudioVoicePurinUnkGrunt3:
    case nSYAudioVoicePurinUnkGrunt4:
    case nSYAudioVoicePurinFuraSleep:
    case nSYAudioVoicePurinSpecialLwSleep:
    case nSYAudioVoicePurinSpecialLwWake:
    case nSYAudioVoicePurinSpecialHi:
    case nSYAudioVoicePublicPurin:
    /* P2-3 Kirby's bank (admit_fighter.py). */
    case nSYAudioFGMKirbyLanding:
    case nSYAudioFGMKirbyPurinJump:
    case nSYAudioFGMKirbyFoot:
    case nSYAudioFGMKirbyDash:
    case nSYAudioFGMKirbySpecialLwLanding:
    case nSYAudioFGMKirbyAttackAirHi:
    case nSYAudioFGMKirbySpecialNThrow:
    case nSYAudioFGMKirbySpecialNCopyEat:
    case nSYAudioFGMKirbySpecialNCopyThrow:
    case nSYAudioFGMKirbySpecialNCopyUnk:
    case nSYAudioFGMKirbyStarPing1:
    case nSYAudioFGMKirbyStarPing2:
    case nSYAudioFGMKirbySpecialLwStart:
    case nSYAudioFGMKirbySpecialNStart:
    case nSYAudioFGMKirbySpecialNLoseCopy:
    case nSYAudioFGMKirbyDeadSlam:
    case nSYAudioFGMKirbyDownBounce:
    case nSYAudioVoiceKirbyAppeal:
    case nSYAudioVoiceKirbySmash1:
    case nSYAudioVoiceKirbySmash2:
    case nSYAudioVoiceKirbySmash3:
    case nSYAudioVoiceKirbyCopyLinkSpecialN:
    case nSYAudioVoiceKirbyCopyPikachuSpecialN:
    case nSYAudioVoiceKirbySpecialHi:
    case nSYAudioVoiceKirbyCopyCaptainSpecialNFalcon:
    case nSYAudioVoiceKirbyCopyCaptainSpecialNPunch:
    case nSYAudioVoiceKirbyCopyDonkeySpecialN:
    case nSYAudioVoiceKirbyCopyPurinSpecialN:
    case nSYAudioVoiceKirbyDeadUp:
    case nSYAudioVoiceKirbyFuraFura:
    case nSYAudioVoiceKirbyDamage:
    case nSYAudioVoiceKirbyUnkGrunt1:
    case nSYAudioVoiceKirbyUnkGrunt2:
    case nSYAudioVoiceKirbyHeavyGet:
    case nSYAudioVoiceKirbyOttotto:
    case nSYAudioVoiceKirbyCopyNessSpecialN:
    case nSYAudioVoiceKirbyDead:
    case nSYAudioVoiceKirbyFuraSleep:
    case nSYAudioVoiceKirbySpecialLw:
    case nSYAudioVoiceKirbyUnkPing:
    case nSYAudioVoiceAnnounceKirby:
    case nSYAudioVoicePublicKirby:
    case nSYAudioFGMExplodeL:
    case nSYAudioFGMSamusJump1:
    case nSYAudioFGMStarGet:
    case nSYAudioFGMInflateJump1:
    case nSYAudioFGMInflateJump5:
    case nSYAudioFGMUnkMechanical4:
    case nSYAudioFGMUnkLongWind:
    case nSYAudioFGMLinkSpecialNGet:
    case nSYAudioFGMCharacterUnkZip4:
    case nSYAudioFGMInflateJump3:
    case nSYAudioFGMInflateJump8:
    case nSYAudioFGMCharacterUnk2:
    case nSYAudioFGMCharacterUnk3:
    case nSYAudioFGMCharacterUnkZip9:
    case nSYAudioFGMBurnL:
    case nSYAudioFGMBurnM:
    case nSYAudioFGMItemThrow:
    case nSYAudioFGMLinkSpecialNShoot:
    case nSYAudioFGMCharacterUnk1:
    case nSYAudioVoicePublicAbsorb:
    case nSYAudioFGMCharacterUnkZip7:
    /* P2-3f13 Captain Falcon's production bank. He landed selectable at P2-3f8
     * with NOTHING packed, so every id below was already being requested by his
     * motion scripts, his FTAttributes lanes, his CSS clip and the
     * announcer/crowd tables, and every one of them fell into the miss ring.
     * The set is gm/gmsound.h's complete `nSYAudio{FGM,Voice}Captain*` run,
     * minus 356 FuraSleep -- that one cue's AOT body is 65,324 bytes against
     * the 53,248-byte largest cache slot, so it CANNOT be played and is
     * deliberately absent from both this list and the pack. Keep the whole
     * fighter bank together so a newly admitted source state does not silently
     * become an audio stub. */
    case nSYAudioFGMCaptainLanding:
    case nSYAudioFGMCaptainFoot:
    case nSYAudioFGMCaptainDash:
    case nSYAudioFGMCaptainAppearCar1:
    case nSYAudioFGMCaptainAppearCar2:
    case nSYAudioFGMCaptainSpecialHi:
    case nSYAudioFGMCaptainSpecialNStart:
    case nSYAudioFGMCaptainSpecialNPunch:
    case nSYAudioFGMCaptainDeadSlam:
    case nSYAudioFGMCaptainDownBounce:
    case nSYAudioVoiceCaptainAppeal:
    case nSYAudioVoiceCaptainSpecialHi:
    case nSYAudioVoiceCaptainSmash1:
    case nSYAudioVoiceCaptainSmash2:
    case nSYAudioVoiceCaptainSmash3:
    case nSYAudioVoiceCaptainSmash4:
    case nSYAudioVoiceCaptainFinalComeOn:
    case nSYAudioVoiceCaptainSmash5:
    case nSYAudioVoiceCaptainAttackS4:
    case nSYAudioVoiceCaptainSpecialLw:
    case nSYAudioVoiceCaptainSpecialNPunch:
    case nSYAudioVoiceCaptainSpecialNFalcon:
    case nSYAudioVoiceCaptainDeadUp:
    case nSYAudioVoiceCaptainFuraFura:
    case nSYAudioVoiceCaptainDamage:
    case nSYAudioVoiceCaptainUnkPing1:
    case nSYAudioVoiceCaptainJumpAerial:
    case nSYAudioVoiceCaptainHeavyGet:
    case nSYAudioVoiceCaptainDead:
    case nSYAudioVoiceCaptainUnkQuick:
    case nSYAudioVoiceCaptainUnkPing2:
    case nSYAudioVoiceCaptainUnkPing3:
    case nSYAudioVoiceAnnounceCaptain:
    case nSYAudioVoicePublicCaptain:
    /* P2-3f14 Donkey Kong's FGM bank. He received his VOICE bank at P2-3
     * (324..336 plus announcer 483 and crowd 603) and never his sound
     * effects, so every id below was already being asked for by
     * 212_DonkeyMainMotion.c, his `dead_fgm_ids[1]` and ft/ftcommondata.c's
     * shared DownBounce table -- 90 requests in one measured minute, 56 of
     * them nSYAudioFGMDonkeyCharge, every one missing. 10 DonkeySlap2 is not
     * his: Captain/Kirby/Purin/Yoshi play it and his 175/176 fork it, and it
     * is one of the seven roster-wide shared cues P2-3f13 left open. */
    case nSYAudioFGMDonkeySlap1:
    case nSYAudioFGMDonkeySlap2:
    case nSYAudioFGMDonkeyLanding:
    case nSYAudioFGMDonkeyFoot:
    case nSYAudioFGMDonkeyDash:
    case nSYAudioFGMBossSlam:
    case nSYAudioFGMBossUnk1:
    case nSYAudioFGMBossUnk2:
    case nSYAudioFGMDonkeySpin:
    case nSYAudioFGMDonkeyCharge:
    case nSYAudioFGMDonkeyDeadSlam:
    case nSYAudioFGMDonkeyDownBounce:
    /* P2-3f15 Luigi's voice bank. He shipped selectable with exactly TWO cues
     * packed -- his announcer line 498 and his selected-clip FuraFura 421 --
     * so every voice his `FTAttributes` lanes and his motion scripts name
     * failed closed. That is why P2-3f12's normalizer repair was latent:
     * correcting his mixed-u16 lanes only changed WHICH unpacked id he asked
     * for. The set is gm/gmsound.h's contiguous run 416..428 plus his row in
     * ft/ftcommondata.c's fighter-call table, 608. 425 Lets and 428 HereWe are
     * source-marked unused and packed anyway so the bank is never reopened.
     * His KO slam and DownBounce are MARIO's own 292/303, already packed --
     * the source spells them that way, so neither is a Luigi cue. */
    case nSYAudioVoiceLuigiSmash1:
    case nSYAudioVoiceLuigiSmash2:
    case nSYAudioVoiceLuigiSmash3:
    case nSYAudioVoiceLuigiSpecialLw:
    case nSYAudioVoiceLuigiDeadUp:
    case nSYAudioVoiceLuigiDamage:
    case nSYAudioVoiceLuigiJump:
    case nSYAudioVoiceLuigiJumpAerial:
    case nSYAudioVoiceLuigiLets:
    case nSYAudioVoiceLuigiHeavyGet:
    case nSYAudioVoiceLuigiDead:
    case nSYAudioVoiceLuigiHereWe:
    case nSYAudioVoicePublicLuigi:
    /* P2-3f16 fighter entry audio. These are not inferred conveniences: the
     * source entry motion scripts play 214 for Mario/Luigi's pipe, 191 for
     * Fox's Arwing, and 59 beside DK's BoxSmash effect. The pack generator
     * bakes each multi-note schedule AOT so the source timing survives the DS
     * one-shot backend, including 214's two explicit rest spans. */
    case nSYAudioFGMMarioDokan:
    case nSYAudioFGMFoxAppearArwing:
    case nSYAudioFGMContainerSmash:
    /* P2-5 items and the Ray Gun. Every one of these is requested by live
     * item/actor code and was failing closed for want of a pack entry, the
     * same silent-miss class as every case above. */
    case nSYAudioFGMMSBombAttach:
    case nSYAudioFGMBombHeiFuse:
    case nSYAudioFGMItemMapCollide:
    case nSYAudioFGMBumperHit:
    case nSYAudioFGMFireFlowerBurn:
    case nSYAudioFGMItemGet:
    case nSYAudioFGMBatHit:
    case nSYAudioFGMStarMapCollide:
    case nSYAudioFGMBombHeiWalkStart:
    case nSYAudioFGMItemSpawn1:
    case nSYAudioFGMFireFlowerShoot:
    case nSYAudioFGMLGunShoot:
    case nSYAudioFGMLGunEmpty:
    case nSYAudioFGMStarRodEmpty:
    /* P2-5 Poke Ball Pokemon effects. The species cues plus the shared
     * MonsterShoot firing cue, same silent-miss class. */
    case nSYAudioFGMDogasSmog:
    case nSYAudioFGMIwarkRockMake:
    case nSYAudioFGMKabigonFall:
    case nSYAudioFGMKabigonJump:
    case nSYAudioFGMKamexHydro:
    case nSYAudioFGMLizardonFlame:
    case nSYAudioFGMMewFly:
    case nSYAudioFGMNyarsCoin:
    case nSYAudioFGMMonsterShoot:
    case nSYAudioFGMTosakintoSplash:
    /* P2-5 Poke Ball voices, the nSYAudioVoiceMBall run. */
    case nSYAudioVoiceMBallDogasAppear:
    case nSYAudioVoiceMBallIwarkAppear:
    case nSYAudioVoiceMBallKabigonFall:
    case nSYAudioVoiceMBallKabigonAppear:
    case nSYAudioVoiceMBallKamexAppear:
    case nSYAudioVoiceMBallLuckyAppear:
    case nSYAudioVoiceMBallMewAppear:
    case nSYAudioVoiceMBallPippiAppear:
    case nSYAudioVoiceMBallLizardonAppear:
    case nSYAudioVoiceMBallSawamuraAppear:
    case nSYAudioVoiceMBallSawamuraKick:
    case nSYAudioVoiceMBallSpearAppear:
    case nSYAudioVoiceMBallSpearSwarm:
    case nSYAudioVoiceMBallStarmieAppear:
    case nSYAudioVoiceMBallTosakintoAppear:
    /* P2-5 Saffron City Pokemon voices. */
    case nSYAudioVoiceYamabukiFushigibana:
    case nSYAudioVoiceYamabukiHitokage:
    case nSYAudioVoiceYamabukiLucky:
    case nSYAudioVoiceYamabukiMarumine:
    case nSYAudioVoiceYamabukiPorygon:
    /* P2-5 stage hazards: Sector Z, the Hyrule twister, the Yamabuki gate,
     * the Yoster cloud, the Inishie POW block, the bonus target, the Jungle
     * barrel cannon and floor-damage fire. */
    case nSYAudioFGMSectorArwingLaser:
    case nSYAudioFGMSectorAmbient1:
    case nSYAudioFGMSectorAmbient2:
    case nSYAudioFGMYamabukiGate:
    case nSYAudioFGMYosterCloudVapor:
    case nSYAudioFGMInishiePowerBlock:
    case nSYAudioFGMBonus1TargetBreak:
    case nSYAudioFGMJungleTaruCannShoot:
    case nSYAudioFGMJungleTaruCannEnter:
    case nSYAudioFGMHyruleTwisterAppear:
    case nSYAudioFGMHyruleTwisterTrapped:
    case nSYAudioFGMFloorDamageFire:
    /* Shared fighter cues no landed bank packed first: shield break, burn,
     * shock, the Harisen and Slash hit-table rows, dead explode, blade
     * swings, ground grind, heal, stock steal and the small ping. */
    case nSYAudioFGMUnkSmallPing1:
    case nSYAudioFGMShieldBreak:
    case nSYAudioFGMBurnE:
    case nSYAudioFGMShockML:
    case nSYAudioFGMHarisenHit:
    case nSYAudioFGMGroundGrind3:
    case nSYAudioFGMDeadExplodeS:
    case nSYAudioFGMBladeSwing4:
    case nSYAudioFGMBladeSwing3:
    case nSYAudioFGMSlashL:
    case nSYAudioFGMSlashM:
    case nSYAudioFGMSlashS:
    case nSYAudioFGMPlayerHeal:
    case nSYAudioFGMStockSteal:
    /* Link's battle cues: the boomerang return, his smash voice and his
     * crowd chant, which rides with him like every fighter bank's own. */
    case nSYAudioFGMLinkSpecialNReturn:
    case nSYAudioVoiceLinkSmash1:
    case nSYAudioVoicePublicLink:
    /* Mario's two unpacked voices. */
    case nSYAudioVoiceMarioHeavyGet:
    case nSYAudioVoiceMarioHereWe:
    /* Announcer match lines: teams, player slots, computer, defeated,
     * failure and wins. */
    case nSYAudioVoiceAnnounceFailure:
    case nSYAudioVoiceAnnounceBlueTeam:
    case nSYAudioVoiceAnnounceComputerPlayer:
    case nSYAudioVoiceAnnounceGreenTeam:
    case nSYAudioVoiceAnnouncePlayer1:
    case nSYAudioVoiceAnnouncePlayer2:
    case nSYAudioVoiceAnnouncePlayer3:
    case nSYAudioVoiceAnnouncePlayer4:
    case nSYAudioVoiceAnnounceRedTeam:
    case nSYAudioVoiceAnnounceDefeated:
    case nSYAudioVoiceAnnounceWins:
    /* FGM coverage close-out (2026-09-05, render-audio-fgm-phase-pack.py
     * SOUNDTEST_COVERAGE_AUDIO plus the two flat entries 150 and 463): the
     * Sound Test tables and the remaining P2-6/P2-7 scene cues. Kept in the
     * generator's order; check-fgm-pack-coverage.py holds this switch equal
     * to the generator's tuple. */
    case nSYAudioFGMUnkShoot1: /* 3 */
    case nSYAudioFGMUnkDial1: /* 4 */
    case nSYAudioFGMChargeShotAll: /* 5 */
    case nSYAudioFGMFoxBlaster: /* 7 */
    case nSYAudioFGMDoorClose: /* 20 */
    case nSYAudioFGMTrainingSel: /* 21 */
    case nSYAudioFGMHammerSwing: /* 50 */
    case nSYAudioFGMStarRodSwing4: /* 63 */
    case nSYAudioFGMStarRodSwing1: /* 65 */
    case nSYAudioFGMSwordSwing4: /* 67 */
    case nSYAudioFGMSwordSwing1: /* 69 */
    case nSYAudioFGMTaruBombHit: /* 70 */
    case nSYAudioFGMTaruBombMap: /* 71 */
    case nSYAudioFGMUnkGrind2: /* 83 */
    case nSYAudioFGMFoxFoot: /* 107 */
    case nSYAudioFGMMMarioFoot: /* 122 */
    case nSYAudioFGMOpeningSectorAmbient: /* 148 */
    case nSYAudioFGMOpeningNewcomersClash: /* 149 */
    case nSYAudioFGMPublicPrologue: /* 150 */
    case nSYAudioFGMOpeningBatM: /* 152 */
    case nSYAudioFGMUnkMechanical1: /* 156 */
    case nSYAudioFGM1PGameContinue: /* 160 */
    case nSYAudioFGMTrainingSel2: /* 162 */
    case nSYAudioFGMScoreDisplayBonus: /* 168 */
    case nSYAudioFGMStageClearScoreRegister: /* 169 */
    case nSYAudioFGMStageClearScoreDisplay: /* 170 */
    case nSYAudioFGMUnkSwoosh1: /* 171 */
    case nSYAudioFGMBossDefeatL: /* 172 */
    case nSYAudioFGMUnkGate1: /* 173 */
    case nSYAudioFGMBossBullet: /* 174 */
    case nSYAudioFGMLinkSpecialLwGet: /* 205 */
    case nSYAudioFGMLinkSpecialHi: /* 209 */
    case nSYAudioFGMLinkCatchHookshot: /* 210 */
    case nSYAudioFGMLinkAppear: /* 211 */
    case nSYAudioFGMMarioAppealGrow: /* 212 */
    case nSYAudioFGMMarioAppealShrink: /* 213 */
    case nSYAudioFGMBladeSwing1: /* 260 */
    case nSYAudioFGMOptionBackupClear: /* 269 */
    case nSYAudioFGMBonusComplete: /* 273 */
    case nSYAudioFGMBonus2PlatformLanding: /* 277 */
    case nSYAudioVoiceCaptainFuraSleep: /* 356 */
    case nSYAudioVoiceFoxHeavyGet: /* 367 */
    case nSYAudioVoiceFoxFuraFura: /* 376 */
    case nSYAudioVoiceLinkSmash2: /* 402 */
    case nSYAudioVoiceLinkSmash3: /* 403 */
    case nSYAudioVoiceLinkSpecialHi: /* 404 */
    case nSYAudioVoiceLinkDeadUp: /* 405 */
    case nSYAudioVoiceLinkDamage: /* 407 */
    case nSYAudioVoiceLinkJump: /* 408 */
    case nSYAudioVoiceLinkJumpAerial: /* 409 */
    case nSYAudioVoiceLinkOttotto: /* 412 */
    case nSYAudioVoiceLinkDead: /* 413 */
    case nSYAudioVoiceLinkGrunt2: /* 415 */
    case nSYAudioVoiceAnnounceComplete: /* 459 */
    case nSYAudioVoiceAnnounceMMario: /* 462 */
    case nSYAudioVoiceAnnounceTitleWait: /* 463 */
    case nSYAudioVoiceAnnounceNewRecord: /* 464 */
    case nSYAudioVoiceAnnounceCongra: /* 465 */
    case nSYAudioVoiceAnnounceIncredible: /* 466 */
    case nSYAudioVoiceAnnounceBoardThePlatforms: /* 476 */
    case nSYAudioVoiceAnnounceBonusStage: /* 477 */
    case nSYAudioVoiceAnnounceBreakTheTargets: /* 478 */
    case nSYAudioVoiceAnnounceSelectPlayer: /* 479 */
    case nSYAudioVoiceAnnounceContinue: /* 481 */
    case nSYAudioVoiceAnnounceZako: /* 482 */
    case nSYAudioVoiceAnnounceGameOver: /* 487 */
    case nSYAudioVoiceAnnounceGDonkey: /* 489 */
    case nSYAudioVoiceBossDead: /* 492 */
    case nSYAudioVoiceBossAppear: /* 493 */
    case nSYAudioVoiceAnnounceHowToPlay: /* 494 */
    case nSYAudioVoiceAnnounceRaceToTheFinish: /* 495 */
    case nSYAudioVoiceAnnounceMarioBros: /* 500 */
    case nSYAudioVoiceAnnounceKirbyTeam: /* 529 */
    case nSYAudioVoiceAnnounceTrainingMode: /* 530 */
    case nSYAudioVoiceAnnounceYoshiTeam: /* 531 */
    case nSYAudioVoiceAnnounceVersus: /* 532 */
    case nSYAudioVoicePublicClapS: /* 629 */
    case nSYAudioFGMCharacterUnkZip1: /* 630 */
        return TRUE;
    default:
        return FALSE;
    }
}

static void ndsAudioFgmRecordMiss(u16 id)
{
    u32 i;

    for (i = 0u; i < gNdsAudioFgmMissRingCount; i++)
    {
        if (gNdsAudioFgmMissRingIDs[i] == id)
        {
            gNdsAudioFgmMissRingCounts[i]++;
            return;
        }
    }
    i = gNdsAudioFgmMissRingNext;
    gNdsAudioFgmMissRingIDs[i] = id;
    gNdsAudioFgmMissRingCounts[i] = 1u;
    gNdsAudioFgmMissRingNext =
        (i + 1u) % NDS_AUDIO_FGM_MISS_RING_CAPACITY;
    if (gNdsAudioFgmMissRingCount < NDS_AUDIO_FGM_MISS_RING_CAPACITY)
    {
        gNdsAudioFgmMissRingCount++;
    }
}

static s32 ndsAudioFgmKoIndex(u16 id)
{
    switch (id)
    {
    case nSYAudioVoiceMarioDead:
        return 0;
    case nSYAudioFGMMarioDeadSlam:
        return 1;
    case nSYAudioVoiceFoxDead:
        return 2;
    case nSYAudioFGMFoxDeadSlam:
        return 3;
    case nSYAudioFGMDeadExplodeL:
        return 4;
    default:
        return -1;
    }
}

static s32 ndsAudioFgmPhaseIndex(u16 id)
{
    switch (id)
    {
    case nSYAudioVoicePublicExcited:
        return 0;
    case nSYAudioVoiceAnnounceThree:
        return 1;
    case nSYAudioVoiceAnnounceTwo:
        return 2;
    case nSYAudioVoiceAnnounceOne:
        return 3;
    case nSYAudioVoiceAnnounceGo:
        return 4;
    default:
        return -1;
    }
}

static s32 ndsAudioFgmIsSamusChargeRoot(u16 id)
{
    return ((id >= NDS_AUDIO_FGM_SAMUS_CHARGE_FIRST) &&
            (id <= NDS_AUDIO_FGM_SAMUS_CHARGE_LAST)) ? TRUE : FALSE;
}

/* id -> entry index + 1 (0: no entry), built once the pack's entries are
 * final (ndsAudioFgmLoadFenced) and dropped with them. The linear scan below
 * walked up to 573 32-byte entries -- one cache line each -- per lookup, and
 * every cue start and every live handle's update looks one up. Ids are unique
 * (ndsAudioFgmValidateCachedEntry), so the map names the scan's own first
 * match. A pack that never loaded takes the scan; so does an id past the
 * map, unless the map holds every base id (`complete`): a P4 content's sound
 * ids all lie past it, and their scan of the whole base pack before the P4
 * pack's own search was 16K cycles a lookup (perf, 2026-10-18). */
#define NDS_AUDIO_FGM_ID_MAP_COUNT 688u
static u16 sNdsAudioFgmIdMap[NDS_AUDIO_FGM_ID_MAP_COUNT];
static u8 sNdsAudioFgmIdMapReady;
static u8 sNdsAudioFgmIdMapComplete;

static void ndsAudioFgmBuildIdMap(void)
{
    u32 i;

    memset(sNdsAudioFgmIdMap, 0, sizeof(sNdsAudioFgmIdMap));
    sNdsAudioFgmIdMapComplete = 1u;
    for (i = NDS_AUDIO_FGM_ENTRY_COUNT; i-- != 0u;)
    {
        u16 id = sNdsAudioFgmEntries[i].id;

        if (id < NDS_AUDIO_FGM_ID_MAP_COUNT)
        {
            sNdsAudioFgmIdMap[id] = (u16)(i + 1u);
        }
        else
        {
            sNdsAudioFgmIdMapComplete = 0u;
        }
    }
    sNdsAudioFgmIdMapReady = 1u;
}

static NDSAudioFgmEntry sNdsAudioFgmP4Entries[NDS_AUDIO_FGM_P4_ENTRY_MAX];
static u32 sNdsAudioFgmP4Count;
static u16 sNdsAudioFgmP4FileId;
/* 1 = loaded; 2 no ROM, 3 no file, 4 short header, 5 bad header,
 * 6 bad entry. */
volatile u32 gNdsAudioFgmP4Result;
volatile u32 gNdsAudioFgmP4Count;

/* The pack lists its entries by ascending id (checked at load). */
static NDSAudioFgmEntry *ndsAudioFgmFindP4Entry(u16 id)
{
    u32 lo = 0u;
    u32 hi = sNdsAudioFgmP4Count;

    while (lo < hi)
    {
        u32 mid = (lo + hi) >> 1;

        if (sNdsAudioFgmP4Entries[mid].id < id)
        {
            lo = mid + 1u;
        }
        else
        {
            hi = mid;
        }
    }
    return ((lo < sNdsAudioFgmP4Count) && (sNdsAudioFgmP4Entries[lo].id == id)) ?
        &sNdsAudioFgmP4Entries[lo] : NULL;
}

static NDSAudioFgmEntry *ndsAudioFgmFindEntryDirect(u16 id);

/* A played vanilla id whose program only forks another cue (0x123 forks
 * 287, DeadSlam: Crash's up special landing, owner 2026-10-18) is that cue
 * (scripts/p4/p4_audio.py vanilla_alias, NDS_P4_FGM_ALIAS_ROWS). */
static NDSAudioFgmEntry *ndsAudioFgmFindEntry(u16 id)
{
    NDSAudioFgmEntry *entry = ndsAudioFgmFindEntryDirect(id);

#if defined(NDS_P4_FGM_ALIAS_ROWS)
    if (entry == NULL)
    {
        switch (id)
        {
#define NDS_P4_FGM_ALIAS_CASE(alias_, target_)                                 \
        case (alias_):                                                         \
            return ndsAudioFgmFindEntryDirect((u16)(target_));
        NDS_P4_FGM_ALIAS_ROWS(NDS_P4_FGM_ALIAS_CASE)
#undef NDS_P4_FGM_ALIAS_CASE
        default:
            break;
        }
    }
#endif
    return entry;
}

static NDSAudioFgmEntry *ndsAudioFgmFindEntryDirect(u16 id)
{
    u32 i;

    if ((sNdsAudioFgmIdMapReady != 0u) && (id < NDS_AUDIO_FGM_ID_MAP_COUNT))
    {
        i = sNdsAudioFgmIdMap[id];
        if (i != 0u)
        {
            return &sNdsAudioFgmEntries[i - 1u];
        }
    }
    else if ((sNdsAudioFgmIdMapReady == 0u) || (sNdsAudioFgmIdMapComplete == 0u))
    {
        for (i = 0u; i < NDS_AUDIO_FGM_ENTRY_COUNT; i++)
        {
            if (sNdsAudioFgmEntries[i].id == id)
            {
                return &sNdsAudioFgmEntries[i];
            }
        }
    }
    return ndsAudioFgmFindP4Entry(id);
}

static void ndsAudioFgmCacheReset(void)
{
    memset(sNdsAudioFgmCacheSlots, 0, sizeof(sNdsAudioFgmCacheSlots));
    sNdsAudioFgmArenaHead = 0u;
    sNdsAudioFgmFillPartsInFlight = 0u;
}

/* The FGM pack is immutable NitroFS data and every live cue already owns exact
 * sample/envelope byte ranges.  Avoid paying stdio/libfat seek traversal in the
 * sound-start frame by resolving the validated pack to one NitroROM file ID.
 * The stdio stream stays open as a byte-identical correctness fallback. */
static void ndsAudioFgmDirectRouteReset(void)
{
    sNdsAudioFgmRom = NULL;
    sNdsAudioFgmRomFileId = 0u;
    sNdsAudioFgmRomReady = FALSE;
}

static void ndsAudioFgmDirectRouteInit(void)
{
    NitroRom *rom = nitroromGetSelf();
    int file_id;

    ndsAudioFgmDirectRouteReset();
    if (rom == NULL)
    {
        return;
    }
    file_id = nitroromResolvePath(rom, NITROROM_ROOT_DIR,
                                  NDS_AUDIO_FGM_ROM_PATH);
    if ((file_id < 0) || (file_id >= (s32)NITROROM_ROOT_DIR) ||
        (nitroromGetFileSize(rom, (u16)file_id) != NDS_AUDIO_FGM_PACK_BYTES))
    {
        return;
    }
    sNdsAudioFgmRom = rom;
    sNdsAudioFgmRomFileId = (u16)file_id;
    sNdsAudioFgmRomReady = TRUE;
}

static s32 ndsAudioFgmReadRange(u32 offset, void *dst, u32 bytes)
{
    if ((dst == NULL) || (offset > NDS_AUDIO_FGM_PACK_BYTES) ||
        (bytes > (NDS_AUDIO_FGM_PACK_BYTES - offset)))
    {
        return FALSE;
    }
    if (sNdsAudioFgmRomReady != FALSE)
    {
        u32 read_start = (u32)tickGetCount();

        if (nitroromReadFile(sNdsAudioFgmRom, sNdsAudioFgmRomFileId, offset,
                             dst, bytes) != false)
        {
            gNdsAudioFgmDirectReadCount++;
            NDS_DIAG(gNdsAudioFgmReadTicks64 += (u32)tickGetCount() - read_start);
            NDS_DIAG(gNdsAudioFgmReadBytes += bytes);
            return TRUE;
        }
        gNdsAudioFgmDirectFallbackCount++;
    }
    gNdsAudioFgmStdioRangeReadCount++;
    if ((sNdsAudioFgmFile == NULL) ||
        (fseek(sNdsAudioFgmFile, (long)offset, SEEK_SET) != 0) ||
        (fread(dst, 1u, bytes, sNdsAudioFgmFile) != bytes))
    {
        return FALSE;
    }
    return TRUE;
}

/* An entry's IMA body, from the pack that holds it. A scene can load without a
 * sound. */
static s32 ndsAudioFgmReadEntryBody(const NDSAudioFgmEntry *entry, void *dst)
{
    s32 read;

    gNdsCardOptional++;
    if ((entry->flags & NDS_AUDIO_FGM_FLAG_P4) != 0u)
    {
        read = ((sNdsAudioFgmRomReady != FALSE) &&
                (nitroromReadFile(sNdsAudioFgmRom, sNdsAudioFgmP4FileId,
                                  entry->data_offset, dst,
                                  entry->data_bytes) != false)) ? TRUE : FALSE;
    }
    else
    {
        read = ndsAudioFgmReadRange(entry->data_offset, dst,
                                    entry->data_bytes);
    }
    gNdsCardOptional--;
    return read;
}

#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
/* LAB: the sound fills and how long each was asked for before an update found it
 * landed, in tickGetCount units (/64): their sum, the longest, and how many took
 * more than a VBlank, which is when a cue starts a frame late. */
__attribute__((used)) volatile u32 gNdsLabFgmFills;
__attribute__((used)) volatile u32 gNdsLabFgmFillTicks64;
__attribute__((used)) volatile u32 gNdsLabFgmFillMaxTicks64;
__attribute__((used)) volatile u32 gNdsLabFgmFillsLate;
static u32 sNdsLabFgmFillSent[NDS_AUDIO_FGM_CACHE_SLOT_COUNT];
#endif

/* Queue the ARM7 read of `entry` into `slot` (32 KiB per part, line-rounded:
 * every capacity is a multiple of 1 KiB). FALSE sends nothing, and the caller
 * falls back to the synchronous read. */
static s32 ndsAudioFgmFillAsync(u32 index, const NDSAudioFgmEntry *entry)
{
    NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[index];
    u32 bytes = (entry->data_bytes + 31u) & ~31u;
    u32 rom_offset;
    u32 part = 0u;
    u32 done = 0u;

    if ((sNdsAudioFgmRomReady == FALSE) || (bytes > slot->capacity) ||
        (bytes > NDS_AUDIO_FGM_FILL_PARTS * NDS_AUDIO_STORAGE_MAX_READ) ||
        /* The ARM7 queue holds 20 messages; a full one would drop the next
         * synchronous request and leave the game thread waiting forever. */
        (sNdsAudioFgmFillPartsInFlight + NDS_AUDIO_FGM_FILL_PARTS >
         NDS_AUDIO_FGM_FILL_PARTS_MAX))
    {
        return FALSE;
    }
    rom_offset = nitroromGetFileOffset(sNdsAudioFgmRom, sNdsAudioFgmRomFileId) +
                 entry->data_offset;
    if ((entry->flags & NDS_AUDIO_FGM_FLAG_P4) != 0u)
    {
        rom_offset = nitroromGetFileOffset(sNdsAudioFgmRom, sNdsAudioFgmP4FileId) +
                     entry->data_offset;
    }
    while (done < bytes)
    {
        u32 chunk = bytes - done;

        if (chunk > NDS_AUDIO_STORAGE_MAX_READ)
        {
            chunk = NDS_AUDIO_STORAGE_MAX_READ;
        }
        if (ndsAudioStorageReadAsync(&sNdsAudioFgmFillRequests[index][part],
                                     rom_offset + done, slot->data + done,
                                     chunk) == 0)
        {
            /* A refused later part leaves earlier parts in flight: the slot
             * waits for them and then reads FAILED. */
            if (part == 0u)
            {
                return FALSE;
            }
            slot->fill_parts = (u8)part;
            sNdsAudioFgmFillPartsInFlight += part;
            slot->fill_state = NDS_AUDIO_FGM_FILL_FAILED;
            return TRUE;
        }
        done += chunk;
        part++;
    }
    slot->fill_parts = (u8)part;
    sNdsAudioFgmFillPartsInFlight += part;
    slot->fill_state = NDS_AUDIO_FGM_FILL_PENDING;
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
    sNdsLabFgmFillSent[index] = (u32)tickGetCount();
#endif
    NDS_DIAG(gNdsAudioFgmAsyncFillCount++);
    return TRUE;
}

/* Collect landed fills. A slot stays unusable (not READY, not evictable)
 * while any of its reads is in flight, whatever it will end as. */
static void ndsAudioFgmPollFills(void)
{
    u32 i;

    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];
        u32 part;
        u32 in_flight = 0u;

        if (slot->fill_parts == 0u)
        {
            continue;
        }
        for (part = 0u; part < (u32)slot->fill_parts; part++)
        {
            s32 result = ndsAudioStorageReadAsyncPoll(
                &sNdsAudioFgmFillRequests[i][part]);

            if (result == 0)
            {
                in_flight++;
            }
            else if (result < 0)
            {
                slot->fill_state = NDS_AUDIO_FGM_FILL_FAILED;
            }
        }
        if (in_flight != 0u)
        {
            continue;
        }
        sNdsAudioFgmFillPartsInFlight -= slot->fill_parts;
        slot->fill_parts = 0u;
        if (slot->fill_state == NDS_AUDIO_FGM_FILL_FAILED)
        {
            slot->fgm_id = 0u;
            slot->data_bytes = 0u;
            gNdsAudioFgmAsyncFillFailCount++;
            gNdsAudioFgmReadFailCount++;
        }
        else
        {
            slot->fill_state = NDS_AUDIO_FGM_FILL_READY;
            gNdsAudioFgmDirectReadCount++;
            NDS_DIAG(gNdsAudioFgmReadBytes += slot->data_bytes);
#if defined(NDS_LAB_FOURCPU_WORDS) && NDS_LAB_FOURCPU_WORDS
            {
                const u32 took = (u32)tickGetCount() - sNdsLabFgmFillSent[i];

                gNdsLabFgmFills++;
                gNdsLabFgmFillTicks64 += took;
                if (took > gNdsLabFgmFillMaxTicks64) gNdsLabFgmFillMaxTicks64 = took;
                if (took > (560190u >> 6)) gNdsLabFgmFillsLate++;
            }
#endif
        }
    }
}

static s32 ndsAudioFgmSlotPinned(const NDSAudioFgmCacheSlot *slot)
{
    return ((slot->references != 0u) || (slot->fill_parts != 0u)) ?
        TRUE : FALSE;
}

/* The cue store is one ring arena, not fixed size classes: a fill takes the
 * next free span after the ring head, overwriting (and forgetting) unpinned
 * cues in its way and stepping past pinned ones -- a live handle's sample or a
 * read still in flight. -> the byte offset, or FALSE when no span of `bytes`
 * clears the pinned cues (a play failure). */
static s32 ndsAudioFgmArenaPlace(u32 bytes, u32 *out_offset)
{
    u32 limit = gNdsAudioFgmArenaLimit;
    u32 start = sNdsAudioFgmArenaHead;
    u32 attempt;
    u32 i;

    if (limit > NDS_AUDIO_FGM_CACHE_BYTES)
    {
        limit = NDS_AUDIO_FGM_CACHE_BYTES;
    }
    limit &= ~31u;
    if (bytes > limit)
    {
        return FALSE;
    }
    for (attempt = 0u; attempt <= NDS_AUDIO_FGM_CACHE_SLOT_COUNT + 1u;
         attempt++)
    {
        u32 blocked_end = 0u;

        if (start > limit - bytes)
        {
            start = 0u;
        }
        for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
        {
            const NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];
            u32 begin;
            u32 end;

            if ((slot->data == NULL) || (ndsAudioFgmSlotPinned(slot) == FALSE))
            {
                continue;
            }
            begin = (u32)(slot->data - sNdsAudioFgmCache);
            end = begin + slot->capacity;
            if ((begin < start + bytes) && (start < end) && (end > blocked_end))
            {
                blocked_end = end;
            }
        }
        if (blocked_end == 0u)
        {
            *out_offset = start;
            return TRUE;
        }
        start = blocked_end;
    }
    return FALSE;
}

/* Take an entry for a new cue at [offset, offset + bytes): forget every
 * unpinned cue the span overwrites, then use a free entry or the least
 * recently used unpinned one. -> the entry index, or -1. */
static s32 ndsAudioFgmArenaClaim(u32 offset, u32 bytes)
{
    s32 best = -1;
    u32 i;

    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];
        u32 begin;

        if ((slot->data == NULL) || (ndsAudioFgmSlotPinned(slot) != FALSE))
        {
            continue;
        }
        begin = (u32)(slot->data - sNdsAudioFgmCache);
        if ((begin < offset + bytes) && (offset < begin + slot->capacity))
        {
            memset(slot, 0, sizeof(*slot));
        }
    }
    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];

        if (slot->data == NULL)
        {
            best = (s32)i;
            break;
        }
        if ((ndsAudioFgmSlotPinned(slot) == FALSE) &&
            ((best < 0) ||
             (slot->last_use < sNdsAudioFgmCacheSlots[best].last_use)))
        {
            best = (s32)i;
        }
    }
    if (best < 0)
    {
        return -1;
    }
    memset(&sNdsAudioFgmCacheSlots[best], 0, sizeof(sNdsAudioFgmCacheSlots[0]));
    sNdsAudioFgmCacheSlots[best].data = &sNdsAudioFgmCache[offset];
    sNdsAudioFgmCacheSlots[best].capacity = bytes;
    sNdsAudioFgmArenaHead = offset + bytes;
    return best;
}

/* S15: the VS select plays a handful of cues against the match's 133 KB
 * pinned peak, and its previews need RAM, so it borrows the arena's tail:
 * the arena keeps `keep` bytes, every unpinned cue past them is forgotten,
 * and [keep, end) is the caller's until ndsAudioFgmReclaimTail. NULL (nothing
 * lent) when a playing or filling cue sits in the tail, or it is lent out. */
static u32 sNdsAudioFgmTailLent;
volatile u32 gNdsAudioFgmTailLendCount;
volatile u32 gNdsAudioFgmTailLendRefusedCount;

void *ndsAudioFgmLendTail(u32 keep, u32 *out_bytes)
{
    u32 i;

    if (out_bytes != NULL)
    {
        *out_bytes = 0u;
    }
    keep = (keep + 31u) & ~31u;
    if ((sNdsAudioFgmTailLent != 0u) || (keep >= NDS_AUDIO_FGM_CACHE_BYTES))
    {
        return NULL;
    }
    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        const NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];

        if ((slot->data != NULL) && (ndsAudioFgmSlotPinned(slot) != FALSE) &&
            ((u32)(slot->data - sNdsAudioFgmCache) + slot->capacity > keep))
        {
            gNdsAudioFgmTailLendRefusedCount++;
            return NULL;
        }
    }
    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];

        if ((slot->data != NULL) &&
            ((u32)(slot->data - sNdsAudioFgmCache) + slot->capacity > keep))
        {
            memset(slot, 0, sizeof(*slot));
        }
    }
    gNdsAudioFgmArenaLimit = keep;
    if (sNdsAudioFgmArenaHead > keep)
    {
        sNdsAudioFgmArenaHead = 0u;
    }
    sNdsAudioFgmTailLent = 1u;
    gNdsAudioFgmTailLendCount++;
    if (out_bytes != NULL)
    {
        *out_bytes = NDS_AUDIO_FGM_CACHE_BYTES - keep;
    }
    return &sNdsAudioFgmCache[keep];
}

static void ndsAudioFgmRetryDeferred(void);

/* The tail is the arena's again; no cue was left pointing into it. A cue
 * waiting for room (ndsAudioFgmPlayWhenRoom: the select's START cheer) starts
 * its fill now, ahead of the next scene's loads. */
void ndsAudioFgmReclaimTail(void)
{
    if (sNdsAudioFgmTailLent == 0u)
    {
        return;
    }
    gNdsAudioFgmArenaLimit = NDS_AUDIO_FGM_CACHE_BYTES;
    sNdsAudioFgmTailLent = 0u;
    ndsAudioFgmRetryDeferred();
}

/* -> the slot holding or filling this cue, or -1. */
static s32 ndsAudioFgmCacheAcquire(const NDSAudioFgmEntry *entry)
{
    static u32 serial;
    s32 best = -1;
    u32 pinned = 0u;
    u32 offset;
    u32 i;

    serial++;
    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        if (sNdsAudioFgmCacheSlots[i].references != 0u)
        {
            pinned += sNdsAudioFgmCacheSlots[i].data_bytes;
        }
    }
    pinned += entry->data_bytes;
    if (pinned > gNdsAudioFgmPinnedBytesMax)
    {
        gNdsAudioFgmPinnedBytesMax = pinned;
    }
    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];
        if ((slot->data != NULL) && (slot->fgm_id == entry->id) &&
            (slot->data_bytes == entry->data_bytes) &&
            (slot->fill_state != NDS_AUDIO_FGM_FILL_FAILED))
        {
            slot->last_use = serial;
            return (s32)i;
        }
    }
    if (ndsAudioFgmArenaPlace((entry->data_bytes + 31u) & ~31u, &offset) !=
        FALSE)
    {
        best = ndsAudioFgmArenaClaim(offset, (entry->data_bytes + 31u) & ~31u);
    }
    if (best < 0)
    {
        gNdsAudioFgmNoFitCount++;
    }
    if (best >= 0)
    {
        if (ndsAudioFgmFillAsync((u32)best, entry) != FALSE)
        {
            sNdsAudioFgmCacheSlots[best].fgm_id = entry->id;
            sNdsAudioFgmCacheSlots[best].data_bytes = entry->data_bytes;
            sNdsAudioFgmCacheSlots[best].last_use = serial;
            return best;
        }
    }
    if ((best < 0) ||
        (ndsAudioFgmReadEntryBody(entry, sNdsAudioFgmCacheSlots[best].data) ==
         FALSE))
    {
        gNdsAudioFgmReadFailCount++;
        return -1;
    }
    sNdsAudioFgmCacheSlots[best].fgm_id = entry->id;
    sNdsAudioFgmCacheSlots[best].data_bytes = entry->data_bytes;
    sNdsAudioFgmCacheSlots[best].last_use = serial;
    sNdsAudioFgmCacheSlots[best].fill_state = NDS_AUDIO_FGM_FILL_READY;
    DC_FlushRange(sNdsAudioFgmCacheSlots[best].data, entry->data_bytes);
    return best;
}

/* Owner BUGS.md CSS row (2026-10-19): "pressing start to enter SSS doesn't
 * play the crowd SFX cue". The select lends the arena's tail to its previews
 * (ndsAudioFgmLendTail keeps 72 KiB), and the cheer's 36,804-byte body found
 * no room there while the fighter name the pick had just called still
 * played: a pinned name placed after FREE FOR ALL leaves under 36 KiB on
 * either side of it, so the request failed (gNdsAudioFgmNoFitCount) and
 * nothing sounded. A walk that waited before START always had room, which is
 * why no capture heard the miss. A cue asked for through
 * ndsAudioFgmPlayWhenRoom waits instead: each update asks again once the
 * arena could place it (the name ended, or the select gave the tail back at
 * its exit), until it starts, NDS_AUDIO_FGM_DEFER_MAX_MS passes or StopAll
 * drops it. One request at a time; a later one replaces it. */
#define NDS_AUDIO_FGM_DEFER_MAX_MS 2000u
static u16 sNdsAudioFgmDeferredId;
static u8 sNdsAudioFgmDeferredPan;
static u32 sNdsAudioFgmDeferredDeadline;
volatile u32 gNdsAudioFgmDeferredWaitCount;
volatile u32 gNdsAudioFgmDeferredStartCount;
volatile u32 gNdsAudioFgmDeferredExpireCount;

/* -> TRUE when the cache holds `entry` or the arena could place it now. */
static s32 ndsAudioFgmCueHasRoom(const NDSAudioFgmEntry *entry)
{
    u32 offset;
    u32 i;

    for (i = 0u; i < NDS_AUDIO_FGM_CACHE_SLOT_COUNT; i++)
    {
        const NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[i];

        if ((slot->data != NULL) && (slot->fgm_id == entry->id) &&
            (slot->data_bytes == entry->data_bytes) &&
            (slot->fill_state != NDS_AUDIO_FGM_FILL_FAILED))
        {
            return TRUE;
        }
    }
    return ndsAudioFgmArenaPlace((entry->data_bytes + 31u) & ~31u, &offset);
}

static void ndsAudioFgmRetryDeferred(void)
{
    const NDSAudioFgmEntry *entry;
    u16 id = sNdsAudioFgmDeferredId;

    if (id == 0u)
    {
        return;
    }
    entry = ndsAudioFgmFindEntry(id);
    if ((entry == NULL) ||
        ((s32)(cpuGetTiming() - sNdsAudioFgmDeferredDeadline) >= 0))
    {
        sNdsAudioFgmDeferredId = 0u;
        gNdsAudioFgmDeferredExpireCount++;
        return;
    }
    if (ndsAudioFgmCueHasRoom(entry) == FALSE)
    {
        return;
    }
    /* Cleared first: ndsAudioFgmPlayAtPan runs ndsAudioFgmUpdate, which comes
     * back here. */
    sNdsAudioFgmDeferredId = 0u;
    if (ndsAudioFgmPlayAtPan(id, sNdsAudioFgmDeferredPan) != NULL)
    {
        gNdsAudioFgmDeferredStartCount++;
    }
}

alSoundEffect *ndsAudioFgmPlayWhenRoom(u16 fgm_id, u8 pan)
{
    const NDSAudioFgmEntry *entry;

    /* Releases the cues that have ended before the room is judged. */
    ndsAudioFgmUpdate();
    entry = ndsAudioFgmFindEntry(fgm_id);
    if ((entry != NULL) && (gNdsAudioFgmLoaded != 0u) &&
        (fgm_id < sNdsAudioFgmNewStartLimit) &&
        (ndsAudioFgmCueHasRoom(entry) == FALSE))
    {
        sNdsAudioFgmDeferredId = fgm_id;
        sNdsAudioFgmDeferredPan = pan;
        sNdsAudioFgmDeferredDeadline =
            cpuGetTiming() +
            (u32)(((u64)BUS_CLOCK * NDS_AUDIO_FGM_DEFER_MAX_MS) / 1000u);
        gNdsAudioFgmDeferredWaitCount++;
        return NULL;
    }
    return ndsAudioFgmPlayAtPan(fgm_id, pan);
}

static u16 ndsAudioFgmNextInstanceToken(void)
{
    sNdsAudioFgmInstanceToken++;
    if (sNdsAudioFgmInstanceToken == 0u)
    {
        sNdsAudioFgmInstanceToken++;
        gNdsAudioFgmInstanceTokenWrapCount++;
    }
    return sNdsAudioFgmInstanceToken;
}


/* A CUE IS ASKED FOR IN A BATTLE'S TICK AND STARTS IN THE FRAME'S IDLE TIME
 * (2026-12-22). Finding a cue's sample, sending for it and starting its voice
 * cost ~8.7K ticks, twice and more in a tick with a hit, in the very frames that
 * have no time left. The game needs its handle at once and nothing else: the
 * rest waits for the wait at the frame's end (ndsAnimPrefetchIdle), a few
 * milliseconds later, and where a frame has none, for the update a VBlank from
 * here. Cues start in the order they were asked for. */
#define NDS_AUDIO_FGM_ANSWER_LATEST 560190u
static s32 sNdsAudioFgmInTick;
static u32 sNdsAudioFgmAsked;
static u32 sNdsAudioFgmAskedAt;         /* the first of them */

static void ndsAudioFgmReleaseHandle(
    NDSAudioFgmHandle *handle, s32 kill_channel
    NDS_AUDIO_FGM_ACK_RELEASE_PARAMS)
{
    NDSAudioFgmHandle *child;
    NDSAudioFgmHandle *parent;
    s32 channel = handle->channel;

    if (handle->allocated == FALSE)
    {
        return;
    }

    /* BattleShip's fork_voice child is owned by the root sound object. Stop it
     * with the root, but only when both generation links still agree; otherwise
     * the pool slot has already completed/recycled and must not be touched. */
    child = handle->child_handle;
    if ((child != NULL) && (child->allocated != FALSE) &&
        (child->live != FALSE) &&
        (child->generation == handle->child_generation) &&
        (child->parent_handle == handle) &&
        (child->parent_generation == handle->generation))
    {
        ndsAudioFgmReleaseHandle(
            child, TRUE
            NDS_AUDIO_FGM_ACK_RELEASE_ARGS(release_reason, service_tick));
    }
    handle->child_handle = NULL;
    handle->child_generation = 0u;

    /* A child that ends naturally detaches itself from its parent immediately,
     * so a later parent stop cannot alias this pool slot after reuse. */
    parent = handle->parent_handle;
    if ((parent != NULL) && (parent->allocated != FALSE) &&
        (parent->generation == handle->parent_generation) &&
        (parent->child_handle == handle) &&
        (parent->child_generation == handle->generation))
    {
        parent->child_handle = NULL;
        parent->child_generation = 0u;
    }
    handle->parent_handle = NULL;
    handle->parent_generation = 0u;

    if ((channel >= 0) && (channel < (s32)NDS_AUDIO_FGM_CHANNEL_COUNT) &&
        (sNdsAudioFgmChannelOwners[channel] == handle) &&
        (sNdsAudioFgmChannelGenerations[channel] == handle->generation))
    {
        if (kill_channel != FALSE)
        {
                soundKill(channel);
        }
        sNdsAudioFgmChannelOwners[channel] = NULL;
        sNdsAudioFgmChannelGenerations[channel] = 0u;
    }
    else if ((handle->live != FALSE) && (handle->pending == FALSE))
    {
        gNdsAudioFgmGenerationMismatchCount++;
    }
    handle->pending = FALSE;
    if (handle->asked != FALSE)
    {
        handle->asked = FALSE;
        sNdsAudioFgmAsked--;
    }
    if (handle->live != FALSE)
    {
        handle->live = FALSE;
        handle->channel = -1;
        if (gNdsAudioFgmActiveHandles != 0u)
        {
            gNdsAudioFgmActiveHandles--;
        }
    }
    if ((handle->cache_slot >= 0) &&
        (handle->cache_slot < (s8)NDS_AUDIO_FGM_CACHE_SLOT_COUNT) &&
        (sNdsAudioFgmCacheSlots[(u32)handle->cache_slot].references != 0u))
    {
        sNdsAudioFgmCacheSlots[(u32)handle->cache_slot].references--;
    }
    handle->cache_slot = -1;
    handle->effect.sfx_id = 0u;
    handle->fgm_id = 0u;
    handle->pause_tick = 0u;
    handle->pause_with_game = FALSE;
    handle->paused = FALSE;
    handle->pause_hardware = FALSE;
    handle->allocated = FALSE;
    gNdsAudioFgmHandleReleaseCount++;
}

static NDSAudioFgmHandle *ndsAudioFgmHandleFromEffect(alSoundEffect *effect)
{
    uintptr_t start = (uintptr_t)&sNdsAudioFgmHandles[0];
    uintptr_t end = (uintptr_t)&sNdsAudioFgmHandles[NDS_AUDIO_FGM_HANDLE_COUNT];
    uintptr_t address = (uintptr_t)effect;

    if ((address < start) || (address >= end) ||
        (((address - start) % sizeof(NDSAudioFgmHandle)) != 0u))
    {
        return NULL;
    }
    return (NDSAudioFgmHandle *)effect;
}

/* CHANNEL QUERIES READ SHARED STATE (2026-10-02). With Calico's auto-update
 * off (its default), soundGetActiveChannels is soundSynchronize: the game
 * thread sends a sync command and waits until the ARM7's sound server (thread
 * priority 12, below the BGM refill at 10) has drained everything queued
 * before it. Every SFX start paid that round trip, and a start during a
 * refill's storage read waited for the read. Auto-update
 * (ndsAudioFgmSoundEnable) has the ARM7 publish the mask at SOUND_UPDATE_HZ,
 * so a query reads memory and sends nothing. The mask lags a start by up to
 * a few updates, so a channel this side started within the grace still reads
 * as sounding. */
#define NDS_AUDIO_FGM_START_GRACE_TICKS (BUS_CLOCK / 64u)

/* CALICO'S SOUND DRIVER IS STARTED HERE, NOT BY LIBNDS (2026-10-02).
 *
 * Calico's soundInit registers the sound PXI handler and grants the ARM9 its
 * 32 command credits; every later sound call waits for a credit. Nothing in
 * the port called it: libnds' sound object (soundPlaySample) carried a
 * constructor, _soundEnsureInit, that ran soundInit and micInit before main,
 * and it was linked only because this file called soundPlaySample. With the
 * channel picker below replacing those calls the linker dropped the object,
 * the credits stayed 0, and the title's first sound command (the walk's
 * Start SFX, tick 159) blocked the game thread for good. The same two calls,
 * at the same point in startup. */
static void __attribute__((constructor)) ndsAudioFgmStartCalicoSound(void)
{
    soundInit();
    micInit();
}

/* soundEnable, then auto-update on. Repeats are free (Calico returns when the
 * mode is already set). */
void ndsAudioFgmSoundEnable(void)
{
    soundEnable();
    soundSetAutoUpdate(true);
}

static u32 ndsAudioFgmActiveChannels(void)
{
    u32 active = (u32)soundGetActiveChannels();
    u32 recent = sNdsAudioFgmRecentStartMask;

    if (recent != 0u)
    {
        u32 now = cpuGetTiming();
        u32 channel;

        for (channel = 0u; channel < NDS_AUDIO_FGM_CHANNEL_COUNT; channel++)
        {
            if ((recent & (1u << channel)) == 0u)
            {
                continue;
            }
            if ((now - sNdsAudioFgmChannelStartTicks[channel]) <
                NDS_AUDIO_FGM_START_GRACE_TICKS)
            {
                active |= 1u << channel;
            }
            else
            {
                recent &= ~(1u << channel);
            }
        }
        sNdsAudioFgmRecentStartMask = recent;
    }
    return active;
}

/* THE MIXER'S ROOM (2026-12-25; the owner: hit sounds crackle in a busy match).
 * The DS adds up its channels and cuts what is more than 16 bits. A sound at full
 * volume in the middle takes half of that on each side, and with four fighters and
 * items five to eight of them sound at once: the sum was cut 7 to 16 times a minute,
 * for up to 7 ms and by up to 4 dB. A hit is loud at its beginning: two at full
 * volume in one instant are enough, and eight that fade away are not. So a new sound
 * starts lower by how loud and how young the others are (each counts twice in its
 * first 50 ms, once up to 150, not after that), and a fade keeps the factor. One
 * other leaves it alone; the music, far below them, does not count.
 * Worked out on four logged matches, every channel by itself: 861 samples cut in 34
 * places, 144 with this, the loud tenth 1.1 dB lower. In 128ths, by the others. */
static const u8 kNdsAudioFgmCrowdGain[] = {
    128u, 128u, 104u, 90u, 79u, 70u, 64u, 59u, 55u, 51u
};
#define NDS_AUDIO_FGM_CROWD_NEW (BUS_CLOCK / 20u)
#define NDS_AUDIO_FGM_CROWD_YOUNG ((BUS_CLOCK / 20u) * 3u)
static u8 sNdsAudioFgmChannelGain[NDS_AUDIO_FGM_CHANNEL_COUNT];
static u8 sNdsAudioFgmChannelLevel[NDS_AUDIO_FGM_CHANNEL_COUNT];
/* Lab: 1 plays every sound at its own volume. */
volatile u32 gNdsAudioFgmCrowdOff __attribute__((used));

/* The factor of a sound that starts now, while these channels sound. */
static u32 ndsAudioFgmCrowdGain(u32 busy, u32 now)
{
    u32 crowd = 63u;
    u32 i;

    for (i = 0u; i < NDS_AUDIO_FGM_CHANNEL_COUNT; i++)
    {
        const u32 age = now - sNdsAudioFgmChannelStartTicks[i];

        if (((busy & ~NDS_BGM_HW_CHANNEL_MASK & (1u << i)) != 0u) &&
            (age < NDS_AUDIO_FGM_CROWD_YOUNG))
        {
            crowd += (u32)sNdsAudioFgmChannelLevel[i] <<
                ((age < NDS_AUDIO_FGM_CROWD_NEW) ? 1u : 0u);
        }
    }
    crowd /= 127u;
    return kNdsAudioFgmCrowdGain[(crowd < sizeof(kNdsAudioFgmCrowdGain)) ?
        crowd : (sizeof(kNdsAudioFgmCrowdGain) - 1u)];
}

static void ndsAudioFgmSetChannelVolume(s32 channel, u32 volume)
{
    soundSetVolume((u32)channel,
                   (u8)((volume * sNdsAudioFgmChannelGain[channel]) >> 7));
}

/* Owner BUGS.md: "In match: some stuttering during heavy fighting".
 * libnds' soundPlaySample takes the lowest channel absent from
 * soundGetActiveChannels(), 0..15. The BGM stream owns 14 and 15 and starts
 * each buffer's channel only at its seam, so the waiting buffer's channel
 * reads as free: once fourteen channels sound (twelve live handles plus
 * one-shots still playing after their handles retired), an SFX took it, and
 * at the next seam the stream started the SFX's registers -- or waited in its
 * refill for the SFX to end. The same call as soundPlaySample (its timer,
 * volume, mode and length arithmetic), with the BGM pair excluded; -1 when
 * channels 0..13 are all sounding, which the callers already handle. */
static s32 ndsAudioFgmPlaySample(const void *data, u32 data_bytes, u16 freq,
                                 u8 volume, u8 pan, sb32 loop,
                                 u16 loop_point_words)
{
    u32 busy = ndsAudioFgmActiveChannels() | NDS_BGM_HW_CHANNEL_MASK;
    u32 channel;
    u32 gain;

    for (channel = 0u; channel < NDS_AUDIO_FGM_CHANNEL_COUNT; channel++)
    {
        if ((busy & (1u << channel)) == 0u)
        {
            break;
        }
    }
    if (channel >= NDS_AUDIO_FGM_CHANNEL_COUNT)
    {
        return -1;
    }
    gain = (gNdsAudioFgmCrowdOff == 0u) ?
        ndsAudioFgmCrowdGain(busy, cpuGetTiming()) : 128u;
    sNdsAudioFgmChannelGain[channel] = (u8)gain;
    sNdsAudioFgmChannelLevel[channel] = (u8)((volume * gain) >> 7);
    /* (11 bits, what 128 of 128 and volume << 4 are) */
    soundPreparePcm(channel | SOUND_START, (volume * gain) >> 3, pan,
                    soundTimerFromHz(freq),
                    (loop != FALSE) ? SoundMode_Repeat : SoundMode_OneShot,
                    SoundFmt_ImaAdpcm, data, loop_point_words,
                    data_bytes >> 2);
    sNdsAudioFgmChannelStartTicks[channel] = cpuGetTiming();
    sNdsAudioFgmRecentStartMask |= 1u << channel;
    return (s32)channel;
}

/* P2-3 DK 324 (FuraSleep) is a source sequencer cue: three long notes restart
 * the SAME wave at ticks 0/400/810. Baking seven seconds of timeline into one
 * sample exceeds the real 52 KiB cache slot, while retaining the source wave
 * once is only ~19 KiB. Replay the N64 note boundary on DS hardware instead.
 *
 * This is deliberately a rare event path (two calls over a seven-second cue),
 * not per-frame synthesis. It keeps the compressed source wave resident and
 * spends one ARM7 play command at each source retrigger. */
static s32 __attribute__((noinline, cold)) ndsAudioFgmRestartHandleSample(
    NDSAudioFgmHandle *handle, u8 volume, u32 now)
{
    NDSAudioFgmEntry *entry;
    NDSAudioFgmHandle *completed_handle;
    s32 old_channel;
    s32 channel;
    u8 restart_pan;

    if ((handle == NULL) || (handle->live == FALSE) ||
        (handle->cache_slot < 0) ||
        (handle->cache_slot >= (s8)NDS_AUDIO_FGM_CACHE_SLOT_COUNT))
    {
        return FALSE;
    }
    entry = ndsAudioFgmFindEntry(handle->fgm_id);
    if (entry == NULL)
    {
        return FALSE;
    }
    old_channel = handle->channel;
    if ((old_channel < 0) ||
        (old_channel >= (s32)NDS_AUDIO_FGM_CHANNEL_COUNT) ||
        (sNdsAudioFgmChannelOwners[old_channel] != handle) ||
        (sNdsAudioFgmChannelGenerations[old_channel] != handle->generation))
    {
        return FALSE;
    }

    soundKill(old_channel);
    sNdsAudioFgmChannelOwners[old_channel] = NULL;
    sNdsAudioFgmChannelGenerations[old_channel] = 0u;
    handle->channel = -1;

    /* Mono fold-down (dSYAudioSoundQuality == 0, see syAudioSetQuality): both
     * channels carry the centred mix. Stereo honours the voice's own pan. */
    restart_pan = handle->effect.balance;
    if (dSYAudioSoundQuality == 0)
    {
        restart_pan = 64u;
    }

    channel = ndsAudioFgmPlaySample(
        sNdsAudioFgmCacheSlots[(u32)handle->cache_slot].data,
        entry->data_bytes - ((u32)entry->loop_point_words * 4u),
        entry->frequency, volume, restart_pan,
        ((entry->flags & 1u) != 0u), entry->loop_point_words);
    if ((channel < 0) || (channel >= (s32)NDS_AUDIO_FGM_CHANNEL_COUNT))
    {
        return FALSE;
    }

    /* ndsAudioFgmPlaySample chooses an inactive hardware channel. Its software owner
     * may still be alive because the DS one-shot ended before the source note
     * duration; retire that stale owner without killing the sample just started. */
    completed_handle = sNdsAudioFgmChannelOwners[channel];
    if ((completed_handle != NULL) && (completed_handle != handle))
    {
        if ((completed_handle->allocated == FALSE) ||
            (completed_handle->live == FALSE) ||
            (completed_handle->channel != channel) ||
            (sNdsAudioFgmChannelGenerations[channel] !=
             completed_handle->generation))
        {
            soundKill(channel);
            return FALSE;
        }
        ndsAudioFgmReleaseHandle(
            completed_handle, FALSE
            NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                NDS_AUDIO_FGM_RELEASE_REASON_DURATION, now));
        gNdsAudioFgmDurationStopCount++;
    }

    handle->channel = (s8)channel;
    handle->volume = volume;
    handle->audible_end_tick =
        now + (u32)(((u64)BUS_CLOCK * entry->sample_count) / entry->frequency);
    sNdsAudioFgmChannelOwners[channel] = handle;
    sNdsAudioFgmChannelGenerations[channel] = handle->generation;
    gNdsAudioFgmChannelMask |= 1u << channel;
    gNdsAudioFgmLastChannel = (u32)channel;
    return TRUE;
}

/* The hardware half of a play: start a live handle's voice from its filled
 * cache slot and take the channel. A hit runs it inside ndsAudioFgmPlayAtPan
 * exactly as before (now == 0: clock read after the play command); a miss
 * runs it from ndsAudioFgmUpdate once the fill lands, at that update's `now`.
 * FALSE leaves the handle for the caller to release. */
static s32 ndsAudioFgmStartHandle(NDSAudioFgmHandle *handle,
                                  const NDSAudioFgmEntry *entry, u32 now)
{
    s32 channel;
    u32 start;
    u32 duration_cpu_ticks;

    NDS_FREEZE_DIAGNOSTICS_FGM_ENTER(handle->fgm_id);
    ndsAudioFgmSoundEnable();
    channel = ndsAudioFgmPlaySample(
        sNdsAudioFgmCacheSlots[(u32)handle->cache_slot].data,
        entry->data_bytes - ((u32)entry->loop_point_words * 4u),
        entry->frequency, entry->volume, handle->effect.balance,
        ((entry->flags & 1u) != 0u), entry->loop_point_words);
    NDS_FREEZE_DIAGNOSTICS_FGM_RETURN(channel);
    if ((channel < 0) || (channel >= (s32)NDS_AUDIO_FGM_CHANNEL_COUNT))
    {
        return FALSE;
    }
    if (sNdsAudioFgmChannelOwners[channel] != NULL)
    {
        NDSAudioFgmHandle *completed_handle =
            sNdsAudioFgmChannelOwners[channel];

        /* ndsAudioFgmPlaySample only selects an inactive
         * hardware channel. Retire its completed software owner instead of
         * killing the newly started sample when the source-duration clock
         * trails the hardware one-shot completion. */
        if ((completed_handle->allocated != FALSE) &&
            (completed_handle->live != FALSE) &&
            (completed_handle->channel == channel) &&
            (sNdsAudioFgmChannelGenerations[channel] ==
             completed_handle->generation))
        {
            /* BUGS.md "Some Crowd noise audio cues get cut off (the for big
             * hits)". The retire above is justified by ndsAudioFgmPlaySample only
             * choosing an INACTIVE hardware channel -- so the owner must be
             * finished. Measure that rather than trust it.
             *
             * Measure it against audible_end_tick, NOT end_tick. This test was
             * written against end_tick first and reported 3 hits over a 5-minute
             * both-CPU soak, which read as confirmed channel contention and was
             * wrong: end_tick is the source note length and every one of the 88
             * cues outlives its own DS sample, so that form fires on ordinary
             * completion and can only ever over-report. Against the audible end
             * a hit means the hardware channel was reused while this cue was
             * genuinely still sounding, which is the row's mechanism; zero
             * clears contention and moves the search to the release ramp. */
            u32 retire_now = cpuGetTiming();

            if ((completed_handle->audible_end_tick != 0u) &&
                ((s32)(completed_handle->audible_end_tick - retire_now) > 0))
            {
                gNdsAudioFgmPrematureRetireCount++;
                gNdsAudioFgmPrematureRetireLastID = completed_handle->fgm_id;
            }
            ndsAudioFgmReleaseHandle(
                completed_handle, FALSE
                NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                    NDS_AUDIO_FGM_RELEASE_REASON_DURATION,
                    retire_now));
            gNdsAudioFgmDurationStopCount++;
        }
        else
        {
            soundKill(channel);
            gNdsAudioFgmGenerationMismatchCount++;
            return FALSE;
        }
    }

    start = ((now != 0u) ? now : cpuGetTiming()) - handle->lag;
    duration_cpu_ticks = (u32)(((u64)BUS_CLOCK * entry->duration_ticks *
                                NDS_AUDIO_FGM_TIMER_MICROSECONDS) /
                               1000000u);
    handle->start_tick = start;
    handle->end_tick = start + duration_cpu_ticks;
    handle->audible_end_tick =
        start + (u32)(((u64)BUS_CLOCK * entry->sample_count) /
                      entry->frequency);
    handle->channel = (s8)channel;
    handle->pending = FALSE;
    sNdsAudioFgmChannelOwners[channel] = handle;
    sNdsAudioFgmChannelGenerations[channel] = handle->generation;
    gNdsAudioFgmChannelMask |= 1u << channel;
    gNdsAudioFgmLastChannel = (u32)channel;
    return TRUE;
}

/* A row of a pack that has passed its checks, kept. FALSE: it has a number the
 * resident row has no room for. */
static s32 ndsAudioFgmKeepEntry(NDSAudioFgmEntry *to,
                                const NDSAudioFgmPackEntry *from,
                                u32 envelope_offset, u32 flags)
{
    memset(to, 0, sizeof(*to));
    to->data_offset = from->data_offset;
    to->volume = from->volume;
    to->sample_count = from->sample_count;
    to->duration_ticks = from->duration_ticks;
    to->loop_point_words = from->loop_point_words;
    to->data_bytes = from->data_bytes;
    to->id = from->id;
    to->flags = from->flags | flags;
    to->frequency = from->frequency;
    to->envelope_offset = envelope_offset;
    to->envelope_count = from->envelope_count;
    return ((to->data_offset == from->data_offset) &&
            (to->volume == from->volume) &&
            (to->sample_count == from->sample_count) &&
            (to->duration_ticks == from->duration_ticks) &&
            (to->loop_point_words == from->loop_point_words) &&
            (to->data_bytes == from->data_bytes) && (to->id == from->id) &&
            (to->flags == (from->flags | flags)) &&
            (to->envelope_offset == envelope_offset) &&
            (to->envelope_count == from->envelope_count)) ? TRUE : FALSE;
}

static s32 ndsAudioFgmValidatePackEntry(const NDSAudioFgmPackEntry *rows,
                                        u32 index)
{
    const NDSAudioFgmPackEntry *const entry = &rows[index];
    u32 prior;

    if ((entry->flags & ~(NDS_AUDIO_FGM_FLAG_LOOP |
                          NDS_AUDIO_FGM_FLAG_PAUSE_WITH_GAME)) ||
        (entry->data_bytes < 4u) ||
        ((entry->data_bytes & 3u) != 0u) ||
        (entry->data_offset < NDS_AUDIO_FGM_PACK_DATA_OFFSET) ||
        (entry->data_offset > NDS_AUDIO_FGM_PACK_BYTES) ||
        (entry->data_bytes > NDS_AUDIO_FGM_PACK_BYTES - entry->data_offset) ||
        (entry->sample_count == 0u) || (entry->frequency == 0u) ||
        (entry->duration_ticks == 0u) || (entry->volume > 127u) ||
        (entry->pan != 64u) ||
        (entry->envelope_count > NDS_AUDIO_FGM_CACHE_MAX_ENVELOPE_POINTS) ||
        /* The loop bit and PNT are one setting: ndsAudioFgmPlaySample derives LEN
         * from loop_point_words either way, and a set bit with PNT at the IMA
         * header repeats the state word as audio.  Reject the mismatched
         * halves rather than play one. */
        (((entry->flags & NDS_AUDIO_FGM_FLAG_LOOP) != 0u) !=
         (entry->loop_point_words != 0u)) ||
        ((u32)entry->loop_point_words * 4u >= entry->data_bytes))
    {
        return FALSE;
    }
    for (prior = 0u; prior < index; prior++)
    {
        if (rows[prior].id == entry->id)
        {
            return FALSE;
        }
    }
    return TRUE;
}

void ndsAudioFgmDiagnosticsReset(void)
{
    u32 i;

    sNdsAudioFgmNewStartLimit = 0xffffu;
    gNdsAudioFgmBlockNewStartCalls = 0u;
    gNdsAudioFgmBlockedPlayCount = 0u;

    /* BattleShip stores a nonzero instance token in sfx_id, snapshots that
     * token in source-side holders, and compares it before stopping a handle.
     * Keep that contract: completed handles clear the token and return to the
     * reusable backend pool. */
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        if (sNdsAudioFgmHandles[i].live != FALSE)
        {
            ndsAudioFgmReleaseHandle(
                &sNdsAudioFgmHandles[i], TRUE
                NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                    NDS_AUDIO_FGM_RELEASE_REASON_RESET, 0u));
        }
    }
    if (sNdsAudioFgmFile != NULL)
    {
        fclose(sNdsAudioFgmFile);
        sNdsAudioFgmFile = NULL;
    }
    ndsAudioFgmDirectRouteReset();
    memset(sNdsAudioFgmHandles, 0, sizeof(sNdsAudioFgmHandles));
    memset(sNdsAudioFgmChannelOwners, 0,
           sizeof(sNdsAudioFgmChannelOwners));
    memset(sNdsAudioFgmChannelGenerations, 0,
           sizeof(sNdsAudioFgmChannelGenerations));
    memset(sNdsAudioFgmEntries, 0, sizeof(sNdsAudioFgmEntries));
    sNdsAudioFgmIdMapReady = 0u;
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        sNdsAudioFgmHandles[i].channel = -1;
        sNdsAudioFgmHandles[i].cache_slot = -1;
    }
    ndsAudioFgmCacheReset();
    if (++sNdsAudioFgmNextGeneration == 0u)
    {
        sNdsAudioFgmNextGeneration = 1u;
    }

    gNdsAudioFgmResult = 0u;
    gNdsAudioFgmMask = 0u;
    gNdsAudioFgmLoaded = 0u;
    gNdsAudioFgmResidentBytes = 0u;
    gNdsAudioFgmSupportedCount = 0u;
    gNdsAudioFgmOpenFailCount = 0u;
    gNdsAudioFgmReadFailCount = 0u;
    gNdsAudioFgmFormatFailCount = 0u;
    gNdsAudioFgmPlayCalls = 0u;
    gNdsAudioFgmSupportedPlayCount = 0u;
    gNdsAudioFgmUnsupportedCallCount = 0u;
    gNdsAudioFgmMissRingCount = 0u;
    gNdsAudioFgmMissRingNext = 0u;
    memset((void *)gNdsAudioFgmMissRingIDs, 0,
           sizeof(gNdsAudioFgmMissRingIDs));
    memset((void *)gNdsAudioFgmMissRingCounts, 0,
           sizeof(gNdsAudioFgmMissRingCounts));
    gNdsAudioFgmIncludedLookupFailCount = 0u;
    gNdsAudioFgmPlayFailCount = 0u;
    gNdsAudioFgmPhasePlayMask = 0u;
    memset((void *)gNdsAudioFgmPhasePlayCounts, 0,
           sizeof(gNdsAudioFgmPhasePlayCounts));
    gNdsAudioFgmKoPlayMask = 0u;
    memset((void *)gNdsAudioFgmKoPlayCounts, 0,
           sizeof(gNdsAudioFgmKoPlayCounts));
    gNdsAudioFgmKoTraceCount = 0u;
    memset((void *)gNdsAudioFgmKoTrace, 0,
           sizeof(gNdsAudioFgmKoTrace));
    gNdsAudioFgmLoopPlayCount = 0u;
    gNdsAudioFgmStopCalls = 0u;
    gNdsAudioFgmStopAllCalls = 0u;
    gNdsAudioFgmDurationStopCount = 0u;
    gNdsAudioFgmStaleStopCount = 0u;
    gNdsAudioFgmGenerationMismatchCount = 0u;
    gNdsAudioFgmActiveHandles = 0u;
    gNdsAudioFgmMaxActiveHandles = 0u;
    gNdsAudioFgmChannelMask = 0u;
    gNdsAudioFgmLastChannel = 0xffffffffu;
    gNdsAudioFgmLastID = 0u;
    gNdsAudioFgmLastGeneration = 0u;
    gNdsAudioFgmLastInstanceToken = 0u;
    gNdsAudioFgmInstanceTokenWrapCount = 0u;
    gNdsAudioFgmPoolExhaustCount = 0u;
    gNdsAudioFgmHandleAcquireCount = 0u;
    gNdsAudioFgmHandleReleaseCount = 0u;
    gNdsAudioFgmHandleRecycleCount = 0u;
    gNdsAudioFgmHandleCapacity = NDS_AUDIO_FGM_HANDLE_COUNT;
    gNdsAudioFgmEnvelopeStepCount = 0u;
    gNdsAudioFgmFidelityDebtMask = 0u;
    gNdsAudioFgmPauseCalls = 0u;
    gNdsAudioFgmResumeCalls = 0u;
    gNdsAudioFgmPauseHandleCount = 0u;
    gNdsAudioFgmResumeHandleCount = 0u;
    gNdsAudioFgmChildStartCount = 0u;
    gNdsAudioFgmChildStartFailCount = 0u;
    gNdsAudioFgmDirectReadCount = 0u;
    gNdsAudioFgmDirectFallbackCount = 0u;
    gNdsAudioFgmStdioRangeReadCount = 0u;
}

/* The P4 pack's header and entries (its bodies stay in NitroFS like the
 * vanilla pack's). No P4 file, or a bad one, leaves the donor cues
 * missing (counted as unsupported) and the vanilla cues untouched. */
static void ndsAudioFgmLoadP4Pack(void)
{
    u8 header[NDS_AUDIO_FGM_PACK_HEADER_BYTES];
    const NDSAudioFgmPackEntry *const rows =
        (const NDSAudioFgmPackEntry *)(const void *)sNdsAudioFgmCache;
    int file_id;
    u32 bytes;
    u32 count;
    u32 i;

    sNdsAudioFgmP4Count = 0u;
    gNdsAudioFgmP4Count = 0u;
    if (sNdsAudioFgmRomReady == FALSE)
    {
        gNdsAudioFgmP4Result = 2u;
        return;
    }
    file_id = nitroromResolvePath(sNdsAudioFgmRom, NITROROM_ROOT_DIR,
                                  NDS_AUDIO_FGM_P4_ROM_PATH);
    if ((file_id < 0) || (file_id >= (s32)NITROROM_ROOT_DIR))
    {
        gNdsAudioFgmP4Result = 3u;
        return;
    }
    bytes = nitroromGetFileSize(sNdsAudioFgmRom, (u16)file_id);
    if ((bytes < sizeof(header)) ||
        (nitroromReadFile(sNdsAudioFgmRom, (u16)file_id, 0u, header,
                          sizeof(header)) == false))
    {
        gNdsAudioFgmP4Result = 4u;
        return;
    }
    count = ndsAudioFgmReadLe16(&header[6]);
    if ((memcmp(header, "FGP4", 4) != 0) ||
        (ndsAudioFgmReadLe16(&header[4]) != 1u) ||
        (count > NDS_AUDIO_FGM_P4_ENTRY_MAX) ||
        (ndsAudioFgmReadLe32(&header[8]) != bytes) ||
        (nitroromReadFile(sNdsAudioFgmRom, (u16)file_id, sizeof(header),
                          sNdsAudioFgmCache,
                          count * NDS_AUDIO_FGM_PACK_ENTRY_BYTES) == false))
    {
        gNdsAudioFgmP4Result = 5u;
        return;
    }
    for (i = 0u; i < count; i++)
    {
        const NDSAudioFgmPackEntry *const entry = &rows[i];

        if ((entry->data_bytes == 0u) || (entry->frequency == 0u) ||
            ((entry->data_offset & 31u) != 0u) ||
            (entry->data_offset > bytes) ||
            (entry->data_bytes > bytes - entry->data_offset) ||
            (entry->envelope_count != 0u) ||
            ((entry->flags & ~NDS_AUDIO_FGM_FLAG_PAUSE_WITH_GAME) != 0u) ||
            (ndsAudioFgmFindEntry(entry->id) != NULL) ||
            ((i != 0u) && (entry->id <= rows[i - 1u].id)) ||
            (ndsAudioFgmKeepEntry(&sNdsAudioFgmP4Entries[i], entry, 0u,
                                  NDS_AUDIO_FGM_FLAG_P4) == FALSE))
        {
            gNdsAudioFgmP4Result = 6u;
            return;
        }
    }
    sNdsAudioFgmP4FileId = (u16)file_id;
    sNdsAudioFgmP4Count = count;
    gNdsAudioFgmP4Count = count;
    gNdsAudioFgmP4Result = 1u;
}

void ndsAudioFgmLoadFenced(void)
{
    FILE *file;
    u8 header[NDS_AUDIO_FGM_PACK_HEADER_BYTES];
    const NDSAudioFgmPackEntry *const rows =
        (const NDSAudioFgmPackEntry *)(const void *)sNdsAudioFgmCache;
    const u32 row_bytes =
        NDS_AUDIO_FGM_ENTRY_COUNT * NDS_AUDIO_FGM_PACK_ENTRY_BYTES;
    long file_size;
    u32 i;
    u32 sample_end = NDS_AUDIO_FGM_PACK_DATA_OFFSET;
    u32 envelope_cursor;

    if (gNdsAudioFgmLoaded != 0u)
    {
        return;
    }
    file = fopen(NDS_AUDIO_FGM_PATH, "rb");
    if (file == NULL)
    {
        gNdsAudioFgmOpenFailCount++;
        return;
    }
    if ((fseek(file, 0, SEEK_END) != 0) ||
        ((file_size = ftell(file)) != (long)NDS_AUDIO_FGM_PACK_BYTES) ||
        (fseek(file, 0, SEEK_SET) != 0))
    {
        fclose(file);
        gNdsAudioFgmFormatFailCount++;
        return;
    }
    if (fread(header, 1, sizeof(header), file) != sizeof(header))
    {
        fclose(file);
        gNdsAudioFgmReadFailCount++;
        return;
    }

    if ((memcmp(header, "FGM1", 4) != 0) ||
        (ndsAudioFgmReadLe16(&header[4]) != 4u) ||
        (ndsAudioFgmReadLe16(&header[6]) != NDS_AUDIO_FGM_ENTRY_COUNT) ||
        (ndsAudioFgmReadLe32(&header[8]) != NDS_AUDIO_FGM_PACK_BYTES) ||
        (ndsAudioFgmReadLe32(&header[12]) !=
         NDS_AUDIO_FGM_PACK_MAPPING_SHA256_LO))
    {
        fclose(file);
        gNdsAudioFgmFormatFailCount++;
        return;
    }
    if (fread(sNdsAudioFgmCache, 1, row_bytes, file) != row_bytes)
    {
        fclose(file);
        gNdsAudioFgmReadFailCount++;
        return;
    }
    for (i = 0u; i < NDS_AUDIO_FGM_ENTRY_COUNT; i++)
    {
        if (ndsAudioFgmValidatePackEntry(rows, i) == FALSE)
        {
            fclose(file);
            gNdsAudioFgmFormatFailCount++;
            return;
        }
    }
    for (i = 0u; i < NDS_AUDIO_FGM_ENTRY_COUNT; i++)
    {
        u32 entry_end = rows[i].data_offset + rows[i].data_bytes;

        if (entry_end > sample_end)
        {
            sample_end = entry_end;
        }
    }
    envelope_cursor = sample_end;
    for (i = 0u; i < NDS_AUDIO_FGM_ENTRY_COUNT; i++)
    {
        const NDSAudioFgmPackEntry *entry = &rows[i];

        if ((entry->envelope_count != 0u) &&
            (entry->envelope_offset != envelope_cursor))
        {
            break;
        }
        if (ndsAudioFgmKeepEntry(&sNdsAudioFgmEntries[i], entry,
                                 (entry->envelope_count != 0u) ?
                                     envelope_cursor - sample_end : 0u,
                                 0u) == FALSE)
        {
            break;
        }
        if (entry->envelope_count != 0u)
        {
            envelope_cursor += (u32)entry->envelope_count *
                               NDS_AUDIO_FGM_ENVELOPE_POINT_BYTES;
        }
    }
    if ((rows[0].data_offset != NDS_AUDIO_FGM_PACK_DATA_OFFSET) ||
        (i != NDS_AUDIO_FGM_ENTRY_COUNT) ||
        (envelope_cursor != NDS_AUDIO_FGM_PACK_BYTES))
    {
        memset(sNdsAudioFgmEntries, 0, sizeof(sNdsAudioFgmEntries));
        fclose(file);
        gNdsAudioFgmFormatFailCount++;
        return;
    }

    /* The envelopes are the pack's tail, sample_end..pack end. */
    if (envelope_cursor - sample_end > sizeof(sNdsAudioFgmEnvelopes))
    {
        memset(sNdsAudioFgmEntries, 0, sizeof(sNdsAudioFgmEntries));
        fclose(file);
        gNdsAudioFgmFormatFailCount++;
        return;
    }
    if ((fseek(file, (long)sample_end, SEEK_SET) != 0) ||
        (fread(sNdsAudioFgmEnvelopes, 1u, envelope_cursor - sample_end, file) !=
         envelope_cursor - sample_end))
    {
        memset(sNdsAudioFgmEntries, 0, sizeof(sNdsAudioFgmEntries));
        fclose(file);
        gNdsAudioFgmReadFailCount++;
        return;
    }

    /* The production boot path reaches this load fence without ever calling
     * ndsAudioFgmDiagnosticsReset, so the cache slot table must be initialized
     * here or every ndsAudioFgmCacheAcquire fails eligibility (capacity 0). */
    ndsAudioFgmCacheReset();
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        sNdsAudioFgmHandles[i].channel = -1;
        sNdsAudioFgmHandles[i].cache_slot = -1;
    }

    sNdsAudioFgmFile = file;
    ndsAudioFgmDirectRouteInit();
    ndsAudioFgmBuildIdMap();
    ndsAudioFgmLoadP4Pack();
    gNdsAudioFgmLoaded = 1u;
    gNdsAudioFgmResidentBytes = NDS_AUDIO_FGM_CACHE_BYTES +
                                sizeof(sNdsAudioFgmEntries);
    gNdsAudioFgmSupportedCount = NDS_AUDIO_FGM_ENTRY_COUNT;
    gNdsAudioFgmHandleCapacity = NDS_AUDIO_FGM_HANDLE_COUNT;
    gNdsAudioFgmMask |= NDS_AUDIO_FGM_MASK_PACK_LOADED;
    gNdsAudioFgmFidelityDebtMask =
        NDS_AUDIO_FGM_EXPECTED_FIDELITY_DEBT_MASK;
    gNdsAudioFgmResult = NDS_AUDIO_FGM_PASS;
}

void ndsAudioFgmTickBegin(void)
{
    sNdsAudioFgmInTick = TRUE;
}

void ndsAudioFgmTickEnd(void)
{
    sNdsAudioFgmInTick = FALSE;
}

/* The sample of a live handle: held or sent for. A sample that is there starts
 * now; else ndsAudioFgmUpdate starts it when its fill has landed. FALSE: the
 * cue is lost and its handle free. */
static s32 ndsAudioFgmVoice(NDSAudioFgmHandle *handle,
                            const NDSAudioFgmEntry *entry)
{
    const s32 cache_slot =
        (entry != NULL) ? ndsAudioFgmCacheAcquire(entry) : -1;

    if (cache_slot >= 0)
    {
        const NDSAudioFgmCacheSlot *slot = &sNdsAudioFgmCacheSlots[cache_slot];

        handle->cache_slot = (s8)cache_slot;
        sNdsAudioFgmCacheSlots[cache_slot].references++;
        if ((slot->fill_parts != 0u) ||
            (slot->fill_state != NDS_AUDIO_FGM_FILL_READY) ||
            (ndsAudioFgmStartHandle(handle, entry, 0u) != FALSE))
        {
            return TRUE;
        }
    }
    ndsAudioFgmReleaseHandle(
        handle, FALSE
        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
            NDS_AUDIO_FGM_RELEASE_REASON_GENERATION_LOST, 0u));
    gNdsAudioFgmPlayFailCount++;
    return FALSE;
}

/* The cues asked for and not answered yet, the oldest first, while the present
 * is at least `margin` ticks away. */
#define NDS_AUDIO_FGM_ANSWER_MARGIN 20000u
u32 ndsPlatformTicksToPresentVBlank(void);
static void ndsAudioFgmAnswer(u32 margin)
{
    while ((sNdsAudioFgmAsked != 0u) &&
           ((margin == 0u) || (ndsPlatformTicksToPresentVBlank() >= margin)))
    {
        NDSAudioFgmHandle *oldest = NULL;
        u32 i;

        for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
        {
            NDSAudioFgmHandle *handle = &sNdsAudioFgmHandles[i];

            if ((handle->asked != FALSE) && (handle->paused == FALSE) &&
                ((oldest == NULL) ||
                 ((s32)(handle->generation - oldest->generation) < 0)))
            {
                oldest = handle;
            }
        }
        if (oldest == NULL)
        {
            return;
        }
        oldest->asked = FALSE;
        oldest->lag = cpuGetTiming() - oldest->start_tick;
        sNdsAudioFgmAsked--;
        (void)ndsAudioFgmVoice(oldest, ndsAudioFgmFindEntry(oldest->fgm_id));
    }
}

void ndsAudioFgmUpdate(void)
{
    u32 now;
    u32 i;

    ndsAudioFgmPollFills();
    if (gNdsAudioFgmActiveHandles == 0u)
    {
        return;
    }
    now = cpuGetTiming();
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        NDSAudioFgmHandle *handle = &sNdsAudioFgmHandles[i];

        if (handle->live != FALSE)
        {
            /* Source pause removes only set_unk1F bit-7 voices from the active
             * audio list. Their sequencer clock is frozen until resume; the
             * non-pauseable Samus charge fork keeps running through this. */
            if (handle->paused != FALSE)
            {
                continue;
            }
            if (handle->asked != FALSE)
            {
                continue;
            }
            if (handle->pending != FALSE)
            {
                const NDSAudioFgmCacheSlot *slot =
                    &sNdsAudioFgmCacheSlots[(u32)handle->cache_slot];
                const NDSAudioFgmEntry *entry;

                if (slot->fill_parts != 0u)
                {
                    continue;
                }
                entry = ndsAudioFgmFindEntry(handle->fgm_id);
                if ((slot->fill_state != NDS_AUDIO_FGM_FILL_READY) ||
                    (entry == NULL) ||
                    (ndsAudioFgmStartHandle(handle, entry, now) == FALSE))
                {
                    NDS_DIAG(gNdsAudioFgmDeferredFailCount++);
                    gNdsAudioFgmPlayFailCount++;
                    ndsAudioFgmReleaseHandle(
                        handle, FALSE
                        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                            NDS_AUDIO_FGM_RELEASE_REASON_GENERATION_LOST,
                            now));
                    continue;
                }
                NDS_DIAG(gNdsAudioFgmDeferredStartCount++);
            }
            u32 elapsed_cpu_ticks = now - handle->start_tick;
            u32 elapsed_fgm_ticks = (u32)(
                ((u64)elapsed_cpu_ticks * 1000000u) /
                ((u64)BUS_CLOCK * NDS_AUDIO_FGM_TIMER_MICROSECONDS));

            while (handle->envelope_index < handle->envelope_count)
            {
                const u8 *point = &handle->envelope_points[
                    (u32)handle->envelope_index *
                    NDS_AUDIO_FGM_ENVELOPE_POINT_BYTES];
                u16 point_tick = ndsAudioFgmReadLe16(point);
                u8 event_flags = point[3];

                if (elapsed_fgm_ticks < point_tick)
                {
                    break;
                }
                if ((event_flags & ~NDS_AUDIO_FGM_EVENT_RESTART_SAMPLE) != 0u)
                {
                    gNdsAudioFgmFormatFailCount++;
                    gNdsAudioFgmPlayFailCount++;
                    ndsAudioFgmReleaseHandle(
                        handle, TRUE
                        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                            NDS_AUDIO_FGM_RELEASE_REASON_DURATION, now));
                    break;
                }
                if ((event_flags & NDS_AUDIO_FGM_EVENT_RESTART_SAMPLE) != 0u)
                {
                    if (ndsAudioFgmRestartHandleSample(handle, point[2], now) ==
                        FALSE)
                    {
                        gNdsAudioFgmPlayFailCount++;
                        ndsAudioFgmReleaseHandle(
                            handle, FALSE
                            NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                                NDS_AUDIO_FGM_RELEASE_REASON_GENERATION_LOST,
                                now));
                        break;
                    }
                }
                if ((handle->channel < 0) ||
                    (sNdsAudioFgmChannelOwners[(u32)handle->channel] !=
                     handle) ||
                    (sNdsAudioFgmChannelGenerations[(u32)handle->channel] !=
                     handle->generation))
                {
                    gNdsAudioFgmGenerationMismatchCount++;
                    ndsAudioFgmReleaseHandle(
                        handle, FALSE
                        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                            NDS_AUDIO_FGM_RELEASE_REASON_GENERATION_LOST,
                            now));
                    break;
                }
                ndsAudioFgmSetChannelVolume(handle->channel, point[2]);
                handle->volume = point[2];
                handle->envelope_index++;
                NDS_DIAG(gNdsAudioFgmEnvelopeStepCount++);
            }
            /* THE NOTE ENDING IS A RELEASE, NOT A KILL, and this used to be a
             * bare soundKill the instant end_tick passed.
             *
             * BUGS.md "Some Crowd noise audio cues get cut off". Five cues in
             * the pack own a sample LONGER than the note that plays them, so
             * that kill landed mid-waveform -- a click, and a lost tail. Four
             * of the five are the crowd, which is exactly the row:
             *   PublicDamageM  862 ms note vs 1,172 ms sample   -309 ms
             *   PublicGaspM  1,322 ms note vs 1,618 ms sample   -295 ms
             *   PublicMario  1,840 ms note vs 2,123 ms sample   -283 ms
             *   GroundGrind2   316 ms note vs   457 ms sample   -141 ms
             *   PublicFox    1,840 ms note vs 1,969 ms sample   -129 ms
             * and all five carry zero packed envelope points, so nothing was
             * fading them either. The other eight crowd cues run out before
             * their note ends, which is what the N64 does too -- their samples
             * do not loop (source_loop_infinite false, loop_start/end 0) -- so
             * they are untouched by this.
             *
             * The N64 sequence player hands a finished note to the envelope's
             * release phase rather than silencing the voice, so ramping to zero
             * and then killing is the source-shaped behaviour, not a cosmetic
             * fade. The window is one constant rather than per-cue release data
             * because the pack does not carry release yet; see the note on
             * NDS_AUDIO_FGM_RELEASE_MICROSECONDS. */
            if (handle->live != FALSE)
            {
                /* ...AND THE RELEASE STARTS AT WHICHEVER END COMES LAST.
                 *
                 * The ramp above turned the note-end kill from a click into a
                 * fade, but it still SILENCED a one-shot that was genuinely
                 * mid-waveform: for the five cues whose sample outlives their
                 * note (PublicDamageM/GaspM/Mario/Fox, GroundGrind2 -- four of
                 * them crowd) the ramp began 129-309 ms before the sample was
                 * done, so the tail was faded out rather than played. The owner
                 * still hears that as "some crowd noise audio cues get cut off".
                 *
                 * A non-looping DS voice stops itself when the sample runs out,
                 * so waiting for audible_end_tick costs nothing audible on the
                 * other 83 cues -- their samples finish first and this reduces
                 * to the old test -- and on these five it lets the waveform
                 * finish, which is what the N64 voice does. A LOOPING voice
                 * never reaches audible_end_tick and must still be bounded by
                 * the note, hence handle->loops.
                 *
                 * The cost is that a long one-shot holds its handle and its
                 * cache slot a little longer, and the pool is eight deep with a
                 * measured high-water of eight. gNdsAudioFgmPoolExhaustCount is
                 * the counter that would show it; it must stay 0. */
                u32 release_from = handle->end_tick;
                s32 into_release;

                if ((handle->loops == FALSE) &&
                    (handle->audible_end_tick != 0u) &&
                    ((s32)(handle->audible_end_tick - release_from) > 0))
                {
                    release_from = handle->audible_end_tick;
                }
                into_release = (s32)(now - release_from);

                if (into_release >= (s32)ndsAudioFgmReleaseCpuTicks())
                {
                    ndsAudioFgmReleaseHandle(
                        handle, TRUE
                        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                            NDS_AUDIO_FGM_RELEASE_REASON_DURATION, now));
                    gNdsAudioFgmDurationStopCount++;
                }
                else if ((into_release >= 0) && (handle->channel >= 0))
                {
                    u32 span = ndsAudioFgmReleaseCpuTicks();
                    u32 remaining = span - (u32)into_release;

                    ndsAudioFgmSetChannelVolume(
                        handle->channel,
                        ((u32)handle->volume * remaining) / span);
                    NDS_DIAG(gNdsAudioFgmReleaseRampCount++);
                }
            }
        }
    }
    /* After this update's releases, so a cue that just ended makes room. Not
     * on the no-handle return above: that head is ITCM text (nds_hot_text.ld),
     * which had no byte to spare, and a cue only waits while a playing one
     * pins the arena -- or until the tail comes back (ndsAudioFgmReclaimTail). */
    ndsAudioFgmRetryDeferred();
    if ((sNdsAudioFgmAsked != 0u) &&
        ((now - sNdsAudioFgmAskedAt) > NDS_AUDIO_FGM_ANSWER_LATEST))
    {
        ndsAudioFgmAnswer(0u);
    }
}

/* In a frame's idle time (ndsAnimPrefetchIdle): the tick's cues are answered,
 * and one whose sample has landed starts now, not at the next tick. -> whether a
 * sample is still on its way.
 * The update runs only for one that has: a releasing voice sends its volume at
 * every update. */
s32 ndsAudioFgmIdle(void)
{
    u32 parts;

    ndsAudioFgmAnswer(NDS_AUDIO_FGM_ANSWER_MARGIN);
    parts = sNdsAudioFgmFillPartsInFlight;
    if (parts != 0u)
    {
        ndsAudioFgmPollFills();
        if (sNdsAudioFgmFillPartsInFlight != parts)
        {
            ndsAudioFgmUpdate();
        }
    }
    return (sNdsAudioFgmFillPartsInFlight != 0u) ? TRUE : FALSE;
}

/* 2026-09-30 (owner, r58: "menu navigation sounds ... play after the next
 * menu is loaded"). A menu screen ends on the frame its confirm cue is asked
 * for, and the next screen's loads then hold the ARM9 and the ARM7's storage
 * queue: a cue still filling, or one whose start the ARM7 has not taken yet,
 * starts after the load. These two let a transition put its cues first. */
__attribute__((used)) volatile u32 gNdsAudioFgmSettleFrames;
__attribute__((used)) volatile u32 gNdsAudioFgmSettleTimeouts;
__attribute__((used)) volatile u32 gNdsAudioFgmPrefetchRequests;

static u32 ndsAudioFgmPendingHandles(void)
{
    u32 count = 0u;
    u32 i;

    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        if ((sNdsAudioFgmHandles[i].live != FALSE) &&
            (sNdsAudioFgmHandles[i].pending != FALSE))
        {
            count++;
        }
    }
    return count;
}

/* Until no requested cue is waiting for its sample, then one VBlank more so
 * the ARM7 has started the channel; at most `max_frames` VBlanks. The screen
 * keeps its last frame meanwhile. */
void ndsAudioFgmSettle(u32 max_frames)
{
    u32 frame;

    ndsAudioFgmAnswer(0u);
    for (frame = 0u; frame < max_frames; frame++)
    {
        ndsAudioFgmUpdate();
        swiWaitForVBlank();
        NDS_DIAG(gNdsAudioFgmSettleFrames++);
        if (ndsAudioFgmPendingHandles() == 0u)
        {
            ndsAudioFgmUpdate();
            return;
        }
    }
    NDS_DIAG(gNdsAudioFgmSettleTimeouts++);
}

/* Starts the sample reads for `ids` that the cache does not already hold,
 * without playing anything, and waits up to `max_frames` VBlanks for them to
 * land. A miss is harmless: the cue then fills when it is first asked for. */
void ndsAudioFgmPrefetch(const u16 *ids, u32 count, u32 max_frames)
{
    u32 frame;
    u32 i;

    if ((ids == NULL) || (gNdsAudioFgmLoaded == 0u))
    {
        return;
    }
    for (i = 0u; i < count; i++)
    {
        const NDSAudioFgmEntry *entry = ndsAudioFgmFindEntry(ids[i]);

        if (entry != NULL)
        {
            (void)ndsAudioFgmCacheAcquire(entry);
            NDS_DIAG(gNdsAudioFgmPrefetchRequests++);
        }
    }
    for (frame = 0u; frame < max_frames; frame++)
    {
        ndsAudioFgmPollFills();
        if (sNdsAudioFgmFillPartsInFlight == 0u)
        {
            return;
        }
        swiWaitForVBlank();
    }
}

void ndsAudioFgmPauseGame(void)
{
    u32 active_channels;
    u32 now;
    u32 i;

    NDS_DIAG(gNdsAudioFgmPauseCalls++);
    if (gNdsAudioFgmActiveHandles == 0u)
    {
        return;
    }
    now = cpuGetTiming();
    active_channels = ndsAudioFgmActiveChannels();
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        NDSAudioFgmHandle *handle = &sNdsAudioFgmHandles[i];

        if ((handle->allocated == FALSE) || (handle->live == FALSE) ||
            (handle->pause_with_game == FALSE) || (handle->paused != FALSE))
        {
            continue;
        }
        handle->pause_tick = now;
        handle->pause_hardware = FALSE;
        if ((handle->channel >= 0) &&
            (handle->channel < (s8)NDS_AUDIO_FGM_CHANNEL_COUNT) &&
            (sNdsAudioFgmChannelOwners[(u32)handle->channel] == handle) &&
            (sNdsAudioFgmChannelGenerations[(u32)handle->channel] ==
             handle->generation) &&
            ((active_channels & (1u << (u32)handle->channel)) != 0u))
        {
            soundPause(handle->channel);
            handle->pause_hardware = TRUE;
        }
        handle->paused = TRUE;
        NDS_DIAG(gNdsAudioFgmPauseHandleCount++);
    }
}

void ndsAudioFgmResumeGame(void)
{
    u32 now;
    u32 i;

    NDS_DIAG(gNdsAudioFgmResumeCalls++);
    if (gNdsAudioFgmActiveHandles == 0u)
    {
        return;
    }
    now = cpuGetTiming();
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        NDSAudioFgmHandle *handle = &sNdsAudioFgmHandles[i];
        u32 paused_cpu_ticks;

        if ((handle->allocated == FALSE) || (handle->live == FALSE) ||
            (handle->paused == FALSE))
        {
            continue;
        }
        paused_cpu_ticks = now - handle->pause_tick;
        handle->start_tick += paused_cpu_ticks;
        handle->end_tick += paused_cpu_ticks;
        if (handle->audible_end_tick != 0u)
        {
            handle->audible_end_tick += paused_cpu_ticks;
        }
        if ((handle->pause_hardware != FALSE) && (handle->channel >= 0) &&
            (handle->channel < (s8)NDS_AUDIO_FGM_CHANNEL_COUNT) &&
            (sNdsAudioFgmChannelOwners[(u32)handle->channel] == handle) &&
            (sNdsAudioFgmChannelGenerations[(u32)handle->channel] ==
             handle->generation))
        {
            soundResume(handle->channel);
        }
        handle->pause_tick = 0u;
        handle->pause_hardware = FALSE;
        handle->paused = FALSE;
        NDS_DIAG(gNdsAudioFgmResumeHandleCount++);
    }
}

void ndsAudioFgmStopAll(void)
{
    u32 i;

    gNdsAudioFgmStopAllCalls++;
    sNdsAudioFgmDeferredId = 0u;
    for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
    {
        if (sNdsAudioFgmHandles[i].live != FALSE)
        {
            ndsAudioFgmReleaseHandle(
                &sNdsAudioFgmHandles[i], TRUE
                NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
                    NDS_AUDIO_FGM_RELEASE_REASON_STOP_ALL, 0u));
        }
    }
}

void ndsAudioFgmStop(alSoundEffect *effect)
{
    NDSAudioFgmHandle *handle;

    gNdsAudioFgmStopCalls++;
    if (effect == NULL)
    {
        return;
    }
    handle = ndsAudioFgmHandleFromEffect(effect);
    if ((handle == NULL) || (handle->allocated == FALSE) ||
        (handle->live == FALSE))
    {
        gNdsAudioFgmStaleStopCount++;
        return;
    }
    ndsAudioFgmReleaseHandle(
        handle, TRUE
        NDS_AUDIO_FGM_ACK_RELEASE_ARGS(
            NDS_AUDIO_FGM_RELEASE_REASON_EXPLICIT, 0u));
}

alSoundEffect *ndsAudioFgmPlayAtPan(u16 fgm_id, u8 pan)
{
    NDSAudioFgmEntry *entry;
    NDSAudioFgmHandle *handle = NULL;
    s32 phase_index;
    s32 ko_index;
    s32 fresh;
    u32 i;

    gNdsAudioFgmPlayCalls++;
    gNdsAudioFgmLastID = fgm_id;
    /* In a tick, the update after the last one freed the cues that had ended. */
    fresh = (sNdsAudioFgmInTick == FALSE) ? TRUE : FALSE;
    if (fresh != FALSE)
    {
        ndsAudioFgmUpdate();
    }
    if (fgm_id >= sNdsAudioFgmNewStartLimit)
    {
        gNdsAudioFgmBlockedPlayCount++;
        gNdsAudioFgmPlayFailCount++;
        return NULL;
    }
    entry = ndsAudioFgmFindEntry(fgm_id);
    if (entry == NULL)
    {
        if (ndsAudioFgmIDIsIncluded(fgm_id) != FALSE)
        {
            gNdsAudioFgmIncludedLookupFailCount++;
            gNdsAudioFgmPlayFailCount++;
        }
        else
        {
            gNdsAudioFgmUnsupportedCallCount++;
            ndsAudioFgmRecordMiss(fgm_id);
        }
        return NULL;
    }
    if ((gNdsAudioFgmLoaded == 0u) ||
        (gNdsAudioFgmResult != NDS_AUDIO_FGM_PASS))
    {
        gNdsAudioFgmIncludedLookupFailCount++;
        gNdsAudioFgmPlayFailCount++;
        return NULL;
    }
    for (;;)
    {
        for (i = 0u; i < NDS_AUDIO_FGM_HANDLE_COUNT; i++)
        {
            if (sNdsAudioFgmHandles[i].allocated == FALSE)
            {
                handle = &sNdsAudioFgmHandles[i];
                break;
            }
        }
        if ((handle != NULL) || (fresh != FALSE))
        {
            break;
        }
        /* The cues this one comes after start now: a voice that takes a channel
         * whose sample has run out frees the handle that still held it. */
        ndsAudioFgmAnswer(0u);
        ndsAudioFgmUpdate();
        fresh = TRUE;
    }
    if (handle == NULL)
    {
        gNdsAudioFgmPoolExhaustCount++;
        gNdsAudioFgmPlayFailCount++;
        return NULL;
    }
    /* Mono fold-down (dSYAudioSoundQuality == 0, see syAudioSetQuality):
     * event-driven at voice start, no per-frame cost. Stereo honours the
     * caller's pan; mono centres it, so both channels carry the centred mix.
     * Every packed cue is authored centre (pan validated == 64u), so current
     * output is unchanged while the switch is real for positioned callers. */
    if (dSYAudioSoundQuality == 0)
    {
        pan = 64u;
    }

    memset(&handle->effect, 0, sizeof(handle->effect));
    handle->effect.sfx_id = ndsAudioFgmNextInstanceToken();
    handle->effect.balance = pan;
    handle->fgm_id = fgm_id;
    handle->generation = sNdsAudioFgmNextGeneration++;
    if (sNdsAudioFgmNextGeneration == 0u)
    {
        sNdsAudioFgmNextGeneration = 1u;
    }
    handle->start_tick = 0u;
    handle->end_tick = 0u;
    handle->audible_end_tick = 0u;
    handle->volume = entry->volume;
    handle->loops = (((entry->flags & NDS_AUDIO_FGM_FLAG_LOOP) != 0u) ?
                     TRUE : FALSE);
    handle->envelope_points = (entry->envelope_count != 0u) ?
        &sNdsAudioFgmEnvelopes[entry->envelope_offset] : NULL;
    handle->envelope_count = entry->envelope_count;
    handle->envelope_index = 0u;
    handle->channel = -1;
    handle->cache_slot = -1;
    handle->child_handle = NULL;
    handle->child_generation = 0u;
    handle->parent_handle = NULL;
    handle->parent_generation = 0u;
    handle->pause_tick = 0u;
    handle->pause_with_game =
        (((entry->flags & NDS_AUDIO_FGM_FLAG_PAUSE_WITH_GAME) != 0u) ?
         TRUE : FALSE);
    handle->paused = FALSE;
    handle->pause_hardware = FALSE;
    handle->pending = TRUE;
    handle->asked = FALSE;
    handle->lag = 0u;
    if (handle->ever_allocated != FALSE)
    {
        gNdsAudioFgmHandleRecycleCount++;
    }
    handle->ever_allocated = TRUE;
    handle->allocated = TRUE;
    handle->live = TRUE;
    gNdsAudioFgmActiveHandles++;
    if (gNdsAudioFgmActiveHandles > gNdsAudioFgmMaxActiveHandles)
    {
        gNdsAudioFgmMaxActiveHandles = gNdsAudioFgmActiveHandles;
    }
    if (sNdsAudioFgmInTick != FALSE)
    {
        handle->asked = TRUE;
        handle->start_tick = cpuGetTiming();
        if (sNdsAudioFgmAsked++ == 0u)
        {
            sNdsAudioFgmAskedAt = handle->start_tick;
        }
    }
    else if (ndsAudioFgmVoice(handle, entry) == FALSE)
    {
        return NULL;
    }

    gNdsAudioFgmSupportedPlayCount++;
    gNdsAudioFgmHandleAcquireCount++;
    gNdsAudioFgmLastGeneration = handle->generation;
    gNdsAudioFgmLastInstanceToken = handle->effect.sfx_id;
    gNdsAudioFgmMask |= NDS_AUDIO_FGM_MASK_SUPPORTED_PLAY;
    if ((entry->flags & 1u) != 0u)
    {
        gNdsAudioFgmLoopPlayCount++;
        gNdsAudioFgmMask |= NDS_AUDIO_FGM_MASK_LOOP_PLAY;
    }
    phase_index = ndsAudioFgmPhaseIndex(fgm_id);
    if (phase_index >= 0)
    {
        gNdsAudioFgmPhasePlayCounts[phase_index]++;
        gNdsAudioFgmPhasePlayMask |= 1u << phase_index;
        if (gNdsAudioFgmPhasePlayMask ==
            NDS_AUDIO_FGM_PHASE_COMPLETE_MASK)
        {
            gNdsAudioFgmMask |= NDS_AUDIO_FGM_MASK_PHASE_COMPLETE;
        }
    }
    ko_index = ndsAudioFgmKoIndex(fgm_id);
    if (ko_index >= 0)
    {
        gNdsAudioFgmKoPlayCounts[ko_index]++;
        gNdsAudioFgmKoPlayMask |= 1u << ko_index;
        if (gNdsAudioFgmKoTraceCount < NDS_AUDIO_FGM_KO_TRACE_CAPACITY)
        {
            gNdsAudioFgmKoTrace[gNdsAudioFgmKoTraceCount++] = fgm_id;
        }
    }

    if (ndsAudioFgmIsSamusChargeRoot(fgm_id) != FALSE)
    {
        alSoundEffect *child_effect = ndsAudioFgmPlayAtPan(
            NDS_AUDIO_FGM_SAMUS_CHARGE_AUX_ID, pan);
        NDSAudioFgmHandle *child_handle =
            ndsAudioFgmHandleFromEffect(child_effect);

        if ((child_handle != NULL) && (child_handle->allocated != FALSE) &&
            (child_handle->live != FALSE))
        {
            handle->child_handle = child_handle;
            handle->child_generation = child_handle->generation;
            child_handle->parent_handle = handle;
            child_handle->parent_generation = handle->generation;
            NDS_DIAG(gNdsAudioFgmChildStartCount++);
        }
        else
        {
            if (child_effect != NULL)
            {
                ndsAudioFgmStop(child_effect);
            }
            NDS_DIAG(gNdsAudioFgmChildStartFailCount++);
        }

        /* The child is an implementation detail of the source D9 fork, not a
         * new source-level FGM call. Restore the externally visible last-play
         * diagnostics to the root returned to BattleShip. */
        gNdsAudioFgmLastID = fgm_id;
        gNdsAudioFgmLastChannel = (u32)handle->channel;
        gNdsAudioFgmLastGeneration = handle->generation;
        gNdsAudioFgmLastInstanceToken = handle->effect.sfx_id;
    }
    return &handle->effect;
}

void ndsAudioFgmSaveAndBlockNewStarts(u16 *out_saved)
{
    if (out_saved != NULL)
    {
        *out_saved = sNdsAudioFgmNewStartLimit;
    }
    sNdsAudioFgmNewStartLimit = 0u;
    gNdsAudioFgmBlockNewStartCalls++;
}

void ndsAudioFgmRestoreNewStarts(u16 saved)
{
    sNdsAudioFgmNewStartLimit = saved;
}

void portAudioSaveAndBlockFGMs(u16 *out_saved)
{
    ndsAudioFgmSaveAndBlockNewStarts(out_saved);
}

void portAudioRestoreFGMs(u16 saved)
{
    ndsAudioFgmRestoreNewStarts(saved);
}

alSoundEffect *ndsAudioFgmPlay(u16 fgm_id)
{
    return ndsAudioFgmPlayAtPan(fgm_id, 64u);
}
