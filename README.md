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
- **Seven more VS stages:** Meta Crystal, Duel Zone and Final Destination from the 1P mode, and Smash Remix's First
  Destination, Dinosaur Land, Bowser's Stadium (with its bombs) and Hyrule Temple.
- All items, and four-fighter matches on one console (one human and up to three CPUs).
- **Wireless multiplayer:** two to four Nintendo DS consoles play VS matches together over the DS's own local
  wireless (no access point), from VS Mode's HOST / JOIN. Every console must run the same ROM build.
- A stability campaign finished on 2026-10-26: every mode on every fighter, 30-minute soaks, 2-, 3- and 4-console
  wireless sessions and 50 rematch laps with no crash, freeze or desync.

Not yet finished:

- A clean one-script build of the current ROM (the 1.0 plan: [docs/RELEASE/RELEASE_PLAN.md](docs/RELEASE/RELEASE_PLAN.md)).
- Training mode, bonus-stage buttons, the ending scene and credits, the intro cinematic, and proper character unlocks.

Known compromises:

- The game targets 30 FPS instead of the original's 60. The DS CPU is anemic compared to the N64 and has no
  coprocessors or FPU to offload work to; the heaviest moments can still drop a few frames.
- Transition/loading screens are longer than on N64 (a couple of seconds of black between scenes) because of the DS's
  limited RAM and storage bandwidth.
- Known bugs are tracked in [docs/BUGS.md](docs/BUGS.md) and [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

Gameplay video is captured on melonDS because it is easier to record, but the game works on real Nintendo DS hardware
too.

## Quick start

```powershell
git clone https://github.com/rockenrooster/Smash64DS_Port.git Smash64DS_Port
# Install the Windows prerequisites listed below, then open PowerShell 7.
pwsh -NoProfile -File .\Smash64DS_Port\build.ps1 -Rom C:\path\to\baserom.us.z64
```

The script downloads pinned source dependencies, checks the ROM, regenerates the
required assets locally, and builds `smash64ds.nds`, the current P2 target.

> **Note:** `build.ps1` dates from September 2026 and predates the wireless, Smash Remix and stage work; it is being
> replaced by a one-script clean build for 1.0 ([the plan](docs/RELEASE/RELEASE_PLAN.md)). Until then it may fail
> or build an older ROM. If the build fails for you, please open an issue.

## Prerequisites

The one-command build currently targets Windows. Install devkitPro's `nds-dev`
group and set `DEVKITPRO` and `DEVKITARM`, then install Git, Python 3, CMake,
GNU Make, PowerShell 7, and Visual Studio C++ Build Tools with a Windows SDK.

These are the exact versions used for the reference build. Other versions may
work, but they may not reproduce the same ROM byte for byte.

| Component | Reference version |
| --- | --- |
| PowerShell | 7.6.3 |
| Git | 2.54.0 |
| Python | 3.10.11 |
| CMake | 4.3.3 |
| GNU Make | 4.4.1 |
| Visual Studio | Community 2026 18.7.4 |
| devkitARM | r67.1-1 |
| ARM GCC / binutils / newlib | 15.2.0 / 2.45.1-2 / 4.6.0.20260123-5 |
| devkitARM rules | 1.6.0-4 |
| libnds | 2.0.2-1 |
| calico | 1.2.0-1 |
| ndstool | 2.3.1-1 |
| devkitPro general-tools | 1.4.4-1 |
| Ninja | 1.12.1 |

The required ROM is the big-endian NTSC-U v1.0 release (`NALE`), exactly
16,777,216 bytes with SHA-1
`e2929e10fccc0aa84e5776227e798abc07cedabf`. Byte-swapped `.v64` and
little-endian `.n64` dumps are rejected.

## Expected output

The reference toolchain builds `smash64ds.nds`, and the script reports the
output's size and SHA-256 when it finishes. A byte-exact reference identity is
not pinned for the P2 ROM yet — the pinned identity in `DECOMP_PIN.txt` still
describes the frozen P1 artifact `smash64ds-battle-playable-hwtri.nds` — so
treat small differences as expected until the P2 ROM is formally released.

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

## Legal

You must supply your own legally obtained Super Smash Bros. cartridge dump.
Nintendo game assets, extracted archives, ROMs, and generated ROM-derived files
are deliberately excluded from this repository and ignored by Git. The build
creates them only on your computer.

Super Smash Bros., Nintendo 64, and Nintendo DS are trademarks of their
respective owners. This is an unofficial fan project and is not affiliated with
or endorsed by Nintendo or HAL Laboratory.
