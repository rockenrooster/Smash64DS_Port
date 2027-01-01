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

## Release of 2027-01-01: Crash's jump boxes, and Kirby's metal (`dev` and `master`)

Two faults mended, nothing else changed for players: Crash's metal jump boxes did not launch him
([issue 11](https://github.com/rockenrooster/Smash64DS_Port/issues/11)), and Kirby stayed metal after
a knockout ([issue 13](https://github.com/rockenrooster/Smash64DS_Port/issues/13)).

| | Version A | Version B |
|---|---|---|
| Size | 124,228,608 B | 131,264,512 B |
| SHA-256 | `09b250197803d96e2fab21f29435df1431497b72a45a3b71ebc11ebfd58eac85` | `a6b485c0cc205beadc3aba4ec87f989c3e16a1844ef2df3b1b12b9cd53f53fd3` |
| Build id | `9fca171e218876b7` | `1410cdeb1b1492a7` |
| This PC (Windows 11) | 13 and 14 min | 19 and 18 min |

- Built twice from the ZIP of `e7fa2ea4cc3` in empty folders with `build.cmd -Yes`: the same ROMs,
  byte for byte. **On this PC only;** the miniserver has not built them.
- **Saves** of the versions before go on. **Wireless:** both DS need this version.
- **Checked before it:** 1,416 host tests, and the full test
  ([longtest](../../scripts/tools/longtest/README.md)): 155 jobs, 151 of them clean. Three runs of
  random buttons were flagged for the same kind of counters as the version before (sounds skipped
  when every channel or the sound memory is in use). The fourth, four linked consoles, is the fault below.
- **Known, not mended:** when Crash spins right on "GO!" of a sudden death, the swirl around him is
  missing for four pictures (1/15 s). Seen with Bowser, Crash, Ike and Dedede on Hyrule Castle: 30
  effect textures do not fit at the start and load just after "GO!"
  (`ndsSCVSBattleEntryRetireStep`). The consoles stayed equal. That code is older than this release.
- **Not checked:** this version on a real DS or DSi.

## Release of 2026-12-31: Giant Donkey Kong can be hit (`dev` and `master`)

One fault of the version of 2026-12-25 mended, nothing else changed for players
([issue 10](https://github.com/rockenrooster/Smash64DS_Port/issues/10), reported from a DSi): hardly
an attack hit Giant Donkey Kong, and his stage of the 1P Game could not be cleared.

| | Version A | Version B |
|---|---|---|
| Size | 124,227,584 B | 131,264,512 B |
| SHA-256 | `469a38f19c6b43f114506f14f99652949fe7d7d20a3df702e3419cd65a300d70` | `28328a59e4bb572204ef189537a6d39b9bf569cffdc5a6a86f1eea9ebd7ef82f` |
| Build id | `3e0e167742849709` | `6e6ed07fc8200451` |
| This PC (Windows 11), beside other work | 15 and 17 min | 24 min |

- Built twice from the commit's ZIP in empty folders with `build.cmd -Yes`: the same ROMs, byte
  for byte. **On this PC only;** the miniserver has not built them.
- **The fault.** His size is 2.0, and the hit test's kernel took a size as a signed halfword at
  Q14, which ends just below two: he got minus two. In `dev` since 2026-12-21. For every size
  below two the mended kernel gives the same boxes to the last bit.
- **Why nothing noticed.** The kernel's test went up to a size of 1.25; it takes every fighter's
  from the game's files now. And the 1P Game's test run took the enemies out by itself; now a
  level-9 computer player has to hit them.
- **Saves** of the versions before go on. **Wireless:** both DS need this version.
- **Checked before it:** 1,395 host tests; the 1P Game with every fighter, fought for real (Giant
  Donkey Kong lasts 11 to 63 seconds, and without the mend seven fights did not beat him); a match
  on each of the 16 stages; 20 minutes of random buttons in matches on each of the two ROMs,
  with the same few counters as the version before.
- **Not checked:** this version on a real DS or DSi; the boards, Training, the half-hour matches
  and linked consoles were not played again.

## Release of 2026-12-25: closer to the N64, and a freeze less (`dev` and `master`)

On `dev` since 2026-12-25, on `master` since 2026-12-30, after the owner had played it on
their DS. What is new for players is in the README.

| | Version A | Version B |
|---|---|---|
| Size | 124,227,584 B | 131,264,512 B |
| SHA-256 | `d5afd2abebade08742af96b25de65d8dff7c1abed6df737995ffa0f7279a82a4` | `350523141c4197e18dc28d6bd22b02406a7015f9c98328411ddceb3e668cd0ac` |
| Build id | `4e4622d0dce7b116` | `8503af1b8fdb26ed` |
| This PC (Windows 11, 6 of its cores) | 19 min | 20 min |
| The miniserver (Windows Server 2022) | 24 min | 37 min |

- Both PCs built them from the commit's ZIP in an empty folder with `build.cmd -Yes`: the
  same ROMs, byte for byte.
- **Saves** of the versions before go on: nothing in the save's code or layout has changed
  since `344a07131f0`.
- **Wireless:** both DS need this version. The other's build id is checked, as ever.
- **Speed,** by the emulator: the owner's measure is P95 required, P97 preferred, P99 if it is
  cheap. Fifteen of sixteen stages hold P99, one match on Sector Z P97 (98.8 % on time). Half
  an hour of the owner's match (Ike, Palutena, Fox and Mario on Sector Z, every item at the
  highest rate) has 233 late pictures of 107,957; the release of the day before, on the same
  emulator, 173 of 107,723. So it is as fast as that one, not faster.
- **Checked before it:** 1,290 host tests, and the full test
  ([longtest](../../scripts/tools/longtest/README.md)): 152 jobs, every fighter through the 1P
  Game, the boards and Training, a match on each stage, two half hours, 2 to 4 linked
  consoles, and four hours of random buttons on the ROMs themselves. One job is no fault: Metal
  Mario's computer player lost to Master Hand until the time was up.
- **Two faults that this test found,** both mended before the release: every 1P Game stopped on
  the stage behind Saffron City (`844379f7a58`, new since the morning), and a shield hit again
  while it rose hung the game (`32f8ac4522d`, in the release of 2026-12-24 as well).
- **Not checked:** wireless between real consoles, and any console but the owner's DS.

## Release of 2026-12-24: 60 pictures a second (branch `dev`)

The owner, 2026-12-24: this release goes to `dev`; `master` keeps the version of
2026-12-19 until they say otherwise. What is new for players is in the README, the way
to 60 in [P8/SIXTY_FPS.md](../P8/SIXTY_FPS.md).

| | Version A | Version B |
|---|---|---|
| Size | 124,148,736 B | 131,179,520 B |
| SHA-256 | `9f4ca518857a1616296aee1dd5c3c8a36cfc6c0f887720287d86d4fb58abc33e` | `10271c3760d15b14434001b0f87a4f39ea357d2557ef2711cae75efc0fee6ffd` |
| Build id | `f764f270880e9916` | `6bfb5c786ba536c4` |
| This PC (Windows 11, 6 of its cores) | 20 min | 35 min |
| The miniserver (Windows Server 2022) | 24 min | 36 min |

- Both PCs built them from the commit's ZIP (`git archive`, what GitHub's **Download ZIP**
  gives) in an empty folder with `build.cmd -Yes`: the same ROMs, byte for byte. The tools were
  there from earlier builds; every address they come from still answered that day.
- **Two steps were broken in `dev` where only a fresh download shows it,** because every
  working tree still had the files of an earlier build: every opponent in the 1P Game's
  intro pictures was Link (the debugger's words were overwritten by the data cache,
  `93a29c86b30`), and Version B stopped at Palutena's export (`38982f9cfa6`). So a fresh
  download is built before every release, on two PCs.
- The figures on the lower screen (pictures a second, a battle's lowest and average, the
  card, a wireless match's delay) are off when the game starts; SELECT on the title screen
  turns them on and off (the owner, 2026-12-24). `build.ps1` sets their start with
  `NDS_BATTLE_FPS_HUD_DRAW=0`; test ROMs start with them and have more rows and switches of
  their own (`NDS_PLAYTEST_LINES`), which the release has not.
- **Saves** of the version before go on: nothing in the save's code or layout has changed
  since `344a07131f0`.
- **Checked before it:** 1,031 host tests; the stability run and the linked consoles
  ([STABILITY_AUDIT.md](../STABILITY_AUDIT.md)); the owner's DS with the state before the
  last mends (ROM 1224d: "plays good enough for me").
- **Two mends came after the stability run had begun** (`8e670ebf4df`): Ness's bat sends shots
  back and Koffing's smog has its size, both for the first time in this port. Checked by
  themselves: a fireball, a laser and a green shell turn round and belong to Ness; the smog
  grows from 50 to 275 as in the N64's data (it was 0) and hits 26 times where it hit 3 times;
  four matches without either are the same in every tick.
- **Not checked:** wireless between real consoles, and any console but the owner's DS.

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

**The references of 2026-12-19** (`master`; today's are at the top): Version A
(2026-12-18, with the corrected rebirth halo): 122,670,080 B, SHA-256 `00786f3c...3440d`, build id
`0e178bde9cafba9c`. Version B (2026-12-19, Ike's and Palutena's maths alike
on every PC): 129,394,688 B, SHA-256 `e9ba987e...7e73`, build id
`22e82a09200e376b`. Both come out the same on this PC and on another (Same
files on other PCs, below). Version B's previous reference (2026-12-18,
`881c42eb...d057`, build id `890b2e3d04ad2630`) differs from the new one in
13 of Palutena's dress-keyed clips (her skirt rows 25-28 only: some frames
of motions 0, 54, 55, 108-111, 161, 191, 198, 209, 215, 218, 222 and menu
motions 8 and 11), the animation stream made from them, `net/build.id`,
ARM9's build id and the header; ARM7, the banner, the overlays and every
other NitroFS file are the same, the intro stills included. The skirt solver
turns last digits into a different solution: 2-53 degrees on some frames.
Its own dress check finds the two alike (in those 14 motions, 2 clean
against 4; a leg outside the dress on 30 frames against 21, the worst by 27
units against 119). The new ROM boots with the same counts (3,373 NitroFS
reads, 0 failures).

The 2026-12-18 references: both built by `build.cmd` in fresh clones on
their own toolchain. Against the ROMs below, each differs in ARM9, the header
and `net/build.id` only; every NitroFS file is identical, the intro stills
(baked again) included. The ROMs below are the references before the halo
change. Each reference came out twice from clean clones: round six from
`release-ab`, round seven from the merged master (`2a8e53df`), B's second
build continued by `build.cmd` after its session ended mid-bake. Both boot
with the old references' counts (3,366 and 3,373 NitroFS reads, 0 failures).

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
(texels uploaded once, particle sheets). Of the 432, 82 are identical to
them and 350 differ slightly: half in under 2% of their pixels, nine in ten
under 8% (shading at edges), seven are one pixel wider or narrower, the
Yoshi Team's and the Fighting Polygon Team's crowds fall differently. One changes visibly (compared 2026-12-18): the
Metal Mario stage's VS picture (`o10`) is silver now, like his three player
cards (`p*_13_0`, identical in both bakes); the owner's was dark red and
black. The owner keeps the release's (2026-12-18).

## One script: `build.cmd` (owner, 2026-12-17)

"The only prereqs should be the n64 rom dump or n64 rom dump + 3DS dump +
Switch dump. The script should handle the entire required toolchain
automatically and be robust and reliable like an automatic install wizard with
warnings beforehand."

- **`build.cmd`** (double-click or command line) runs
  `scripts/release/bootstrap.ps1` in Windows PowerShell 5.1, which every
  Windows 10/11 has (`-ExecutionPolicy Bypass`, so the default policy does not
  block it). The bootstrap finds PowerShell 7.2+, or downloads a private copy
  after asking, then runs `build.ps1` with the same arguments, and keeps the
  window open when started from Explorer.
- **The wizard** (`build.ps1`, before anything is downloaded): asks for the
  dumps in file windows when none were given (Version B after a yes/no),
  checks each one's first bytes (N64 header and size, the 3DS image's NCSD,
  the data.arc magic), checks the PC (64-bit, AVX2/FMA, the project's path on
  a drive letter without spaces or non-ASCII, a warning past 80 characters,
  free space: 6 GB for A, 9 GB for B, 3 GB for the tools; the tools folder
  writable with working hard links), lists each download with its size and
  where it goes, and starts after a yes (`-Yes` skips the questions). The list
  holds only what is missing: each part is stamped once installed and checked
  (the Python packages too, since 2026-12-18), so a rerun lists none of it.
- **The tools** (`scripts/release/toolchain.ps1`) go into one folder,
  `%SystemDrive%\Smash64DS-tools` (`-ToolsDir`), and nowhere else: MSYS2 (a
  pinned base snapshot) with devkitPro's 12 packages, GNU Make and diffutils (the makefiles'
  `cmp`), pacman
  fetching the exact pinned files from devkitPro's and MSYS2's servers (both
  serve them today, byte-identical to this PC's) and the build checking each
  file's SHA-256 before installing it; CPython 3.13.17 from its NuGet package
  (the same build as the reference's); MinGit when the PC has no Git. Each
  part is stamped when complete, so a stopped install starts that part again
  and a rerun skips it; new pins install beside old ones. The build's ROM does
  not depend on where devkitPro lives (`mk/toolchain.mk` maps its path).
- **Why the system drive:** devkitPro's packages install some programs as hard
  links, which a pooled drive (this PC's D:) or a FAT drive cannot make;
  pacman then silently leaves out `arm-none-eabi-gcc.exe`, `ld`, `objcopy` and
  more. The wizard tests hard links in the tools folder before starting.
- **Pins:** `libfat-nds` 2.1.0-4 (`-lfat -lfilesystem`) was missing from the
  version pins; it is pinned now, with make 4.4.1-3. Signature checks are off
  in the tools' private pacman config: the SHA-256 pins name the exact bytes,
  and devkitPro's signing subkeys expire on 2028-08-23.
- **A ZIP download** (no Git, no submodules): Git comes from MinGit and the
  submodules are cloned at their pinned commits, each beside its folder and
  moved in when checked out, so a stopped clone is redone (tried on a
  `git archive` export holding a stopped clone).
- **Found by the first clean builds through `build.cmd`:** the NuGet Python
  has no tkinter, which Remix EXTRA's appender imports (the tools' Python now
  adds python.org's `tcltk.msi`, unpacked by `msiexec /a`, which registers
  nothing); an MSYS2 git first on PATH stalled a clone (the build now takes
  Git for Windows or its MinGit, and git never prompts:
  `GIT_TERMINAL_PROMPT=0`); Windows PowerShell started from a PowerShell 7
  session cannot load `Get-FileHash` (the bootstrap hashes and unzips with
  .NET).
- **Found by the build on another PC** (2026-12-19, Same files on other
  PCs): the makefiles' `cmp` came from this PC's own devkitPro on the system
  PATH (diffutils is pinned now); pip's cache went to the user's AppData (now
  `pip-cache` in the tools folder); Palutena's skirt guides differed in their
  last digits (checked rounded to 4 places now,
  `palutena_skirt_guides.json`); four of her dress-keyed clips differed
  (Windows' maths library, below). And on this PC, a ZIP download's
  submodule clone could not be renamed into place while the antivirus
  scanned it, so Move-Item copied part of it instead: it is renamed with
  Directory.Move now, tried again for a minute, and a half copy is cloned
  again.
- **melonDS at a time:** two by default (owner, 2026-12-17: "less concurrent
  melonds please"; it was one per four CPU threads, six here), `-BakeSlots`
  to change. A picture is one boot each, so the count changes only the time.
- **Run again after a finished build** (found 2026-12-18): the ROM build
  stages `assets/intro/*.s1i` by wildcard, so the bake ROM held the last
  bake's pictures, its bytes changed, and step 6 threw every capture away: a
  finished Version A run again baked all 456 (48 min, the same ROM). The bake
  ROM leaves the pictures out now (`mk/rules_link.mk`; in bake mode the intro
  renders the live cards and reads none), so a rerun keeps the captures: the
  finished Version B ran again in 22 min, `jobs: 0`, its bake ROM unchanged,
  `rom_B` again. A fresh build has no pictures when it bakes, so its bake ROM
  and both references are unchanged.

- **MSYS2's first login asked key servers** (issue 9, 2026-12-31): it makes a
  keyring and looks up each packager's key on the internet, one after another.
  Here that took 18 s; against a server that takes the call and never answers it
  stood at the first of 12 keys until it was stopped. Nothing we install is signed
  by those keys, so the step goes before the first login: 1 s, and every tool the
  same file as before.

- **The Remix sources have a second address** (2026-12-31): when Smash Remix or
  Remix EXTRA cannot be had from its owner's repository, or no longer has the
  pinned commit, step 2 takes the same commit from the project's fork
  (pins.json, `submodule_mirrors`; the tag `smash64ds-pin` keeps the commit
  there). Moving a pin: sync the fork, then set its tag to the new commit.
  `scripts/release/test_source_mirrors.py` tests it. It also fills a source that
  a failed `git clone --recurse-submodules` left at its commit without files,
  which the build took for complete.

- **devkitPro's packages have a second address** (2026-12-31): the 14 pinned
  files, unchanged, and their sources are in the project's release
  `toolchain-r67.1` (pins.json, `packages_mirror`); a package the original
  servers no longer have, or have changed, comes from there, checked by the same
  SHA-256. Tried with the real servers' names broken, and with one package they
  do not have: every installed tool is the same file. Until now a failed
  download stopped the build at its first try. Moving a package pin: publish a
  new release with the new files and their sources, and keep the old one, which
  older versions of the build name. `scripts/release/test_package_mirror.py`
  tests it. `devkitarm-rules` states no licence; the owner chose to include it.

What could still break it: the MSYS2 base, Python, Git or PowerShell download
going away (large projects; no second address), and the melonDS or toolchain
release being deleted (`-MelonDS` takes a copy of the same build, checked by its SHA-256).

## Build time (2026-12-19 and 20, branch `dev`)

Owner's goal: "reduce compile time as much as possible without changing final
ROM bytes and overloading PC". After every change below both ROMs are the
references (`rom_A`, `rom_B`), built end to end on the owner's PC and from a
fresh download of `dev` on the miniserver.

Where the time went (a cold Version B on the miniserver, i5-8400T, 150 min):
Palutena's skirt (59 min on one core), the intro pictures (a melonDS boot and
menu walk each, ~17 s apiece on two melonDS), and two ROM builds that each made
every asset.

- **Intro pictures.** One melonDS boot bakes a run of pictures
  (`bake_1p_intro_stills.ps1 -PerBoot`; `build.ps1` one run a slot, a boot
  costing ~7 s). After a
  capture the intro ends, the battle the 1P manager starts next returns at
  entry as a soft reset ends it, and the walk takes the 1P select into the next
  intro, whose commit sets the kind, costume, content, Metal flag and stage as
  a boot does. The owner's melonDS has two traps: its GDB stub reads and writes
  RAM behind the emulated ARM9 data cache (the bake ROM flushes it before
  `ndsIntroBakeCaptured`), and a `$pc` write is a BX (bit 0 picks Thumb). About
  one pass in a hundred misses the capture tic: the rest of that run goes back
  in the queue, its first picture on a boot of its own. All 456 Version A
  pictures are byte-identical to one boot each; on two melonDS the owner's PC
  bakes them in ~12 min, not ~34. In the bake ROM the 1P select takes START
  at once (its arm and start wait are two tics, and the walk presses START on
  the fifth frame: 179 frames a picture before, ~36 now), and the intro draws
  no fighter until 8 tics before the capture (each is hidden for the draw
  alone and shown again after it; the animation runs in the updates either
  way). Those tics also run back to back in the source-menu pump
  (`taskman_seam_harness.c`, bake ROM only): no draw and no frame between
  them, the body poses held as a battle's are between presents, and no
  controller read, which waits for the next retrace (nothing is pressed in
  the bake's intro). The intro's 240 tics take ~38 emulated frames, not ~266,
  and a picture ~120, not ~490: Version A's bake took 5.7 min on the owner's
  PC (one melonDS run a slot), every capture unchanged.
- **Palutena's skirt.** Its clips are solved in worker processes
  (`p6_author.py`, one a physical core, at most 16; `P6_SKIRT_JOBS`
  overrides): a cold run's 192 results equal the serial solver's.
  `build.ps1` counts the physical cores (`SMASH64DS_CORES`), which the Remix
  song renders use too: half the threads counted that on a PC whose cores
  run two threads each, but only three of the miniserver's six.
- **ROM steps.** The menu UI kit decodes each placement once (4-7 min to
  26 s), the Kirby hats compile side by side (`scripts/p4/p4_kirby_hats.mk`,
  219 s to 27 s), the contents' O2R files stage in one process
  (`scripts/p4/stage_o2r.py`, 128 s to seconds), the Remix songs render side
  by side, and `check_native_only_rom.py` skips the inputs that name none of
  its functions. A cold ROM build on the owner's PC: 625 s to 415 s. The
  Remix fighters' animation compaction (`p4_anim_compact.py`) fits its
  segments in integer arithmetic instead of 18 million Fraction operations
  (Snake's generator 31 s to 14 s): a cold bake ROM build 132 s to 115 s.
- **Extraction.** `rom_assets.py` decoded the same 499 VPK0 files twice (the
  O2R files and relocData, two copies of the decoder's module): it loads the
  module once and keeps what it decoded, and the decoder reads a field at a
  time instead of a bit. 73 s to 29 s on the owner's PC, the digests the ones
  `expected.json` records.
- **Overlap.** The ROM's own make runs while the pictures bake (on the
  physical cores but two a melonDS: on every thread it slowed the pictures by
  a third); step 7 then stages them and links. The BGM and FGM renders run
  while Remix and EXTRA are staged.
- **Tools.** Python (with its venv and packages), MinGit and melonDS install
  on threads of their own while devkitPro installs, pacman downloads
  devkitPro's packages five at a time, and a ZIP download's Remix sources
  clone meanwhile. tkinter's package unpacks straight into the Python folder
  (a copy a file at a time took over half a minute). A shallow fetch of the
  Remix sources was tried and dropped: GitHub serves the full clone faster.
- **The PC stays usable.** `build.ps1` runs at the lowest CPU, I/O and memory
  priority (the idle class, very low I/O and memory priority), which
  everything it starts inherits. It sets them directly: Windows' background
  mode gives the same three, but children do not inherit the mode, and in it
  the antivirus's checks of the build's own PowerShell took seconds each (the
  bake script 18 s to start, 0.1 s without). A stopped build releases its
  lock, and a lock whose process id Windows gave to another program no longer
  blocks the next run.

Measured from fresh downloads of `dev` at 85d3331297f, two melonDS, every
ROM the reference: the owner's PC (Ryzen 9 5950X) Version A in 13 min, the
tools downloaded too (tools and sources 1.6 min, extraction 0.5, audio and
staging 1.6, the bake ROM 2.1, the pictures 6.2, the ROM 0.7), and Version B
in 22 min in a new folder with the tools kept; the miniserver (i5-8400T, six
cores, which also runs SQL Server and Veeam), each from GitHub's ZIP through
`build.cmd`, Version A in 27 min and Version B in 55 min. Before: Version A
27 min and Version B 37 min on the owner's PC at a713ca19427 (2026-12-19),
Version B 150 min on the miniserver before any of this.

Not done, or tried and dropped:
- One build folder for the bake ROM and the ROM. About a dozen rules depend
  on the per-build config header, the one thing the two differ in, so sharing
  a folder would make most of it again and slow every rerun. Their objects
  also differ byte for byte (the debug information names the folder), so a
  compile cache shared between them would find nothing to share.
- Skipping the 1P mode menu in the bake loop (back from the soft reset
  straight to the 1P select): Version A's 912 captures were identical, but
  one of Version B's 480 pictures changed (Marth's card in his third
  costume), so it was reverted (85d3331297f). A bake ROM change is checked
  on Version B too.
- Skipping the 1P select in the bake loop as well (its commit for the walk's
  fighter, then the 1P game): some cards then captured nothing at all, so the
  select does something the intro needs beyond its commit.
- A make goal that starts the Remix fighters' generators and the renderer
  that includes their output first: the same 131 s as without it.
- More melonDS instances: the owner keeps it to two.

## Same files on other PCs

Wireless play needs every user's ROM to be the reference one, so each step
must compute alike on any PC. Proven here: two builds of each version on
this PC (a Zen 3 CPU) agree. What could differ elsewhere, and what holds it:

- **numpy:** the pinned 2.5.2 wheel has no SIMD paths above `X86_V3`
  (`show_runtime()`: dispatch `X86_V3`, nothing not found), so every AVX2
  CPU, AVX-512 ones included, runs the same code. `build.ps1` refuses a CPU
  without AVX2 and FMA, which would run the baseline paths.
- **OpenBLAS** (numpy's matrix products and solvers) picks kernels by CPU
  (here `Haswell`; AVX-512 CPUs get SkylakeX or later ones) and splits long
  sums by thread count (here 24). `build.ps1` sets `OPENBLAS_CORETYPE=Haswell`
  and `OPENBLAS_NUM_THREADS=1`; with them every Version B input still matches
  its recorded digest on this PC (look, clips, cues, gate).
- **Windows' maths library:** Python's `math` functions and numpy's
  double-precision ones come from Windows' C runtime, which is updated with
  Windows itself, and it differs: Windows 11 (build 26300, this PC) and
  Windows Server 2022 give different last digits for atan2, acos, asin and
  pow on 0.05-8% of inputs, pow even for squares (Python's `x ** 2` and
  `x ** 0.5` are its pow). sin, cos, tan, exp, log, hypot and cbrt agreed, and
  so did numpy's float32 functions. Palutena's skirt solver turned such last
  digits into different keys, so Version B's scripts take those functions
  from `scripts/p6/detmath.py` (2026-12-19): fdlibm's atan and atan2 (asin
  and acos through them, scalar and numpy alike), a correctly rounded pow
  from Python's decimal module, squares as `x * x`. With it every checked
  Version B input stayed the same here (looks, clips, cues, gate). Version
  A's scripts call none of them except `** 0.5` in `generate_p4_fighter.py`
  (a Remix fighter's vertex inset, rounded to whole units), which came out
  the same on both PCs.
- **The rest:** the compilers are pinned (devkitPro packages); the intro bake
  runs in the pinned melonDS; file listings are sorted (DrivePool). A step
  whose output differs stops the build when the step is checked (every
  Version B input, the ROM extraction, the staging); the final check reports
  any other difference.

**Another PC (2026-12-19):** the miniserver (Windows Server 2022, Intel Core
i5-8400T, 6 threads, 10 GB) built both versions with `build.cmd` from a
`git archive` download, its tools installed from the internet into an empty
folder, the dumps copied from this PC (each checked by its SHA-256). Version
A came out `rom_A` (88 min, `793a6d9ef2a`). Version B differed at first
(`2e4afcc5...`: four of Palutena's dress-keyed clips); with `detmath.py`
(`5ed8e25368b`) the miniserver (150 min) and this PC (86 min, the same
download in a new folder with new tools) built the same ROM, the new
`rom_B`: Palutena's 606 build files (export, clips, guides, gate) identical
on both, then the ROM.

## Leak audit

`scripts/release/leak_audit.py` audits the tracked tree as committed (the
release is the repository: users clone it). It fails on dump and game-format
names and signatures, N64 header bytes anywhere, the trees the build writes
from dumps, extracted relocData assets, `*.generated.*` files outside the
documented exceptions and binaries over 256 KiB outside an allowlist (each
with its reason). `release-ab` passes (26,896 files); master `663a114228e`
fails (58 generated files, 6,977 files in build trees, 20 large binaries, one
file with N64 header bytes), as did this branch before `scripts/generated/`
left. `scripts/publish/audit_minimal.ps1` audits the July minimal export,
which is not how users get the code any more.

What the audit allows, for the owner to confirm:

- **The decomp reference tree** (`decomp/BattleShip-main/decomp/src/relocData`,
  4,243 files): ssb-decomp-re's committed block sources, which hold the
  game's data as C (animations, stage geometry), as upstream publishes them;
  the extracted assets its `.gitignore` keeps out (`.inc.c`, `.bin`, PNGs) are
  not tracked. Same standing as the rest of the vendored decomp (R7).
- **`media/`**: the owner's recordings of the port (the README's teaser).
- **Local folder names** in 13 docs and tool files (`D:\Stuff\...`): reported,
  not a leak of game data.

## Owner decisions (2026-12-18) and what is left

Done:

- **melonDS published** (owner: publish it with gh): the release
  `melonds-aa8850cb` on rockenrooster/Smash64DS_Port holds
  `melonDS-smash64ds-aa8850cb.zip` (the pinned `melonDS.exe`, its GPL-3.0
  licence, a README) and the complete source as built (chemical-x2 at
  `aa8850cb` plus the ARM9 profiler patch: its five changed and six added
  files read before publishing). `pins.json` names the zip; `build.cmd`
  downloads it (a clean-clone build did so).
- **Licence: MIT** (`LICENSE`); the README says what keeps its own terms.
- **The rebirth halo: the corrected texture** (owner: switch). The include
  tracked since 2026-08-08 uploaded DD0 16 texels wide, its second half
  opaque black, and the halo samples DD0 across 320 texels with an 8-texel
  wrap, so every other span drew black (the castle roof's r50 defect). The
  include is now a build output from the current generator, whose only
  difference is DD0 one period wide. Both reference ROMs change.
- **Congratulations stills:** `art/p6/congra/c19.png` and `c20.png` are the
  owner's own art, dropped into `assets/congra/` on 2026-10-22 19:11
  (from `Palutena_Ike_Congrats.jpg`), replacing the rendered placeholders of
  10-19 (P7_STATUS's "studio stills" text predates them); the committed files
  are byte-identical to the owner's.
- **Merge** (owner: merge locally): master first untracked what this branch
  untracked (7,069 paths, all ignored here, kept on disk: `20d33ea516a`), then
  `release-ab` was merged into it locally (`2a8e53df1a3`); nothing is pushed.
  None of the 39 files with uncommitted changes on master, and none of its
  untracked files, was touched: their changes are byte-identical to the
  backup taken just before. Later fixes go on `release-ab`, which master
  fast-forwards to.
- **Owner checks** (2026-12-18): the intro pictures as the release bakes them
  (Metal Mario's VS picture silver), and Palutena's smash wings as in the
  owner's build. Her torso in today's down smash is turned about 10 degrees
  from the clip the table was baked on, all through the smash; re-baked on
  it, her wings would move at most 4.3% of their span on screen (frames
  49-54, median 1.8%). The forward smash's: 0.3 degrees, 0.2%.

Left for the owner:

1. The Smash Remix and Remix EXTRA teams' permission for the code ported
   from them (R7), before the release is announced. Asked on 2026-12-18:
   https://github.com/JSsixtyfour/smashremix/issues/243 and
   https://github.com/joaorb64/smashremix-plus-extra/issues/77 (plus a note in
   the Smash Remix Discord, from the owner). Their answer goes in the README.
2. Master pushed on 2026-12-19, before the teams answered (owner); the
   release's tag waits for their answer.
3. History: the files this branch untracks are already public in the
   history before it (origin's master was `663a114228e`); the push added
   none: every new file version in it passes the audit (2026-12-19). Only
   rewriting the public history would remove them (the owner chose not to).
4. A build on another PC: done (2026-12-19, both versions; Same files on
   other PCs).

## Owner checks

| Item | Why |
|---|---|
| Intro stills | decided 2026-12-18: the release's, baked from today's code (above): Metal Mario's VS picture is silver now, not dark red and black; the rest differ in shading only |
| Palutena's smash wings | decided 2026-12-18: as is. The game shows the wings' table baked on 2026-10-18 against the smashes' clips of that day (the down smash's arms changed on 10-20, its torso about 10 degrees with them); a re-bake would move the down smash's wings at most 4.3% of their span |

## Cursor

| # | Item | State |
|---|---|---|
| 1 | Version A ROM assets from the ROM in Python (O2R, relocData, credits) | done |
| 2 | Audio renders and Remix/EXTRA staging as script steps | done (staging reproduces the owner's) |
| 3 | Intro stills without a hand-run bake (R3) | done: `build.ps1` bakes 408 (A) / 432 (B) with the owner's melonDS |
| 4 | Version A builds from a fresh worktree; NitroFS list matches the play ROM's minus Ike/Palutena | done (`rom_A` recorded) |
| 5 | ROM-derived tracked files become build outputs (R2); leak audit | done: `leak_audit.py` passes; the rebirth halo became a build output too (2026-12-18) |
| 6 | Ultimate `data.arc` reader; Ike's clips and sounds from the dump | done |
| 7 | Palutena's clips, sounds and masks from the dump | done (exact) |
| 8 | Smash 3DS reader; Palutena's look from the dump | done (exact) |
| 9 | New `build.ps1` (A and B), pinned toolchain and Python packages | done (`rom_A`, `rom_B`) |
| 10 | Proof: two clean builds per version, identical hashes, boot check | done on this PC before the halo change: A three times (twice from clean clones), B twice (once from a clean clone), all identical; both ROMs boot (3,366 and 3,373 NitroFS reads, 0 failures). The halo-corrected references (2026-12-18) differ from those proven ROMs only in ARM9, the header and the build id, and each came out twice from clean clones through `build.cmd` (round six from `release-ab`, round seven from the merged master `2a8e53df`), and boots with the same counts. On another PC (2026-12-19): A `rom_A`, B the new `rom_B` (Palutena's maths alike on every PC since), the same as here |
| 11 | README, credits, owner actions list (licence, Remix/EXTRA permission) | done (README: both versions, prerequisites, dumps, credits) |
| 12 | One script (`build.cmd`): wizard, checks, the toolchain installed and pinned | done: fresh clones, `build.cmd -Yes`, the tools installed from the internet into an empty folder: Version A gives `rom_A` (through a PC crash: rerunning `build.cmd` went on from step 6; four missed pictures then led to the bake's own retries) and Version B gives `rom_B` (115 min, two melonDS). Round seven's B stopped mid-bake when its session ended; `build.cmd` again kept the 50 finished pictures and gave `rom_B`. The plan lists only what is missing (the Python packages are stamped too, 2026-12-18), and a finished build run again keeps its intro captures (the bake ROM leaves the pictures out, 2026-12-18) |
| 13 | Build time (owner, 2026-12-19: "reduce compile time as much as possible without changing final ROM bytes and overloading PC") | done on `dev` (see Build time): `rom_A` and `rom_B` unchanged; from fresh downloads the owner's PC builds A in 13 min and B in 22 min, the miniserver A in 27 min and B in 55 min (150 before) |
| 14 | The release at 60 pictures a second, on `dev` (owner, 2026-12-24) | done: both versions built from the commit's ZIP on two PCs, identical (top of this page) |
