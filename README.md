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
  <a href="#get-the-game"><b>Get the game</b></a> ·
  <a href="#screenshots">Screenshots</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#playing-together">Play together</a> ·
  <a href="media/match-full.mp4">Watch a full match</a>
</p>

> **There is no ROM to download here.** You make the game yourself, from your own copy of Super Smash Bros. A script
> does all the work on a Windows PC in about two hours. [How to get it](#get-the-game)

Please support me on Patreon to help me continue this project! (slow progress for now) https://www.patreon.com/cw/Rockenrooster

## Screenshots

<table>
  <tr>
    <td align="center" width="50%"><img src="media/showcase/battle-dreamland-metaknight-dedede.png" alt="Meta Knight vs. King Dedede on Dream Land" width="100%"><br><sub>Meta Knight vs. King Dedede on Dream Land</sub></td>
    <td align="center" width="50%"><img src="media/showcase/battle-metacrystal-ike-palutena.png" alt="Ike vs. Palutena on Meta Crystal" width="100%"><br><sub>Ike vs. Palutena on Meta Crystal (Version B)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="media/showcase/battle-hyrulecastle-ganondorf-link.png" alt="Ganondorf vs. Link on Hyrule Castle" width="100%"><br><sub>Ganondorf vs. Link on Hyrule Castle</sub></td>
    <td align="center"><img src="media/showcase/battle-firstdestination-snake-sheik.png" alt="Snake vs. Sheik on First Destination" width="100%"><br><sub>Snake vs. Sheik on First Destination</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="media/showcase/battle-mushroomkingdom-bowser-peach.png" alt="Bowser vs. Peach on Mushroom Kingdom" width="100%"><br><sub>Bowser vs. Peach on Mushroom Kingdom</sub></td>
    <td align="center"><img src="media/showcase/battle-peachscastle-madpiano-luigi.png" alt="Mad Piano vs. Luigi on Peach's Castle" width="100%"><br><sub>Mad Piano vs. Luigi on Peach's Castle</sub></td>
  </tr>
</table>

## At a glance

<table>
  <tr>
    <td width="36%"><img src="media/showcase/both-screens.png" alt="Both DS screens: the battle on top, the timer and damage on the bottom" width="100%"></td>
    <td>
      <ul>
        <li><b>Plays on:</b> a Nintendo DS or DS Lite with a flashcart, or the melonDS emulator on a PC.</li>
        <li><b>Fighters:</b> 30, or 32 in Version B (which adds Ike and Palutena).</li>
        <li><b>Stages:</b> 16 for VS battles, plus the whole 1P Game.</li>
        <li><b>Players:</b> you and up to 3 CPUs on one DS, or 2 to 4 players over wireless, each with their own DS.</li>
        <li><b>You need:</b> a Windows PC and your own Super Smash Bros. (N64) game file.</li>
      </ul>
      <p>The battle plays on the top screen; the timer and everyone's damage are on the bottom screen.</p>
    </td>
  </tr>
</table>

## Get the game

There are two versions:

- **Version A** needs only your Super Smash Bros. (N64) game file.
- **Version B** also adds **Ike and Palutena**. Their models, animations and sounds are made from your own copies of
  *Super Smash Bros. for Nintendo 3DS* and *Super Smash Bros. Ultimate*, so it needs those two games as well.

### What you need

- **A Windows 10 or 11 PC** (64-bit). Most PCs from 2015 or later work; the build checks yours before it starts.
- **An internet connection,** for the first build only.
- **About 9 GB of free space** (12 GB for Version B).
- **Your game files,** copied from games you own:

| Game | Needed for | Which file |
| --- | --- | --- |
| Super Smash Bros. (N64) | both versions | the **USA** release, **version 1.0**, as a `.z64`, `.v64` or `.n64` file |
| Super Smash Bros. for Nintendo 3DS | Version B | the **USA** cartridge as a **decrypted** `.3ds` or `.cci` file (GodMode9 can make one) |
| Super Smash Bros. Ultimate | Version B | the game's `data.arc` file from **version 1.0.0**, without any update installed |

The build checks each file and tells you if one is not the right version.

### 1. Download this project

Click the green **Code** button at the top of this page, then **Download ZIP**. Unzip it into a folder **with no
spaces in its path**, such as `C:\Smash64DS`.

(Using Git? `git clone --recurse-submodules https://github.com/rockenrooster/Smash64DS_Port.git C:\Smash64DS`)

### 2. Run `build.cmd`

Double-click **`build.cmd`** in that folder. If Windows asks whether to run a file from the internet, choose **Run**.

1. A window asks for your N64 game file. Pick it.
2. It asks whether to build **Version B**. Press **Enter** for Version A, or type **y** and press Enter for Version B,
   then pick your Smash 3DS file and your Smash Ultimate `data.arc`.
3. It checks your PC and your files, and shows what it will download (300 to 500 MB). Nothing is downloaded until you
   say yes: press **Enter** at *Start?*
4. Wait. It takes about an hour and a half (two hours for Version B), longer on a slower PC. You can keep using your
   PC meanwhile. For part of the build, two melonDS windows open minimized: leave them alone, they close by themselves.

If the build gets interrupted (you closed the window, the PC restarted...), just run `build.cmd` again: it carries
on where it stopped.

It installs what it needs into `C:\Smash64DS-tools` and nowhere else, and it never changes your game files.

### 3. Play

Your game is in the project folder:

- Version A: `builds\release-A\smash64ds.nds`
- Version B: `builds\release-B\smash64ds.nds`

**On a DS:** copy it to your flashcart's SD card and start it like any other homebrew.

**On a PC:** open it in [melonDS](https://melonds.kuribo64.net/). To let the game save, turn on melonDS's SD card
first: **Config > Emu settings > DLDI > Enable DLDI**. Without it, the game works but forgets your progress when you
close it.

At the end, the build checks that your game is identical to everyone else's: it says it **matches**. A matching game
can play wirelessly with every other matching copy of the same version.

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

<p align="center">
  <img src="media/showcase/character-select.png" alt="The character select with every fighter, Ike and Palutena chosen" width="512"><br>
  <sub>The character select, with everyone unlocked</sub>
</p>

| | Fighters |
| --- | --- |
| **The original twelve** | Mario, Donkey Kong, Link, Samus, Yoshi, Kirby, Fox and Pikachu, plus Luigi, Ness, Captain Falcon and Jigglypuff to unlock, as on the N64 |
| **From Smash Remix** | Falco, Ganondorf, Wolf, Bowser, Marth, Roy, Wario, Peach, Crash, Lanky Kong, Sheik, Sonic, King Dedede and Mad Piano |
| **From Smash Remix Plus Extra** | Meta Knight, Mr. Game & Watch and Snake |
| **Also playable** | Metal Mario |
| **Version B only** | Ike and Palutena |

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

### Stages

<table>
  <tr>
    <td align="center" width="50%"><img src="media/showcase/stage-select.png" alt="The stage select, Hyrule Temple chosen" width="100%"><br><sub>The stage select, on Hyrule Temple</sub></td>
    <td align="center" width="50%"><img src="media/showcase/battle-dinosaurland-sonic-mario.png" alt="Sonic vs. Mario on Dinosaur Land" width="100%"><br><sub>Sonic vs. Mario on Dinosaur Land</sub></td>
  </tr>
</table>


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
- **Data** (Characters, VS Record, Sound Test), **Options**, and saving of your unlocks, records and settings.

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
  leave it alone, and How to Play.
- **30 frames per second** instead of the N64's 60. The DS is much less powerful than the N64, and the busiest moments
  can still slow down a little.
- **Loading** between screens takes a little longer than on the N64, and longer still from a slow SD card.
- **Known bugs:** the 3D fighter preview on the character select appears a moment late; menu sounds on the character
  and stage selects lag a little; hit sounds can crackle in busy matches; Saffron City's garage door never closes.
  The full list is in [docs/BUGS.md](docs/BUGS.md).

It is stable: before release, every mode was played with every fighter, including 30-minute four-player matches with
every item and wireless sessions of two, three and four consoles, with no crash or freeze.

## FAQ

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
| devkitPro: devkitARM, libnds, libfat, calico, ndstool (in MSYS2, with GNU Make) | devkitARM r67.1-1, libnds 2.0.2-1, calico 1.2.0-1 | pkg.devkitpro.org, repo.msys2.org |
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
| A | 122,670,080 bytes | `00786f3c91b23f461c9048ad9359d50ed9f494e9e6849c42f65402275663440d` |
| B | 129,394,688 bytes | `881c42eb2554727f3c09c327f904d42f2716f143896702cf0d247f070206d057` |

</details>

Where to read more:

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
