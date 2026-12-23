# linkclock -- linked consoles on one clock

`melonds-linkclock.patch` makes the melonDS that wireless tests run on
(`emulators/melonds-mp`): several consoles in one program
(`MELONDS_MP_INSTANCES=N`), and one clock for all of them.

## Why

melonDS lets every console run as fast as the PC can: one that only waits runs
through its seconds many times faster than one that draws a battle. A tenth of a
second in which Windows gives one console's thread no time was a wait of 30 to 50
refreshes on the other, and four seconds of it a "Connection lost" after thirty
(2026-12-23: four of six sessions on a loaded PC, none of them the game's fault).
With one clock a wait is what two real consoles would see, however busy the PC is and
also while a debugger holds one of them.

Each console reports its time while its radio is on; one that is more than
`MELONDS_MP_PACE_US` microseconds (512) ahead of the slowest waits for it. 0 turns
the clock off. VBlank counts of two consoles can be compared now: they differ by the
difference at which their radios went on.

## Making it

The patch is against the owner's melonDS-Accurate at commit `4a1abf61`, with or
without `../calltree/melonds-calltree.patch` below it (that one's debugger stub reads
memory as the program does, so take both):

```powershell
git clone D:\Stuff\DevFolder\melonDS-Accurate C:\...\melonDS-linkclock
cd C:\...\melonDS-linkclock
git apply D:\...\scripts\tools\calltree\melonds-calltree.patch
git apply D:\...\scripts\tools\linkclock\melonds-linkclock.patch
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON -DUSE_QT6=OFF -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt5-static
cmake --build build -j 8
```

Copy `build\melonDS.exe` to `emulators\melonds-mp\` when the build has ended.

## Reading a run

- `scripts/tools/wireless_lag.ps1` and any other tool that starts
  `emulators/melonds-mp/melonDS.exe` need nothing new.
- A clean session: each radio sends two packets a tick and receives all of the other's,
  and no wait reaches a refresh but at a match's first ticks, where the consoles'
  loads differ.
