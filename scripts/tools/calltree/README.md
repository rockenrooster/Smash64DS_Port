# calltree -- a frame's cost by call tree

`scripts/tools/calltree.py` runs a match on a melonDS that keeps the guest's
call stack and charges every ARM9 instruction to its place in the
calling-context tree. A flat profile of a battle has no function above 5% of the
work; the tree shows what a subsystem costs with everything it calls (one
barrel: 26K ticks a frame; preparing the stage before a triangle is sent: 46K).

## The emulator

`melonds-calltree.patch` is a change to the owner's melonDS-Accurate
(`D:\Stuff\DevFolder\melonDS-Accurate`, on commit `4a1abf61`): its ARM9 profiler,
and two things in its debugger stub. A match on it repeats to the tick, whatever
the debugger does; its timing is not the runner's (another build of melonDS, ~450
ticks a frame away on average), so do not compare a run on one with a run on the other.

The stub reads and writes main memory through the ARM9's data cache, as the program
does; the original goes behind it, so a word the program had just written could
read as its old value. And `monitor screens FILE` writes the last finished frame,
both screens, top first, 256x384 pixels of B, G, R, 0 (`bench.py --shots`).

The profiler wakes when
`MELONDS_ARM9_PROFILE_SYMS` names a symbol file beside
`MELONDS_ARM9_PROFILE_CSV`, and writes `<csv>.tree.csv`. Calls are BL/BLX; a
jump into another function is a tail call; an interrupt is a frame of its own;
a return to an address no frame holds has switched stacks (a coroutine or a
thread) and takes that stack up again.

Three recorders ride on the profiler, all for the profiled window only:

- `MELONDS_ARM9_RUNS=FILE`: every straight run of main-RAM and ITCM code the ARM9
  executed, in order, as two words, its first and its last instruction.
- `MELONDS_ARM9_DATA=FILE`: the address of every read the data cache answered or
  fetched a line for, and of every read of ITCM and DTCM, in order, a word each. The
  two together are the input of a cache simulation (`scripts/tools/fastmem_select.py`).
- `MELONDS_ARM9_FLOW=CSV` with `MELONDS_ARM9_FLOW_TICKS=FIRST,COUNT`: which memory the
  draw of a frame wrote and the next logic tick read, by the functions at both ends.

`MELONDS_ARM9_SHIFT=2` runs the ARM9 at twice its clock beside the same memory and
bus, as a DSi does for a program in DSi mode (`ndsCpuClockOfADsi`, src/nds/main.c):
what the game does there, and how much it gains, without a DSi's firmware.

Its source and build live in `D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree`.
To make it again, from PowerShell (not Git Bash: ccache needs USERPROFILE):

```powershell
git clone D:\Stuff\DevFolder\melonDS-Accurate D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree
cd D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree
git apply D:\...\scripts\tools\calltree\melonds-calltree.patch
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON -DUSE_QT6=OFF -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt5-static
cmake --build build -j 10        # ~15 minutes the first time
mkdir release -Force; copy build\melonDS.exe release\melonDS.new
move release\melonDS.new release\melonDS.exe -Force
```

The tools run `release\melonDS.exe`. The link takes minutes and `build\melonDS.exe`
is an incomplete file all that time: copy it only when the build has ended.

## The ROM

A gate ROM with the profile window compiled in:
`build_gate_rom.ps1 -Build prof1 -Seed <gate build> -Extra NDS_CPU_PROFILE=1`.
The window's first frame and length are boot-poked words
(`gNdsCpuProfileStart`, `gNdsCpuProfileFrames`), so one ROM serves every run.
A run takes about two minutes. Compare trees of the same roster, stage and
window: the match is the same while the replay digest is.
