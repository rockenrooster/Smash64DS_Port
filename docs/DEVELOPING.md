# Developing

How to change the port: set up, rebuild, run, test and follow the project's rules. Read
[HOW_IT_WORKS.md](HOW_IT_WORKS.md) first for how the pieces fit together.

## Before you start

- **Windows only.** The build (`build.cmd`, PowerShell and devkitPro's MSYS2) and the tools run on Windows.
- **Your own game files.** The repository holds no game data: the build extracts everything from your own dumps. Never
  commit a dump or anything made from one (see "Rules" below).
- **Branches.** Work happens on `dev`. `master` is updated when a version is released. Each release gets its entry, with
  date and time, in [CHANGELOG.md](../CHANGELOG.md), and the top of the README sums up
  the latest one in a line or two.

## 1. Build once

Clone the repository and run `build.cmd` as the [main README](../README.md#build-the-game) describes. Besides the game,
this gives you a ready development tree:

- the pinned tools in `C:\Smash64DS-tools` (`-ToolsDir` changes it): devkitPro in a `devkitpro-<id>` folder, and
  Python;
- the build's Python environment, `builds\release-venv`;
- the game files extracted from your dumps, and the converted assets;
- the project's melonDS build, `emulators\melonds\melonDS.exe`;
- a built tree, `builds\release-A` (or `release-B`), that later builds reuse;
- logs of every step, in `builds\release-logs`.

## 2. Rebuild after a change

Open PowerShell 7 (`pwsh`) in the repository folder, not Git Bash, and set up the build's environment. These are the
settings `build.ps1` itself uses:

```powershell
$dkp = (Get-ChildItem C:\Smash64DS-tools -Directory -Filter 'devkitpro-*').FullName
$env:DEVKITPRO = $dkp -replace '\\', '/'
$env:DEVKITARM = "$env:DEVKITPRO/devkitARM"
$env:PYTHONHASHSEED = '0'
$env:PATH = "$PWD\builds\release-venv\Scripts;$dkp\msys2\usr\bin;$dkp\tools\bin;$env:PATH"
```

Then build Version A with the same command the release build runs:

```powershell
$names = 'FALCO','GANONDORF','WOLF','BOWSER','MARTH','ROY','WARIO','PEACH','CRASH','LANKY',
         'SHEIK','SONIC','DEDEDE','PIANO','METAKNIGHT','MRGAW','SNAKE'
$flags = @($names | ForEach-Object { "NDS_P4_$_=1" }) + 'NDS_P5=1'
$out = "$PWD/builds/release-A" -replace '\\', '/'
make TARGET=smash64ds BUILD=builds/release-A "NDS_OUTPUT_ROOT=$out" @flags
```

The game is `builds\release-A\smash64ds.nds`. For Version B, add `'IKE','PALUTENA'` to the names and use
`release-B` in both places (this needs a Version B build first).

- make only rebuilds what changed. A rebuild after comment changes in 9 widely used headers and several generator
  scripts took 5.5 minutes on the owner's PC.
- make prints a note that it is "writing the PUBLISHED ROM smash64ds.nds into the project root". With
  `NDS_OUTPUT_ROOT` set it does not; ignore the note.
- Do not pass `-j`. The Makefile already runs one job per processor; `NDS_JOBS=<n>` sets how many.
- Run one build at a time, and don't edit files while it runs: generators share output paths.
- The build options (`NDS_*`) are defined, with comments, in `mk/config.mk`.

**Did the game change?** If your change should not change the game (a refactor, a comment, a tool), compare the
ROM's SHA-256 (`Get-FileHash builds\release-A\smash64ds.nds`) with the reference in
[scripts/release/expected.json](../scripts/release/expected.json). A ROM that differs works, but it only plays
wirelessly with consoles running the same build: the lobby refuses a different build.

## 3. Run it

- **In melonDS:** open the ROM in `emulators\melonds\melonDS.exe`, with **Config > Emu settings > DLDI > Enable DLDI**
  turned on so the game can save. This is the project's timing-accurate build; stock melonDS runs the game faster than a
  real DS does, so judge performance on this one.
- **On a DS:** copy the ROM to a flashcart's SD card. Saves are files at the top of the SD card.

## 4. Test

**Host tests.** 140 test files under `scripts/` check the converters, generators and source rules on the PC.
The build's Python has no pytest, so install it first:

```powershell
python -m pip install pytest
python -m pytest scripts/menus                                  # the tests of one area
python scripts/tools/quick_tests.py                             # those that read what you changed; HEAD~3 for the last commits
python scripts/tools/run_host_tests.py host-tests.txt --workers 4   # all of them, before a release; a summary goes to the file
```

All 734 tests pass (December 2026); the full run takes about 1.5 minutes with 4 workers on the owner's PC.

**Pick the proof that fits the change** ([VERIFYING.md](VERIFYING.md) has the details):

| Change | Proof |
| --- | --- |
| Comments, renames, moving code without changing it | The preprocessed sources are identical (`scripts/tools/pp_run.py`, `pp_cmp.py`), or the ROM is byte-identical to the one before. |
| Code that must not change behavior | The compiled objects (or the function sizes) are the same, then replays of the gate ROM's test matches give identical results. |
| A performance change | The worst-case benchmark (`scripts/tools/worst_case_sweep.ps1`) against the previous build, with identical replay results. |
| Anything visible or audible | The owner's OK on screenshots or recordings. |

**The project's test tools** are in `scripts/tools/` ([README](../scripts/tools/README.md)): `quick_check.ps1` (the
checks a change passes, in one command), test-ROM builders (play, menu walk, gate, soak), and the scripted runs and
audits behind [STABILITY_AUDIT.md](STABILITY_AUDIT.md). They were written for the owner's PC: they expect devkitPro in
`C:\devkitPro` (set in `scripts/tools/common.ps1`), with the versions in
[scripts/release/pins.json](../scripts/release/pins.json), and melonDS runner folders that
`scripts/New-MelonDSRunnerSlots.ps1` creates.

## 5. Rules

- **`decomp/` is read-only.** To change game behavior, change the wrapper in `src/import/` or the DS code in
  `src/port/` and `src/nds/`; the original file stays as it is.
- **No N64 graphics in the ROM.** No display-list interpreters or software renderers: every link runs
  `scripts/check_native_only_rom.py`, which refuses them. New graphics become native drawing programs, made by the
  generators under `scripts/`.
- **Generated files come from their generator.** Files named `*.generated.*` are written by a script: change the
  script, not the output.
- **No game data in commits.** Before you push, run `python -I scripts/release/leak_audit.py`; it must print
  `LEAK_AUDIT=PASS`. It fails on dumps, extracted files, build output and anything that looks like data from the games.
- **Wireless needs determinism.** Every console must compute exactly the same thing, so gameplay code must not depend
  on timing, uninitialized memory or anything that differs between consoles.
- **The rest of the rules** for code are in [ARCHITECTURE.md](ARCHITECTURE.md), and the bug process is in
  [BUG_FIXING_PROCESS.md](BUG_FIXING_PROCESS.md).

## 6. When something goes wrong

- **Build errors:** the release build's logs are in `builds\release-logs`. For your own make runs, redirect the output
  to a file (`make ... *> build.log`).
- **Freezes:** if a frame does not finish within three to four seconds, the game shows a freeze report on the bottom
  screen: where the game thread and the interrupted code were, the build id, the screen, the stage, the fighters and
  the free memory. The counters and markers the test tools read are listed in [DIAGNOSTIC_REFERENCE.md](DIAGNOSTIC_REFERENCE.md).
- **Debugging:** melonDS has a GDB server, and devkitPro has `arm-none-eabi-gdb`
  (`$env:DEVKITARM\bin\arm-none-eabi-gdb.exe`). The test tools drive the game this way: see
  `scripts/tools/probe_session.ps1`.
- **Known problems** are in [BUGS.md](BUGS.md) and [KNOWN_ISSUES.md](KNOWN_ISSUES.md).
