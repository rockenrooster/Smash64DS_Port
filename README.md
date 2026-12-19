# Smash 64 DS Port

![Mario vs. Fox on Dream Land — looping teaser](media/match-teaser.gif)

Super Smash Bros. for the Nintendo 64, running on the Nintendo DS. The game logic is the original's, reconstructed by
the [BattleShip](https://github.com/JRickey/BattleShip) project, with a Nintendo DS renderer, sound and storage
underneath: a port, not a new Smash-style game written from scratch. On top of the original it adds 17 fighters from
[Smash Remix](https://github.com/JSsixtyfour/smashremix) and
[Smash Remix Plus Extra](https://github.com/joaorb64/smashremix-plus-extra), seven more VS stages, Ike and Palutena
(Version B), and wireless play for up to four DS consoles.

You build the ROM yourself, on a Windows PC, from your own game dumps: one script, `build.cmd`, does everything.
This repository contains no Nintendo game files.

[Watch a full match (MP4)](media/match-full.mp4) · [How to build](#how-to-build) · [Controls](#controls) ·
[Unlocking everything](#unlocking-everything) · [Troubleshooting](#troubleshooting)

Please support me on Patreon to help me continue this project! (slow progress for now) https://www.patreon.com/cw/Rockenrooster

## What's in the game

### Fighters

| | Fighters |
| --- | --- |
| **The original twelve** | Mario, Donkey Kong, Link, Samus, Yoshi, Kirby, Fox and Pikachu, with Luigi, Ness, Captain Falcon and Jigglypuff to unlock as on the N64 |
| **From Smash Remix** | Falco, Ganondorf, Wolf, Bowser, Marth, Roy, Wario, Peach, Crash, Lanky Kong, Sheik, Sonic, King Dedede and Mad Piano |
| **From Smash Remix Plus Extra** | Meta Knight, Mr. Game & Watch and Snake |
| **Also playable** | Metal Mario |
| **Version B only** | Ike and Palutena |

That makes 30 fighters in Version A and 32 in Version B. The new ones unlock as you play
([how](#unlocking-everything)), or all at once with a button press.

### Stages

- **The nine original VS stages:** Peach's Castle, Congo Jungle, Hyrule Castle, Planet Zebes, Yoshi's Island, Dream
  Land, Sector Z, Saffron City and Mushroom Kingdom.
- **Seven more for VS:** Meta Crystal, Duel Zone and Final Destination from the 1P Game, and Smash Remix's First
  Destination, Dinosaur Land, Bowser's Stadium (with its bombs) and Hyrule Temple.
- **Every 1P Game stage,** and Break the Targets and Board the Platforms for every fighter.

### Modes

- **1P Game,** start to finish with any fighter: every stage and boss, the bonus stages, Race to the Finish, the ending
  and the staff roll, at all five difficulty levels, with continues.
- **VS Mode:** up to four fighters on one console (you and up to three CPU players), free-for-all or teams, time or
  stock, with every item and the Item Switch.
- **Wireless VS:** two to four DS consoles play together over the DS's own local wireless, no access point needed:
  one player on each console, CPU players in the empty slots. In VS Mode, one console chooses HOST and the others
  JOIN.
- **Training Mode** and **Bonus Practice** with every fighter.
- **Data:** Characters, VS Record (counting every fighter) and Sound Test. **Options** and Backup Clear too.
- **Saves:** unlocks, records and options are saved, as on the cartridge ([where](#saving)).

## Project status (December 2026)

The game is complete apart from three pieces of the original's presentation: the opening movie (the game starts at the
title screen), the attract demo the title shows when left alone, and How to Play.

Before release, a stability campaign (October 2026) ran every mode with every fighter, 30-minute four-fighter matches
with every item on, wireless sessions of two, three and four consoles, and 50 rematches in a row, with no crash, freeze
or desync.

Compromises the DS forces:

- **30 FPS** instead of the N64's 60. The DS's CPU is far weaker than the N64's and has no floating-point unit; the
  busiest moments can still drop a frame or two.
- **A digital stick:** the D-pad is either off or fully pressed, so there is no walking (see [Controls](#controls)).
- **Scene changes** take a little longer than on the N64, and longer still from a slow SD card.

Known bugs (the owner's list is [docs/BUGS.md](docs/BUGS.md); technical notes are in
[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)):

- The character select's 3D fighter preview appears a moment after the cursor reaches a fighter.
- Sounds in the character and stage selects lag a little, and hit sounds can crackle in busy matches.
- Saffron City's garage door never closes.

Gameplay video is recorded in melonDS because it is easier to capture, but the game runs on real Nintendo DS hardware
too.

## Controls

| DS | N64 | What it does |
| --- | --- | --- |
| D-pad | Control stick | Move; up jumps |
| A | A | Attack |
| B | B | Special move |
| X or Y | C buttons | Jump |
| L | Z | Shield (left or right while shielding rolls); A while shielding grabs |
| R | R | Grab |
| Select | L | Taunt |
| Start | Start | Pause |

The D-pad is a digital stick: a direction is either off or fully pressed. Left and right dash (there is no walking
button), up jumps, and a direction with A at the same moment is a smash attack.

## Two versions

| | Version A | Version B |
| --- | --- | --- |
| You need | Super Smash Bros. (N64) | Super Smash Bros. (N64), Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate |
| Fighters | the original twelve, Metal Mario and the 17 Smash Remix / Remix Plus Extra fighters | the same, plus Ike and Palutena |

Version B needs the two newer games because Ike's and Palutena's models, animations and sounds are made from them, on
your PC. Both versions build from the same folder: run `build.cmd` once with only the N64 ROM for Version A, and once
with all three dumps for Version B. The two versions do not play wirelessly with each other.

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
2. checks your PC and the dumps, lists everything it will download (about 300 MB the first time, up to 500 MB) and
   where it goes, and **waits for your yes**: nothing is downloaded or installed before it;
3. installs its own tools into `C:\Smash64DS-tools` (nothing else on your PC changes);
4. makes every game file from your dumps and builds the ROM.

That takes about an hour and a half for Version A and two hours for Version B on a fast PC, longer on a slower one.
While the 1P Game's intro pictures render, two minimized melonDS windows open: leave them alone. You can use the PC
meanwhile. If you stop it (Ctrl+C, closing the window, a restart), run `build.cmd` again: it keeps what it finished
and goes on from there.

### 4. Play

The ROM is `builds\release-A\smash64ds.nds` (Version B: `builds\release-B\smash64ds.nds`). Play it in
[melonDS](https://melonds.kuribo64.net/), or copy it to a DS flashcart's SD card and start it as you would other
homebrew.

The build ends by checking the ROM against the reference ROM of its version. When it says it matches, it plays
wirelessly with everyone else's build of that version: consoles only connect when they run identical ROMs.

#### Saving

The game saves into files at the root of the SD card. On a flashcart that just works. In melonDS, turn on DLDI
(**Config > Emu settings > DLDI > Enable DLDI**) so the game has an SD card to save to; without it, the game plays but
forgets your unlocks and records when you close it.

#### Wireless in melonDS

melonDS can run several consoles on one PC: **System > Multiplayer > Launch new instance** opens another window. Load
the same ROM in each, then HOST in one and JOIN in the others.

## Unlocking everything

New fighters and stages unlock by playing, as on the N64. When you meet a fighter's condition, they usually appear as
a challenger: beat them to unlock them. The rows marked *at once* unlock as soon as the condition is met.

Rather have everything now? Press **Select** on the **VS Options** screen: every fighter and stage unlocks (and stays
unlocked in your save). In a wireless room, the host's unlocks count for everyone.

| Fighter | How |
| --- | --- |
| Luigi, Ness, Captain Falcon, Jigglypuff | As on the N64 |
| Metal Mario | Clear the Metal Mario stage of the 1P Game as Luigi (*at once*) |
| Peach | Clear the 1P Game as Mario without losing a life (*at once*) |
| Bowser | Once you have Peach: clear the 1P Game as Mario or Luigi on Normal or harder |
| Wario | Clear the 1P Game as Bowser on Normal or harder |
| Mad Piano | Clear the 1P Game as Luigi |
| Falco | Clear the 1P Game as Fox on Normal or harder |
| Wolf | Once you have Falco: clear the 1P Game as Fox on Hard or harder without continuing |
| Ganondorf | Clear the 1P Game as Link on Normal or harder |
| Sheik | As Link, break all the targets and board all the platforms |
| Marth | Clear the 1P Game on Hard or harder without continuing |
| Roy | Once you have Marth: clear the 1P Game on Very Hard |
| Lanky Kong | Clear the 1P Game as Donkey Kong on Normal or harder |
| Crash | Clear the 1P Game with 20 seconds or more left in Race to the Finish |
| Sonic | Clear the 1P Game in under 11 minutes |
| King Dedede | Clear the 1P Game as Kirby on Normal or harder |
| Meta Knight | Once you have King Dedede: clear the 1P Game as Kirby on Hard or harder without continuing |
| Mr. Game & Watch | Clear the 1P Game with each of the original twelve |
| Snake | Clear the 1P Game on Normal or harder with one stock, without continuing |
| Ike (Version B) | Once you have Marth and Roy: clear the 1P Game on Very Hard without continuing |
| Palutena (Version B) | Break all the targets with each of the original twelve |

| Stage | How |
| --- | --- |
| Mushroom Kingdom | As on the N64 |
| Meta Crystal | Comes with Metal Mario |
| Bowser's Stadium | Comes with Bowser |
| Hyrule Temple | Comes once you have both Ganondorf and Sheik |
| Final Destination | Clear the 1P Game on Hard or harder (*at once*) |
| First Destination | Clear the 1P Game on Very Hard (*at once*) |
| Duel Zone | Clear the Fighting Polygon Team stage without losing a life (*at once*) |
| Dinosaur Land | Clear the 1P Game as Yoshi (*at once*) |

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
| The project's melonDS build, which renders the 1P Game's intro pictures (they are part of the ROM) | [melonds-aa8850cb](https://github.com/rockenrooster/Smash64DS_Port/releases/tag/melonds-aa8850cb) (with its source) | this project's Releases page |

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

**Where are my saves?** In files at the root of the SD card (in melonDS, inside its SD card image). Copy them along
with the ROM to keep your unlocks and records.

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
checks; `build.ps1` is the build itself (`build.cmd` starts it in PowerShell 7). Each phase keeps its own status file:
wireless play in [docs/P3_Multiplayer](docs/P3_Multiplayer/P3_STATUS.md), the Smash Remix fighters in
[docs/P4](docs/P4/P4_STATUS.md) and stages in [docs/P5](docs/P5/P5_STATUS.md), Ike and Palutena in
[docs/P6](docs/P6/P6_STATUS.md), unlocks, saves and the 1P, bonus and Training work in
[docs/P7](docs/P7/P7_STATUS.md), and stability, RAM and speed in [docs/P8](docs/P8/P8_STATUS.md), with its results in
[docs/STABILITY_AUDIT.md](docs/STABILITY_AUDIT.md).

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
- [melonDS](https://melonds.kuribo64.net/) (GPL-3.0), whose timing-accurate build renders the 1P Game's intro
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
