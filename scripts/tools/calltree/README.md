# calltree -- a frame's cost by call tree

`scripts/tools/calltree.py` runs a match on a melonDS that keeps the guest's
call stack and charges every ARM9 instruction to its place in the
calling-context tree. A flat profile of a battle has no function above 5% of the
work; the tree shows what a subsystem costs with everything it calls (one
barrel: 26K ticks a frame; preparing the stage before a triangle is sent: 46K).

## The emulator

`melonds-calltree.patch` is a change to the ARM9 profiler of the owner's
melonDS-Accurate (`D:\Stuff\DevFolder\melonDS-Accurate`, on commit `4a1abf61`):
two files, no change to the emulated timing. It wakes when
`MELONDS_ARM9_PROFILE_SYMS` names a symbol file beside
`MELONDS_ARM9_PROFILE_CSV`, and writes `<csv>.tree.csv`. Calls are BL/BLX; a
jump into another function is a tail call; an interrupt is a frame of its own;
a return to an address no frame holds has switched stacks (a coroutine or a
thread) and takes that stack up again.

Its source and build live in `D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree`.
To make it again, from PowerShell (not Git Bash: ccache needs USERPROFILE):

```powershell
git clone D:\Stuff\DevFolder\melonDS-Accurate D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree
cd D:\Stuff\DevFolder\Recomps_DS\melonDS-calltree
git apply D:\...\scripts\tools\calltree\melonds-calltree.patch
$env:PATH = "C:\msys64\ucrt64\bin;C:\msys64\usr\bin;$env:PATH"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC=ON -DUSE_QT6=OFF -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64/qt5-static
cmake --build build -j 10        # ~15 minutes the first time
```

## The ROM

A gate ROM with the profile window compiled in:
`build_gate_rom.ps1 -Build prof1 -Seed <gate build> -Extra NDS_CPU_PROFILE=1`.
The window's first frame and length are boot-poked words
(`gNdsCpuProfileStart`, `gNdsCpuProfileFrames`), so one ROM serves every run.
A run takes about two minutes. Compare trees of the same roster, stage and
window: the match is the same while the replay digest is.
