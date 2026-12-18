# Smash 64 DS Port

![Mario vs. Fox on Dream Land — looping teaser](media/match-teaser.gif)

Super Smash Bros. for the Nintendo 64, running on the Nintendo DS. The game logic is the original's, reconstructed by
the [BattleShip](https://github.com/JRickey/BattleShip) project, with a Nintendo DS backend: a port, not a new
Smash-style game written from scratch.

You build the ROM yourself, on your Windows PC, from your own game dumps: one script, `build.cmd`, does everything.
This repository contains no Nintendo game files.

Please support me on Patreon to help me continue this project! (slow progress for now) https://www.patreon.com/cw/Rockenrooster

## Status (December 2026)

Working:

- Title screen and full menu navigation; the 1P campaign is playable start to finish.
- All twelve original fighters and all original stages.
- **17 more fighters**, built from your own ROM: Falco, Ganondorf, Wolf, Bowser, Marth, Roy, Wario, Peach, Crash,
  Lanky, Sheik, Sonic, Dedede and Mad Piano from [Smash Remix](https://github.com/JSsixtyfour/smashremix), and Meta
  Knight, Mr. Game & Watch and Snake from
  [Smash Remix Plus Extra](https://github.com/joaorb64/smashremix-plus-extra).
- **Ike and Palutena** in Version B (below).
- **Seven more VS stages:** Meta Crystal, Duel Zone and Final Destination from the 1P mode, and Smash Remix's First
  Destination, Dinosaur Land, Bowser's Stadium (with its bombs) and Hyrule Temple.
- All items, and four-fighter matches on one console (one human and up to three CPUs).
- **Wireless multiplayer:** two to four Nintendo DS consoles play VS matches together over the DS's own local
  wireless (no access point), from VS Mode's HOST / JOIN.
- A stability campaign finished on 2026-10-26: every mode on every fighter, 30-minute soaks, 2-, 3- and 4-console
  wireless sessions and 50 rematch laps with no crash, freeze or desync.

Not yet finished:

- Training mode, bonus-stage buttons, the ending scene and credits, the intro cinematic, and proper character unlocks.

Known compromises:

- The game targets 30 FPS instead of the original's 60. The DS CPU is anemic compared to the N64 and has no
  coprocessors or FPU to offload work to; the heaviest moments can still drop a few frames.
- Transition/loading screens are longer than on N64 (a couple of seconds of black between scenes) because of the DS's
  limited RAM and storage bandwidth.
- Known bugs are tracked in [docs/BUGS.md](docs/BUGS.md) and [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

Gameplay video is captured on melonDS because it is easier to record, but the game works on real Nintendo DS hardware
too.

## Two versions

| | Version A | Version B |
| --- | --- | --- |
| You need | Super Smash Bros. (N64) | Super Smash Bros. (N64), Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate |
| Fighters | the twelve originals and the 17 Smash Remix / Remix Plus Extra fighters | the same, plus Ike and Palutena |

Version B needs the two newer games because Ike's and Palutena's models, animations and sounds are made from them, on
your PC. Both versions build from the same folder: run `build.cmd` once with only the N64 ROM for Version A, and once
with all three dumps for Version B.

## How to build

### 1. Get your dumps

Dump the games from your own cartridges. The build checks each dump and stops, saying which one, if it is not the
right one.

| Game | What the build needs |
| --- | --- |
| Super Smash Bros. (N64) | The USA release, version 1.0, as a `.z64`, `.v64` or `.n64` file (16 MB). Other regions and revisions do not work. |
| Super Smash Bros. for Nintendo 3DS (Version B) | The USA cartridge as a **decrypted** `.3ds` or `.cci` image (GodMode9 makes one). |
| Super Smash Bros. Ultimate (Version B) | `data.arc` from the **base game, version 1.0.0**, without any update: the RomFS of your cartridge or eShop base title. An updated `data.arc` is refused. |

### 2. Get the project

Put it in a folder whose path has **no spaces**, such as `C:\Smash64DS`.

- With Git: `git clone --recurse-submodules https://github.com/rockenrooster/Smash64DS_Port.git C:\Smash64DS`
- Without Git: download the ZIP (the green **Code** button, then **Download ZIP**) and unpack it to `C:\Smash64DS`.
  The build fetches what the ZIP leaves out. Windows may ask whether to run a file that came from the internet:
  choose **Run**.

### 3. Run `build.cmd`

Double-click `build.cmd` in that folder. It:

1. asks for your dumps (a file window for each; for Version B, answer yes when it asks);
2. checks your PC and the dumps, lists everything it will download (about 300 MB the first time, up to 500 MB) and where it goes,
   and **waits for your yes**: nothing is downloaded or installed before it;
3. installs its own tools into `C:\Smash64DS-tools` (nothing else on your PC changes);
4. makes every game file from your dumps and builds the ROM.

That takes about an hour and a half for Version A and two hours for Version B on a fast PC, longer on a slower one.
While the 1P intro's fighter pictures render, two minimized melonDS windows open: leave them alone. You can use the
PC meanwhile. If you stop it (Ctrl+C, closing the window, a restart), run `build.cmd` again: it keeps what it
finished and goes on from there.

### 4. Play

The ROM is `builds\release-A\smash64ds.nds` (Version B: `builds\release-B\smash64ds.nds`). Play it in
[melonDS](https://melonds.kuribo64.net/), or copy it to a DS flashcart's SD card and start it as you would other
homebrew.

The build ends by checking the ROM against the reference ROM of its version. When it says it matches, it plays
wirelessly with everyone else's build of that version: consoles only connect when they run identical ROMs, so
Version A and Version B do not play together.

## What you need

- Windows 10 or 11, 64-bit, on a CPU with AVX2 and FMA (Intel since 2013, AMD since 2015).
- An internet connection for the first build.
- About 6 GB free for Version A (9 GB for Version B) on the project's drive, plus 3 GB on the system drive for the
  tools.
- Your dumps. Nothing else: `build.cmd` installs everything the build needs (below), pinned to the exact versions
  the reference ROMs were built with, and checks every download by its SHA-256.

| Tool | Version | From |
| --- | --- | --- |
| PowerShell (only if the PC has no PowerShell 7) | 7.6.11 | github.com/PowerShell |
| devkitPro: devkitARM, libnds, libfat, calico, ndstool (in MSYS2, with GNU Make) | devkitARM r67.1-1, libnds 2.0.2-1, calico 1.2.0-1 | pkg.devkitpro.org, repo.msys2.org |
| Python, with tkinter and the packages in [requirements.txt](scripts/release/requirements.txt) | 3.13.17 | nuget.org, python.org, PyPI |
| Git (only if the PC has no Git for Windows) | 2.54.0 | github.com/git-for-windows |
| The project's melonDS build, which renders the 1P intro's pictures (they are part of the ROM) | [melonds-aa8850cb](https://github.com/rockenrooster/Smash64DS_Port/releases/tag/melonds-aa8850cb) (with its source) | this project's Releases page |

## Troubleshooting

When the build stops, it says why in red and names the log to look at. Everything it writes is in
`builds\release-logs`; `build.log` there is what the window showed.

| Message | What to do |
| --- | --- |
| *this folder's path ... has spaces or non-ASCII characters* | Move the project to a short plain path such as `C:\Smash64DS` and run `build.cmd` there. |
| *SHA-1 ...; the build needs Super Smash Bros. (USA) v1.0* | Your N64 dump is another region or revision. Only the USA v1.0 cartridge works. |
| *is not a 3DS cartridge image* / *the game partition is encrypted* | Dump the 3DS cartridge again as a decrypted `.3ds`/`.cci` image (GodMode9). |
| *this data.arc has a compressed file table, so it is an updated archive* | Use the `data.arc` of the base game 1.0.0, without its update. |
| *the CPU lacks AVX2 or FMA* | This PC is too old for the build; any PC from 2015 or later works. |
| *the tools folder ... cannot be written, or its drive has no hard links* | Start it as `build.cmd -ToolsDir D:\Smash64DS-tools` with a folder on a plain NTFS drive (not a pooled or FAT drive). |
| *could not download ...* | Check the internet connection (or a firewall blocking the build's downloads), then run `build.cmd` again. |
| *the intro bake failed three times* | Run `build.cmd` again: it bakes only the missing pictures. |
| *Differs from the reference ROM* (at the end) | The ROM works, but it will not play wirelessly with other builds. Please open an issue with `builds\release-logs\build.log` attached. |

Antivirus software can slow the build down a lot (it checks every file the build writes); that is expected. For
anything else, open an issue on this repository with `build.log` and the log the message names.

## FAQ

**How do I update?** With Git, run `git pull --recurse-submodules` in the folder, then `build.cmd` again: it
reuses what is still valid (a code change makes it render the intro pictures again). With the ZIP, unpack the new
one into a new folder and run `build.cmd` there; the tools in `C:\Smash64DS-tools` are reused.

**How do I remove everything?** Delete the project folder and `C:\Smash64DS-tools`. Nothing else was installed.

**Does it change my dumps?** No. They are only read, and nothing is sent anywhere.

**Can I choose the options without the windows?** Yes: `build.cmd` takes them on the command line, for example
`build.cmd -Rom "C:\dumps\Super Smash Bros. (USA).z64" -Smash3DS "C:\dumps\Smash 3DS (USA).3ds" -UltimateArc
"C:\dumps\data.arc"`. The options:

| Option | |
| --- | --- |
| `-Rom` | your Super Smash Bros. (N64) ROM |
| `-Smash3DS`, `-UltimateArc` | Version B's dumps |
| `-MelonDS` | the project's melonDS build, if you have it already (otherwise it is downloaded) |
| `-ToolsDir` | where the tools go (default `C:\Smash64DS-tools`) |
| `-BakeSlots` | melonDS instances rendering the intro pictures at once (default 2; more is faster but heavier on the PC) |
| `-CheckOnly` | check the dumps and the PC, list what would be downloaded, and stop |
| `-Yes` | ask nothing: start after the checks |

## Reference ROMs

A build that matches these plays wirelessly with every other matching build of its version
([scripts/release/expected.json](scripts/release/expected.json)):

| Version | Size | SHA-256 |
| --- | --- | --- |
| A | 122,670,080 bytes | `00786f3c91b23f461c9048ad9359d50ed9f494e9e6849c42f65402275663440d` |
| B | 129,394,688 bytes | `881c42eb2554727f3c09c327f904d42f2716f143896702cf0d247f070206d057` |

## For developers

[PROJECT_GOAL.md](PROJECT_GOAL.md) is the product, fidelity, milestone and definition-of-done contract.
[docs/RELEASE/RELEASE_STATUS.md](docs/RELEASE/RELEASE_STATUS.md) describes how the release build works and what it
checks; `build.ps1` is the build itself (`build.cmd` starts it in PowerShell 7).

## Credits

- [BattleShip](https://github.com/JRickey/BattleShip), the Super Smash Bros. 64
  decompilation-based port that supplies the original game-code foundation.
- [ssb-decomp-re](https://github.com/VetriTheRetri/ssb-decomp-re), the pinned
  decompilation source used by the build.
- [Smash Remix](https://github.com/JSsixtyfour/smashremix) and
  [Smash Remix Plus Extra](https://github.com/joaorb64/smashremix-plus-extra), the sources of the added fighters
  and stages (git submodules, applied to your own ROM by the build).
- [Hydr8gon's sm64 Nintendo DS port](https://github.com/Hydr8gon/sm64), used as
  an architectural reference for Nintendo DS hosting.
- [libultraship](https://github.com/Kenix3/libultraship) and
  [Torch](https://github.com/HarbourMasters/Torch), used by BattleShip's asset
  extraction tools.
- [devkitPro](https://devkitpro.org/) and the libnds/calico contributors for the
  Nintendo DS toolchain and runtime libraries.
- [melonDS](https://melonds.kuribo64.net/) (GPL-3.0), whose timing-accurate build renders the 1P intro's fighter
  pictures.
- [ArcCross](https://github.com/Ploaj/ArcCross) by Ploaj, for the layout of Ultimate's `data.arc`, and
  [ssbh_data_py](https://github.com/ScanMountGoat/ssbh_data_py) by ScanMountGoat, which reads Ultimate's animations
  and skeletons.

## Licence

This project's own code and tools are under the MIT licence ([LICENSE](LICENSE)). What it includes from other projects
keeps its own terms: the decompilations and ports under `decomp/` (each folder's own licence, where it has one), Smash
Remix and Smash Remix Plus Extra (git submodules), and the code ported from them (`src/port/nds_p4_*.c`). Nintendo's
games and their data are not part of it: the build makes those files on your PC from your own dumps.

## Legal

You must supply your own legally obtained Super Smash Bros. cartridge dump, and for Version B your own dumps of
Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate.
Nintendo game assets, extracted archives, ROMs, and generated ROM-derived files
are deliberately excluded from this repository and ignored by Git. The build
creates them only on your computer.

Super Smash Bros., Nintendo 64, Nintendo DS, Nintendo 3DS and Nintendo Switch are
trademarks of their respective owners. This is an unofficial fan project and is
not affiliated with or endorsed by Nintendo, HAL Laboratory, Sora Ltd. or
Bandai Namco.
