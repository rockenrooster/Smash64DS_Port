#Requires -Version 7.2
<#
.SYNOPSIS
Builds Smash64DS from your own game dumps. Start it with build.cmd.

.DESCRIPTION
build.cmd runs this in PowerShell 7 (installing a private copy when the PC has
none). It asks for anything it was not given, checks the PC, lists what it will
download and install, and waits for a yes. Then it installs its own pinned
tools into one folder (%SystemDrive%\Smash64DS-tools unless -ToolsDir says
otherwise; nothing else on the PC changes), makes every game file from your
dumps, builds the ROM and checks it against the reference: consoles play
together over wireless only on identical ROMs.

Version A needs only the N64 ROM. Version B also needs Super Smash Bros. for
Nintendo 3DS and Super Smash Bros. Ultimate, and adds Ike and Palutena.

Takes from about 15 minutes (Version A) or 25 (Version B) on a fast PC to an
hour or more on an older one; a rerun continues where the
last one stopped. It runs at the lowest priority, so the PC stays usable.
docs/RELEASE/RELEASE_STATUS.md describes the release.

.PARAMETER Rom
Super Smash Bros. (USA) for the Nintendo 64, v1.0 (.z64, .n64 or .v64).

.PARAMETER UltimateArc
Version B: data.arc from Super Smash Bros. Ultimate's base game, version 1.0.0
(the RomFS of the cartridge or the eShop base title, without its update).

.PARAMETER Smash3DS
Version B: Super Smash Bros. for Nintendo 3DS (USA) as a decrypted cartridge
image (.3ds/.cci, for example dumped with GodMode9).

.PARAMETER MelonDS
The melonDS build the 1P intro's fighter pictures are rendered with
(scripts/release/pins.json names the exact one). Without it the build
downloads that build from pins.json's URL, once the project publishes it.

.PARAMETER ToolsDir
Where the build's tools go (default %SystemDrive%\Smash64DS-tools): a folder
without spaces on a drive that supports hard links (a plain NTFS drive, not a
pooled or FAT one).

.PARAMETER Yes
Asks nothing: starts after the checks, and stops where it would have asked.

.PARAMETER CheckOnly
Checks the dumps and the PC, lists what the build would download and install,
and stops there.

.EXAMPLE
build.cmd

.EXAMPLE
build.cmd -Rom "D:\roms\Super Smash Bros. (USA).z64"
#>
[CmdletBinding()]
param(
    [string]$Rom,
    [string]$UltimateArc,
    [string]$Smash3DS,
    [string]$MelonDS,
    [string]$ToolsDir,
    [switch]$Yes,
    [switch]$CheckOnly,
    # melonDS instances rendering the intro pictures at once; 0 means two (one on
    # a PC with four CPU threads or fewer). More is faster but loads the PC more.
    [ValidateRange(0, 32)][int]$BakeSlots = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$Repo = $PSScriptRoot
$Logs = Join-Path $Repo 'builds\release-logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Pins = Get-Content (Join-Path $Repo 'scripts\release\pins.json') -Raw | ConvertFrom-Json -AsHashtable
$Expected = Get-Content (Join-Path $Repo 'scripts\release\expected.json') -Raw | ConvertFrom-Json -AsHashtable
$Clock = [Diagnostics.Stopwatch]::StartNew()
# The lowest CPU, I/O and memory priority (the idle class, very low I/O and
# memory priority), which every tool the build starts inherits: the PC stays
# responsive while it works, and an idle PC builds as fast. Set directly, not
# by background mode, which gives the same three but which children do not
# inherit, and in which the antivirus's checks of this script's own code took
# seconds at a time (the bake script 18 s to start; 2026-12-20). Background
# mode stays the fallback.
try {
    Add-Type -Namespace Smash64DSBuild -Name Priority -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern IntPtr GetCurrentProcess();
[DllImport("kernel32.dll")] public static extern bool SetPriorityClass(IntPtr h, uint c);
[DllImport("ntdll.dll")] public static extern int NtSetInformationProcess(IntPtr h, int c, ref int info, int len);
'@
    $self = [Smash64DSBuild.Priority]::GetCurrentProcess()
    $ioVeryLow = 0
    $memoryVeryLow = 1
    if (([Smash64DSBuild.Priority]::NtSetInformationProcess($self, 33, [ref]$ioVeryLow, 4) -ne 0) -or       # ProcessIoPriority
        ([Smash64DSBuild.Priority]::NtSetInformationProcess($self, 39, [ref]$memoryVeryLow, 4) -ne 0)) {    # ProcessPagePriority
        [void][Smash64DSBuild.Priority]::SetPriorityClass($self, 0x00100000)  # PROCESS_MODE_BACKGROUND_BEGIN
    }
    [void][Smash64DSBuild.Priority]::SetPriorityClass($self, 0x00000040)  # IDLE_PRIORITY_CLASS
} catch { }
$Interactive = (-not $Yes) -and [Environment]::UserInteractive -and -not [Console]::IsInputRedirected

# builds\release-logs\build.log: what the build showed, line for line. Not
# Start-Transcript: it renders every line a tool writes to stderr, and the
# compiler's warnings then slowed make about four times over. Lines wait in
# memory until this run holds the build lock (its log is then its own).
$BuildLog = Join-Path $Logs 'build.log'
$BuildLogLines = [Collections.Generic.List[string]]::new()
$BuildLogOpen = $false
function Write-Host {
    param(
        [Parameter(Position = 0, ValueFromRemainingArguments = $true)][object[]]$Object,
        [ConsoleColor]$ForegroundColor,
        [switch]$NoNewline
    )
    $text = if ($null -eq $Object) { '' } else { ($Object | ForEach-Object { "$_" }) -join ' ' }
    $params = @{ Object = $text; NoNewline = $NoNewline }
    if ($PSBoundParameters.ContainsKey('ForegroundColor')) { $params.ForegroundColor = $ForegroundColor }
    Microsoft.PowerShell.Utility\Write-Host @params
    if ($script:BuildLogOpen) { Add-Content -LiteralPath $script:BuildLog -Value $text } else { $script:BuildLogLines.Add($text) }
}
function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host ("== {0}  ({1:0} min)" -f $Text, $Clock.Elapsed.TotalMinutes) -ForegroundColor Cyan
}
function Stop-Build([string]$Text) {
    Write-Host ''
    Write-Host "BUILD STOPPED: $Text" -ForegroundColor Red
    Write-Host "Logs: $Logs. Once it is fixed, run build.cmd again: finished steps are kept." -ForegroundColor Red
    # This run's lock goes with it (a run that never held it leaves it alone).
    $held = Join-Path $Logs 'build.lock'
    if ((Test-Path -LiteralPath $held) -and ((Get-Content -LiteralPath $held -Raw) -eq "$PID")) {
        Remove-Item -LiteralPath $held -ErrorAction SilentlyContinue
    }
    exit 1
}
# Runs a program with its output in builds\release-logs\<Name>.log; stops the
# build (showing the log's end) when it fails. Returns the log's lines.
function Invoke-Logged([string]$Name, [string]$Exe, [string[]]$Arguments, [string]$Cwd = $Repo) {
    $log = Join-Path $Logs "$Name.log"
    Push-Location $Cwd
    try {
        & $Exe @Arguments *> $log
        $code = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    if ($code -ne 0) {
        Get-Content $log -Tail 30 | ForEach-Object { Write-Host "    $_" }
        Stop-Build "$Name failed (exit $code). Log: $log"
    }
    return @(Get-Content $log)
}
# Invoke-Logged in the background (a job, which inherits the environment and
# the priority): Wait-Logged waits for it and stops the build when it failed.
function Start-Logged([string]$Name, [string]$Exe, [string[]]$Arguments, [string]$Cwd = $Repo) {
    $log = Join-Path $Logs "$Name.log"
    $job = Start-Job -ScriptBlock {
        param($Exe, $Arguments, $Cwd, $Log)
        Set-Location -LiteralPath $Cwd
        & $Exe @Arguments *> $Log
        $LASTEXITCODE
    } -ArgumentList $Exe, $Arguments, $Cwd, $log
    return @{ Name = $Name; Job = $job; Log = $log }
}
function Get-LoggedExit($Run) {
    # The exit code counts, not whether the job's process then closed in time
    # (on a busy PC it answered too late, which is an error of its own).
    return Receive-Job -Job $Run.Job -Wait -AutoRemoveJob -ErrorAction SilentlyContinue | Select-Object -Last 1
}
function Wait-Logged($Run) {
    $code = Get-LoggedExit $Run
    if ($code -ne 0) {
        Get-Content $Run.Log -Tail 30 | ForEach-Object { Write-Host "    $_" }
        Stop-Build "$($Run.Name) failed (exit $code). Log: $($Run.Log)"
    }
}
function Get-Sha256([string]$Path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant() }
# A tool installed on a thread of its own while the build goes on: Body runs
# with toolchain.ps1, a Stop-Build that throws, an Invoke-Logged and a
# Write-Host that keeps its lines, which Receive-Side shows (and stops the
# build on a failure).
function Start-Side([scriptblock]$Body, [object[]]$Arguments) {
    $lines = [Collections.Concurrent.ConcurrentQueue[string]]::new()
    $job = Start-ThreadJob -ArgumentList (@($Repo, $Logs, $lines, $Body.ToString()) + $Arguments) -ScriptBlock {
        param($Repo, $Logs, $Lines, $BodyText)
        Set-StrictMode -Version Latest
        $ErrorActionPreference = 'Stop'
        $ProgressPreference = 'SilentlyContinue'
        function Write-Host {
            param([Parameter(Position = 0, ValueFromRemainingArguments = $true)][object[]]$Object,
                [ConsoleColor]$ForegroundColor, [switch]$NoNewline)
            $Lines.Enqueue($(if ($null -eq $Object) { '' } else { ($Object | ForEach-Object { "$_" }) -join ' ' }))
        }
        function Stop-Build([string]$Text) { throw $Text }
        function Get-Sha256([string]$Path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant() }
        function Invoke-Logged([string]$Name, [string]$Exe, [string[]]$Arguments) {
            $log = Join-Path $Logs "$Name.log"
            & $Exe @Arguments *> $log
            $code = $LASTEXITCODE
            if ($code -ne 0) {
                Get-Content $log -Tail 30 | ForEach-Object { Write-Host "    $_" }
                Stop-Build "$Name failed (exit $code). Log: $log"
            }
            return @(Get-Content $log)
        }
        . (Join-Path $Repo 'scripts\release\toolchain.ps1')
        & ([scriptblock]::Create($BodyText)) @args
    }
    return @{ Job = $job; Lines = $lines }
}
function Receive-Side($Side) {
    $failed = $null
    $result = Receive-Job -Job $Side.Job -Wait -AutoRemoveJob -ErrorAction SilentlyContinue -ErrorVariable failed
    $line = $null
    while ($Side.Lines.TryDequeue([ref]$line)) { Write-Host $line }
    if ($failed) { Stop-Build "$($failed[0].Exception.Message)" }
    return $result
}
# A Remix source folder is complete when it has a checkout; a ZIP download's
# also needs every file (a stopped move leaves its .git but not every file).
function Test-SourceComplete([string]$Git, [string]$Dir, [bool]$ZipDownload) {
    if (-not (Test-Path (Join-Path $Dir '.git'))) { return $false }
    & $Git -C $Dir rev-parse --verify --quiet HEAD *> $null
    if ($LASTEXITCODE -ne 0) { return $false }
    if (-not $ZipDownload) { return $true }
    $changed = & $Git -C $Dir status --porcelain --untracked-files=no 2> $null
    return ($LASTEXITCODE -eq 0) -and -not $changed
}
# A download without git (a GitHub ZIP) clones the pinned Remix sources, each
# in the background (Start-Logged) into <folder>.s64-clone; step 2 checks them
# out and moves them in, so a stopped clone leaves nothing half done.
function Start-SourceClones([string]$Git) {
    $clones = [Collections.Generic.List[hashtable]]::new()
    if (Test-Path (Join-Path $Repo '.git')) { return ,$clones }
    foreach ($path in $Pins.submodules.Keys) {
        $dir = Join-Path $Repo $path
        if (Test-SourceComplete $Git $dir $true) { continue }
        $leftover = (Test-Path -LiteralPath $dir) -and @(Get-ChildItem -LiteralPath $dir -Force).Count
        if ($leftover -and -not (Test-Path (Join-Path $dir '.git'))) {
            Stop-Build "$path holds files but no git checkout; empty it, or clone the project with: git clone --recurse-submodules"
        }
        $name = ($path -replace '[\\/]', '-')
        $tmp = "$dir.s64-clone"
        if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
        $clones.Add(@{ Path = $path; Dir = $dir; Tmp = $tmp; Name = $name
            Run = (Start-Logged "clone-$name" $Git @('clone', '--quiet', $Pins.submodule_urls[$path], $tmp)) })
    }
    return ,$clones
}
# Runs a program with its output in builds\release-logs\<Name>.log; true when it
# worked. For a step that has a second way (Invoke-Logged stops the build).
function Test-Logged([string]$Name, [string]$Exe, [string[]]$Arguments) {
    & $Exe @Arguments *> (Join-Path $Logs "$Name.log")
    return $LASTEXITCODE -eq 0
}
# The Remix sources when their owners' repositories are gone, or no longer have
# the pinned commit: the project's forks have the same commits (pins.json,
# submodule_mirrors). The commit's hash is the check, so a fork cannot differ.
function Complete-SourceClone([string]$Git, $Clone) {
    $pin = $Pins.submodules[$Clone.Path]
    if (((Get-LoggedExit $Clone.Run) -eq 0) -and
        (Test-Logged "checkout-$($Clone.Name)" $Git @('-C', $Clone.Tmp, 'checkout', '--quiet', $pin))) { return }
    $mirror = $Pins.submodule_mirrors[$Clone.Path]
    Write-Host "    could not get it from $($Pins.submodule_urls[$Clone.Path]); using $mirror"
    if (Test-Path -LiteralPath $Clone.Tmp) { Remove-Item -LiteralPath $Clone.Tmp -Recurse -Force }
    Invoke-Logged "mirror-$($Clone.Name)" $Git @('clone', '--quiet', $mirror, $Clone.Tmp) | Out-Null
    Invoke-Logged "mirror-checkout-$($Clone.Name)" $Git @('-C', $Clone.Tmp, 'checkout', '--quiet', $pin) | Out-Null
}
function Update-Submodules([string]$Git) {
    foreach ($path in $Pins.submodules.Keys) {
        $name = ($path -replace '[\\/]', '-')
        $dir = Join-Path $Repo $path
        if (-not (Test-Logged "submodule-$name" $Git @('-C', $Repo, 'submodule', 'update', '--init', '--', $path))) {
            $mirror = $Pins.submodule_mirrors[$path]
            Write-Host "    could not get it from $($Pins.submodule_urls[$path]); using $mirror"
            if (Test-Path -LiteralPath (Join-Path $dir '.git')) {
                Invoke-Logged "mirror-$name" $Git @('-C', $dir, 'fetch', '--quiet', $mirror, $Pins.submodules[$path]) | Out-Null
                Invoke-Logged "mirror-checkout-$name" $Git @('-C', $dir, 'checkout', '--quiet', $Pins.submodules[$path]) | Out-Null
            } else {
                Invoke-Logged "mirror-$name" $Git @('-C', $Repo, '-c', "submodule.$path.url=$mirror",
                    'submodule', 'update', '--init', '--', $path) | Out-Null
            }
        }
        # git clone --recurse-submodules that failed on one source leaves the
        # other at its commit without any file (no index yet), and git then
        # calls it up to date.
        $index = & $Git -C $dir rev-parse --path-format=absolute --git-path index
        if (-not (Test-Path -LiteralPath $index)) {
            Invoke-Logged "submodule-files-$name" $Git @('-C', $dir, 'checkout', '--quiet', $Pins.submodules[$path]) | Out-Null
        }
    }
}
# The project's melonDS and bake scripts predate strict mode: run them without it.
function Invoke-ProjectScript([string]$Path, [hashtable]$Params, [string]$Log) {
    Set-StrictMode -Off
    & $Path @Params *> $Log
}
. (Join-Path $Repo 'scripts\release\toolchain.ps1')

# -- the wizard: what to build, checks, the plan, a yes ---------------------------
function Read-YesNo([string]$Question, [bool]$Default) {
    $hint = if ($Default) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $answer = (Read-Host "$Question $hint").Trim()
        if (-not $answer) { return $Default }
        if ($answer -match '^(y|yes)$') { return $true }
        if ($answer -match '^(n|no)$') { return $false }
    }
}
function Select-File([string]$Title, [string]$Filter) {
    Write-Host "  $Title"
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $owner = [Windows.Forms.Form]@{ TopMost = $true; ShowInTaskbar = $false }
        $dialog = [Windows.Forms.OpenFileDialog]@{ Title = $Title; Filter = $Filter; CheckFileExists = $true }
        if ($dialog.ShowDialog($owner) -eq [Windows.Forms.DialogResult]::OK) { return $dialog.FileName }
    } catch {
        Write-Host "    (no file window: $($_.Exception.Message))" -ForegroundColor Yellow
    }
    $typed = (Read-Host '  Or type or paste its path (Enter alone stops)').Trim().Trim('"')
    if (-not $typed) { Stop-Build "no file chosen for: $Title" }
    return $typed
}
# A quick look at the first bytes, so a wrong file is caught before any download.
function Get-DumpProblem([string]$Kind, [string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return "no such file: $Path" }
    $stream = [IO.File]::OpenRead($Path)
    try {
        $head = [byte[]]::new(0x110)
        $read = $stream.Read($head, 0, $head.Length)
        $length = $stream.Length
    } finally {
        $stream.Dispose()
    }
    switch ($Kind) {
        'Rom' {
            $magic = [BitConverter]::ToString($head, 0, 4)
            if ($magic -notin @('80-37-12-40', '37-80-40-12', '40-12-37-80')) { return "$Path is not an N64 ROM image" }
            if ($length -ne 16MB) { return "$Path is $length bytes; Super Smash Bros. (USA) is 16,777,216" }
        }
        'Smash3DS' {
            if ($read -lt 0x104 -or [Text.Encoding]::ASCII.GetString($head, 0x100, 4) -ne 'NCSD') {
                return "$Path is not a 3DS cartridge image (.3ds/.cci)"
            }
        }
        'UltimateArc' {
            if ([BitConverter]::ToString($head, 0, 8) -ne '10-32-54-76-98-EF-CD-AB') { return "$Path is not Super Smash Bros. Ultimate's data.arc" }
        }
    }
    return $null
}

Write-Host ''
Write-Host 'Smash64DS build' -ForegroundColor Green
# One build at a time in this folder.
$lock = Join-Path $Logs 'build.lock'
if (Test-Path -LiteralPath $lock) {
    $other = 0
    [void][int]::TryParse((Get-Content -LiteralPath $lock -Raw), [ref]$other)
    # A lock left by a run that is gone is stale: Windows gives its process id
    # to other programs, so only a PowerShell still holding it counts.
    $holder = if ($other -and $other -ne $PID) { Get-Process -Id $other -ErrorAction SilentlyContinue }
    if ($holder -and ($holder.ProcessName -match '^(pwsh|powershell)$')) {
        Stop-Build "another build is running in this folder (process $other); let it finish or close it first."
    }
}
Write-Host '  Version A needs your Super Smash Bros. (N64) ROM.'
Write-Host '  Version B also needs Super Smash Bros. for Nintendo 3DS and Super Smash Bros. Ultimate, and adds Ike and Palutena.'
Write-Host ''
if (-not $Rom) {
    if (-not $Interactive) { Stop-Build 'no -Rom given.' }
    $Rom = Select-File 'Choose your Super Smash Bros. (N64, USA) ROM' 'N64 ROM (*.z64;*.n64;*.v64)|*.z64;*.n64;*.v64|All files (*.*)|*.*'
    if (-not $UltimateArc -and -not $Smash3DS -and (Read-YesNo 'Build Version B (needs the 3DS and Switch dumps too)?' $false)) {
        $Smash3DS = Select-File 'Choose Super Smash Bros. for Nintendo 3DS (USA), a decrypted cartridge image' '3DS cartridge image (*.3ds;*.cci)|*.3ds;*.cci|All files (*.*)|*.*'
        $UltimateArc = Select-File "Choose Super Smash Bros. Ultimate's data.arc (base game 1.0.0)" 'data.arc|data.arc|All files (*.*)|*.*'
    }
}
if ($UltimateArc -or $Smash3DS) {
    if (-not ($UltimateArc -and $Smash3DS)) { Stop-Build 'Version B needs both -Smash3DS and -UltimateArc (Version A needs neither).' }
    $Version = 'B'
} else {
    $Version = 'A'
}
foreach ($pair in @(@('Rom', $Rom), @('Smash3DS', $Smash3DS), @('UltimateArc', $UltimateArc))) {
    if (-not $pair[1]) { continue }
    $problem = Get-DumpProblem $pair[0] $pair[1]
    if ($problem) { Stop-Build $problem }
}
$Rom = (Resolve-Path -LiteralPath $Rom).Path
if ($Version -eq 'B') {
    $Smash3DS = (Resolve-Path -LiteralPath $Smash3DS).Path
    $UltimateArc = (Resolve-Path -LiteralPath $UltimateArc).Path
}

# melonDS: given, already here, or published (pins.json url); else ask.
$melonDir = Join-Path $Repo 'emulators\melonds'
$melonExe = Join-Path $melonDir 'melonDS.exe'
$melonReady = (Test-Path -LiteralPath $melonExe) -and (Get-Sha256 $melonExe) -eq $Pins.melonds.sha256
if (-not $MelonDS -and -not $melonReady -and -not $Pins.melonds.url) {
    if (-not $Interactive) { Stop-Build "pass -MelonDS <melonDS.exe> (the build with SHA-256 $($Pins.melonds.sha256))." }
    Write-Host "  The 1P intro's pictures are rendered with the project's melonDS build, which is not published yet."
    $MelonDS = Select-File 'Choose that melonDS.exe' 'melonDS.exe|melonDS.exe|All files (*.*)|*.*'
}
if ($MelonDS) {
    if (-not (Test-Path -LiteralPath $MelonDS -PathType Leaf)) { Stop-Build "-MelonDS: no such file: $MelonDS" }
    if ((Get-Sha256 $MelonDS) -ne $Pins.melonds.sha256) {
        Stop-Build "$MelonDS is not the project's melonDS build (SHA-256 $($Pins.melonds.sha256)); another build renders other pictures."
    }
}

# The PC.
$tc = $Pins.toolchain
$Tools = Expand-S64ToolsDir $(if ($ToolsDir) { $ToolsDir } else { $tc.dir })
$checks = [Collections.Generic.List[object]]::new()
function Add-Check([string]$Level, [string]$Text) { $checks.Add([pscustomobject]@{ Level = $Level; Text = $Text }) }
if (-not [Environment]::Is64BitOperatingSystem) { Add-Check 'FAIL' 'a 64-bit Windows is needed' }
if (([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Add-Check 'WARN' 'running as administrator is not needed, and a later run without it may not be able to change these files'
}
if ([System.Runtime.Intrinsics.X86.Avx2]::IsSupported -and [System.Runtime.Intrinsics.X86.Fma]::IsSupported) {
    Add-Check 'OK' 'the CPU has AVX2 and FMA'
} else {
    Add-Check 'FAIL' 'the CPU lacks AVX2 or FMA (Intel since 2013, AMD since 2015): the reference files are computed with them'
}
# A drive letter, no spaces, ASCII only: what MSYS2, make and the tools need.
function Test-PlainPath([string]$Path) { return $Path -match '^[A-Za-z]:\\' -and $Path -notmatch '\s' -and $Path -cmatch '^[\x21-\x7E]+$' }
$repoGB = if ($Version -eq 'B') { 9 } else { 6 }
if (-not (Test-PlainPath $Repo)) {
    Add-Check 'FAIL' "this folder's path is not on a drive letter or has spaces or non-ASCII characters, which the build tools cannot handle: move it (for example to C:\Smash64DS) and start again"
} else {
    if ($Repo.Length -gt 80) {
        Add-Check 'WARN' "this folder's path is $($Repo.Length) characters long; Windows limits paths to 260, so a shorter one (for example C:\Smash64DS) is safer"
    } else {
        Add-Check 'OK' "this folder: $Repo"
    }
    $repoFree = [Math]::Floor((Get-PSDrive -Name $Repo.Substring(0, 1)).Free / 1GB)
    if ($repoFree -lt $repoGB) { Add-Check 'FAIL' "$repoFree GB free on drive $($Repo.Substring(0, 2)); the build needs about $repoGB GB" }
    else { Add-Check 'OK' "$repoFree GB free on drive $($Repo.Substring(0, 2)) (the build needs about $repoGB GB)" }
}
$toolsExisted = Test-Path -LiteralPath $Tools
if (-not (Test-PlainPath $Tools)) {
    Add-Check 'FAIL' "the tools folder $Tools has spaces or non-ASCII characters: choose another with -ToolsDir"
} else {
    $linksOk = $false
    try { $linksOk = Test-S64HardLinks $Tools } catch { }
    if (-not $toolsExisted -and (Test-Path -LiteralPath $Tools) -and -not (Get-ChildItem -LiteralPath $Tools -Force)) {
        Remove-Item -LiteralPath $Tools   # the check made it; the install makes it again after the yes
    }
    if ($linksOk) { Add-Check 'OK' "tools folder: $Tools" }
    else { Add-Check 'FAIL' "the tools folder $Tools cannot be written, or its drive has no hard links (a pooled or FAT drive): choose a folder on a plain NTFS drive with -ToolsDir" }
}

# What is missing: each with its download size.
$devkitRoot = Get-S64DevkitProRoot $tc $Tools
$pythonRoot = Join-Path $Tools "python-$($tc.python.version)"
$need = [Collections.Generic.List[string]]::new()
$mb = 0
if (-not (Test-Path -LiteralPath (Join-Path $devkitRoot '.s64-complete'))) {
    $need.Add("devkitPro for Nintendo DS: MSYS2 and $($tc.packages.Count) pinned packages ($($tc.msys2.mb + $tc.packages_mb) MB)")
    $mb += $tc.msys2.mb + $tc.packages_mb
}
if (-not (Test-S64Stamp (Join-Path $pythonRoot '.s64-complete') "$($tc.python.sha256);$($tc.python.tcltk.sha256)")) {
    $need.Add("Python $($tc.python.version) with tkinter ($($tc.python.mb + $tc.python.tcltk.mb) MB)")
    $mb += $tc.python.mb + $tc.python.tcltk.mb
}
# Git for Windows (its version names it), not an MSYS2 or Cygwin git that may
# come first on PATH; else a private MinGit.
$systemGit = $null
foreach ($g in @(Get-Command git.exe -All -ErrorAction SilentlyContinue)) {
    if ("$(& $g.Source --version 2>$null)" -match '\.windows\.') { $systemGit = $g.Source; break }
}
$privateGit = Join-Path $Tools "git-$($tc.git.version)\cmd\git.exe"
if (-not $systemGit -and -not (Test-S64Stamp (Join-Path (Split-Path (Split-Path $privateGit)) '.s64-complete') $tc.git.sha256)) {
    $need.Add("Git $($tc.git.version), as this PC has no Git for Windows ($($tc.git.mb) MB)")
    $mb += $tc.git.mb
}
# The build's Python packages, stamped once pip has installed and checked them,
# so a run that continues a build lists no download for them. The stamp names
# the Python the venv must come from, so another -ToolsDir lists them again.
$venv = Join-Path $Repo 'builds\release-venv'
$venvStamp = Join-Path $venv '.s64-requirements'
$venvWant = "$pythonRoot;$(Get-Sha256 (Join-Path $Repo 'scripts\release\requirements.txt'))"
if (-not (Test-S64Stamp $venvStamp $venvWant)) {
    $need.Add('the build''s Python packages, from PyPI (about 70 MB)')
    $mb += 70
}
if (-not $MelonDS -and -not $melonReady) {
    $need.Add("the project's melonDS build, from its GitHub release (17 MB)")
    $mb += 17
}
$hasSubmodules = @($Pins.submodules.Keys | Where-Object { Test-Path -LiteralPath (Join-Path $Repo "$_\.git") }).Count -eq $Pins.submodules.Count
if (-not $hasSubmodules) {
    $need.Add('Smash Remix and Remix EXTRA, at their pinned commits, into this folder (about 110 MB)')
    $mb += 110
}
if ($need.Count -and (Test-PlainPath $Tools)) {
    $toolsFree = [Math]::Floor((Get-PSDrive -Name $Tools.Substring(0, 1)).Free / 1GB)
    if ($toolsFree -lt 3) { Add-Check 'FAIL' "$toolsFree GB free on drive $($Tools.Substring(0, 2)); the tools need about 3 GB" }
}

Write-Host "Version $Version" -ForegroundColor Green
Write-Host "  N64 ROM               $Rom"
if ($Version -eq 'B') {
    Write-Host "  3DS cartridge image   $Smash3DS"
    Write-Host "  Ultimate data.arc     $UltimateArc"
}
Write-Host '  Your dumps are only read: nothing changes them and nothing is sent anywhere.'
Write-Host ''
Write-Host 'Checks'
foreach ($c in $checks) {
    $color = switch ($c.Level) { 'OK' { 'Green' } 'WARN' { 'Yellow' } default { 'Red' } }
    Write-Host ("  [{0,-4}] {1}" -f $c.Level, $c.Text) -ForegroundColor $color
}
if (@($checks | Where-Object Level -eq 'FAIL').Count) { Stop-Build 'a check failed (above); nothing was downloaded or installed.' }
Write-Host ''
if ($need.Count) {
    Write-Host "It will download about $mb MB:"
    $need | ForEach-Object { Write-Host "  - $_" }
} else {
    Write-Host 'Nothing to download: the tools and packages it needs are already here.'
}
Write-Host "The tools go into $Tools, the rest into this folder. Nothing else on this PC changes."
Write-Host ''
Write-Host 'Then it builds the ROM: from about 15 minutes (25 for Version B) on a fast PC to an hour or more on an older one. While the 1P'
Write-Host 'intro''s pictures render, two melonDS windows open minimized (-BakeSlots changes how many): leave them'
Write-Host 'alone. Ctrl+C stops the build; build.cmd continues it.'
Write-Host "To remove everything later, delete this folder and $Tools."
Write-Host ''
if ($CheckOnly) { Write-Host 'Checked only (-CheckOnly): nothing was downloaded or installed.'; exit 0 }
if ($Interactive -and -not (Read-YesNo 'Start?' $true)) { Write-Host 'Stopped: nothing was downloaded or installed.'; exit 1 }

Set-Content -LiteralPath $lock -Value $PID -NoNewline
Set-Content -LiteralPath $BuildLog -Value (@("Smash64DS build, $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')") + $BuildLogLines)
$BuildLogOpen = $true
$ContentIds = @(1..11) + @(13..18)
$ContentNames = @('FALCO', 'GANONDORF', 'WOLF', 'BOWSER', 'MARTH', 'ROY', 'WARIO', 'PEACH', 'CRASH', 'LANKY',
    'SHEIK', 'SONIC', 'DEDEDE', 'PIANO', 'METAKNIGHT', 'MRGAW', 'SNAKE')
if ($Version -eq 'B') {
    $ContentIds += @(19, 20)
    $ContentNames += @('IKE', 'PALUTENA')
}
# The frame rate on the lower screen starts switched off: SELECT on the title screen
# shows it (gNdsDebugText, src/nds/nds_platform.c).
$Flags = @($ContentNames | ForEach-Object { "NDS_P4_$_=1" }) + @('NDS_P5=1', 'NDS_BATTLE_FPS_HUD_DRAW=0')

# -- 1. the tools ----------------------------------------------------------------
Write-Step '1/8 Installing the tools'
# Git never waits for a password or a question: a public clone needs none.
$env:GIT_TERMINAL_PROMPT = '0'
$env:GCM_INTERACTIVE = 'never'
# Python, MinGit and melonDS install on threads of their own while devkitPro
# installs, and a ZIP download's Remix sources clone meanwhile (on a PC without
# Git, once MinGit is in).
# pip's download cache in the tools folder, not the user's AppData: the plan
# promises nothing outside this folder and the tools folder (a fresh PC showed
# %LOCALAPPDATA%\pip left behind).
$env:PIP_CACHE_DIR = Join-Path $Tools 'pip-cache'
$pySide = Start-Side {
    param($Pin, $Dir, $Venv, $Requirements)
    $pyBase = Install-S64Python $Pin $Dir
    $py = Join-Path $Venv 'Scripts\python.exe'
    # The venv must come from the pinned Python: recreate one made from another.
    $cfg = Join-Path $Venv 'pyvenv.cfg'
    $venvHome = if (Test-Path -LiteralPath $cfg) { (Select-String -LiteralPath $cfg -Pattern '^home\s*=\s*(.+)$').Matches.Groups[1].Value.Trim() } else { '' }
    if ((Test-Path -LiteralPath $Venv) -and $venvHome -ne (Split-Path $pyBase)) { Remove-Item -LiteralPath $Venv -Recurse -Force }
    if (-not (Test-Path -LiteralPath $py)) {
        Invoke-Logged 'venv' $pyBase @('-m', 'venv', $Venv) | Out-Null
    }
    Invoke-Logged 'pip' $py @('-m', 'pip', 'install', '--disable-pip-version-check', '-q', '--prefer-binary', '-r',
        $Requirements) | Out-Null
    $frozen = @(& $py -m pip freeze --disable-pip-version-check) -join "`n"
    foreach ($req in @(Get-Content $Requirements | Where-Object { $_ -match '^[A-Za-z]' })) {
        if ($frozen -notmatch [regex]::Escape($req)) { Stop-Build "the release Python does not have $req" }
    }
    $pyBase
} @($tc.python, $Tools, $venv, (Join-Path $Repo 'scripts\release\requirements.txt'))
$gitSide = if ($systemGit) { $null } else { Start-Side { param($Pin, $Dir) Install-S64Git $Pin $Dir } @($tc.git, $Tools) }
$melonSide = $null
if ((-not $MelonDS) -and (-not $melonReady)) {
    $melonSide = Start-Side {
        param($Url, $MelonDir, $MelonExe)
        # The published build: melonDS.exe itself, or a .zip holding it.
        New-Item -ItemType Directory -Force $MelonDir | Out-Null
        $download = Join-Path $MelonDir ('download' + [IO.Path]::GetExtension(([uri]$Url).AbsolutePath))
        Write-Host "    downloading melonDS from $Url"
        Invoke-WebRequest -Uri $Url -OutFile $download -MaximumRetryCount 3 -RetryIntervalSec 5
        if ($download -like '*.zip') {
            $unpacked = Join-Path $MelonDir 'download'
            Expand-Archive -LiteralPath $download -DestinationPath $unpacked -Force
            $found = Get-ChildItem -LiteralPath $unpacked -Recurse -Filter 'melonDS.exe' | Select-Object -First 1
            if (-not $found) { Stop-Build "$Url holds no melonDS.exe." }
            Move-Item -LiteralPath $found.FullName -Destination $MelonExe -Force
            Remove-Item -LiteralPath $download -Force
            Remove-Item -LiteralPath $unpacked -Recurse -Force
        } else {
            Move-Item -LiteralPath $download -Destination $MelonExe -Force
        }
    } @($Pins.melonds.url, $melonDir, $melonExe)
}
$clones = if ($systemGit) { Start-SourceClones $systemGit } else { $null }
$dkp = Install-S64DevkitPro $tc $Tools
$make = Join-Path $dkp 'msys2\usr\bin\make.exe'
$pyBase = Receive-Side $pySide
$Git = if ($systemGit) { $systemGit } else { Receive-Side $gitSide }
if ($null -eq $clones) { $clones = Start-SourceClones $Git }
$Py = Join-Path $venv 'Scripts\python.exe'
Set-Content -LiteralPath $venvStamp -Value $venvWant -NoNewline
if ($MelonDS) {
    New-Item -ItemType Directory -Force $melonDir | Out-Null
    if ((Resolve-Path -LiteralPath $MelonDS).Path -ne $melonExe) { Copy-Item -LiteralPath $MelonDS -Destination $melonExe -Force }
} elseif ($melonSide) {
    Receive-Side $melonSide | Out-Null
}
if ((Get-Sha256 $melonExe) -ne $Pins.melonds.sha256) {
    Stop-Build "$melonExe is not the pinned melonDS build (SHA-256 $($Pins.melonds.sha256))."
}
Write-Host "    devkitPro ($dkp), Python $($tc.python.version), Git, melonDS"
$env:DEVKITPRO = $dkp -replace '\\', '/'
$env:DEVKITARM = (Join-Path $dkp 'devkitARM') -replace '\\', '/'
$env:PYTHONHASHSEED = '0'
# numpy's matrix products and solvers run in OpenBLAS, which picks its kernels
# by CPU (AVX-512 ones on many) and splits long sums by thread count. One kernel
# set and one thread make them compute alike on every PC; the reference files
# are unchanged by it (2026-12-17).
$env:OPENBLAS_CORETYPE = 'Haswell'
$env:OPENBLAS_NUM_THREADS = '1'
# Physical cores: Palutena's skirt and the Remix songs run one worker a core
# (half the threads counted that on a PC whose cores run two each, but a
# whole half of one whose cores run one).
try {
    $cores = (Get-CimInstance -ClassName Win32_Processor -ErrorAction Stop | Measure-Object -Property NumberOfCores -Sum).Sum
    if ($cores -ge 1) { $env:SMASH64DS_CORES = "$cores" }
} catch { }
$env:PATH = @((Join-Path $venv 'Scripts'), (Split-Path $Git), (Join-Path $dkp 'msys2\usr\bin'),
    (Join-Path $dkp 'tools\bin'), $env:PATH) -join ';'

# -- 2. sources ---------------------------------------------------------------
Write-Step '2/8 Checking the sources'
if (Test-Path (Join-Path $Repo '.git')) {
    Update-Submodules $Git
}
$zipDownload = -not (Test-Path (Join-Path $Repo '.git'))
foreach ($c in $clones) {
    Write-Host "    cloning $($c.Path)"
    Complete-SourceClone $Git $c
    if (Test-Path -LiteralPath $c.Dir) { Remove-Item -LiteralPath $c.Dir -Recurse -Force }   # empty, or a stopped clone
    # A rename, tried again for a minute: an antivirus scanning the new
    # files can hold the folder (Move-Item then copied part of it, found
    # on a PC with Defender).
    for ($try = 1; ; $try++) {
        try { [System.IO.Directory]::Move($c.Tmp, $c.Dir); break }
        catch {
            if ($try -ge 30) {
                Stop-Build "could not move $($c.Tmp) to $($c.Dir) ($($_.Exception.Message)); run build.cmd again"
            }
            Start-Sleep -Seconds 2
        }
    }
}
foreach ($path in $Pins.submodules.Keys) {
    $dir = Join-Path $Repo $path
    # A ZIP download's folders were checked (and cloned) in step 1.
    if ((-not $zipDownload) -and -not (Test-SourceComplete $Git $dir $false)) {
        Stop-Build "$path is not checked out; run: git submodule update --init"
    }
    $head = (& $Git -C $dir rev-parse HEAD).Trim()
    if ($head -ne $Pins.submodules[$path]) { Stop-Build "$path is at $head, not the pinned $($Pins.submodules[$path])." }
}
Write-Host '    Smash Remix and Remix EXTRA at their pinned commits'

# -- 3. from the N64 ROM ------------------------------------------------------
Write-Step '3/8 Extracting from the N64 ROM'
$out = Invoke-Logged 'rom-assets' $Py @('scripts\release\rom_assets.py', '--rom', $Rom, '--digests')
foreach ($line in $out) {
    if ($line -match '^digest (\w+) \(\d+ files\): ([0-9a-f]{64})$') {
        if ($Expected.rom_assets[$Matches[1]] -ne $Matches[2]) {
            Stop-Build "the $($Matches[1]) files made from your ROM differ from the reference (Python or package versions?)"
        }
    }
}
Write-Host '    O2R, relocData and credits: reference digests'
# The audio renders (every CPU thread) run while step 4 stages Remix and
# EXTRA (mostly one): they read the O2R files above, staging the ROM copy.
$audioRun = Start-Logged 'audio' $Py @('scripts\release\audio_renders.py')

# -- 4. Smash Remix and EXTRA -------------------------------------------------
Write-Step '4/8 Applying Smash Remix and Remix EXTRA to your ROM'
$staging = Join-Path $Repo 'builds\p4-staging\extra-96621af'
$manifest = Join-Path $staging 'staging-manifest.json'
$stagingOk = $false
if (Test-Path $manifest) {
    $m = Get-Content $manifest -Raw | ConvertFrom-Json -AsHashtable
    $stagingOk = ($m.sha1['ssb64asm.z64'] -eq $Expected.staging_sha1['ssb64asm.z64'])
}
if (-not $stagingOk) {
    if (Test-Path $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
    Invoke-Logged 'staging' $Py @('scripts\p4\stage_extra.py', '--rom', (Join-Path $Repo 'builds\release-inputs\baserom.us.z64'),
        '--dest', $staging, '--python', $Py) | Out-Null
    $m = Get-Content $manifest -Raw | ConvertFrom-Json -AsHashtable
    foreach ($f in $Expected.staging_sha1.Keys) {
        if ($m.sha1[$f] -ne $Expected.staging_sha1[$f]) { Stop-Build "the Remix/EXTRA staging's $f differs from the reference" }
    }
}
Write-Host '    staging: reference digests'
Wait-Logged $audioRun
Get-Content -LiteralPath $audioRun.Log -Tail 2 | ForEach-Object { Write-Host "    $_" }

# -- 5. Version B: Ike and Palutena ---------------------------------------------
Write-Step '5/8 Ike and Palutena'
if ($Version -eq 'B') {
    Invoke-Logged 'p6-inputs' $Py @('scripts\release\p6_inputs.py', '--arc', $UltimateArc,
        '--3ds', $Smash3DS) | ForEach-Object { Write-Host "    $_" }
    # Palutena's gate again: its wings' table poses her through her content
    # export, which copies the gate (p6_inputs.py wrote a provisional one), so
    # make her export (the inner make's target), then the gate as the owner's.
    $msysRoot = '/' + $Repo.Substring(0, 1).ToLower() + ($Repo.Substring(2) -replace '\\', '/')
    $exportBuild = Join-Path $Repo 'builds\release-export-B'
    New-Item -ItemType Directory -Force $exportBuild | Out-Null
    Invoke-Logged 'make-export-palutena' $make (@('--no-print-directory', '-C', $exportBuild, '-f', "$msysRoot/Makefile",
        "PROJECT_ROOT=$msysRoot", 'BUILD=builds/release-export-B', 'TARGET=smash64ds') + $Flags +
        @("-j$([Environment]::ProcessorCount)", "$msysRoot/builds/p4-staging/export-x/palutena/resolved.json")) | Out-Null
    Invoke-Logged 'p6-gate' $Py @('scripts\release\p6_inputs.py', '--arc', $UltimateArc, '--gate') |
        ForEach-Object { Write-Host "    $_" }
} else {
    Write-Host '    Version A: skipped'
}

# -- 6. the 1P intro's fighter pictures ---------------------------------------
Write-Step '6/8 Rendering the 1P intro pictures (melonDS)'
$slots = if ($BakeSlots) { $BakeSlots } elseif ([Environment]::ProcessorCount -le 4) { 1 } else { 2 }
Invoke-ProjectScript (Join-Path $Repo 'scripts\New-MelonDSRunnerSlots.ps1') @{ Count = $slots; Force = $true } (Join-Path $Logs 'melonds-slots.log')
$bakeBuild = "builds/release-bake-$Version"
Invoke-Logged "make-bake-$Version" $make (@('-C', $Repo, 'TARGET=smash64ds', "BUILD=$bakeBuild",
    "NDS_OUTPUT_ROOT=$((Join-Path $Repo $bakeBuild) -replace '\\', '/')") + $Flags + @('NDS_MENU_WALK=1', 'NDS_1P_INTRO_BAKE=1')) | Out-Null
# The ROM's own build (step 7) runs meanwhile: only its last steps need the
# pictures, and step 7 makes them again once they are in. It leaves the
# melonDS instances two cores each: on every thread it slowed them by a
# third, and it has minutes to spare.
$build = "builds/release-$Version"
$romOut = (Join-Path $Repo $build) -replace '\\', '/'
$cores = if ($env:SMASH64DS_CORES) { [int]$env:SMASH64DS_CORES } else { [Math]::Max(1, [Math]::Floor([Environment]::ProcessorCount / 2)) }
$romJobs = [Math]::Max(1, $cores - 2 * $slots)
$early = Start-Logged "make-$Version-early" $make (@('-C', $Repo, 'TARGET=smash64ds', "BUILD=$build",
    "NDS_OUTPUT_ROOT=$romOut", "NDS_JOBS=$romJobs") + $Flags)
$raw = Join-Path $Repo "builds\release-inputs\intro-raw-$Version"
# Captures are reused on a rerun (-SkipExisting) only if the bake ROM is the same.
$bakeRomSha = Get-Sha256 (Join-Path $Repo "$bakeBuild\smash64ds.nds")
$stamp = Join-Path $raw 'bake-rom.sha256'
if ((Test-Path $raw) -and (-not (Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $bakeRomSha)) {
    Remove-Item -LiteralPath $raw -Recurse -Force
}
New-Item -ItemType Directory -Force $raw | Out-Null
Set-Content -LiteralPath $stamp -Value $bakeRomSha -NoNewline
# A capture now and then fails for no lasting reason (NO CAPTURE, a pair of
# them at once on a busy PC): bake the missing pictures again, up to three
# passes (-SkipExisting keeps the captured ones).
$failed = @()
for ($pass = 1; $pass -le 3; $pass++) {
    $bakeLog = Join-Path $Logs ("intro-bake-$Version" + $(if ($pass -gt 1) { "-pass$pass" } else { '' }) + '.log')
    Invoke-ProjectScript (Join-Path $Repo 'scripts\menus\bake_1p_intro_stills.ps1') @{
        Slots = [int[]](0..($slots - 1)); RomDir = $bakeBuild; OutDir = $raw; Contents = [int[]]$ContentIds
        Metal = $true; SkipExisting = $true; TimeoutSeconds = 400; PerBoot = 0 } $bakeLog
    # One line per job: "<still> BAKED ..." or "<still> TIMEOUT / HALT ... / NO CAPTURE".
    $failed = @(Get-Content -LiteralPath $bakeLog | Where-Object { $_ -match '^\S+ ' -and $_ -notmatch '^jobs:' -and $_ -notmatch ' BAKED ' })
    if (-not $failed) { break }
    if ($pass -lt 3) {
        Write-Host "    $($failed.Count) picture(s) not captured ($(@($failed | ForEach-Object { ($_ -split ' ')[0] }) -join ', ')): baking them again"
    }
}
if ($failed) { $failed | Select-Object -First 5 | ForEach-Object { Write-Host "    $_" }; Stop-Build "the intro bake failed three times. Log: $bakeLog" }
$packed = Join-Path $Repo "builds\release-inputs\intro-$Version"
if (Test-Path $packed) { Remove-Item -LiteralPath $packed -Recurse -Force }
New-Item -ItemType Directory -Force $packed | Out-Null
Invoke-Logged "intro-pack-$Version" $Py @('scripts\menus\pack_1p_intro_stills.py', $raw, $packed) | Out-Null
$stills = @(Get-ChildItem -LiteralPath $packed -Filter '*.s1i')
$wantStills = if ($Version -eq 'B') { 432 } else { 408 }
if ($stills.Count -ne $wantStills) { Stop-Build "the intro bake made $($stills.Count) pictures, not $wantStills." }
# The ROM's early build read assets\intro (the last run's pictures): it ends
# before they change.
Wait-Logged $early
# The build stages assets\intro\*.s1i by wildcard: it must hold exactly this version's set.
$intro = Join-Path $Repo 'assets\intro'
New-Item -ItemType Directory -Force $intro | Out-Null
$keep = @{}
foreach ($s in $stills) { $keep[$s.Name] = $true; Copy-Item -LiteralPath $s.FullName -Destination (Join-Path $intro $s.Name) -Force }
Get-ChildItem -LiteralPath $intro -Filter '*.s1i' | Where-Object { -not $keep[$_.Name] } | ForEach-Object { Remove-Item -LiteralPath $_.FullName }
Write-Host "    $($stills.Count) pictures on $slots melonDS instance(s)"

# -- 7. the ROM -----------------------------------------------------------------
Write-Step '7/8 Building the ROM'
# The early build staged the last run's pictures: this version's set only.
$staged = Join-Path $Repo "$build\nitrofs\intro"
if (Test-Path -LiteralPath $staged) { Remove-Item -LiteralPath $staged -Recurse -Force }
$makeLog = Invoke-Logged "make-$Version" $make (@('-C', $Repo, 'TARGET=smash64ds', "BUILD=$build", "NDS_OUTPUT_ROOT=$romOut") + $Flags)
$nds = Join-Path $Repo "$build\smash64ds.nds"
if (-not (Test-Path $nds)) { Stop-Build "make finished without $nds" }

# -- 8. check -----------------------------------------------------------------
Write-Step '8/8 Checking the ROM'
$sha = Get-Sha256 $nds
$buildId = ($makeLog | Select-String -Pattern 'build id ([0-9a-f]+)' | Select-Object -Last 1).Matches.Groups[1].Value
Write-Host "    $nds"
Write-Host "    $((Get-Item $nds).Length) bytes, SHA-256 $sha, wireless build id $buildId"
$reference = $Expected["rom_$Version"]
if ($reference) {
    if ($sha -eq $reference['sha256']) {
        Write-Host '    Matches the reference ROM: it plays wirelessly with every other build of this version.' -ForegroundColor Green
    } else {
        Write-Host '    Differs from the reference ROM: it will not play wirelessly with other builds.' -ForegroundColor Yellow
    }
}
Write-Host ("Done in {0:0} minutes." -f $Clock.Elapsed.TotalMinutes) -ForegroundColor Green
Remove-Item -LiteralPath $lock -ErrorAction SilentlyContinue
