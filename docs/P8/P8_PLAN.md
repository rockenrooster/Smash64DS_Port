# P8 -- Stability, RAM, CPU, VRAM and readability

Owner brief (2026-10-22): find RAM savings, bugs and crashes/stalls, and run
refactoring / human-readability loops, so the game plays more stably and faster
and is easier to develop on. Later the same day: CPU hunting beside the RAM
hunting (loop P). 2026-10-23: VRAM hunting too, packing every bank as
efficiently as possible (loop V, section 2b).

Live state and the cursor: [P8_STATUS.md](P8_STATUS.md).
`PROJECT_GOAL.md` still owns fidelity and acceptance. Nothing in this plan
changes a game rule, a visual or a sound without the owner's go.

## 0. Starting point (measured 2026-10-22)

### Memory (ship play ROM `builds/play-p7z`, `arm-none-eabi-size -A` and its map)

| region | bytes | biggest owners |
|---|---|---|
| `.main` code + rodata | 1,865,184 | `nds_renderer.o` 579,980 (346,528 ARM code, 233,452 rodata); `scene_backend.o` 326,973 (259,822 Thumb code); merged string literals 41,928; ~440 objects under 31 KB each |
| `.main.rw` | 175,580 | `battleship_ftdata.o` 37,112; `nds_p4_data.o` 18,996; `nds_renderer.o` 16,747; `nds_particle_banks.o` 14,416 |
| `.main.bss` | 875,208 | `nds_audio_fgm.o` 204,484 (163,840 cue cache); `nds_renderer.o` 183,693; `scene_backend.o` 162,980; `gSYFramebufferSets` 147,840 |
| frontend overlays | 423,040 | select 189,856; frontend 121,888; 1P head parts; Results; Training |
| ITCM | 32,728 of 32,768 | full: a new ITCM byte breaks the ship link |
| DTCM | 12,244 of 16,384 | includes the 6 KB hot stack; the system stacks share the rest |

About 0.8 MB of arena sits above the image, and a battle also borrows
347,520 B of the overlay tail. Every byte the battle-resident image loses is a
byte of battle heap, and the heavy four-content mixes are memory-bound.

**Already reused -- do not rediscover:** the framebuffer serves the fighter
packets in battle; the cue cache lends its tail; the overlay tail is lent to
VS, 1P, bonus and Training battles; stages' and articles' dead geometry bytes
are lent; the 1P head lends its idle parts; polygon models load compact; a
stage program yields to the heap floor; 3-4 player CPUs load only their low
image. Frontend code already lives in overlays (about 25 KB of
frontend-named objects remain in `.main`).

**Resident whatever the match holds** (name-based census; R0 replaces it):
about 400 KB of fighter-named, 250 KB entry/effect-named, 240 KB stage-named
and 130 KB item-named symbols; ~150 KB of per-fighter object files for 32
fighters while a match plays at most four; 901 NitroFS path strings
(36,439 B of the 41,928 B of merged string literals; factoring the directory
prefixes alone saves ~19 KB); two printf engines (`_vfiprintf_r`,
`_svfiprintf_r`, 5.8 KB each); ~30 KB of code and ~10 KB of bss named as
diagnostics. The frame-summary recorders (`nds_renderer_preamble.c`) cost
~1,300 ticks a frame and feed only dormant verifiers (a perf cut, not RAM).
Symbols inside `.ovl.frontend.*` are already lent to VS battles (1P battles
lend only the tail after `__nds_frontend_1p_end`): check the map before
counting a symbol as battle RAM.

### Performance (`build-sweep-s56`, worst-case search, 1,960 frames)

- The cast passes 1,250,000 / 95% on all 16 VS stages (worst Saffron City,
  1,208,064).
- The heavy roster (Crash, Sonic, Mr. Game & Watch, Palutena) misses
  1,250,000 / 90% on 11 of 16 stages: Hyrule Temple 1,609,344 (80.7%, segment
  0 of its program only, and that by 36 B of slack), Congo Jungle 1,518,976,
  Saffron City 1,470,144, Sector Z 1,459,584. A whole program is worth a lot:
  Hyrule Temple's mix 13, 10, 16, 3 went 1,595,136 -> 1,381,504 when its whole
  program loaded (`s44`).
- The four heavy mixes: 24 of 64 over the stress target; lowest heap 25,604.
- Memory is the limit: Hyrule Temple drawn uncompiled cost ~550K profile
  cycles a frame in mix A (`s44p`); the motion arena missed 608 times in mix A;
  lean materializations own most of the P95 set.

### Stability

`docs/STABILITY_AUDIT.md` (2026-10-20): every mode on every fighter, 0 halts.
Since then the readability pass removed ~47,000 lines (A, B-1..B-4b) with
battle replay digests as proof; menus, the 1P campaign, bonus, Training and
wireless were not walked again. Open rows in `docs/BUG_NOTES.md`: Results
freeze after a Yoshi four-player win (not reproduced); Master Hand stiff
before the fight (not reproduced); Final Destination's shooting stars and boss
backgrounds; Palutena's dress darker on Results; the client lagging the host
on hardware (a 2 GB and an 8 GB card). `docs/BACKLOG.md`: Results confetti
(owner-deferred). The ship ROM already has a freeze report (exception handler,
battle-frame watchdog, breadcrumbs: `nds_freeze_diagnostics.c`).

### Readability and tooling

- Done: A (267 fixed flags), B-1..B-4b (dead statics, discarded externs, the
  harness `#if`s, the P1 proof code). C started: `nds_renderer_native_common.c`
  split into slices (`7f0dca28600`).
- 13 port-owned files are still over 4,000 lines (section 3).
- The live build and probe tools are not in the repository: 617 scripts sit in
  two session scratchpads under `%TEMP%` (`31e5c78d-...`, `4aa2b87d-...`),
  where a temp cleanup would delete them.
- `AGENTS.md`, `docs/README.md` and `docs/HANDOFF.md` still route to the P2
  board as the live queue.

## 1. The loop

Every turn:

1. **Intake.** Read `docs/BUGS.md`, `docs/PLAYTEST_NOTES.md` and
   `docs/OWNER_QUESTIONS.md` for new owner text. An owner row goes to the top;
   loop V (particle animations, owner 2026-10-22) is the standing owner row.
2. **Pick** the first open item in `P8_STATUS.md`, in this order: a crash,
   freeze or regression any run found; an owner row; the current phase item.
   After D, RAM (R), CPU (P) and VRAM (V) batches alternate, the larger
   expected gain over risk first.
3. **One batch:** one rule or one lever, everything it touches, nothing else.
4. **Prove** it with the matching row of the table below.
5. **Commit** with explicit paths and log it: the `P8_STATUS.md` row;
   deletions also in `OLD_MACHINERY_DELETED.md`; measurements in
   `PERF_LEDGER.md` or the phase doc; bug evidence in `BUG_NOTES.md`.
6. **Background:** keep one probe campaign running in the runner slots while
   code batches go on (emulator runs do not block edits; builds do).

**Checkpoint** every five batches and at each phase end: the short worst-case
sweep (heavy roster and one mix on Hyrule Temple, Congo Jungle, Saffron City;
the cast on Saffron City) and a play ROM for the owner.

**Stability testing goes last (owner 2026-10-23).** S1's matrix, S2's fault
injection and soaks and S5's freeze-report pass run once, as P8's final step,
on the final HEAD (section 6). Until then bugs and crashes still come first --
an owner row, or a crash, freeze or regression any run or playtest finds -- and
each batch keeps its own proof (the table below); only the stability campaigns
wait.

### Proof by kind of change

| change | proof |
|---|---|
| text only: split, rename, comment, move | the touched TUs preprocess byte-identical in the five live configs (`pp_run.py`), or objects identical (`obj_cmp.py`); host tests |
| deletion | compiles in the five configs; no new `-Wreturn-type` (`warn_diff.py`); `obj_cmp` / `obj_secdiff`; gate ROM symbol diff; replay digests on three configs; the ship play ROM links (ITCM) |
| RAM lever | the ledger delta (R0) matches the prediction; the new path's engagement counter is positive; digests identical; frame-0 heap on the heavy mixes up by the bytes; WORK P95 no worse; the affected scenes walked; 0 native failures |
| VRAM lever | V4's map moves by the predicted bytes; exact levers capture pixel-identical (approved cuts: captures to the owner); 0 texture refusals, rejects and quad misses; stage prepare rebuilds not up; WORK P95 no worse; digests identical; main-RAM heap unchanged or charged to R |
| bug fix | `BUG_FIXING_PROCESS.md`: reproduction, fix, witness on the failing input, the nearest regression probe |
| performance | worst-case search on the ship layout; digests; the share within two VBlanks |

## 2. Loop S -- bugs, crashes, stalls

A **crash** is a data abort, undefined instruction, malloc-overflow or objman
halt. A **freeze** is no presented frame for 2 s. A **stall** is a frame past
two VBlanks outside the gate's known set, or a scene load slower than its
ledger entry (S4).

**S1 Regression net (last: P8's final step, owner 2026-10-23).** Run the audit
matrix on the final HEAD's ship layout, which also covers A and B's ~47,000
deleted lines (only battle digests stood behind them):

- walk ROM: the 1P campaign for every fighter (32), both bonus practices
  (64 boards), Training for every fighter (32), the VS select (3D previews) to
  Results and back for 20 laps, the SSS on every stage;
- soak ROM: the 5-minute four-player all-items (Very High) matches m1-m8;
- melonDS-mp: two and four consoles, the four heavy mixes, Results, rematch.

Record per run: halts, native failures, lean declines, ledger refusals, heap
low-water, desyncs. **S1-short** (a quick regression pass when a batch touches
scenes a sweep does not cover, not a checkpoint): the campaign for Mario,
Kirby, Bowser, Sonic, Snake and Palutena; soak m5 and m6; one wireless heavy
mix; 5 rematch laps.

**S2 Fault injection** (lab builds only; never in the gate or ship ROMs; with
S1, at the end):

- **Heap squeeze:** a lab flag takes 16 KB from the heap at each battle's
  first frame. The 25,600 B floor exists so that this survives: the heavy
  roster and the four mixes on Hyrule Temple, Congo Jungle, Saffron City,
  Sector Z and Yoshi's Island must finish without a halt, the stage program's
  yield and the lean caches giving way first.
- **Slow storage:** a lab flag adds a fixed delay to every card read, at
  levels that bracket slow SD cards. Measure select and stage load times,
  frames pushed past two VBlanks by motion and audio reads, and the wireless
  start (the owner's "client lags the host").
- **Long soak:** 30-minute four-player matches on the two worst stages, the
  heavy mix and the cast. Plot the source pools' growth (14.8-19.8 KB per
  5 minutes today): it must flatten; a straight line is a leak.
- **Rematch laps:** 50 VS rounds through Results; heap and pool levels at each
  round's first frame must not drift.
- **Seeded fuzz:** a walk route that picks roster, costumes, stage, items,
  rules and match length from a seed, plays, goes through Results and picks
  again; unattended on spare slots; every failure logged with its seed.

**S3 Static analysis.**

- GCC `-fanalyzer` per port TU (`src/nds`, `src/port`; never `decomp/`),
  triaged by class: NULL use after a failable allocation, use after free,
  out-of-bounds, leaks across scene changes. Fix the real ones in batches.
- Unchecked allocations: every port caller of `syTaskmanMalloc`,
  `ndsSceneAssetTryAlloc` and the reloc loaders either checks the result or is
  proved unable to fail; required setup fails cleanly, never a NULL write
  (`RAM_RECOVERY_PLAN.md`).
- Stacks: a `-fstack-usage` table for the port TUs, and the DTCM hot stack's
  paint (`coroutine.c`) extended to every coroutine stack (GObj 4 KB, service
  16 KB, relay 4 KB) and the system stacks; read the high-water in S1 and S2.
  Every stack keeps at least 25% free in the worst run; oversized ones shrink
  in R5.

**S4 Stalls.**

- A load ledger: time from a scene's exit to the next scene's first presented
  frame, for every transition the walk takes, on the ship layout (and under
  S2's slow storage). Cut the slowest by prefetch or by moving work off the
  critical path.
- Synchronous storage waits in battle: `ndsAudioStorageReadSync` spins (7.4M
  ticks in the `s48p` heavy profile) and motion reads after GO. Read
  asynchronously or prefetch at the status change; the criterion stays "no
  frame pushed past two VBlanks" (STRD).
- Menu frame spikes: the CSS cover streaming, SSS previews, Results.

**S5 Freeze report gaps.** The ship ROM's freeze report is what the owner sees
on hardware, so it must cover every scene: check it trips in menus, during
loads and before the first presented frame (`KNOWN_ISSUES.md` names that gap),
and that it shows the build identity, scene, stage, roster and heap free beside
PC/LR. Test with `gNdsFreezeDiagnosticsForceTrip` in each scene class.

**S6 Open rows.** Each gets a reproduction attempt with S2's tools before it is
closed or parked: the Results freeze after a Yoshi win; Master Hand stiff;
Final Destination's backgrounds; Palutena's dress darker on Results; the
wireless start on a slow card. Confetti stays parked until the owner says go.

**Exit S:** S1's full matrix and S2's runs end with 0 crashes, 0 freezes,
0 desyncs and 0 native failures; heap low-water >= 25,600 everywhere on the
ship layout; every stack >= 25% free; pool growth flat; every owner row fixed
or answered.

## 2b. Loop V -- particle animations, then VRAM hunting (owner 2026-10-22 and 2026-10-23)

Owner: "Lets make a plan to fix this so we have actual animations now.
resolution reductions may need to take place. 32x32>24x24 is approved
automatically (0.75x reductions approved)." V runs first, beside S; R and P
go on in its gaps (V spends texture VRAM, not main RAM).

**The problem.** The particle quad atlas
(`scripts/generate_nds_particle_banks.py` ->
`include/nds/generated/nds_particle_banks.generated.h`, drawn by
`nds_renderer_particles.c`) keeps one frame of most textures: the admission
search settles at `QUAD_FRAME_CAP` 1, so the effect shows frame 0 for its
whole life. The sheets are 8 KiB allocations, the only size texture VRAM has
never refused (16 and 32 KiB failed for contiguity, 2026-08-02/03, and took
the stage's texture resolve and the Results panel with them); the sheet count
is the free variable (`QUAD_ATLAS_SHEETS_MAX`, 9 today). The runtime lookup
(`ndsParticleQuadFrameFor`) returns the nearest earlier packed frame, so a
decimated animation still plays its whole arc, at a lower rate.

Done first: the item explosion (texture 29, `a45a48ffd2a`) and SparkleWhite
(45, `cd0c687f4d5`), all frames at 24x24, sheets 8 and 9. Still on frame 0
(the owner's list; DS frames / N64 frames):

| effect | texture | frames |
|---|---|---|
| DamageElectric (electric hit) | 28 (32x32) | 1/20 |
| DamageCoin (Mario's coins) | 25 (16x16) | 1/15 |
| ImpactShock | 30 (32x32) | 1/10 |
| DustDash (running dust) | 17 (64x64) | 1/10 |
| DamageFire (fire hit) | 40 (32x32) | 1/9 |
| DamageNormalLight (light hits) | 33-36 (32x32) | 1/8 to 1/9 |
| FlameRandom/Static, DustLight/Collide/Expand | 15 (16x16) | 1/8 |
| DustHeavy, DustHeavyDouble | 16 (64x64) | 1/7 |
| FlameLR (fighter on fire) | 12 (32x32) | 1/6 |
| ItemSpawnSwirl | 42 (32x32) | 1/4 |
| DamageNormalHeavy | 41 (32x32) | 1/3 |
| SetOff | 38 (16x16) | 1/3 |
| ThunderAmp (Pikachu's Thunder burst) | 46 (64x64) | 1/3 |
| FlashSmall/Middle/Large | 2 (16x16) | 1/3 |
| FireGrind | 5 (16x16) | 1/3 |
| EggBreak | 44 (16x16) | 1/2 |

Every source frame of these is about 187,000 texels at source size and about
105,000 at 0.75x (one byte a texel; the CI4 ones half): 13 to 23 more 8 KiB
sheets against the nine resident. The two 64x64 dusts are 40% of it.

**V0 The ledger (first).** (a) Per texture: the frames its reachable scripts
actually step (the generator's script walk), its size and format, its cells
today, and its texels at 1x and 0.75x. (b) Texture VRAM in battle on the gate
ROM: `gNdsVramCensus` (free bytes, the largest free run, the minimum over the
match, per-bucket peaks) on every VS stage with the heavy roster and on Hyrule
Temple and Saffron City with mix A. Battle texture VRAM is banks A, B and D
(D lent from BG3 for the match), holding the static battle corpus, the
interface atlases, the particle sheets and the texture cache's stage and
fighter textures. Output: how many 8 KiB sheets fit with one sheet's margin
above the worst stage's peak. (c) The texture-cache name budget (the
particle/Whispy/blaster static assert, 12 names today).

**V1 Fit**, cheapest first, until every listed effect has its frames:
1. Only the frames the scripts step ship (no unreachable frame).
2. Every animated cell at 0.75x (approved): 32x32 -> 24x24, 64x64 -> 48x48,
   16x16 -> 12x12, area-averaged (`QUAD_CELL_SIZE`).
3. More 8 KiB sheets, inside V0's measured headroom.
4. Even decimation of the longest animations (DamageElectric's 20, the coin's
   15) before any further size cut: the full arc at a lower rate.
5. Per-match residency if VRAM still falls short: only the textures this
   match's fighters, items and stage can spawn (the generator's reach data),
   loaded with the match like the fighter packs.
6. Anything below 0.75x, or a decimation the eye can see, goes to the owner
   with captures first.

**V2 Bake** one family a batch (hits, dust, fire, electric, flashes, items):
the generator's frame lists, cell sizes and sheet count; the runtime's name
assert and per-sheet binds.

**V3 Prove** each batch: captures of each effect beside the N64 frames (the
generator's source decode), every scripted frame present and in order; the
particle check's pins (`check-nds-particle-banks.ps1`); no texture resolve
failure, no static texture violation, the stage prepare count and the Results
scoreboard as before (the 2026-08-02 failure modes); WORK P95 on the short
worst-case sweep no worse (a sheet change costs one bind); main-RAM heap
unchanged; a play ROM for the owner.

**Measured (2026-10-23).** Every scripted frame at 0.75x in one atlas is 24 sheets, and texture VRAM cannot hold it beside the countdown: the census refused stage textures on every measured stage but Dream Land. The countdown's traffic/cloud atlases (57,344 B) were resident the whole match although drawn ~7 s. So: (A) they are released when the countdown's process ends; (B) the frames the base cells lack go in animation sheets after the nine base ones, uploaded one a frame once the countdown is gone, into banks A+B's holes (A+B are locked after battle setup), the lookup skipping sheets not yet resident. Taking every sheet a stage could hold (up to 17) starved the texture cache (Hyrule Temple heavy +146K WORK P95, two native failures), so the budget is the countdown's bytes: 7 sheets, in `QUAD_ANIMATION_PRIORITY` order, textures whole or not at all, and the frames a 30 Hz present cannot show left out (every second frame a script holds one tick). That animates the whole owner list but the two 64x64 dusts (DustDash, DustHeavy: 32,256 texels at 0.75x); they wait on the owner (0.5x, or more VRAM). Dream Land's leaf (Whispy native, 4 frames) and Ness's PK Fire / Yoshi's egg (fighter banks) also still hold frame 0.

**Then (owner 2026-10-23: the dusts at 0.5x; "Anything not using 0.75x textures?").** The dusts' 32x32 cells alone push five textures out of the seven sheets, so frame 0 goes to 0.75x as well (`QUAD_BASE_SCALE`; the cells the rules set smaller keep theirs): 65,536 -> 41,904 texels, but 24x24 cells seat ten a 128x64 sheet against eight 32x32, so the frame-0 set still takes seven of the nine prepare sheets (palette-grouped, the last sheet folded into the holes before it). The other two prepare sheets and the countdown's seven take animation frames, the set chosen whole in priority order and packed largest cells first: 28 textures, 108 frames (60,272 texels) -- the owner list with the dusts, the KO blast's four pieces, the music notes. Still on frame 0: StockSnap (23), Ness's PK Fire (160), Yoshi's egg (176); they need about one more sheet (every one of the 31 seats in ten). Texture VRAM elsewhere: the stage textures are PAL16 already (Hyrule Castle: 36 names, 71,808 B, every one 4-bit and a power of two), so 0.75x saves nothing unless they are repacked into shared sheets; the entry-effect names kept after GO (31,680 B) hold 15,040 B that only Link, Kirby, Samus, Captain Falcon, Yoshi or Fox draw -- a per-match load would free it in matches without them.

**Exit V (animations):** every listed effect, and any other effect whose
source animates, plays its scripted frames at 0.75x or better, or the owner
has picked the remaining reductions.

### VRAM hunting (owner 2026-10-23: "make sure we are packing it as efficiently as possible")

The particle frames above are VRAM's first spend. The hunt makes every bank
hold more, the way R does for main RAM: measure, recover at the owning
representation, spend. V batches alternate with R and P by expected gain
over risk.

**The banks today** (`nds_platform.c`, `nds_renderer_fighter_vram.c`):

| bank | size | menus | battle |
|---|---|---|---|
| A | 128 KB | texture slot 0 | texture slot 0, locked after setup |
| B | 128 KB | texture slot 1 | texture slot 1, locked after setup |
| C | 128 KB | main BG2, a 256x256 16-bit bitmap | the same: the stage wallpaper (`nds_native_wallpaper.c`), a 16-colour or direct-colour image |
| D | 128 KB | main BG3, a 256x256 16-bit bitmap (the foreground) | texture slot 3, lent at battle setup and returned after |
| E | 64 KB | main OBJ (IFCommon's OAM cells) | the same: the HUD |
| F, G | 16 KB each | texture palette slots 0 and 1 | the same |
| H | 32 KB | sub BG (the text console) | the same |
| I | 16 KB | sub OBJ | the same |

Battle texture VRAM is A + B + D = 393,216 B. At GO on Hyrule Castle (the
9-sheet baseline) it held stage textures 71,808, entry-effect textures kept
after GO 55,744, particle sheets 73,728, the countdown's atlases 57,344 (now
released when the countdown ends), battle scene textures 29,696, halo and
shield 8,192, the fighters' textures, and 23,040 free. Formats in use: PAL16
for most (every stage texture), PAL256, A3I5, A5I3, one 4-colour use, and
direct 16-bit colour (`GL_RGBA`) in the converter, the resolver, particles,
entry effects and fighter VRAM; no compressed 4x4 texture anywhere. libnds
places textures first-fit and A+B are locked after setup, so a free byte is
not a usable byte: 86 KB free and 55 KB contiguous while every 8 KiB upload
failed, and 16 and 32 KiB allocations refused for contiguity since August.

**V4 The VRAM map (first).** Extend `gNdsVramCensus` and `vram_census.ps1` to
every bank and scene class (title, the CSS with four previews, SSS, the 1P
intro, VS battle with two and four fighters, 1P battle, bonus, Training,
Results). Per texture: its owner (stage, fighter, effect, item, HUD, scene),
format, size, bytes, distinct colours, the smallest exact format, whether
every 4x4 block fits the compressed format losslessly, a hash for duplicates,
and the first and last frame it is drawn. Per bank: the allocations, the holes
and the largest free run. Also the palette bytes, the OBJ tiles in E and I,
and what BG2 and BG3 hold. Output a static HTML page of the banks
(`artifacts/visibility/vram/<build>/`, rebuilt by a ps1, no JavaScript) and the
bytes each lever below would recover.

| # | lever | expected | notes |
|---|---|---|---|
| V5 | Bank C to textures in battle: the wallpaper leaves its 128 KB 16-bit bitmap, either as a textured backdrop in texture VRAM at 4 or 8 bits (32-64 KB), or as an 8-bit BG in E with the HUD's OBJ cells in G and the texture palettes in F alone, whichever V4 shows fits | texture VRAM 384 -> 512 KB, less the backdrop | exact for wallpapers of up to 256 colours; the affine motion moves with it; translucent 3D blends against the backdrop inside the 3D engine instead of through BG2's blend, so captures decide |
| V6 | The project's own battle texture allocator, planned at setup: match-long textures from one end, pre-GO textures from the other, so their release leaves one hole for post-GO uploads; size-class pools for the lean images; no locks found by surprise | contiguity: no refusal while the bytes are free; larger sheets fit | replaces libnds's first-fit list for battle textures; A+B's lock becomes part of the plan |
| V7 | Smallest exact format per texture: direct colour with up to 256 colours to PAL256, up to 16 to PAL16, up to 4 to the 4-colour format; translucent textures to A3I5/A5I3 where alpha and colour fit exactly | direct to PAL16 is 4x; V4 counts it | lossless only; pixel-identical captures |
| V8 | Compressed 4x4 textures where every block's colours fit losslessly: about 3 bits a texel against 4 or 8 | 25-60% of each eligible texture | texel data in slot 0 or 2 (A, C), index data in slot 1 (B): V5's bank C fits that plan |
| V9 | Duplicates once: identical texels (costumes that differ only in palette, four of one fighter, shared effect cells) and identical palettes | the mirrors and the costume sets | V4's hashes |
| V10 | Per-match residency (owner 2026-10-23): only what this match's fighters, items and stage can draw: the 15 KB of fighter-specific entry names kept after GO, item textures with items off, other stages' and fighters' effects | 15-60 KB a match | the generators' reach data, loaded with the match |
| V11 | Shared sheets for the small clamp-only textures (stage, effects): no power-of-two padding, fewer allocations; then the owner-approved 0.75x stage textures inside them | the padding, then 44% of the stage's texels | textures that wrap or mirror stay alone |
| V12 | Bigger particle sheets once V6 makes them fit: 24x24 cells fill 70% of a 128x64 sheet, 88% of a 128x128 or 256x128 one | +25% particle cells in the same bytes | `QUAD_ATLAS` sheet size |
| V13 | Palette VRAM packed (4-colour palettes at 8 B, CI4 palettes sharing one 256-colour block, duplicates once) so one 16 KB bank holds them | frees G for V5's bank plan | |
| V14 | OBJ and 2D: the HUD's cells in E (4-bit where they fit, duplicates once, only this match's icons); the menus' 16-bit BG2/BG3 bitmaps where a smaller BG or a texture does the same | more texture VRAM for the CSS previews and covers | the menus' own map from V4 |
| V15 | Owner-gated: any cut below 0.75x, any HUD cut, any lossy compressed texture | | captures to the owner first |

**Spend**, in order: (1) the particle frames still missing (StockSnap, PK
Fire, Yoshi's egg), then the frames left out (every second 1-tick frame), then
frame 0 back at 1x; (2) the texture cache never refused (Hyrule Castle's stage
prepare rebuilds to 0), which is CPU too; (3) the lean fighter images kept
resident, fewer uploads a match; (4) a margin of one 32 KiB sheet on the worst
stage.

**Exit V (VRAM):** V4's map on the final HEAD shows every battle texture in
its smallest exact format, no duplicate texel or palette upload and no texture
resident that the match cannot draw; the heavy roster and the four mixes run
on every VS stage with 0 texture refusals, 0 quad misses and 0 stage prepare
rebuilds; or every lever V5-V14 landed or refuted with numbers.

## 3. Loop C -- readability and ease of development

Owner order (2026-10-21): readability C and D before the RAM hunt. Bugs and
crashes still go first.

**C Split the giant files** as consecutive slices of the same translation unit
(preprocess-identical), each slice headed by what it holds. First delete what
is dead in a file (B's tool chain), so no slice is cut through dead code.
Source-derived `src/import` files and decomp-shaped headers keep the source's
layout. Port-owned files over 4,000 lines:

| file | lines |
|---|---|
| `src/port/reloc_backend_assets.c` | 18,245 |
| `src/nds/nds_renderer_textures_effects.c` | 16,293 |
| `src/port/renderer_adapter_stage.c` | 14,938 |
| `src/port/reloc_backend_compat_shims.c` | 11,232 |
| `src/port/renderer_adapter_matrix.c` | 8,791 |
| `include/nds/nds_startup.h` (604 `#define`s of pass and blocker codes) | 8,601 |
| `src/port/reloc_backend_movement.c` | 6,623 |
| `src/nds/nds_renderer_assets.c` | 6,556 |
| `src/nds/nds_ifcommon_oam.c` | 5,998 |
| `src/port/reloc_backend_mp_collision.c` | 5,804 |
| `src/nds/nds_menu_shell_css.c` | 5,147 |
| `src/port/taskman_seam_core.c` | 4,587 |
| `src/port/diagnostics_renderer_census.c` (delete if only dormant tools read it) | 4,129 |

**D Comments.** Every port file opens with what it owns, who calls it, the
contracts it keeps (memory, timing, what it must never do) and where its
generated inputs come from. Comment the non-obvious invariants where they
live: DMA ownership, lent spans, the heap floor, ITCM placement. No code
change.

**E Dormant machinery.** The P1/P2 verifier framework listed under "Still to
do" in `OLD_MACHINERY_DELETED.md` (owner OK, `OWNER_QUESTIONS.md` 6): keep
`docs/VERIFYING.md`'s live parts; never touch the dirty
`check-gbi-decode-fixtures.ps1`. Then the legacy fighter executor.

**F Names.** Replace history names in live code with what the thing is:
`NDS_TASK27_*`, `task37/44/49`, `R2_*` and `P2_*` prefixes where the code is
not about that phase, `compat_shims`, `battle_playable_*`. One family a batch;
objects identical apart from symbol names.

**G The Makefile (8,361 lines).** Delete the knobs no live config sets (A's
follow-up), name the ship map (`builds/<name>/.map` today), then split by
topic into `mk/*.mk` (P4, P5, ITCM placement, generated rules, harnesses, ROM
targets). Proof: `make -n` output identical for every live target and config.

**H Tools into the repository.** Promote the tools this plan runs into
`scripts/tools/` with one README: the gate ROM build (`build_ship_sweep`), the
play ROM build, the worst-case sweep (`p95sweep_x`), the digest compare, the
heap census, the lean trace, the audit drivers (campaign, soak, bonus,
training, VS walk, Metal Mario), the wireless lag driver, the capture tools,
and the readability chain (`pp_run`, `compile_check`, `warn_diff`, `obj_cmp`,
`obj_secdiff`, `unifdef_multi`, `const_pred`, `dead_tail`, `unref_*`). Same
parameter names across tools; no session paths. Then
`scripts/tools/quick_check.ps1`: host tests, the five-config compile, the ship
link, the gate ROM and three replay digests, in one command.

**I Docs.** One live route for this phase (`P8_STATUS.md`): `AGENTS.md` and
`HANDOFF.md` point at it (owner yes, Q1); `docs/README.md`'s routing table
next (it carries uncommitted edits: merge, never overwrite). Reconcile
`docs/P7/P7_STATUS.md`'s in-progress rows with their evidence (the audit, the
commits): the owner expects P7 complete, so a row is closed with its proof or
its gap becomes a bug row. Move the closed parts of `BUG_NOTES.md` (7,684 lines) and
`PERF_LEDGER.md` (9,216) to `docs/archive/`, leaving the open rows and an
index.

**Exit C:** no port-owned source over 4,000 lines; every port file headed; E
deleted; F's families renamed; the Makefile split with `make -n` identity; the
tools in `scripts/tools/` and `quick_check.ps1` green on HEAD; the docs route
to P8.

## 4. Loop R -- RAM (after D)

Rules (`RAM_RECOVERY_PLAN.md`): recover bytes at their owning representation;
prove the live set; no hidden output; no new streaming after GO to disguise a
static saving. A lever that does not measure is recorded as refuted, with its
numbers, and not reopened without a new invalidator.

**R0 The ledger (first).** `scripts/tools/ram_ledger.py` reads a map and its
ELF and prints tables by output section, object, symbol and family (fighter,
stage, item, entry/effect, menu, diagnostics, common), plus the diff of two
builds. It reports three totals: the image (`.main` + `.main.rw` +
`.main.bss`), **battle-resident** (the image plus the overlay bytes a VS
battle keeps) and menu-resident. A runtime census adds each big static
buffer's peak use per scene class (menus, VS battle, 1P, bonus, Training,
Results): a buffer's size is not its use. Baseline: `play-p7z`.

Levers, ranked by expected bytes over risk (estimates from the census; R0
replaces them):

| # | lever | expected | notes |
|---|---|---|---|
| R1 | Cold code in the ARM renderer unit built as Thumb `-Os` (`#pragma GCC push_options`, `target("thumb")`, `optimize("Os")` around cold slices: setup, validate, bind, learn, prepare); cold parts of `scene_backend` `-Os` | 30-60 KB | hot slices untouched; Phase C's slices make the boundary clean; WORK P95 must not move |
| R2 | NitroFS paths: 901 `nitro:/...` strings (from the generated X-macro rows in `nds_fighter_production.generated.h` and `sNdsRelocAssets`) stored as a directory index plus leaf names, or formatted from file ids | ~19 KB (prefixes) to ~30 KB (ids) | generator and loader change; the consumers `fopen`/`strcmp` the path |
| R3 | Entry-effect data loaded for the match's fighters and released at GO | 40-60 KB | `sNdsEntryEffect*` tables resident for every fighter; entry corners already retire at GO |
| R4 | Diagnostics out of the ship image (startup diagnostics, debug HUD, census and frame-summary recorders), one printf engine instead of two, keeping the freeze report and the counters the gate reads | 15-35 KB, and ~1,300 ticks a frame | the gate ROM keeps what it measures |
| R5 | Static buffers right-sized from R0's peaks, or scene-scoped loans like the cue cache's tail: renderer owner materials 28.8 KB, texture scratch 32 KB, refresh-large 16 KB, stage workspace 15.8 KB, owner workspace 12.4 KB, cue entry tables 35 KB, oversized stacks (S3) | 20-60 KB | peaks per scene class plus overlap |
| R6 | Residual frontend code to overlays (`nds_results_oam`, `nds_net_lobby`, staff roll data, opening data) | 15-25 KB | the overlay tail is lent to battles |
| R7 | The original fighters' native owner tables (`nds_native_fighter_owner.generated.inc`) as per-fighter files loaded with the fighter, as the P4 donors' are | 60-100 KB in a 4P match | generator change; tables only |
| R8 | Stage-specific renderer code and tables (Dream Land's Whispy, Yoshi's Island's clouds, Congo Jungle's barrel, Mushroom Kingdom's POW and Piranha Plants, ...) in one battle stage overlay | 30-60 KB | one stage per battle; ROM grows, which is allowed |
| R9 | P4 content data (`nds_p4_data`: 26 KB rodata + 19 KB rw) per content | 25-35 KB | loaded with the content |
| R10 | Spike (owner yes, Q2): per-fighter code in four overlay slots, each fighter linked once per slot | 100-200 KB in a 4P match | architecture change; only if R1-R9 leave the heavy mixes short |

**Spend** (loop P): recovered bytes go, in order, to (1) Hyrule Temple's whole
stage program for the heavy roster and the mixes (segment 0 or one segment
today; R0 measures the shortfall), then the other memory-bound programs
(Congo Jungle, Saffron City, Sector Z); (2) lean spares in the heavy mixes;
(3) the motion arena. Each
spend is measured on the worst-case set; a spend that does not move P95 goes
back to margin.

**Exit R:** battle-resident at least 128 KB under `play-p7z`'s, or every lever
R1-R9 landed or refuted with numbers; Hyrule Temple keeps its whole program
with the heavy roster and the four mixes; the floor and the digests hold.

## 5. Loop P -- CPU hunting (beside R)

Same timing as R: the cuts start after D and alternate with R's batches;
P0's profiling changes no source and may run in the background earlier.
Every CPU lever keeps gameplay identical (replay digests) and, where the draw
path changes, frames pixel-identical; a visible change needs the owner
(`PROJECT_GOAL.md`'s sacrifice order). R's spends are measured here too.

**P0 The CPU ledger (first).** A profile census of the worst-case set on a
ship-layout profiling ROM: the heavy roster on Hyrule Temple, Congo Jungle,
Saffron City and Sector Z; mix A on Hyrule Temple and Saffron City; the cast
on Saffron City. Split each run into the P95 band (frames P90-P97) and the
median band per symbol group (`run-task37-profile-census.ps1`,
`band_groups.py`, `band_all.py`, the lean trace, STRD; promoted under H).
Output: who owns the band's premium over the median, per stage and roster;
the same for the menus (the CSS with four previews, SSS, Results) and for
scene loads (S4's ledger). Re-run after every five P batches.

**Known owners today** (P0 re-ranks them): lean materializations (heavy Congo
Jungle: 77 in a 900-frame match, 48 of them repeats, no spare); status changes
(~60K ticks each: the motion parse, the status switch, the new motion's load;
~1 a band frame against 0.25 at the median); hit detection (21-30% of the
over-gate premium, 2026-10-07); stages drawn uncompiled (~290K profile cycles
a frame on Congo Jungle, ~550K on Hyrule Temple in the heavy profiles); Hyrule
Temple's floor queries; card reads (motion clips; the audio read spin, 7.4M
ticks a heavy match); the frame-summary recorders (~1,300 ticks a frame,
feeding only dormant verifiers).

**Tried and refuted -- do not redo without a new invalidator:** the uncompiled
no-Z translated painter and coloured entry corners (`s51`/`s52`, no P95 gain);
event32 prenormalize at effect init (Congo Jungle's digest diverged); a
per-fighter hurtbox epoch (digests diverged, saved nothing); the stage matrix
memo (`s28`); whole-subsystem soft-float passes (slower, parked 2026-10-06);
Hyrule Temple decimation (nothing to take).

| # | lever | target | notes |
|---|---|---|---|
| P1 | Frame-summary recorders and other per-frame instrumentation off the ship and gate hot path (the gate ring stays) | ~1,300+ ticks every frame | pairs with R4 |
| P2 | Lean materializations: spares from R's spend, fewer repeats (a learned variant kept across a status's re-entry), a cheaper materialize | the band's top owner in the heavy mixes | lean trace per match |
| P3 | Status changes: each motion's script header and event stream parsed once at load, a table-driven status switch, the new motion's first frame without a re-parse | ~60K a change, ~1 a band frame | exact: digests identical |
| P4 | Hit detection: a conservative broad phase (bounding spheres per fighter, weapon and item, from the same positions) in front of the source's exact tests | 21-30% of the band premium; item-dense scenes (Pay Day's coins) | same results, fewer tests |
| P5 | Stage draws: R's spends (whole programs), and where a program cannot fit, the segment choice weighted by measured cost | uncompiled Congo Jungle ~290K, Hyrule Temple ~550K a frame | with R |
| P6 | Collision: Hyrule Temple's floor queries (sweep keys, topology cache), per-frame work shared between fighters | Hyrule Temple's band | the `s28` memo is refuted |
| P7 | Storage waits off the frame: asynchronous audio reads instead of the spin, motion prefetch at the status change (S4) | 7.4M ticks a heavy match; post-GO reads | the STRD criterion holds |
| P8 | Code placement from P0's band: ITCM re-chosen by ticks saved per byte (it is full: swap, never add), hot data in DTCM, the band's hot functions contiguous for the 8 KB instruction cache, the source's hottest Thumb functions built ARM (`battleship_gmcollision.o` as ARM was worth -511,174 ticks in its census) | broad | the counterpart of R1 |
| P9 | Soft-float in the band: the hottest float paths to fixed point or the hardware divider and square root, one path at a time | per path | whole-subsystem passes were slower |
| P10 | Menus and loads: the CSS with four previews, SSS and Results WORK; scene-load CPU (relocation, normalization, decompression) from S4's ledger | menu frames within two VBlanks; shorter loads | |
| P11 | Hyrule Temple's half-res textures (owner-approved 2026-10-21, gkind 43 only) | Hyrule Temple's heavy roster | only if it still misses after its spend |
| P12 | Lower update rates where `PROJECT_GOAL.md` allows them (particles, background animation) | | visible: owner's yes first, and only after P1-P11. Tried 2026-10-25 (material animations and stage layers at 15 Hz, a particle-draw bound: P95 -1K to -14K mean); not taken (owner: "drop 15hz, not worth it") |

Added 2026-10-25 from the modern-techniques audit
(`docs/archive/optimization/MODERN_TECHNIQUES_AUDIT.md`; its bounds are from the
`s70`/`s82` profiles, none built). Each is one gate trial, cheapest first:

| # | lever | target | notes |
|---|---|---|---|
| P13 | Main RAM priority to the ARM9 (`EXMEMCNT` bit 15: no ARM9 code writes it today, so the boot value's ARM7 priority stands) | ARM9 miss latency under ARM7 traffic | one register write; watch BGM seams, FGM drops, STRD and wireless (audit M7) |
| P14 | The lean kernel reads the pose engine's fixed-point joint values instead of the DObj floats it converts back | the kernel's DObj misses and float-to-fixed work (`ndsFtrLeanKernelCompose` 6.0% of work) | audit M2, 1-3% of work; a host proof of identical cells; joints other code writes keep the DObj path |
| P15 | I-cache lockdown: the hottest main-RAM lines in one contiguous section, two of the four ways locked at boot | fetch stalls of the hottest main-RAM code | audit item 1: 2.9-3.7% of work gross for 4 KB; the rest of the code keeps half the cache, and its misses are capacity misses |
| P16 | Selective LTO, size first: a trial link of the decomp gameplay objects with `-flto` | code bytes (heap for P2's spares), then the cross-unit calls (~1% of work) | audit item 2; ITCM's name list, `--wrap` and the decomp's mismatched declarations decide whether it can ship |
| P17 | Section anchors for `scene_backend.o` and `nds_renderer.o` (built without `-fdata-sections`; their DTCM name rules become section attributes) | same-file literal loads (~1.4% of work at stake) | audit M1; costs the unused data `--gc-sections` can no longer drop in those two objects |

**Exit P:** the heavy roster and the four mixes meet the owner's stress target
(<= 1,250,000 and >= 90% within two VBlanks) on every VS stage, or every lever
P1-P17 landed or refuted with numbers (P12 tried and dropped by the owner); the cast keeps <= 1,250,000 / >= 95% on
all 16 VS stages with no stage worse than `s56`; replay digests identical;
no frame pushed past two VBlanks by a motion read. Record the over-target
counts at every checkpoint (`s56`: heavy 11 of 16, mixes 24 of 64).

## 6. Done

1. Every owner row fixed or answered (loop S's bugs, as they come).
2. Exit V (animations and VRAM).
3. Exit C.
4. Exit R.
5. Exit P.
6. Last (owner 2026-10-23): stability testing on the final HEAD -- S1's full
   matrix, S2's fault injection, soaks, rematch laps and fuzz, S5's freeze
   report -- for Exit S, then the worst-case search and a final play ROM,
   recorded in `P8_STATUS.md`.

## 7. Owner decisions (answered 2026-10-22)

- **Q1** Route `AGENTS.md`'s "Continue, do not restart" section to
  `docs/P8/P8_STATUS.md` instead of the P2 board? **Yes.** Done, with
  `docs/HANDOFF.md`'s route.
- **Q2** If R1-R9 leave the heavy mixes short, spike R10 (per-fighter code in
  four overlay slots; ROM grows about 1 MB; nothing visible changes)? **Yes.**
- **Q3** The P7 items still marked in progress (U3-U5's unlock chain, U9's
  layout answer, C5's probe classes)? **Only as bugs:** "P7 should probably be
  complete now." Item I reconciles `P7_STATUS.md`'s rows with their evidence;
  a real gap becomes a bug row.

## 8. Goal block

```
/goal run docs/P8/P8_PLAN.md (stability, readability, RAM, CPU and VRAM hunting) as fast as possible; docs/P8/P8_STATUS.md is the cursor.
Done when:
Every owner row in BUGS.md and PLAYTEST_NOTES.md is fixed.
Every particle effect whose source animates plays its scripted frames at 0.75x or better (loop V), or the owner has picked the rest.
VRAM: every battle texture in its smallest exact format, no duplicate or unreachable texture resident, 0 texture refusals, quad misses and stage prepare rebuilds with the heavy roster and the four mixes on every VS stage (or every lever in P8_PLAN section 2b settled with numbers).
Stability matrix on the final HEAD (ship layout): every mode x every fighter, 30-min 4P all-items soaks, 2-4 console heavy mixes, 50 rematch laps, seeded fuzz, 16 KB heap-squeeze and slow-SD runs: 0 crashes, 0 freezes, 0 desyncs, 0 native failures; heap low-water >= 25,600; every stack >= 25% free; pool growth flat.
No port-owned source over 4,000 lines; every port file has a purpose header; history names gone; Makefile split; live tools in scripts/tools with quick_check.ps1 green.
Battle-resident RAM >= 128 KB below play-p7z (or every lever in P8_PLAN section 4 settled with numbers); Hyrule Temple keeps its whole stage program with the heavy roster and the four mixes.
Heavy roster and the four mixes: WORK P95 <= 1,250,000 with >= 90% in two VBlanks on every VS stage (or every lever in P8_PLAN section 5 settled with numbers); cast <= 1,250,000 with >= 95% on all 16 VS stages, none worse than s56; replay digests identical; 0 frames pushed by motion reads.

Guardrails:
decomp/ is read-only; game rules stay source code; no visible or audible change without the owner's OK.
Native-only ROMs; measure the config that ships; instruments and fault injection stay out of the gate and ship ROMs.
Never edit source while a build is running. One batch = one rule, proved by P8_PLAN section 1's table, committed with explicit paths.
Bugs and crashes first, then the owner's loop V rows; the RAM, CPU and VRAM hunts by gain over risk.
Ask only about visible approximations or a contract change.
Subagents: NO Subagents.
Keep docs updated.
Be as efficient and as fast as you can to completion.
```
