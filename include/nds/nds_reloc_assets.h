/* The relocation asset table's interface (src/nds/nds_reloc_assets.c): the
 * O2R asset header, the loaded file's layout, the load and path calls and
 * the filesystem lock. */

#ifndef SSB64_NDS_RELOC_ASSETS_H
#define SSB64_NDS_RELOC_ASSETS_H

#include <stddef.h>

#include <PR/ultratypes.h>

#define NDS_RELOC_ASSET_INIT_PASS 0x4e465349u /* NFSI */

typedef struct NDSRelocAssetHeader {
    u32 file_id;
    u16 reloc_intern_offset;
    u16 reloc_extern_offset;
    u32 extern_file_ids_num;
    u32 data_size;
} NDSRelocAssetHeader;

struct MObjSub;

void ndsRelocAssetsInit(void);
/* Retire caller-owned LBFileNode workspaces after the scene has returned. */
void ndsRelocReleaseSceneStatusBuffers(void);
/* R2-04 E4/E5. Makes the match's animation streams resident. PreloadMatch arms
 * the walk at the battle-start seam; PreloadStep advances one bounded chunk.
 * PreloadFinish drains those bounded chunks before battle BGM/countdown starts,
 * so gameplay never inherits the old background warm walk. The chunking stays
 * because the same routine is also safe for callers that elect to step it.
 * Declared unconditionally so this header does not depend on the generated
 * config defines being visible before it; definitions/callers are guarded by
 * NDS_ANIM_CACHE. */
void ndsAnimCachePreloadMatch(void);
void ndsAnimCachePreloadStep(void);
s32 ndsAnimCachePreloadFinish(void);
/* After a source scene constructor, before its first update/draw. */
void ndsRelocFinishSceneSetup(void);
struct SYTaskmanSceneSetup;
void ndsRelocRecordSceneMemory(const struct SYTaskmanSceneSetup *setup);
/* Preload one fighter animation into the same resident cache used by battle.
 * This is for scene setup seams that must prove an imminent fighter creation
 * cannot synchronously touch NitroFS once live audio/presentation starts.
 * Returns FALSE when the token is not a fighter animation or residency could
 * not be established; callers should keep their blocking-load fallback then. */
s32 ndsAnimCachePreloadFighterFile(const void *file_id);
/* CSS lazy fighter residency needs the complete initial-pose animation working
 * set reserved before the first per-kind closure load. The reservation is
 * derived from source/build identities rather than live fighter-file state. */
s32 ndsAnimCacheReserveCSSWorkingSet(void);
/* The motion cache's elastic block bytes above the heap cursor (0: none). */
u32 ndsAnimCacheElasticBytes(void);
extern volatile u32 gNdsAnimCacheHits;
extern volatile u32 gNdsAnimCacheMisses;
/* P8 R2: the asset, stage, music and fighter-image tables name a NitroFS
 * file by its directory's code byte and its leaf (NDS_NITRO_RELOC_MENUS
 * "MNCommon"), not the whole "nitro:/reloc/reloc_menus/MNCommon": their paths
 * repeated a few directory prefixes hundreds of times in RAM. ndsNitroPath
 * writes the whole path into `buf` (NDS_NITRO_PATH_MAX bytes) and returns it;
 * a path that is already whole (its first byte printable) comes back as it
 * is. ndsRelocAssetStreamOpen, every open in nds_reloc_assets.c and the music
 * table's resolver take either form. */
#define NDS_NITRO_PATH_MAX 96u
#define NDS_NITRO_RELOC_MENUS "\001"
#define NDS_NITRO_RELOC_MISC_NAMED "\002"
#define NDS_NITRO_RELOC_MOVIES "\003"
#define NDS_NITRO_RELOC_TRANSITIONS "\004"
#define NDS_NITRO_RELOC_INTERFACE "\005"
#define NDS_NITRO_RELOC_FIGHTERS_COMMON "\006"
#define NDS_NITRO_RELOC_EXTERN_DATA "\007"
#define NDS_NITRO_RELOC_FIGHTERS_MAIN "\010"
#define NDS_NITRO_RELOC_STAGES "\011"
#define NDS_NITRO_RELOC_BONUS "\012"
#define NDS_NITRO_RELOC_SCENE "\013"
#define NDS_NITRO_RELOC_ANIMATIONS "\014"
#define NDS_NITRO_RELOC_EFFECTS "\015"
#define NDS_NITRO_RELOC_ITEMS "\016"
#define NDS_NITRO_RELOC_SUBMOTIONS "\017"
#define NDS_NITRO_RELOC_P4 "\020"
#define NDS_NITRO_STAGES "\021"
#define NDS_NITRO_AUDIO "\022"
#define NDS_NITRO_FIGHTERS "\023"
#define NDS_NITRO_FIGHTERS_P4 "\024"
#define NDS_NITRO_P4_AUDIO "\025"
const char *ndsNitroPath(const char *path, char *buf);
const char *ndsRelocAssetGetPath(u32 asset_id);
s32 ndsRelocAssetReadHeader(u32 asset_id, NDSRelocAssetHeader *out_header);
s32 ndsRelocAssetReadExternFileIDs(u32 asset_id, u16 *out_file_ids,
                                   u32 capacity, u32 *out_count);
s32 ndsRelocAssetLoadData(u32 asset_id, void *dst, size_t dst_capacity,
                           NDSRelocAssetHeader *out_header);
/* One-open O2R acquisition for source extern trees.  The caller supplies the
 * AOT payload capacity; this returns the file header, external file-id table
 * and payload from the same NitroFS open so the DS does not re-walk the path
 * once for each immutable piece of ROM metadata. */
s32 ndsRelocAssetLoadDataAndExternIDs(u32 asset_id, void *dst,
                                      size_t dst_capacity,
                                      NDSRelocAssetHeader *out_header,
                                      u16 *out_file_ids, u32 file_id_capacity,
                                      u32 *out_file_id_count);
/* Both from one open. Prefer this wherever a caller wants the header and the
 * payload: the two-call form walks the NitroFS directory twice. */
s32 ndsRelocAssetLoadHeaderAndData(u32 asset_id, void *dst,
                                   size_t dst_capacity,
                                   NDSRelocAssetHeader *out_header);
/* A byte range out of a NitroFS payload that is NOT an o2r asset -- no asset
 * table entry, no o2r header, no file id. Slice 1's resident figatree pack is
 * the only such payload the animation path reads, and it is streamed in chunks
 * because the seam's budget is one BGM packet.
 *
 * File I/O stays in this module rather than being re-implemented in
 * reloc_backend_assets.c: that TU has no <stdio.h> and the open/short-read
 * counters that the after-GO zero assertions read live here. */
s32 ndsRelocAssetReadRawRange(const char *path, u32 offset, void *dst,
                              u32 bytes);
/* The same raw range read, with the NitroFS open hoisted out of the loop.
 *
 * WHY IT EXISTS (P2-1c residual, closed by P2-1d). An open by path on NitroFS
 * is a directory walk -- the same walk Task 71 measured `strncasecmp` at
 * 30,484 ticks/frame on -- and a caller that reads one payload in N staged
 * chunks pays it N times for one file. The UI kit's pack was twelve opens for
 * 24 KB before this, and the digit block P2-1d adds would have made it
 * twenty-three.  Open once, read the chunks, close.
 *
 * `stream` is opaque state the caller owns; a failed Open leaves it closed and
 * every later call on it returns FALSE, so a caller may check once at the end.
 * Close is idempotent and safe on a stream that never opened. Reads count
 * through gNdsRelocAssetPayloadReadCount exactly as the one-shot form does, so
 * a run's payload-read total does not change shape when a caller switches.
 *
 * 2026-10-12: a "nitro:/" stream reads by NitroFS file id (calico's NitroRom,
 * the ARM7 storage path) instead of through libfat's FILE: newlib's buffer
 * is not 32-byte aligned, so each 1 KB refill went to the ARM7 as a bounced
 * head and a body -- the VS select's 10 KB card bake took 27 round trips
 * (~330K ticks waiting) where an aligned destination takes one per read.
 * `file` stays NULL for such a stream. */
typedef struct NdsRelocAssetStream {
    void *file; /* FILE*, kept void so callers need no <stdio.h> */
    void *rom;  /* the NitroRom of a stream read by file id, else NULL */
    u32 nitro_id;
    u32 size;   /* that file's bytes */
    u32 pos;    /* where ndsRelocAssetStreamReadNext continues */
} NdsRelocAssetStream;

s32 ndsRelocAssetStreamOpen(NdsRelocAssetStream *stream, const char *path);
s32 ndsRelocAssetStreamRead(NdsRelocAssetStream *stream, u32 offset, void *dst,
                            u32 bytes);
/* The next `bytes` after the last read (byte zero after Open), uncounted:
 * the caller counts its payload. */
s32 ndsRelocAssetStreamReadNext(NdsRelocAssetStream *stream, void *dst,
                                u32 bytes);
/* The file's size for a stream read by file id, else 0. */
u32 ndsRelocAssetStreamSize(const NdsRelocAssetStream *stream);
void ndsRelocAssetStreamClose(NdsRelocAssetStream *stream);
/* Size, zero and load from one open. Prefer this over sizing with
 * ndsRelocAssetAllocSize and then loading: that pair walks the NitroFS
 * directory twice for a size the load's own header already carries. `align` is
 * the caller's allocation granularity; *out_alloc_size receives data_size
 * rounded up to it, and dst is zeroed over exactly that region. */
s32 ndsRelocAssetLoadIntoZeroedHeap(u32 asset_id, void *dst, u32 align,
                                    size_t *out_alloc_size,
                                    NDSRelocAssetHeader *out_header);
s32 ndsRelocAssetLoadFighterStreamClip(u32 asset_id, void *dst,
                                       u32 *out_size);
/* The whole sectors a stream clip and the start image before it touch: `span`
 * bytes (a multiple of 512) from `sector` (ROM-absolute) on, with the clip's
 * `size` bytes `head` bytes in and the image's `image` bytes, whole
 * NDS_FTANIM_STREAM_IMAGE_UNITs, up to there. The read takes a 32-byte aligned
 * buffer of exactly `span` bytes and is one storage command
 * (nds_reloc_assets.c). */
#define NDS_FTANIM_STREAM_IMAGE_UNIT 128u
typedef struct NDSFtAnimStreamSpan
{
    u32 sector;
    u32 span;
    u32 head;
    u32 size;
    u32 image;
} NDSFtAnimStreamSpan;
s32 ndsRelocAssetFighterStreamClipSpan(u32 asset_id,
                                       NDSFtAnimStreamSpan *out);
s32 ndsRelocAssetReadFighterStreamClipSpan(u32 asset_id, void *dst, u32 span);
void ndsRelocAssetNoteFighterStreamRead(u32 size);
s32 ndsRelocGetLoadedAssetView(u32 asset_id, const void **out_data,
                               u32 *out_size);
/* Lend `count` dead byte ranges [lo, hi) of a loaded file (16-aligned offsets
 * from its data, ascending) for this heap generation: from here on an address
 * inside one is no longer the file's. Returns the file's data, or NULL (not
 * loaded in this scene, not `expect_size` bytes, a range out of bounds or out
 * of order, the file lent already, or the generation's 16 files / 64 ranges
 * taken). */
void *ndsRelocLendDeadSpans(u32 asset_id, u32 expect_size, const u32 *lo,
                            const u32 *hi, u32 count);
/* TRUE when `ptr` lies in a range this heap generation lent out. */
s32 ndsRelocAddressInLentSpan(const void *ptr);
/* CSS residency seams. The first loads one source reloc tree by numeric asset
 * id using syTaskmanMalloc for both payload and reloc metadata, so callers may
 * bracket it with ndsTaskmanSwapMallocRegion. The second retires every reloc
 * registration whose bytes live in a reclaimable arena range before reuse. */
s32 ndsRelocLoadExternTreeAssetID(u32 asset_id);
/* The bytes ndsRelocLoadExternTreeAssetID would take (0 when resident): what
 * the VS select sizes a content's preview block by (S15). */
u32 ndsRelocExternTreeAssetBytes(u32 asset_id);
void ndsRelocReleaseHeapRange(void *base, size_t size);
/* Resolve a live pointer through the authoritative loaded-file table. Used by
 * route diagnostics and safe wherever a caller needs stable asset provenance
 * instead of a taskman-heap address. */
/* A port-built block registered as this scene's loaded file (asset ids from
 * NDS_RELOC_SYNTHETIC_ASSET_BASE up; reloc_backend_assets.c). */
#define NDS_RELOC_SYNTHETIC_ASSET_BASE 0x00FE0000u
s32 ndsRelocRegisterSyntheticFile(u32 asset_id, void *data, u32 size);
s32 ndsRelocGetLoadedPointerProvenance(const void *ptr, u32 *out_asset_id,
                                       u32 *out_offset);
s32 ndsRelocCopyMObjSubForAttachment(struct MObjSub *dst,
                                     const struct MObjSub *src);
/* Recover the file returned by lbRelocGetForceExternHeapFile when pristine
 * BattleShip code later hands its original figatree_heap pointer to the port.
 * Non-matching pointers pass through unchanged. */
void *ndsRelocResolveAuthoritativeForceFile(void *file);

extern volatile u32 gNdsRelocAssetInitResult;
extern volatile u32 gNdsRelocAssetHeaderReadCount;
extern volatile u32 gNdsRelocAssetPayloadReadCount;
extern volatile u32 gNdsRelocAssetFighterStreamDispatch;
extern volatile u32 gNdsRelocAssetFighterStreamReads;
extern volatile u32 gNdsRelocAssetFighterStreamMisses;
extern volatile u32 gNdsRelocAssetFighterStreamFailures;
extern volatile u32 gNdsRelocAssetFighterStreamDirBytes;
extern volatile u32 gNdsRelocAssetFighterStreamDirHits;
extern volatile u32 gNdsRelocAssetFighterStreamDirFallbackReads;
extern volatile u32 gNdsRelocAssetFighterStreamDirLoadFailures;
extern volatile u32 gNdsRelocAssetOpenFailCount;
void ndsFsLock(void);
void ndsFsUnlock(void);
extern volatile u32 gNdsRelocAssetFormatFailCount;
extern volatile u32 gNdsRelocAssetShortReadCount;
extern volatile u32 gNdsAnimPreloadBarrierRuns;
extern volatile u32 gNdsAnimPreloadBarrierSteps;
extern volatile u32 gNdsAnimPreloadBarrierCompleteCount;
extern volatile u32 gNdsAnimPreloadBarrierIncompleteCount;

/* ---- Slice 1 phase 7: the K0 after-GO zero-I/O assertion, per fighter -------
 *
 * `plan.md` K0 requires that once the battle is in GO, the fighter animation
 * path performs no FAT read, no seek, no payload byte-swap, no relocation, no
 * AObj16 normalization, no raw-cache copy and no token/file discovery. Every
 * one of those already had a whole-run counter, and every one of them reads
 * zero on the pack-hit path *by construction* -- the early return in
 * `ndsRelocForceLoadFighterAObj16File` precedes them all. A zero one level
 * downstream of a rejected request is indistinguishable from a working
 * deletion, so these counters are incremented AT EACH SITE, keyed by the
 * asset's own fighter, and gated on the battle actually being in GO.
 *
 * THE CONTROL IS IN THE SAME RUN. Only one fighter's clips fit the arena, so
 * `NDS_BATTLEPACK=1` leaves the other fighter on the generic path: index
 * [NDS_K0_FIGHTER_MARIO] must read NON-ZERO wherever [NDS_K0_FIGHTER_FOX]
 * reads zero. A row that is zero on both arms proves nothing; a row that is
 * zero for the packed fighter while its neighbour counts is a deletion.
 *
 * The spans mirror `reloc_backend_assets.c`'s per-animation defines, which are
 * text-pinned by `check-ft-hitstatus-fixtures.ps1` and therefore stay where
 * they are; that TU carries `_Static_assert`s tying these four values to them,
 * so the two cannot drift. Mario's block ends exactly where Fox's begins. */
#define NDS_K0_MARIO_ANIM_FIRST 0x1f3u
#define NDS_K0_MARIO_ANIM_LAST 0x281u
#define NDS_K0_FOX_ANIM_FIRST 0x282u
#define NDS_K0_FOX_ANIM_LAST 0x31fu

#define NDS_K0_FIGHTER_MARIO 0u
#define NDS_K0_FIGHTER_FOX 1u
#define NDS_K0_FIGHTER_NONE 2u

/* 1 while `gSCManagerBattleState->game_status == nSCBattleGameStatusGo`,
 * published once per logic update by both taskman update loops from a read
 * they already perform. Not a latch: a rematch and a Sudden Death entry each
 * run their own countdown, and the asset work their scene setup does is
 * legitimately pre-GO for that entry. */
extern volatile u32 gNdsK0BattleInGo;

extern volatile u32 gNdsK0AfterGoAcquisitions[2];
extern volatile u32 gNdsK0AfterGoPackHits[2];
extern volatile u32 gNdsK0AfterGoFatReads[2];
extern volatile u32 gNdsK0AfterGoSeeks[2];
extern volatile u32 gNdsK0AfterGoByteSwaps[2];
extern volatile u32 gNdsK0AfterGoRelocs[2];
extern volatile u32 gNdsK0AfterGoNormalizes[2];
extern volatile u32 gNdsK0AfterGoCacheCopies[2];
extern volatile u32 gNdsK0AfterGoTokenResolves[2];
extern volatile u32 gNdsK0AfterGoPathLookups[2];

/* NDS_K0_FIGHTER_NONE for anything that is not a Mario/Fox animation asset, or
 * whenever the battle is not in GO. */
u32 ndsK0AfterGoFighter(u32 asset_id);

#define NDS_K0_MARK(counter_, asset_id_)                                       \
    do                                                                         \
    {                                                                          \
        u32 nds_k0_index_ = ndsK0AfterGoFighter(asset_id_);                    \
                                                                               \
        if (nds_k0_index_ < NDS_K0_FIGHTER_NONE)                               \
        {                                                                      \
            (counter_)[nds_k0_index_]++;                                       \
        }                                                                      \
    } while (0)

#endif
