# Release status: Version A and Version B

**Goal (owner, 2026-12-17):** make the project ready to release two builds.
No new art. The full version requires three dumps.

- **Version A:** the user's N64 ROM only. Every content but Ike and Palutena.
- **Version B:** the N64 ROM, Super Smash Bros. for Nintendo 3DS and Super
  Smash Bros. Ultimate. Adds Ike and Palutena, rebuilt on the user's PC from
  their own dumps. Nothing Nintendo-derived is committed.

Work happens on branch `release-ab` (worktree
`D:\Stuff\DevFolder\Recomps_DS\Smash64DS_Port_Clean\dev`), based on master
`663a114228e`. Master's uncommitted Nov 10 changes are not part of it.

This file is the cursor: the first row that is not done is the next job.

## Done means

1. One entry script, `build.ps1`, run from a fresh clone (with submodules)
   on Windows: checks prerequisites, validates each dump, produces every
   ROM-derived input itself, builds the ROM, and checks the result.
2. With only the N64 ROM it builds Version A. Given the 3DS and Ultimate
   dumps as well it builds Version B, and refuses (naming the file) when a
   dump-derived file does not match its recorded SHA-256.
3. Two clean builds give the same SHA-256 for each version (the wireless build
   id depends on it). The reference hashes are recorded.
4. The repository tracks no Nintendo-derived data (leak audit green).
5. README: quick start, prerequisites, the two versions, credits.

## Inputs on the owner's PC

| Dump | Where | Check |
|---|---|---|
| N64 | `D:\Games\N64\Super Smash Bros.z64` | SHA-1 `e2929e10...dabf` (matches `DECOMP_PIN.txt`) |
| Ultimate 1.0.0 `data.arc` | `D:\Stuff\DevFolder\Recomps\ssbu-recomp\build\romfs_xci\data.arc` (14,460,050,172 B) | the stored clips came from it |
| Ultimate 13.0.x `data.arc` | `...\ssbu-recomp\build\dump\romfs\data.arc` | not used |
| Smash 3DS | `D:\Games\3DS\Super Smash Bros. for Nintendo 3DS (USA) (En,Fr,Es) (Rev 7).cci` (decrypted, program id `00040000000edf00`) | Palutena's kit regenerates from it |

## Version A: what a fresh checkout lacks (discovery build 2026-12-17)

| Input | Today | Release step |
|---|---|---|
| `decomp/BattleShip-main/BattleShip_o2r` (2,159 files) | Torch (CMake, MSVC, vcpkg) | Python: `remix_rom.py` writes the 2,132 relocs (proved identical to Torch); the 26 audio/particle files are BLOB containers of ROM ranges in BattleShip's `yamls/us/{audio,particles}.yml`; `version` is `01` + the ROM header's CRC1, little-endian |
| `decomp/.../decomp/assets/us/relocData` (3,130 files) | splat, then `extract-battleship-relocdata.py` | `relocData.bin` is ROM `0x1AC870`-`0xAC7340`; cut it directly, then the same extractor |
| `decomp/.../decomp/src/credits/*.credits.{encoded,metadata}` | the decomp's `tools/creditsTextConverter.py` | run it in the script |
| `assets/audio/bgm_*_ima.bin` (47) and `fgm_phase_pack_ima.bin` | old `build.ps1` step 5 | run the same renderers in the script |
| `builds/p4-staging/extra-96621af` | `scripts/p4/stage_extra.py` by hand | run it in the script |
| `assets/intro/*.s1i` (432) | melonDS bake by hand (R3); a wildcard, so a clean build silently ships none | `build.ps1` step 6: the bake ROM on 8 melonDS instances (the owner's build), packed, synced per version (A 408, B 432) |
| Banner icon, stage packets, native fighter tables | make rules | come for free once the above exist |

## Version B: what Ike and Palutena need

| Input | Source now | Release source |
|---|---|---|
| Ike: look (`assets/p6-art/ike/look/1a00`, `1a03`) | Roy (Remix) + committed recipes, hand-run | script step from the staging |
| Ike: 46 clips | Ultimate 1.0.0 `.nuanmb` + `model.nusktb` (dump) | regenerate from `data.arc`, check the stored hashes |
| Palutena: 134 clips | Ultimate `.nuanmb` (dump) on a Models Resource DAE skeleton | regenerate on the dump's `model.nusktb`; re-freeze once if they differ |
| 119 sounds | WAV files in `decomp/alt_assets` | decode Ultimate's own sound banks from `data.arc`; re-freeze once if they differ |
| Palutena: model, textures, costumes, stock icon, gate, wings | downloads (Models Resource kit, Spriters Resource sheet) + hand edits | extract from the 3DS dump, then apply committed difference files |
| Palutena: three glow masks | Ultimate effect images from a download | extract from `data.arc` |
| Portraits, congratulations stills | the owner's art | check they are original, then commit |

## Decisions and findings (2026-12-17)

- **Torch, MSVC and splat leave the build.** `scripts/release/rom_assets.py`
  writes all 2,159 O2R files, 3,132 relocData files and the 8 credits files
  byte-identical to the Torch/splat outputs, in about 75 s.
- **Audio renders:** `scripts/release/audio_renders.py`; the 48 `.bin`
  renders are byte-identical. Their `.json` sidecars gain an
  `"ima_encoder"` key; nothing in the build reads them.
- **Remix/EXTRA staging was not deterministic.** EXTRA's appender numbers the
  files it adds in `os.listdir` order, which only NTFS keeps sorted (this
  PC's D: is a DrivePool: 329 of 5,850 files moved). `stage_extra.py` now
  runs it under `scripts/release/sorted_listing.py` (NTFS order on any drive)
  with `PYTHONHASHSEED=0`; the staging then matches the owner's exactly
  (`original_extra.z64` a55fabe6..., `ssb64asm.z64` 7e2bbbe9...).
- **R2:** 58 ROM-derived generated sources untracked; make writes them (two
  new rules, one missing prerequisite added). Same ROM. Still tracked: port
  data, five factual tables, and `nds_rebirth_halo.generated.inc` (owner check,
  below).
- **Hygiene:** `artifacts/` (6,925 files, 1.7 GB), the shield-pose blobs and
  the sm64 decomp's F3DEX microcode are untracked. So is `scripts/generated/`
  (52 files: the Dream Land simplifier's meshes, streams and reports, made
  from the stage's geometry). The one the build read, candidate `c120`, is
  now rebuilt from the user's stage mesh and a recipe
  (`scripts/stages/dreamland/c120.recipe.json`: per vertex the source
  vertices it averages, as indices, and the triangles; no geometry). The
  include comes out byte-identical. The simplifier's `pinv` rounding is
  replaced by exact fractions plus three recorded one-unit corrections, so
  no LAPACK result feeds the build. The mesh is compiled only with
  `NDS_DREAMLAND_DS_MESH=1` (default 0). Merge note: untrack them
  on master with `git rm -r --cached` before merging, or git deletes the
  local copies.
- **Intro stills (R3) must be baked by the owner's melonDS** (owner
  2026-12-17: "my version of melonds is accurate to DS performance and the
  official one is not"). That build is
  `D:\Stuff\DevFolder\melonDS-cache-profiler\build\melonDS.exe`, SHA-256
  `de80e46bdcf1fd98...`: melonDS commit `aa8850cb` (chemical-x2, 370 commits
  of timing work past upstream master) plus a host-side ARM9 profiler patch.
  Users need that exact binary: the owner publishes it (with its source, GPL)
  and the build script downloads and checks it.

## Version B: exact from the three dumps (2026-12-17)

Every file the build reads for Ike and Palutena now rebuilds on the user's PC
from their dumps byte-identical to the owner's, and is checked against the
owner's SHA-256 (`scripts/release/expected.json`, each clip's and cue's
"frozen" block). Nothing kit-derived is committed: what the repository holds
for her are anchors (kit vertices and weights), the rip tools' recorded noise,
and the owner's own recipes and code.

- **Ike:** his look from Roy's staged files and committed ops; 46 clips, 48
  cues from the 1.0.0 `data.arc`.
- **Palutena's 3DS kit** (`scripts/release/palutena_kit.py`): all 90 kit files
  (low and high bodies, gate, godwing, costume alternates) read the same as
  the downloaded kit's, number texts included (`smash3ds_model.py` prints as
  the kit's C# exporter, .NET "G7"); her stock icons come from the game's own
  icons, converted as the owner's sprite sheet shows them (all 1,568 texels).
- **Her look** (`1b00`, `1b03`, both scenes, `stock.json`): the owner's chain
  of 2026-10-20 run on the owner's inputs gives the owner's files exactly; the
  earlier mismatch came from dumps re-exported on 10-21, not from the tools.
  Those inputs are now made from the dumps:
  - the work mesh: `art/p6/palutena/look/work_mesh.json`, each vertex an
    anchor on a kit triangle (`scripts/p6/work_mesh_anchors.py`);
  - the twelve baked textures: `art/p6/palutena/look/bake_anchors.npz`, every
    bake sample as kit vertices and float32 weights, captured by replaying the
    10-13/15 live session's recorded bake code on the owner's file
    (`scripts/p6/blender/capture_bake_anchors.py`). Two things the saved file
    had lost were found by search: Blender had triangulated five degenerate
    baseline n-gons differently (shield, hair), and the face mesh was edited
    after its bake (the 10-15 dump's face is the baked one). The scripted
    edits run as code (cheek lift, skirt skin fill, V panel, rod, slit fill);
  - the costume correspondence the same way (the legs from 10-14's skinny legs).
  `scripts/release/palutena_look.py` rebuilds all twelve PNGs texel for texel
  without Blender.
- **Her clips:** converted on a downloaded Ultimate DAE (a 2019 3ds Max
  export). `scripts/release/ultimate_kit.py` writes the same joints from the
  dump's `model.nusktb` plus the rip's recorded differences
  (`art/p6/palutena/ultimate_skeleton.json`, largest 0.00017); all 134 clips
  and skirt guides come out frozen-identical.
- **Her gate** (`gate/1b10`): her light's textures decode from the `.eff`'s
  BNTX bank (`scripts/release/bntx.py`, BC5/BC7, texel for texel). The owner's
  10-22 gate kept the smash wings' table baked on 10-18; that bake is
  reproduced from the smashes' 10-18 recipes on the re-aimed skeleton
  (`art/p6/palutena/wings/torso_20261018`, `palutena_look.py reaim-scene`).
  The release writes the gate twice: first with a still torso, then, once make
  has made her export (which copies the gate), as the owner's.

### Palutena from the dumps: steps

| # | Step | State |
|---|---|---|
| P1 | 3DS kit from the cartridge (`palutena_kit.py`, `$S64_KIT_ROOT`) | done: 90/90 files, stock icons |
| P2 | Ultimate skeletons and light textures from `data.arc` (`ultimate_kit.py`, `bntx.py`) | done: 134 clips exact, textures exact |
| P3 | Work mesh as kit anchors | done |
| P4 | Baked textures as kit anchors and recorded edits | done: 12/12 PNGs exact |
| P5 | Costume correspondence | done (the face's 161 texels differ, its costumes are kept: no effect) |
| P6 | The chain (`p6_inputs.py`) and the gate | done: look, gate, clips, cues exact |
| P7 | Version B ROM built by `build.ps1`; two runs identical; boot check | built (below); clean-clone runs next |

## Version A ROM (reference)

Version A from the release worktree, without intro stills (2026-12-17):
114,700,288 B, SHA-256 `3D9A31BB...A188`, build id `052ded43ed5f5b2b`, 3,121
NitroFS files. Its NitroFS list equals `play-ord1`'s minus Ike/Palutena's files
and the 433 intro stills.

Version A by `build.ps1` from the ROM, intro stills baked (2026-12-17, 27 min):
122,670,080 B, SHA-256 `4b4c8c63...1774`, build id `88fcab03fcb9145c`
(`expected.json` `rom_A`).

Version B by `build.ps1` from the three dumps (2026-12-17, 36 min):
129,394,688 B, SHA-256 `56076fad...af4e`, build id `0f63b7ff0c32057b`
(`expected.json` `rom_B`). Against the owner's play ROM of 2026-10-29
(`play-ord1`, `2EF9A9D9...A0CB`): ARM9, ARM7, banner and header identical; of
3,822 NitroFS files 3,471 identical, every Ike and Palutena file among them.
The rest are 350 of the 432 intro stills and `net/build.id` (made from the
ROM's contents).

**The intro stills:** the release bakes them with the owner's melonDS; two
bakes on this PC (A's and B's) agree on all 408 shared stills. The owner's
stills were baked on 2026-10-20, before the renderer changes of 10-25/26
(texels uploaded once, particle sheets); today's differ from them in about
2% of pixels (seven are one pixel wider or narrower), the Fighting Polygon
team's scattered triangles fall differently. Owner check: look at the 1P
intro in the release ROM.

## Owner checks

| Item | Why |
|---|---|
| Rebirth halo texture | `generate_nds_rebirth_halo.py` today flips its DD0 texture and makes it 8 texels wide (the tracked copy, from Aug 8, is 16). Look at a respawn platform in a build with the regenerated file; if it is right, the file becomes a build output |
| melonDS binary | publish the bake's melonDS build (a GitHub release asset) with its source |
| Congratulations stills | `art/p6/congra/c19.png`, `c20.png` are committed as the owner's art (the portraits are: owner, 2026-12-17); confirm the stills are original too |
| Intro stills | the release ROM's 1P intro pictures are baked from today's code (above); look at a few fighters' |
| Palutena's smash wings | the game shows the wings' table baked on 2026-10-18 against the smashes' clips of that day (the down smash's arms changed on 10-20); the release keeps it, as the owner's build does |

## Cursor

| # | Item | State |
|---|---|---|
| 1 | Version A ROM assets from the ROM in Python (O2R, relocData, credits) | done |
| 2 | Audio renders and Remix/EXTRA staging as script steps | done (staging reproduces the owner's) |
| 3 | Intro stills without a hand-run bake (R3) | done: `build.ps1` bakes 408 (A) / 432 (B) with the owner's melonDS |
| 4 | Version A builds from a fresh worktree; NitroFS list matches the play ROM's minus Ike/Palutena | done (`rom_A` recorded) |
| 5 | ROM-derived tracked files become build outputs (R2); leak audit | R2 done (but the halo); audit next |
| 6 | Ultimate `data.arc` reader; Ike's clips and sounds from the dump | done |
| 7 | Palutena's clips, sounds and masks from the dump | done (exact) |
| 8 | Smash 3DS reader; Palutena's look from the dump | done (exact) |
| 9 | New `build.ps1` (A and B), pinned toolchain and Python packages | done for A; B's steps wired, first full run next |
| 10 | Proof: two clean builds per version, identical hashes, boot check | |
| 11 | README, credits, owner actions list (licence, Remix/EXTRA permission) | |
