<h1 align="center">Smash 64 DS Port</h1>

<p align="center">
  <img src="media/match-teaser.gif" alt="Mario vs. Fox on Dream Land, running on a Nintendo DS" width="512">
</p>

<p align="center">
  <b>Super Smash Bros. for the N64, on the Nintendo DS.</b><br>
  The actual N64 game, ported to the DS from its decompiled code: not a remake.<br>
  17 extra fighters from the Smash Remix mods, more stages, and wireless battles for up to four players.
</p>

<p align="center">
  <img alt="Runs on Nintendo DS and melonDS" src="https://img.shields.io/badge/runs_on-Nintendo_DS_%7C_melonDS-e60012">
  <img alt="30 fighters, 32 in Version B" src="https://img.shields.io/badge/fighters-30_%7C_32_in_Version_B-f39c12">
  <img alt="1 to 4 players" src="https://img.shields.io/badge/players-1--4,_wireless-2f80ed">
  <img alt="MIT licence" src="https://img.shields.io/badge/licence-MIT-3c9d5d">
</p>

<p align="center">
  <a href="#build-the-game"><b>Build the game</b></a> ·
  <a href="#new-fighters">New fighters</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#playing-together">Play together</a> ·
  <a href="media/match-full.mp4">Watch a full match</a>
</p>

> **There is no ROM to download here.** You make the game yourself, from your own copy of Super Smash Bros. A script
> does all the work on a Windows PC: from about 15 minutes on a fast PC to a few hours on an older one.
> [How to build it](#build-the-game)

Please support me on Patreon to help me continue this project! (slow progress for now) https://www.patreon.com/cw/Rockenrooster

## New fighters

All 20 fighters this port adds, Metal Mario included, as the character select shows them, two to a card:

<table>
  <tr>
    <td align="center" width="20%"><img src="media/showcase/card-falco-wolf.png" alt="Falco and Wolf" width="100%"><br><sub>Falco, Wolf</sub></td>
    <td align="center" width="20%"><img src="media/showcase/card-marth-roy.png" alt="Marth and Roy" width="100%"><br><sub>Marth, Roy</sub></td>
    <td align="center" width="20%"><img src="media/showcase/card-bowser-peach.png" alt="Bowser and Peach" width="100%"><br><sub>Bowser, Peach</sub></td>
    <td align="center" width="20%"><img src="media/showcase/card-sonic-snake.png" alt="Sonic and Snake" width="100%"><br><sub>Sonic, Snake</sub></td>
    <td align="center" width="20%"><img src="media/showcase/card-metaknight-dedede.png" alt="Meta Knight and King Dedede" width="100%"><br><sub>Meta Knight, King Dedede</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="media/showcase/card-ganondorf-sheik.png" alt="Ganondorf and Sheik" width="100%"><br><sub>Ganondorf, Sheik</sub></td>
    <td align="center"><img src="media/showcase/card-wario-lanky.png" alt="Wario and Lanky Kong" width="100%"><br><sub>Wario, Lanky Kong</sub></td>
    <td align="center"><img src="media/showcase/card-crash-gameandwatch.png" alt="Crash and Mr. Game &amp; Watch" width="100%"><br><sub>Crash, Mr. Game &amp; Watch</sub></td>
    <td align="center"><img src="media/showcase/card-madpiano-metalmario.png" alt="Mad Piano and Metal Mario" width="100%"><br><sub>Mad Piano, Metal Mario</sub></td>
    <td align="center"><img src="media/showcase/card-ike-palutena.png" alt="Ike and Palutena" width="100%"><br><sub>Ike, Palutena (Version B)</sub></td>
  </tr>
</table>

## At a glance

- **Plays on:** a Nintendo DS or DS Lite with a flashcart, or the melonDS emulator on a PC.
- **Fighters:** 30, or 32 in the optional Version B (which adds Ike and Palutena).
- **Stages:** 16 for VS battles, plus the whole 1P Game.
- **Players:** you and up to 3 CPUs on one DS, or 2 to 4 players over wireless, each with their own DS.
- **You need:** a Windows PC and your own copy of Super Smash Bros. for the N64. (Version B also needs Smash 3DS and
  Smash Ultimate.)

## What's new

**End of December 2026**

- **A rare freeze is gone:** a shield that was hit again while it was still going up could stop the game for good. The
  last version had this fault, too.
- **Drawn as on the N64:** Captain Falcon's car, Jigglypuff's Sing (its notes were missing), PK Fire, Starmie's stars,
  Thunder Shock, Kirby's warp star and Final Cutter, capsules, Chansey's egg and the ships behind Sector Z. Bombs and
  the hammer flash before their time is up.
- **Bones:** every fighter shows his skeleton when electricity hits him, the added ones too. Only Mario and Fox did.
  Mr. Game & Watch and Meta Knight have none.
- **Throws and shots:** a caught fighter hangs right in the hand, and up to 32 shots fly at once. It was 10.
- **Stages:** Dream Land's water flows again, Whispy makes his faces, and the Koopas, lamps and whirls of five more
  stages move, which stood still in the last version. Nobody falls through a rising platform any more, and Sector Z's
  Arwing keeps to its path.
- **Sound:** the crowd shouts every fighter's own name, and busy fights crackle less.
- **If the DS stops its 3D chip,** the match goes on with its sound and the lower screen, and the game tries to wake
  the chip up. So far this is tested in the emulator only.

**December 2026**

- **60 frames per second:** matches run as smoothly as on the N64, also with four players. The version before showed 30.
- **Quicker menus:** the character and stage selects show their 3D models as soon as the cursor stops.
- **Closer to the N64:** fighters have shadows and stand level on slopes, moves flash and glow, hard hits throw sparks,
  PK Thunder and Thunder Jolt have their real shape, broken crates fly apart, 18 missing sounds are back, Ness's bat
  sends shots back, Koffing's gas hurts all around it, and many smaller differences are gone.
- **The lower screen** shows the stage behind the timer and the damage. It used to be black.
- **Wireless:** your buttons act sooner, and a lost packet no longer holds up the match. So far this is tested in the
  emulator only.
- **Safer loading:** the files a match loads are checked, and read again if the card delivered one damaged.
- **Palutena** (Version B) gets up from a ledge again. Her Explosive Flame is 10% bigger, and her second jump goes 10%
  higher.

## Build the game

You make the game on your own PC, from your own game files. You need a 64-bit Windows 10 or 11 PC (most from 2015 or
later work), an internet connection the first time, and the game files below.

### Choose a version

| | **Version A** (recommended) | **Version B** (optional, experimental) |
| --- | --- | --- |
| **Fighters** | 30 | 32: adds Ike and Palutena |
| **Game files** | Super Smash Bros. (N64) | Super Smash Bros. (N64), Smash 3DS and Smash Ultimate |
| **Build time** | 15 minutes to over an hour | 25 minutes to a few hours |
| **Free disk space** | 9 GB | 12 GB |

**Not sure? Choose Version A.** Version B is experimental: Ike and Palutena are newer and may still have rough edges.
Build times depend a lot on your PC. Versions A and B cannot play wirelessly with each other.

### Your game files

Copy them from games you own. The build checks each one and tells you if it is not the right one.

| Game | For | Which file | Size |
| --- | --- | --- | --- |
| **Super Smash Bros.** (N64) | A and B | USA, version 1.0 (`.z64`, `.v64` or `.n64`) | 16 MB |
| **Super Smash Bros. for Nintendo 3DS** | B only | USA cartridge, decrypted (`.3ds` or `.cci`; GodMode9 can make one) | 2 GB or less |
| **Super Smash Bros. Ultimate** | B only | `data.arc` from version 1.0.0, with no update installed | 13.4 GB |

### Steps

1. **Download.** Click the green **Code** button at the top of this page, then **Download ZIP**. Unzip it to a folder
   with no spaces in its path, such as `C:\Smash64DS`.
2. **Start.** Double-click **`build.cmd`** in that folder (if Windows asks, choose **Run**). Pick your N64 game file.
   Press **Enter** for Version A, or type **y** and press Enter for Version B and pick your 3DS and Ultimate files.
   Then press **Enter** at *Start?*
3. **Wait.** You can keep using your PC. Two melonDS windows open minimized for a while: leave them alone. If the
   build stops, run `build.cmd` again and it carries on where it left off.
4. **Play.** Your game is `builds\release-A\smash64ds.nds` (118 MB), or `builds\release-B\smash64ds.nds` (125 MB) for
   Version B. Copy it to a DS flashcart, or open it in [melonDS](https://melonds.kuribo64.net/): turn on **Config >
   Emu settings > DLDI > Enable DLDI** first, so the game can save.

At the end the build should say your game **matches**: it is identical to everyone else's, so it can play wirelessly
with other copies of the same version.

<details>
<summary>More about the build</summary>

- The first time, it downloads 300 to 500 MB of tools into `C:\Smash64DS-tools`, and nothing anywhere else. It shows
  the list first and waits for your OK.
- It only reads your game files: it never changes them or sends them anywhere.
- Using Git? `git clone --recurse-submodules https://github.com/rockenrooster/Smash64DS_Port.git C:\Smash64DS`, then
  run `build.cmd`.
- If it stops with a red message, see [If the build stops](#if-the-build-stops).

</details>

## Controls

| DS button | Does |
| --- | --- |
| **D-pad** | Move. Up jumps. |
| **A** | Attack |
| **B** | Special move |
| **X** or **Y** | Jump |
| **L** | Shield. While shielding, left or right rolls, and A grabs. |
| **R** | Grab |
| **Select** | Taunt |
| **Start** | Pause |

**Tips:** the D-pad has no half-press, so left and right always dash (there is no walking). For a smash attack,
press a direction and A at the same time.

**Frame rate:** press **Select** once on the title screen, and the lower screen shows the frame rate and the speed of
your SD card. Press it again to hide them. They are off each time you start the game.

## Playing together

- Everyone needs their own DS (or melonDS window) running the **same version** of the game. Version A and Version B
  cannot play together.
- In **VS Mode**, one player picks **HOST** and the others pick **JOIN**. CPU players can fill the empty spots.
- It uses the DS's own local wireless, so everyone plays in the same room. There is no online play.
- The host's unlocked fighters and stages count for everyone in the room.
- **In melonDS:** open more windows with **System > Multiplayer > Launch new instance**, load the same game in each,
  then HOST in one and JOIN in the others.

If you cannot connect, check that everyone's build said it **matches** at the end.

## What's in the game

### Fighters

| | Fighters |
| --- | --- |
| **The original twelve** | Mario, Donkey Kong, Link, Samus, Yoshi, Kirby, Fox and Pikachu, plus Luigi, Ness, Captain Falcon and Jigglypuff to unlock, as on the N64 |
| **From Smash Remix** | Falco, Ganondorf, Wolf, Bowser, Marth, Roy, Wario, Peach, Crash, Lanky Kong, Sheik, Sonic, King Dedede and Mad Piano |
| **From Smash Remix Plus Extra** | Meta Knight, Mr. Game & Watch and Snake |
| **Also playable** | Metal Mario |
| **Version B only** | Ike and Palutena |

### Stages

- **The nine N64 stages:** Peach's Castle, Congo Jungle, Hyrule Castle, Planet Zebes, Yoshi's Island, Dream Land,
  Sector Z, Saffron City and Mushroom Kingdom.
- **Seven more:** Meta Crystal, Duel Zone and Final Destination (from the 1P Game), and First Destination, Dinosaur
  Land, Bowser's Stadium and Hyrule Temple (from Smash Remix).
- **The whole 1P Game,** plus Break the Targets and Board the Platforms for every fighter.

### Modes

- **1P Game** with any fighter, all the way through: every stage and boss, the bonus stages, the ending and the
  credits, on all five difficulty levels.
- **VS Mode:** up to four fighters on one DS (you and up to three CPUs), free-for-all or teams, time or stock, with
  every item.
- **Wireless VS:** 2 to 4 players, each on their own DS ([how](#playing-together)).
- **Training Mode** and **Bonus Practice** with every fighter.
- **Data** (VS Record, Sound Test), **Options**, and saving of your unlocks, records and settings.

### Unlocking fighters and stages

New fighters and stages unlock as you play, like on the N64. Meet a fighter's challenge and they show up to fight you:
beat them to unlock them.

**Want everything right away?** Press **Select** on the **VS Options** screen. Every fighter and stage unlocks, and
your save keeps them.

<details>
<summary>How to unlock each fighter and stage (spoilers)</summary>

"At once" means it unlocks straight away, with no fight.

| Fighter | How to unlock |
| --- | --- |
| Luigi, Ness, Captain Falcon, Jigglypuff | As on the N64 |
| Metal Mario | Beat the Metal Mario stage of the 1P Game as Luigi (at once) |
| Peach | Beat the 1P Game as Mario without losing a life (at once) |
| Bowser | After Peach: beat the 1P Game as Mario or Luigi on Normal or harder |
| Wario | Beat the 1P Game as Bowser on Normal or harder |
| Mad Piano | Beat the 1P Game as Luigi |
| Falco | Beat the 1P Game as Fox on Normal or harder |
| Wolf | After Falco: beat the 1P Game as Fox on Hard or harder without continuing |
| Ganondorf | Beat the 1P Game as Link on Normal or harder |
| Sheik | As Link, break all the targets and board all the platforms |
| Marth | Beat the 1P Game on Hard or harder without continuing |
| Roy | After Marth: beat the 1P Game on Very Hard |
| Lanky Kong | Beat the 1P Game as Donkey Kong on Normal or harder |
| Crash | Beat the 1P Game with 20 seconds or more left in Race to the Finish |
| Sonic | Beat the 1P Game in under 11 minutes |
| King Dedede | Beat the 1P Game as Kirby on Normal or harder |
| Meta Knight | After King Dedede: beat the 1P Game as Kirby on Hard or harder without continuing |
| Mr. Game & Watch | Beat the 1P Game with each of the original twelve |
| Snake | Beat the 1P Game on Normal or harder with one life and without continuing |
| Ike (Version B) | After Marth and Roy: beat the 1P Game on Very Hard without continuing |
| Palutena (Version B) | Break all the targets with each of the original twelve |

| Stage | How to unlock |
| --- | --- |
| Mushroom Kingdom | As on the N64 |
| Meta Crystal | Comes with Metal Mario |
| Bowser's Stadium | Comes with Bowser |
| Hyrule Temple | Comes once you have both Ganondorf and Sheik |
| Final Destination | Beat the 1P Game on Hard or harder (at once) |
| First Destination | Beat the 1P Game on Very Hard (at once) |
| Duel Zone | Beat the Fighting Polygon Team stage without losing a life (at once) |
| Dinosaur Land | Beat the 1P Game as Yoshi (at once) |

</details>

## What's not finished yet

- **Missing:** the opening movie (the game starts at the title screen), the demo the title screen plays when you
  leave it alone, How to Play, and the Characters screen under Data (the row is there but does not open).
- **Not every moment runs at 60 frames per second.** Matches do, as on the N64, also with four players. The DS is much
  less powerful, though, and in the busiest moments a picture can stay a little longer.
- **Loading** between screens takes a little longer than on the N64, and longer still from a slow SD card.
- **Known bugs:** menu sounds on the character and stage selects lag a little; hit sounds can crackle in busy
  matches. The full list is in [docs/BUGS.md](docs/BUGS.md).
- **One report is still open:** on a DSi, the version of December 18 crashed in Break the Targets with some fighters.
  We could not make it happen here. If you see a crash, please open an issue: say which console and card you use and
  what you played, and add a photo of both screens.

It is stable: before release, every mode was played with every fighter, including 30-minute four-player matches with
every item and wireless sessions of two, three and four consoles, with no crash or freeze.

## FAQ

**Which version should I build?**
Version A, unless you want Ike and Palutena and have the 3DS and Ultimate games too. Version B is experimental.

**Why can't I just download the game?**
It is made from Nintendo's game, which cannot be shared. Instead, the build makes it on your PC from your own copy.
This project contains no Nintendo files.

**Does it work on a real DS?**
Yes, from a flashcart on a DS or DS Lite. The videos here are recorded in melonDS only because it is easier.

**Can I play online?**
No. Wireless play is local, like other DS games: everyone in the same room, 2 to 4 players.

**Where are my saves?**
In files at the top of the SD card (in melonDS, inside its SD card). To keep your progress, keep them with the game.

**How do I update?**
Download the new ZIP, unzip it into a new folder and run `build.cmd` there. The tools it installed are reused, so
it downloads less. (With Git: `git pull --recurse-submodules`, then run `build.cmd` again.)

**How do I remove it all?**
Delete the project folder and `C:\Smash64DS-tools`. Nothing else was installed.

**Does the build change or upload my game files?**
No. It only reads them, and nothing is sent anywhere.

## If the build stops

When something goes wrong, the build stops and says why in red. Find the message here:

| The build says | What to do |
| --- | --- |
| *this folder's path ... has spaces or non-ASCII characters* | Move the project to a simple folder such as `C:\Smash64DS` and run `build.cmd` from there. |
| *SHA-1 ...; the build needs Super Smash Bros. (USA) v1.0* | Your N64 file is from another region or version. Only the USA version 1.0 works. |
| *is not a 3DS cartridge image* or *the game partition is encrypted* | Copy your 3DS game again as a decrypted `.3ds` or `.cci` file (GodMode9 can do this). |
| *this data.arc has a compressed file table, so it is an updated archive* | Use the `data.arc` from Smash Ultimate version 1.0.0, with no update installed. |
| *the CPU lacks AVX2 or FMA* | This PC's processor is too old for the build. Try another PC. |
| *the tools folder ... cannot be written, or its drive has no hard links* | Run `build.cmd -ToolsDir D:\Smash64DS-tools`, with a folder on a normal internal drive. |
| *could not download ...* | Check your internet connection (or your firewall), then run `build.cmd` again. |
| *the intro bake failed three times* | Run `build.cmd` again. It only redoes what is missing. |
| *Differs from the reference ROM* (at the end) | Your game works, but it will not play wirelessly with other people's. Please open an issue and attach `builds\release-logs\build.log`. |

Antivirus software can make the build much slower; that is normal. For anything else, open an issue on this page and
attach `builds\release-logs\build.log`.

## For developers

The game code is the [BattleShip](https://github.com/JRickey/BattleShip) decompilation of Super Smash Bros. (N64)
running on a Nintendo DS backend of its own: renderer, audio, storage and wireless. The build applies Smash Remix and
Smash Remix Plus Extra (git submodules) to your ROM, extracts every game file from your dumps, renders the 1P Game's
intro pictures in a pinned melonDS build, and checks that the ROM is byte-identical to the reference, which wireless
play needs.

`build.cmd` starts `scripts/release/bootstrap.ps1` (Windows PowerShell), which runs `build.ps1` in PowerShell 7.
Everything it writes is logged in `builds\release-logs`.

<details>
<summary>Command-line options</summary>

For example: `build.cmd -Rom "C:\dumps\Super Smash Bros. (USA).z64" -Smash3DS "C:\dumps\Smash 3DS (USA).3ds"
-UltimateArc "C:\dumps\data.arc" -Yes`

| Option | |
| --- | --- |
| `-Rom` | your Super Smash Bros. (N64) ROM |
| `-Smash3DS`, `-UltimateArc` | Version B's dumps |
| `-MelonDS` | the project's melonDS build, if you have it already (otherwise it is downloaded) |
| `-ToolsDir` | where the tools go (default `C:\Smash64DS-tools`) |
| `-BakeSlots` | melonDS instances rendering the intro pictures at once (default 2) |
| `-CheckOnly` | check the dumps and the PC, list what would be downloaded, and stop |
| `-Yes` | ask nothing: start after the checks |

</details>

<details>
<summary>What the build installs</summary>

Each download is pinned to the exact version the reference ROMs were built with and checked by its SHA-256. The
build needs a CPU with AVX2 and FMA, and hard links in its tools folder (a pooled or FAT drive has none).

| Tool | Version | From |
| --- | --- | --- |
| PowerShell (only if the PC has no PowerShell 7) | 7.6.11 | github.com/PowerShell |
| devkitPro: devkitARM, libnds, libfat, calico, ndstool (in MSYS2, with GNU Make and diffutils) | devkitARM r67.1-1, libnds 2.0.2-1, calico 1.2.0-1 | pkg.devkitpro.org, repo.msys2.org |
| Python, with tkinter and the packages in [requirements.txt](scripts/release/requirements.txt) | 3.13.17 | nuget.org, python.org, PyPI |
| Git (only if the PC has no Git for Windows) | 2.54.0 | github.com/git-for-windows |
| The project's melonDS build, which renders the 1P Game's intro pictures | [melonds-aa8850cb](https://github.com/rockenrooster/Smash64DS_Port/releases/tag/melonds-aa8850cb) (with its source) | this project's Releases page |

</details>

<details>
<summary>Reference ROMs</summary>

A build that matches these plays wirelessly with every other matching build of its version
([scripts/release/expected.json](scripts/release/expected.json)):

| Version | Size | SHA-256 |
| --- | --- | --- |
| A | 124,227,584 bytes | `d5afd2abebade08742af96b25de65d8dff7c1abed6df737995ffa0f7279a82a4` |
| B | 131,264,512 bytes | `350523141c4197e18dc28d6bd22b02406a7015f9c98328411ddceb3e668cd0ac` |

Two different PCs (Windows 11 and Windows Server 2022) built exactly these ROMs.

</details>

Where to read more:

- [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md): **start here.** How the port works and why, in plain language.
- [docs/DEVELOPING.md](docs/DEVELOPING.md): making a change: rebuilding, running, testing and the rules.
- [docs/README.md](docs/README.md): a map of all the documentation.
- [PROJECT_GOAL.md](PROJECT_GOAL.md): the product, fidelity and definition-of-done contract.
- [docs/RELEASE/RELEASE_STATUS.md](docs/RELEASE/RELEASE_STATUS.md): how the release build works and what it checks.
- Status of each phase: wireless play in [docs/P3_Multiplayer](docs/P3_Multiplayer/P3_STATUS.md), the Smash Remix
  fighters in [docs/P4](docs/P4/P4_STATUS.md) and stages in [docs/P5](docs/P5/P5_STATUS.md), Ike and Palutena in
  [docs/P6](docs/P6/P6_STATUS.md), unlocks, saves and the 1P, bonus and Training work in [docs/P7](docs/P7/P7_STATUS.md),
  and stability, RAM and speed in [docs/P8](docs/P8/P8_STATUS.md).
- [docs/STABILITY_AUDIT.md](docs/STABILITY_AUDIT.md): the stability test results.
- [docs/BUGS.md](docs/BUGS.md) and [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md): open bugs and technical notes.

## Credits

- [BattleShip](https://github.com/JRickey/BattleShip), the Super Smash Bros. 64 decompilation-based port that
  supplies the original game code.
- [ssb-decomp-re](https://github.com/VetriTheRetri/ssb-decomp-re), the pinned decompilation source used by the build.
- [Smash Remix](https://github.com/JSsixtyfour/smashremix) and
  [Smash Remix Plus Extra](https://github.com/joaorb64/smashremix-plus-extra), the sources of the added fighters
  and stages (applied to your own ROM by the build).
- [Hydr8gon's sm64 Nintendo DS port](https://github.com/Hydr8gon/sm64), an architectural reference for Nintendo DS
  hosting.
- [libultraship](https://github.com/Kenix3/libultraship) and [Torch](https://github.com/HarbourMasters/Torch), used
  by BattleShip's asset extraction tools.
- [devkitPro](https://devkitpro.org/) and the libnds/calico contributors, for the Nintendo DS toolchain and libraries.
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
Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate. Nintendo game assets, extracted archives, ROMs and
generated ROM-derived files are deliberately left out of this repository and ignored by Git. The build creates them
only on your computer.

Super Smash Bros., Nintendo 64, Nintendo DS, Nintendo 3DS and Nintendo Switch are trademarks of their respective
owners. This is an unofficial fan project and is not affiliated with or endorsed by Nintendo, HAL Laboratory, Sora
Ltd. or Bandai Namco.
