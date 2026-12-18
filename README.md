# Smash 64 DS Port

![Mario vs. Fox on Dream Land — looping teaser](media/match-teaser.gif)

This project combines the original game logic reconstructed by the
[BattleShip](https://github.com/JRickey/BattleShip) project with a Nintendo DS
backend. The result is a playable Nintendo DS port rather than a new Smash-style
game written from scratch.

See [PROJECT_GOAL.md](PROJECT_GOAL.md) for the authoritative product, fidelity,
milestone, and definition-of-done contract.

Bring your own legally obtained North American Super Smash Bros. ROM; this
repository contains no Nintendo assets or ROM-derived data.

Please support me on Patreon to help me continue this project! (slow progress for now) https://www.patreon.com/cw/Rockenrooster

## Current status (2026-10-29)

Working today:

- Title screen and full menu navigation; the 1P campaign is playable start to finish.
- All twelve original fighters and all original stages.
- **17 fighters from [Smash Remix](https://github.com/JSsixtyfour/smashremix)**, built from your own ROM by the build:
  Falco, Ganondorf, Wolf, Bowser, Marth, Roy, Wario, Peach, Crash, Lanky, Sheik, Sonic, Dedede, Mad Piano, Meta
  Knight, Mr. Game & Watch and Snake.
- **Ike and Palutena** in Version B (below), rebuilt on your PC from your own Super Smash Bros. for Nintendo 3DS and
  Super Smash Bros. Ultimate dumps.
- **Seven more VS stages:** Meta Crystal, Duel Zone and Final Destination from the 1P mode, and Smash Remix's First
  Destination, Dinosaur Land, Bowser's Stadium (with its bombs) and Hyrule Temple.
- All items, and four-fighter matches on one console (one human and up to three CPUs).
- **Wireless multiplayer:** two to four Nintendo DS consoles play VS matches together over the DS's own local
  wireless (no access point), from VS Mode's HOST / JOIN. Every console must run the same ROM build.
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
| You need | your Super Smash Bros. (N64) ROM | the N64 ROM, Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate |
| Fighters | the twelve originals and 17 Smash Remix fighters | the same, plus Ike and Palutena |

Both are built on your PC by one script, `build.ps1`, which makes every game file the ROM needs from your own dumps.
Consoles play together over wireless only on identical ROMs, so the script checks your ROM against the reference ROM
of its version.

## Quick start

```bat
git clone --recurse-submodules https://github.com/rockenrooster/Smash64DS_Port.git C:\Smash64DS
C:\Smash64DS\build.cmd
```

Without Git, download the project's ZIP, unpack it to `C:\Smash64DS` and run `build.cmd` there: it fetches the rest
(Windows may ask whether to run a file that came from the internet: choose Run).
Or double-click `build.cmd`. It asks for your dumps (file windows), checks your PC, lists everything it will download
and install, and starts only after you say yes. Then it installs its own tools, makes every game file from your dumps
and builds the ROM: `builds\release-A\smash64ds.nds` (or `builds\release-B\...`). That takes about an hour for
Version A and two for Version B on a fast PC; two minimized melonDS windows open while the 1P intro's fighter
pictures render (`-BakeSlots` sets how many run at once: more is faster). Ctrl+C stops it, and
`build.cmd` continues where it stopped. The log is `builds\release-logs\build.log`.

The dumps can also be given on the command line, for example for Version B:

```bat
build.cmd -Rom "C:\dumps\Super Smash Bros. (USA).z64" ^
    -Smash3DS "C:\dumps\Super Smash Bros. for Nintendo 3DS (USA).3ds" -UltimateArc "C:\dumps\Ultimate\data.arc"
```

| Option | |
| --- | --- |
| `-Rom` | your Super Smash Bros. (N64) ROM |
| `-Smash3DS`, `-UltimateArc` | Version B's dumps (below) |
| `-MelonDS` | the project's melonDS build, if you have it already (otherwise it is downloaded) |
| `-ToolsDir` | where the tools go (default `C:\Smash64DS-tools`) |
| `-BakeSlots` | melonDS instances rendering the intro pictures at once (default 2) |
| `-CheckOnly` | check the dumps and the PC, list what would be downloaded, and stop |
| `-Yes` | ask nothing: start after the checks |

## What you need

- Windows 10 or 11, 64-bit, on a CPU with AVX2 and FMA (Intel since 2013, AMD since 2015).
- An internet connection for the first build, and about 6 GB free for Version A (9 GB for Version B) where you
  cloned the project, plus 3 GB on the system drive for the tools.
- The project in a folder whose path has no spaces, such as `C:\Smash64DS`.
- Your dumps (below). Nothing else: `build.cmd` installs what the build needs into `C:\Smash64DS-tools`, pinned to
  the exact versions the reference ROM was built with, and checks every download by its SHA-256. It changes
  nothing else on your PC; delete that folder to remove the tools.

  | Tool | Version | From |
  | --- | --- | --- |
  | PowerShell (only if the PC has no PowerShell 7) | 7.6.11 | github.com/PowerShell |
  | devkitPro: devkitARM, libnds, libfat, calico, ndstool (in MSYS2, with GNU Make) | devkitARM r67.1-1, libnds 2.0.2-1, calico 1.2.0-1 | pkg.devkitpro.org, repo.msys2.org |
  | Python, and the packages in [requirements.txt](scripts/release/requirements.txt) | 3.13.17 | nuget.org, PyPI |
  | Git (only if the PC has none) | 2.54.0 | github.com/git-for-windows |
  | The project's melonDS build, which renders the 1P intro's pictures (they are part of the ROM) | see [pins.json](scripts/release/pins.json) | this project's Releases page |

## Your dumps

| Game | What the script takes | What it checks |
| --- | --- | --- |
| Super Smash Bros. (N64) | the USA v1.0 cartridge (`NALE`), `.z64`, `.v64` or `.n64` | SHA-1 `e2929e10fccc0aa84e5776227e798abc07cedabf` |
| Super Smash Bros. for Nintendo 3DS (Version B) | the USA cartridge as a decrypted `.3ds`/`.cci` image (GodMode9 makes one) | program ID `00040000000EDF00`, then every file made from it |
| Super Smash Bros. Ultimate (Version B) | `data.arc` from the base game's RomFS, version 1.0.0 (cartridge or eShop base title, no update) | the 1.0.0 layout, then every file made from it |

Every file the script makes from your dumps is checked against the SHA-256 the reference build recorded, and the
script stops, naming the file, when one differs.

## Expected output

The script ends with the ROM's size, SHA-256 and wireless build id, and says whether it matches its version's
reference ([scripts/release/expected.json](scripts/release/expected.json)):

| Version | Size | SHA-256 |
| --- | --- | --- |
| A | 122,670,080 bytes | `4b4c8c63677d152e653c01417b43647f3d5b320cee57025b4f5819a7bda51774` |
| B | 129,394,688 bytes | `56076fad939aa352f84834586d53c2659576133863ff6769d9358608057faf4e` |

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
