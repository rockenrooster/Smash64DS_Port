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
| Smash 3DS | **missing.** Azahar last loaded `D:\Games\3DS\Super Smash Bros. for Nintendo 3DS (USA) (En,Fr,Es) (Rev 7).cci`; that folder is gone | asked the owner |

## Version A: what a fresh checkout lacks (discovery build 2026-12-17)

| Input | Today | Release step |
|---|---|---|
| `decomp/BattleShip-main/BattleShip_o2r` (2,159 files) | Torch (CMake, MSVC, vcpkg) | Python: `remix_rom.py` writes the 2,132 relocs (proved identical to Torch); the 26 audio/particle files are BLOB containers of ROM ranges in BattleShip's `yamls/us/{audio,particles}.yml`; `version` is `01` + the ROM header's CRC1, little-endian |
| `decomp/.../decomp/assets/us/relocData` (3,130 files) | splat, then `extract-battleship-relocdata.py` | `relocData.bin` is ROM `0x1AC870`-`0xAC7340`; cut it directly, then the same extractor |
| `decomp/.../decomp/src/credits/*.credits.{encoded,metadata}` | the decomp's `tools/creditsTextConverter.py` | run it in the script |
| `assets/audio/bgm_*_ima.bin` (47) and `fgm_phase_pack_ima.bin` | old `build.ps1` step 5 | run the same renderers in the script |
| `builds/p4-staging/extra-96621af` | `scripts/p4/stage_extra.py` by hand | run it in the script |
| `assets/intro/*.s1i` (432) | melonDS bake by hand (R3); a wildcard, so a clean build silently ships none | open |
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

## Cursor

| # | Item | State |
|---|---|---|
| 1 | Version A ROM assets from the ROM in Python (O2R, relocData, credits) | next |
| 2 | Audio renders and Remix/EXTRA staging as script steps | |
| 3 | Intro stills without a hand-run bake (R3) | |
| 4 | Version A builds from a fresh worktree; NitroFS list matches the play ROM's minus Ike/Palutena | |
| 5 | ROM-derived tracked files become build outputs (R2); leak audit | |
| 6 | Ultimate `data.arc` reader; Ike's clips and sounds from the dump | |
| 7 | Palutena's clips, sounds and masks from the dump | |
| 8 | Smash 3DS reader; Palutena's look from the dump (needs the dump) | blocked: no 3DS dump on this PC |
| 9 | New `build.ps1` (A and B), pinned toolchain and Python packages | |
| 10 | Proof: two clean builds per version, identical hashes, boot check | |
| 11 | README, credits, owner actions list (licence, Remix/EXTRA permission) | |
