# watch -- a match without the debugger

`melonds-watch.patch` lets the emulator of the tests do itself what they asked gdb for: write
words into the game at its start, save the frame records, log values as they change, report a
fault with the way there, and name whoever writes a byte to video memory, which the hardware
ignores. `bench.py` takes it by itself for every run without pictures; the debugger is still
there for `--shots`, for `--gdb`, and for a tool that puts its own script in place of
`bench.script`. The full test before a release ([../longtest](../longtest/README.md)) runs on
it, linked consoles too: each has a list and a log of its own.

**What it gains** (2026-12-25, the owner's PC with other work on it): 3,600 pictures of a
four-player match in 64 seconds instead of 73, Break the Targets in 13 instead of 43. The
numbers are the same to the byte as with a debugger on the same emulator: 3,504 rows of 39
columns, two matches; and seven stages of the 1P Game to the refresh. The older emulator of
`../calltree` keeps its own time: the same game, ticks some 0.3 % beside these (which of the
patches does it is not known yet), so a run of the one is never compared with one of the other.
With a debugger attached the emulator asks before every instruction whether it has a breakpoint.

**What costs far more** is a ROM build beside a test. At the same priority 32 compilers slowed
an emulator to a third, which is why `common.ps1` builds at idle priority. How long a run took
says nothing on a busy PC; the ticks in it are the console's and stay the same.

## How it works

`MELONDS_WATCH` names a list, `MELONDS_WATCH_LOG` the log; the head of `src/Watch.cpp` has the
words of the list. A *trap* stands at a function's first instruction: an undefined one, which
costs nothing anywhere else. The interpreter comes to it, does what the list says, and carries
out the instruction that belongs there. The start-up code moves the program and fills the
ITCM, so the traps are laid line by line of the screen, wherever the ELF's own instruction has
come to stand, until `main` is met. `MELONDS_NO_2D=1` leaves out the 2D layers, which nobody
sees in such a run; the 3D picture has a thread of its own and costs the match nothing.

Not with the JIT: with the exact timing of this melonDS the game does not get past its first
picture there (tried 2026-12-25).

## Making it

On top of the patches of [../calltree](../calltree/README.md) and [../linkclock](../linkclock/README.md), the same way:

```powershell
git clone D:\Stuff\DevFolder\melonDS-Accurate S:\melonDS-watch
cd S:\melonDS-watch
git apply --ignore-whitespace D:\...\scripts\tools\calltree\melonds-calltree.patch
git apply --ignore-whitespace D:\...\scripts\tools\linkclock\melonds-linkclock.patch
git apply --ignore-whitespace D:\...\scripts\tools\watch\melonds-watch.patch
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON -DUSE_QT6=OFF -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt5-static
cmake --build build -j 12
```

`bench.py` runs `D:\Stuff\DevFolder\Recomps_DS\melonDS-watch\release\melonDS.exe`
(`S64_WATCHING` names another) and goes the debugger's way where that is missing.

Do not build it with `-fprofile-generate`: GCC 16.1 then gets a hexadecimal digit of the
debugger's memory answers wrong, and who knows what else.
