# The release build's own tools, dot-sourced by build.ps1 (it defines
# Stop-Build, Invoke-Logged and Get-Sha256). They go into one folder, the
# tools folder (pins.json toolchain.dir, or build.ps1 -ToolsDir), and nowhere
# else on the PC:
#
#   devkitpro-<pins>\   an MSYS2 base snapshot with devkitPro's pinned packages
#                       and make; /opt/devkitpro is this folder, as devkitPro's
#                       own MSYS2 maps C:\devkitPro, so DEVKITPRO points here
#   python-<version>\   CPython from its NuGet package (no installer, no registry)
#   git-<version>\      MinGit, only when the PC has no Git
#   downloads\          the archives, kept so a reinstall needs no download
#
# Every download is checked against its pinned SHA-256 before it is used. A
# component is finished when its stamp file exists; an unfinished one is
# removed and installed again, so a stopped install resumes cleanly. New pins
# install beside the old ones (devkitpro-<hash of its pins>).

function Expand-S64ToolsDir([string]$Dir) {
    return [IO.Path]::GetFullPath([Environment]::ExpandEnvironmentVariables($Dir)).TrimEnd('\')
}

# Hard links: devkitPro's packages install some programs as hard links, which
# a pooled or FAT drive cannot make (pacman then leaves them out).
function Test-S64HardLinks([string]$Dir) {
    New-Item -ItemType Directory -Force $Dir | Out-Null
    $a = Join-Path $Dir '.s64-hardlink-test'
    $b = "$a.link"
    Remove-Item -LiteralPath $a, $b -ErrorAction SilentlyContinue
    Set-Content -LiteralPath $a -Value 'x'
    try {
        New-Item -ItemType HardLink -Path $b -Target $a -ErrorAction Stop | Out-Null
        return $true
    } catch {
        return $false
    } finally {
        Remove-Item -LiteralPath $a, $b -ErrorAction SilentlyContinue
    }
}

# Downloads Url to Path (via Path.part) unless Path is already there with the
# pinned SHA-256; three tries. Returns Path.
function Save-S64Download([string]$Url, [string]$Sha256, [string]$Path, [string]$What) {
    if ((Test-Path -LiteralPath $Path) -and (Get-Sha256 $Path) -eq $Sha256) { return $Path }
    New-Item -ItemType Directory -Force (Split-Path $Path) | Out-Null
    $part = "$Path.part"
    $problem = ''
    Write-Host "    downloading $What"
    for ($try = 1; $try -le 3; $try++) {
        try {
            Invoke-WebRequest -Uri $Url -OutFile $part -MaximumRetryCount 2 -RetryIntervalSec 5
            $got = Get-Sha256 $part
            if ($got -eq $Sha256) {
                Move-Item -LiteralPath $part -Destination $Path -Force
                return $Path
            }
            $problem = "it arrived with SHA-256 $got, not the pinned $Sha256"
        } catch {
            $problem = $_.Exception.Message
        }
        Start-Sleep -Seconds (5 * $try)
    }
    Remove-Item -LiteralPath $part -ErrorAction SilentlyContinue
    Stop-Build "could not download $What from $Url ($problem). Check the internet connection and run the build again."
}

function Test-S64Stamp([string]$Stamp, [string]$Value) {
    return (Test-Path -LiteralPath $Stamp) -and ((Get-Content -LiteralPath $Stamp -Raw).Trim() -eq $Value)
}

# Unpacks a zip (a .nupkg is one) into Root, through Root.tmp; Inner names the
# zip's folder that becomes Root ('' for the whole zip).
function Expand-S64Zip([string]$Zip, [string]$Root, [string]$Inner) {
    $tmp = "$Root.tmp"
    foreach ($dir in @($tmp, $Root)) {
        if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($Zip, $tmp)
    if ($Inner) {
        Move-Item -LiteralPath (Join-Path $tmp $Inner) -Destination $Root
        Remove-Item -LiteralPath $tmp -Recurse -Force
    } else {
        Move-Item -LiteralPath $tmp -Destination $Root
    }
}

# CPython from its NuGet package, plus python.org's tkinter component (the
# package has none; Remix EXTRA imports it), unpacked into it by an
# administrative msiexec, which installs and registers nothing. Returns
# python.exe.
function Install-S64Python([hashtable]$Pin, [string]$Dir) {
    $root = Join-Path $Dir "python-$($Pin.version)"
    $exe = Join-Path $root 'python.exe'
    $stamp = Join-Path $root '.s64-complete'
    $want = "$($Pin.sha256);$($Pin.tcltk.sha256)"
    if (Test-S64Stamp $stamp $want) { return $exe }
    $pkg = Save-S64Download $Pin.url $Pin.sha256 (Join-Path $Dir "downloads\python-$($Pin.version).nupkg") "Python $($Pin.version) ($($Pin.mb) MB)"
    $msi = Save-S64Download $Pin.tcltk.url $Pin.tcltk.sha256 (Join-Path $Dir "downloads\python-$($Pin.version)-tcltk.msi") "Python's tkinter ($($Pin.tcltk.mb) MB)"
    Expand-S64Zip $pkg $root 'tools'
    # Its DLLs, Lib and tcl folders unpack straight into the Python folder (a
    # copy a file at a time from a folder of their own took over half a
    # minute); the administrative install's copy of the .msi and the
    # package's import library go again.
    $p = Start-Process -FilePath 'msiexec.exe' -Wait -PassThru -WindowStyle Hidden `
        -ArgumentList @('/a', "`"$msi`"", '/qn', "TARGETDIR=`"$root`"")
    if ($p.ExitCode -ne 0) { Stop-Build "tkinter's package did not unpack (msiexec exit $($p.ExitCode))" }
    foreach ($extra in @((Split-Path $msi -Leaf), 'libs\_tkinter.lib')) {
        Remove-Item -LiteralPath (Join-Path $root $extra) -ErrorAction SilentlyContinue
    }
    $check = & $exe -c 'import sys, venv, ensurepip, tkinter; print(sys.version.split()[0])' 2>&1
    if ("$check".Trim() -ne $Pin.version) { Stop-Build "the installed Python does not run ($check)" }
    Set-Content -LiteralPath $stamp -Value $want -NoNewline
    return $exe
}

# MinGit, for a PC without Git. Returns git.exe.
function Install-S64Git([hashtable]$Pin, [string]$Dir) {
    $root = Join-Path $Dir "git-$($Pin.version)"
    $exe = Join-Path $root 'cmd\git.exe'
    $stamp = Join-Path $root '.s64-complete'
    if (Test-S64Stamp $stamp $Pin.sha256) { return $exe }
    $zip = Save-S64Download $Pin.url $Pin.sha256 (Join-Path $Dir "downloads\mingit-$($Pin.version).zip") "Git $($Pin.version) ($($Pin.mb) MB)"
    Expand-S64Zip $zip $root ''
    if (-not (Test-Path -LiteralPath $exe)) { Stop-Build "the Git archive holds no cmd\git.exe" }
    Set-Content -LiteralPath $stamp -Value $Pin.sha256 -NoNewline
    return $exe
}

function Get-S64DevkitProRoot([hashtable]$Toolchain, [string]$Dir) {
    $text = $Toolchain.msys2.sha256 + ';' + (($Toolchain.packages | ForEach-Object { $_.sha256 }) -join ';')
    $sha = [Security.Cryptography.SHA256]::Create()
    $hash = -join ($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($text))[0..5] | ForEach-Object { $_.ToString('x2') })
    return Join-Path $Dir "devkitpro-$hash"
}

# Runs a command in the toolchain's MSYS2 (a login shell, as devkitPro's own
# MSYS2 runs) with its output in builds\release-logs\<Name>.log. A failure stops
# the build; with -MayFail it does not, and the caller looks at what came of it.
function Invoke-S64Msys([string]$Name, [string]$Root, [string]$Command, [switch]$MayFail) {
    $saved = @{ MSYSTEM = $env:MSYSTEM; CHERE_INVOKING = $env:CHERE_INVOKING }
    $env:MSYSTEM = 'MSYS'
    $env:CHERE_INVOKING = '1'
    try {
        $bash = Join-Path $Root 'msys2\usr\bin\bash.exe'
        if ($MayFail) { & $bash -lc $Command *> (Join-Path $Logs "$Name.log") }
        else { Invoke-Logged $Name $bash @('-lc', $Command) | Out-Null }
    } finally {
        $env:MSYSTEM = $saved.MSYSTEM
        $env:CHERE_INVOKING = $saved.CHERE_INVOKING
    }
}

# The pinned package files, into Cache (the MSYS2's own pacman cache): pacman
# downloads them (devkitPro's server serves pacman) and each file is checked. One
# the servers no longer have, or have changed, comes from the project's release
# of the same files (pins.json, packages_mirror), checked by the same SHA-256.
function Save-S64Packages([hashtable]$Toolchain, [string]$Root, [string]$Cache) {
    Write-Host "    downloading devkitPro's packages ($($Toolchain.packages_mb) MB)"
    $urls = ($Toolchain.packages | ForEach-Object { $_.url }) -join ' '
    $missing = @($Toolchain.packages)
    for ($try = 1; $try -le 3 -and $missing.Count; $try++) {
        Invoke-S64Msys 'toolchain-download' $Root -MayFail `
            "pacman --config /etc/pacman-s64.conf -U --downloadonly --noconfirm $urls"
        $missing = @(foreach ($p in $Toolchain.packages) {
            $f = Join-Path $Cache $p.file
            if (-not (Test-Path -LiteralPath $f) -or (Get-Sha256 $f) -ne $p.sha256) {
                Remove-Item -LiteralPath $f -ErrorAction SilentlyContinue
                $p
            }
        })
    }
    foreach ($p in $missing) {
        Save-S64Download "$($Toolchain.packages_mirror)/$($p.file)" $p.sha256 (Join-Path $Cache $p.file) `
            "$($p.file) from the project's copy" | Out-Null
    }
}

# devkitPro for Nintendo DS. Returns its root (DEVKITPRO).
function Install-S64DevkitPro([hashtable]$Toolchain, [string]$Dir) {
    $root = Get-S64DevkitProRoot $Toolchain $Dir
    $stamp = Join-Path $root '.s64-complete'
    if (Test-Path -LiteralPath $stamp) { return $root }
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }

    # 1. The MSYS2 base snapshot (a 7-Zip self-extractor holding msys64\).
    $leaf = Split-Path ([uri]$Toolchain.msys2.url).AbsolutePath -Leaf
    $base = Save-S64Download $Toolchain.msys2.url $Toolchain.msys2.sha256 (Join-Path $Dir "downloads\$leaf") "MSYS2 ($($Toolchain.msys2.mb) MB)"
    $tmp = "$root.tmp"
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
    New-Item -ItemType Directory -Force $tmp | Out-Null
    Write-Host '    unpacking MSYS2'
    & $base -y "-o$tmp" | Out-Null
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $tmp 'msys64'))) {
        Stop-Build "the MSYS2 archive did not unpack (exit $LASTEXITCODE)"
    }
    New-Item -ItemType Directory -Force $root | Out-Null
    Move-Item -LiteralPath (Join-Path $tmp 'msys64') -Destination (Join-Path $root 'msys2')
    Remove-Item -LiteralPath $tmp -Recurse -Force
    $msys = Join-Path $root 'msys2'

    # 2. /opt/devkitpro is this root; pacman without repositories, so nothing is
    # synced or upgraded: it installs exactly the pinned files.
    Add-Content -LiteralPath (Join-Path $msys 'etc\fstab') -Encoding ascii `
        -Value "$($root -replace '\\', '/') /opt/devkitpro ntfs binary,posix=0,noacl,user 0 0"
    $conf = @(
        '# The Smash64DS toolchain: no repositories. build.ps1 has pacman download'
        '# the pinned package files by URL, checks their SHA-256, then installs them.'
        '[options]', 'HoldPkg = pacman', 'Architecture = auto', 'CheckSpace', 'ParallelDownloads = 5',
        'SigLevel = Never', 'LocalFileSigLevel = Never') -join "`n"
    [IO.File]::WriteAllText((Join-Path $msys 'etc\pacman-s64.conf'), "$conf`n")
    # The first login would make a keyring for signed packages and ask servers on
    # the internet for each of its keys, one after another: where they do not
    # answer, that stood for an hour and more (issue 9). Nothing here is signed
    # (SigLevel above); the build checks each package against its pinned SHA-256.
    Remove-Item -LiteralPath (Join-Path $msys 'etc\post-install\07-pacman-key.post')
    Write-Host '    setting up MSYS2'
    Invoke-S64Msys 'toolchain-msys2-setup' $root 'true'

    # 3. The pinned packages, downloaded and checked; then pacman installs them.
    Save-S64Packages $Toolchain $root (Join-Path $msys 'var\cache\pacman\pkg')
    Write-Host "    installing devkitPro"
    $files = ($Toolchain.packages | ForEach-Object { "/var/cache/pacman/pkg/$($_.file)" }) -join ' '
    Invoke-S64Msys 'toolchain-install' $root "pacman --config /etc/pacman-s64.conf -U --noconfirm $files"
    # Every program the makefiles run, from this install alone: one another
    # devkitPro on PATH would otherwise supply (cmp was missed that way).
    foreach ($tool in @('devkitARM\bin\arm-none-eabi-gcc.exe', 'devkitARM\bin\arm-none-eabi-objcopy.exe',
            'devkitARM\bin\arm-none-eabi-gdb.exe', 'tools\bin\ndstool.exe', 'msys2\usr\bin\make.exe',
            'msys2\usr\bin\cmp.exe')) {
        if (-not (Test-Path -LiteralPath (Join-Path $root $tool))) { Stop-Build "the devkitPro install lacks $tool" }
    }
    Set-Content -LiteralPath $stamp -Value (Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
    return $root
}
