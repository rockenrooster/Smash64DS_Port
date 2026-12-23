param([string]$Build = 'benchrom', [string]$Seed = '')
# The benchmark ROM for a real console (include/nds/nds_benchmark.h): the gate ROM
# with one match built in -- Ike, Palutena, Fox and Mario on Sector Z, items very
# high, the heaviest the owner plays -- at automatic pacing. After 3,400 ticks of
# the game, a minute, its numbers stay on the lower screen. The same ROM on the
# emulator (bench.PATCHED) gives the numbers to hold them against: SUM tells
# whether both played the same match.
& "$PSScriptRoot\build_gate_rom.ps1" -Build $Build -Seed $Seed -Extra 'NDS_BENCHMARK=1', 'NDS_BATTLE_PACE=0',
    'NDS_LAB_FOURCPU_SWEEP_GKIND=1', 'NDS_LAB_FOURCPU_SWEEP_KINDS=65799', 'NDS_LAB_FOURCPU_SWEEP_P4=5139'
