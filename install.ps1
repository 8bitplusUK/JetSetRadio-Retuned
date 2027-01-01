# Jet Set Radio Retuned for Windows: first-run recompile.
#
# This repository holds no game data. The installer takes your own copy of the disc (a .gdi dump
# of the European release, MK-5105850), reads the game's program from it, translates that program from
# SH-4 machine code into C++ with dreamcomp (dream-recomp), and compiles a native Windows
# executable: "JetSetRadio-Retuned\JetSetRadio-Retuned.exe". Everything it makes stays inside this folder.
#
# Usage:  install.cmd                       (double-click; finds the .gdi in this folder or asks)
#         install.cmd -Gdi "D:\path\game.gdi"
#         install.cmd -NoShortcut            (do not offer a desktop shortcut)
#         install.cmd -Yes                   (answer yes to every question)
#         install.cmd -Launch                (start the game when done; used by the updater)
param(
    [string]$Gdi = "",
    [switch]$Yes,
    [switch]$NoShortcut,
    [switch]$Launch,
    # Where the game keeps its settings (the disc's location is written there). For tests.
    [string]$SettingsFile = ""
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "Continue"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Dreamcomp = Join-Path $Root "dreamcomp"
$Installer = Join-Path $Root "installer"
$Toml = Join-Path $Root "game\jetsetradio.toml"
$Extracted = Join-Path $Root "game\extracted"
$Boot = Join-Path $Extracted "fs\1ST_READ.BIN"
$Build = Join-Path $Root "build"
$Tools = Join-Path $Root ".tools"
$Downloads = Join-Path $Tools "downloads"
$Logs = Join-Path $Root "install-logs"
$GameDir = Join-Path $Root "JetSetRadio-Retuned"
$GameExe = Join-Path $GameDir "JetSetRadio-Retuned.exe"
if ($SettingsFile -eq "") {
    $SettingsFile = if ($env:DREAMCOMP_SETTINGS) { $env:DREAMCOMP_SETTINGS }
                    else { Join-Path $env:APPDATA "dreamcomp\jetsetradio\settings.ini" }
}

# The program on the supported disc. The translation settings in game\jetsetradio.toml (relocations,
# extra functions) are addresses in exactly this file, so any other version is refused.
$ExpectedProduct = "MK-5105850"
# The PAL boot file is only a loader: the game program is this file (game\jetsetradio.toml [disc]).
$Program = "JET.BIN"
$MinClang = 19
$MinCMake = [version]"3.24"

# Everything downloaded, pinned to its SHA-256. All are build-time only; none is game data.
$Pins = @{
    Python  = @{ Url = "https://www.python.org/ftp/python/3.13.11/python-3.13.11-embed-amd64.zip"
                 Sha = "1EC066FB61BA5E8C73E29E048CD07C26850F74585E3A116005135B31B8004890"; Dir = "" }
    SDL3    = @{ Url = "https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-VC.zip"
                 Sha = "78D84602AE616CFE26B33A73B7D3B9B6B56E8A6650E53D92C9C6CA938F747ACD"; Dir = "SDL3-3.4.18" }
    Vulkan  = @{ Url = "https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.363.0.zip"
                 Sha = "F4BE95220FF0EE0B1C620301FF4FE9AE48592D71F4C30F2D5C571351A153AE81"; Dir = "Vulkan-Headers-vulkan-sdk-1.4.363.0" }
    FreeType = @{ Url = "https://github.com/freetype/freetype/archive/refs/tags/VER-2-14-3.zip"
                 Sha = "3F624983444F9E9149707853A792DC5A897F3AFC9F23A9B8669C03AC564779D1"; Dir = "freetype-VER-2-14-3" }
    RmlUi   = @{ Url = "https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.zip"
                 Sha = "BFB340660E4BCE38D4211CFFC836CFBE1BE676AA36EF9CC48E7DF3855EE74FE3"; Dir = "RmlUi-6.3" }
    # Online play (1.1.0): header-only networking for the Broadband Adapter gateway, the commit
    # Flycast uses (dreamcomp engine/runtime/CMakeLists.txt pins the same archive and hash).
    Asio    = @{ Url = "https://github.com/chriskohlhoff/asio/archive/d3402006e84efb6114ff93e4f2b8508412ed80d5.zip"
                 Sha = "333E5EB6B568C27F2C1A0BEB5D0147DCD1DF62D4C03F28A56C30FF005506D953"; Dir = "asio-d3402006e84efb6114ff93e4f2b8508412ed80d5" }
}

function Write-Step([string]$text) { Write-Host ""; Write-Host "== $text" -ForegroundColor Cyan }
function Write-Note([string]$text) { Write-Host "   $text" }
function Stop-Install([string]$text) {
    Write-Host ""
    Write-Host "Install stopped: $text" -ForegroundColor Red
    exit 1
}
function Confirm-Choice([string]$question) {
    if ($Yes) { return $true }
    $answer = Read-Host "$question [Y/n]"
    return ($answer -eq "" -or $answer -match "^[Yy]")
}

# Reads a log that another process is still writing.
function Read-SharedText([string]$path) {
    try {
        $fs = [System.IO.File]::Open($path, "Open", "Read", "ReadWrite")
        try { return (New-Object System.IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Close() }
    } catch { return "" }
}

# Runs a long step with its output going to a log, and shows that it is still working: a
# spinner, the elapsed time and, for the compile, the build step and a progress bar.
function Invoke-LongStep {
    param([string]$Activity, [string]$File, [string[]]$Arguments, [string]$Log, [switch]$Ninja)
    $quoted = $Arguments | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }
    $err = "$Log.err"
    $p = Start-Process -FilePath $File -ArgumentList ($quoted -join " ") -NoNewWindow -PassThru `
        -RedirectStandardOutput $Log -RedirectStandardError $err
    $null = $p.Handle  # keeps the exit code readable after the process ends
    $clock = [System.Diagnostics.Stopwatch]::StartNew()
    $spinner = "|/-\"
    $tick = 0
    $step = ""
    $percent = -1
    while (-not $p.HasExited) {
        Start-Sleep -Milliseconds 250
        $tick++
        if ($Ninja -and ($tick % 8 -eq 0)) {
            $found = [regex]::Matches((Read-SharedText $Log), '\[(\d+)/(\d+)\]')
            if ($found.Count -gt 0) {
                $last = $found[$found.Count - 1]
                $done = [int]$last.Groups[1].Value
                $total = [int]$last.Groups[2].Value
                $percent = [math]::Min(100, [int](100 * $done / [math]::Max(1, $total)))
                $step = "step $done of $total"
            }
        }
        $elapsed = "{0:mm\:ss}" -f $clock.Elapsed
        $status = "Still working... elapsed $elapsed"
        if ($step) { $status += ", $step" }
        Write-Progress -Activity $Activity -Status $status -PercentComplete $percent
        Write-Host -NoNewline ("`r   {0} {1}   " -f $spinner[$tick % 4], $status)
    }
    $p.WaitForExit()
    Write-Progress -Activity $Activity -Completed
    Write-Host ("`r   Done in {0:mm\:ss}.{1}" -f $clock.Elapsed, (" " * 40))
    if ($p.ExitCode -ne 0) {
        Write-Host ""
        # The error itself: Ninja lets other files finish first, so it is not among the last lines.
        $lines = (Read-SharedText $Log) -split "`r?`n"
        $bad = @($lines | Select-String -Pattern '^FAILED: |\berror( [A-Z]+\d+)?:' | Select-Object -First 6)
        foreach ($b in $bad) {
            $text = $b.Line.Trim()
            Write-Host "   $($text.Substring(0, [math]::Min(300, $text.Length)))" -ForegroundColor Red
        }
        Write-Host "   The last lines of the log ($Log):" -ForegroundColor Yellow
        (Read-SharedText $Log) -split "`r?`n" | Select-Object -Last 30 | ForEach-Object { Write-Host "   $_" }
        (Read-SharedText $err) -split "`r?`n" | Select-Object -Last 15 | ForEach-Object { Write-Host "   $_" }
    }
    return $p.ExitCode
}

# PATH as Windows has it now (machine + user): a tool winget just installed is on it.
function Update-Path {
    $m = [Environment]::GetEnvironmentVariable("Path", "Machine")
    $u = [Environment]::GetEnvironmentVariable("Path", "User")
    $env:PATH = "$m;$u;$env:PATH"
}

function Install-WithWinget([string]$id, [string]$what, [string[]]$extra = @()) {
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        Stop-Install "$what is needed and winget is not available to install it. Install it yourself and run this again."
    }
    if (-not (Confirm-Choice "   Install $what with winget now?")) { Stop-Install "$what is needed to compile the game." }
    Write-Note "Installing $what. Please wait; Windows may ask for permission."
    & winget install --id $id -e --accept-source-agreements --accept-package-agreements @extra
    Update-Path
}

# A pinned download, kept in .tools\downloads so a second run (or an update) does not fetch it again.
function Get-Pinned([string]$name) {
    $pin = $Pins[$name]
    New-Item -ItemType Directory -Force $Downloads | Out-Null
    $dest = Join-Path $Downloads ([System.IO.Path]::GetFileName($pin.Url))
    if ((Test-Path -LiteralPath $dest) -and (Get-FileHash -Algorithm SHA256 -LiteralPath $dest).Hash -eq $pin.Sha) {
        return $dest
    }
    Write-Note "Downloading $name..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $old = $ProgressPreference
    $ProgressPreference = "SilentlyContinue"  # Windows PowerShell downloads very slowly with it on
    try { Invoke-WebRequest -Uri $pin.Url -OutFile $dest -UseBasicParsing }
    catch { Stop-Install "could not download $name from $($pin.Url): $($_.Exception.Message)" }
    finally { $ProgressPreference = $old }
    $got = (Get-FileHash -Algorithm SHA256 -LiteralPath $dest).Hash
    if ($got -ne $pin.Sha) {
        Remove-Item -LiteralPath $dest -Force
        Stop-Install "the download of $name is not the expected file (SHA-256 $got)."
    }
    return $dest
}

# Unpacks a pinned download into .tools (once); returns the folder.
function Expand-Pinned([string]$name, [string]$into) {
    $pin = $Pins[$name]
    $target = if ($pin.Dir) { Join-Path $into $pin.Dir } else { $into }
    $stamp = Join-Path $target ".installed-$($pin.Sha.Substring(0, 12))"
    if (Test-Path -LiteralPath $stamp) { return $target }
    $zip = Get-Pinned $name
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    New-Item -ItemType Directory -Force $into | Out-Null
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $into)
    New-Item -ItemType File -Force $stamp | Out-Null
    return $target
}

Write-Host ""
Write-Host "  Jet Set Radio Retuned - native Windows recompilation" -ForegroundColor White
Write-Host "  Brought to you by 8bitplus (www.8bitplus.co.uk)" -ForegroundColor Yellow
Write-Host ""
Write-Host "  This builds the game from your own disc image. Only build tools are downloaded."
New-Item -ItemType Directory -Force $Logs | Out-Null

# ---------------------------------------------------------------------------------------------
Write-Step "1/7  Build tools (Visual Studio Build Tools, LLVM, CMake)"
$VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
function Find-VS {
    if (-not (Test-Path -LiteralPath $VsWhere)) { return $null }
    $found = @(& $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath)
    foreach ($p in $found) {
        if ($p -and (Test-Path -LiteralPath (Join-Path $p "VC\Auxiliary\Build\vcvars64.bat"))) { return $p }
    }
    return $null
}
$Vs = Find-VS
if (-not $Vs) {
    Write-Note "The Visual Studio C++ build tools were not found. They are a one-time download of"
    Write-Note "several GB, from Microsoft. They are needed to build the game, not to play it."
    $VsArgs = "--wait --passive --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
    $any = if (Test-Path -LiteralPath $VsWhere) { @(& $VsWhere -latest -products * -property installationPath) } else { @() }
    if ($any.Count -gt 0 -and $any[0]) {
        # Visual Studio is there without the C++ tools: add them to it.
        if (-not (Confirm-Choice "   Add the C++ build tools to your Visual Studio ($($any[0])) now?")) {
            Stop-Install "the C++ build tools are needed. In the Visual Studio Installer, add 'Desktop development with C++'."
        }
        $setup = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\setup.exe"
        $p = Start-Process -FilePath $setup -ArgumentList "modify --installPath `"$($any[0])`" $VsArgs" -Wait -PassThru
    } else {
        Install-WithWinget "Microsoft.VisualStudio.2022.BuildTools" "Visual Studio 2022 Build Tools (C++)" @("--override", $VsArgs)
    }
    $Vs = Find-VS
    if (-not $Vs) { Stop-Install "the Visual Studio C++ build tools are still missing. Install 'Visual Studio Build Tools' with 'Desktop development with C++', then run this again." }
}
Write-Note "Visual Studio C++ tools: $Vs"

# The compiler environment (MSVC libraries, Windows SDK) from vcvars64.bat, imported into this
# session. A small batch file avoids Windows PowerShell's quoting of nested quotes.
$vcvars = Join-Path $Vs "VC\Auxiliary\Build\vcvars64.bat"
$envBat = Join-Path $Logs "vcvars-env.cmd"
Set-Content -LiteralPath $envBat -Encoding ASCII -Value "@call `"$vcvars`" >nul 2>&1`r`n@set"
foreach ($line in (& cmd.exe /d /c $envBat)) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($matches[1])" -Value $matches[2] }
}
if (-not $env:WindowsSdkDir -or -not (Get-Command rc.exe -ErrorAction SilentlyContinue)) {
    Stop-Install "the Windows SDK is missing. In the Visual Studio Installer, add a 'Windows 11 SDK' to the Build Tools."
}

function Find-Clang {
    $cands = @((Join-Path $env:ProgramFiles "LLVM\bin\clang-cl.exe"))
    $onPath = Get-Command clang-cl.exe -ErrorAction SilentlyContinue
    if ($onPath) { $cands += $onPath.Source }
    foreach ($c in $cands) {
        if (-not (Test-Path -LiteralPath $c)) { continue }
        $bin = Split-Path -Parent $c
        if (-not (Test-Path -LiteralPath (Join-Path $bin "lld-link.exe"))) { continue }
        $v = (& $c --version 2>$null | Select-Object -First 1)
        if ($v -match "clang version (\d+)\." -and [int]$matches[1] -ge $MinClang) { return $bin }
    }
    return $null
}
$Llvm = Find-Clang
if (-not $Llvm) {
    Write-Note "LLVM (clang-cl $MinClang or newer) was not found."
    Install-WithWinget "LLVM.LLVM" "LLVM (the clang compiler)"
    $Llvm = Find-Clang
    if (-not $Llvm) { Stop-Install "LLVM did not appear in $env:ProgramFiles\LLVM. Install it from https://github.com/llvm/llvm-project/releases and run this again." }
}
$env:PATH = "$Llvm;$env:PATH"
Write-Note "Compiler: $((& (Join-Path $Llvm 'clang-cl.exe') --version | Select-Object -First 1))"

# Every CMake on this PC is looked at, not only the first on the PATH: some copies (MSYS2, other
# toolchains) come without cmcldeps.exe, and Ninja then cannot compile Windows resource files:
# "fatal error RC1107" (GitHub issues 2 and 3).
function Find-CMake {
    $cands = @(Get-Command cmake.exe -All -CommandType Application -ErrorAction SilentlyContinue | ForEach-Object { $_.Source })
    $cands += Join-Path $env:ProgramFiles "CMake\bin\cmake.exe"
    $cands += Join-Path $Vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    foreach ($c in ($cands | Select-Object -Unique)) {
        if (-not (Test-Path -LiteralPath $c)) { continue }
        if (-not (Test-Path -LiteralPath (Join-Path (Split-Path -Parent $c) "cmcldeps.exe"))) {
            Write-Note "Passed over (incomplete, no cmcldeps.exe): $c"
            continue
        }
        $v = (& $c --version 2>$null | Select-Object -First 1)
        if ($v -match "(\d+\.\d+)" -and [version]$matches[1] -ge $MinCMake) { return $c }
    }
    return $null
}
$CMake = Find-CMake
if (-not $CMake) {
    Install-WithWinget "Kitware.CMake" "CMake"
    $CMake = Find-CMake
    if (-not $CMake) { Stop-Install "CMake $MinCMake or newer is needed (https://cmake.org/download/)." }
}
if (-not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) {
    Install-WithWinget "Ninja-build.Ninja" "Ninja"
    if (-not (Get-Command ninja.exe -ErrorAction SilentlyContinue)) { Stop-Install "Ninja is needed (https://ninja-build.org/)." }
}
Write-Note "CMake: $CMake"
Write-Note "Ninja: $((Get-Command ninja.exe).Source)"

# ---------------------------------------------------------------------------------------------
Write-Step "2/7  Helper downloads (Python, SDL3, Vulkan headers, FreeType, RmlUi, asio)"
$PyDir = Expand-Pinned "Python" (Join-Path $Tools "python")
$Python = Join-Path $PyDir "python.exe"
$Sdl3 = Expand-Pinned "SDL3" $Tools
$VkHeaders = Expand-Pinned "Vulkan" $Tools
$FreeType = Expand-Pinned "FreeType" $Tools
$RmlUi = Expand-Pinned "RmlUi" $Tools
$Asio = Expand-Pinned "Asio" $Tools
# The Vulkan loader's import library, made from its export list (the loader itself, vulkan-1.dll,
# comes with every GPU driver). The Vulkan SDK is not needed.
$VkLib = Join-Path $Tools "vulkan-lib\vulkan-1.lib"
if (-not (Test-Path -LiteralPath $VkLib)) {
    New-Item -ItemType Directory -Force (Split-Path -Parent $VkLib) | Out-Null
    & (Join-Path $Llvm "llvm-lib.exe") "/def:$(Join-Path $Installer 'vulkan-1.def')" /machine:x64 "/out:$VkLib" | Out-Null
    if ($LASTEXITCODE -ne 0) { Stop-Install "could not make the Vulkan import library." }
}
Write-Note "Ready."

# ---------------------------------------------------------------------------------------------
Write-Step "3/7  Your disc image"
if ($Gdi -eq "") {
    $here = @(Get-ChildItem -LiteralPath $Root -Filter "*.gdi" -File)
    if ($here.Count -eq 1) {
        $Gdi = $here[0].FullName
        Write-Note "Found $($here[0].Name) in this folder."
    } else {
        if ($here.Count -gt 1) { Write-Note "There are several .gdi files in this folder; choose one." }
        else { Write-Note "No .gdi file in this folder. Choose your Jet Set Radio disc image (Europe, $ExpectedProduct)." }
        Add-Type -AssemblyName System.Windows.Forms
        $dialog = New-Object System.Windows.Forms.OpenFileDialog
        $dialog.Title = "Choose your Jet Set Radio disc image (.gdi)"
        $dialog.Filter = "GD-ROM image (*.gdi)|*.gdi"
        $dialog.InitialDirectory = $Root
        if ($dialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) {
            Stop-Install "no disc image was chosen."
        }
        $Gdi = $dialog.FileName
    }
}
# -LiteralPath throughout: names such as "Jet Set Radio v1.002 (2000)(Sega)(PAL)[!].gdi" contain
# brackets, which PowerShell would otherwise read as a wildcard pattern.
if (-not (Test-Path -LiteralPath $Gdi -PathType Leaf)) { Stop-Install "$Gdi does not exist." }
$Gdi = (Get-Item -LiteralPath $Gdi).FullName
Write-Note "Disc image: $Gdi"

# ---------------------------------------------------------------------------------------------
Write-Step "4/7  Reading the game program from the disc"
$want = ""
foreach ($line in [System.IO.File]::ReadAllLines($Toml)) {
    if ($line -match '^\s*sha1_1st_read\s*=\s*"([0-9a-fA-F]{40})"') { $want = $matches[1].ToLower() }
}
if (-not $want) { Stop-Install "game\jetsetradio.toml has no sha1_1st_read." }
$infoText = (& $Python -B (Join-Path $Installer "disc.py") $Gdi $Boot $want $Program 2>&1 | Out-String).Trim()
$info = $null
try { $info = ($infoText -split "`r?`n" | Select-Object -Last 1) | ConvertFrom-Json } catch { }
if (-not $info -or $info.error) {
    Write-Host $infoText
    Stop-Install "that disc image could not be read. Check that the track files it lists (.bin/.raw) are in the same folder as the .gdi."
}
if ($info.product -ne $ExpectedProduct) {
    Stop-Install "this is not the European release of Jet Set Radio ($ExpectedProduct): the disc says '$($info.title)' $($info.product) $($info.version)."
}
if (-not $info.ok) {
    Stop-Install "the game program on this disc differs from the supported version (SHA-1 $($info.sha1)). A modified or different release cannot use this translation."
}
Write-Note "Found $($info.title) $($info.product) $($info.version); game program verified."

# ---------------------------------------------------------------------------------------------
Write-Step "5/7  Preparing the build"
# A build folder from another location (the folder was moved) cannot be reused.
$cache = Join-Path $Build "CMakeCache.txt"
if (Test-Path -LiteralPath $cache) {
    $home_ = (Select-String -LiteralPath $cache -Pattern "^CMAKE_HOME_DIRECTORY:INTERNAL=(.*)$" | Select-Object -First 1)
    $was = if ($home_) { $home_.Matches[0].Groups[1].Value } else { "" }
    if ($was -ne ($Root -replace "\\", "/")) { Remove-Item -LiteralPath $Build -Recurse -Force }
}
# Updates replace the sources with files from the release zip, whose dates are the release's: older
# than this build's outputs (Ninja would skip changed files; Outtrigger 1.1.0 came out with the
# 1.0.1 menu that way) or newer (Ninja would recompile every file). The build therefore keeps a SHA-256 of every source file it
# was made from (build\source-hashes.txt); a file whose content changed since -- or every file,
# for a build made before this list existed -- is stamped with the current time, so it is rebuilt.
# Unchanged files get a fixed old date and are not recompiled. While a build runs, the list holds only
# the unchanged files: if it fails, the next run rebuilds the others whatever they then contain.
$HashList = Join-Path $Build "source-hashes.txt"
function Get-SourceFiles {
    $files = @(Get-ChildItem -LiteralPath $Root -File | Where-Object { $_.Extension -in ".txt", ".cmake" -and $_.Name -ne "version.txt" })
    foreach ($d in "src", "game", "frontend", "installer", "dreamcomp") {
        $dir = Join-Path $Root $d
        if (Test-Path -LiteralPath $dir) {
            $files += @(Get-ChildItem -LiteralPath $dir -File -Recurse |
                Where-Object { $_.FullName -notmatch '\\game\\extracted\\' })
        }
    }
    return $files
}
function Get-SourceHashes {
    $h = @{}
    foreach ($f in Get-SourceFiles) {
        $h[$f.FullName.Substring($Root.Length).TrimStart("\")] = (Get-FileHash -Algorithm SHA256 -LiteralPath $f.FullName).Hash
    }
    return $h
}
$SourceHashes = Get-SourceHashes
if (Test-Path -LiteralPath $Build) {
    $old = @{}
    if (Test-Path -LiteralPath $HashList) {
        foreach ($line in [System.IO.File]::ReadAllLines($HashList)) {
            $i = $line.IndexOf(" ")
            if ($i -gt 0) { $old[$line.Substring($i + 1)] = $line.Substring(0, $i) }
        }
    }
    $now = Get-Date
    $past = [datetime]"2000-01-01"
    $stamped = 0
    $kept = New-Object System.Collections.Generic.List[string]
    foreach ($rel in $SourceHashes.Keys) {
        $file = Join-Path $Root $rel
        if ($old[$rel] -ne $SourceHashes[$rel]) {
            [System.IO.File]::SetLastWriteTime($file, $now)
            $stamped++
        } else {
            [System.IO.File]::SetLastWriteTime($file, $past)
            $kept.Add("$($SourceHashes[$rel]) $rel")
        }
    }
    [System.IO.File]::WriteAllLines($HashList, $kept.ToArray(), (New-Object System.Text.UTF8Encoding($false)))
    if ($stamped -gt 0) { Write-Note "$stamped source file(s) changed since the last build: they will be rebuilt." }
}
$fwd = { param($p) $p -replace "\\", "/" }
$cfgArgs = @("-S", $Root, "-B", $Build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
    "-DCMAKE_C_COMPILER=clang-cl", "-DCMAKE_CXX_COMPILER=clang-cl",
    "-DDREAMCOMP_DIR=$(& $fwd $Dreamcomp)",
    "-DSDL3_DIR=$(& $fwd (Join-Path $Sdl3 'cmake'))",
    "-DVulkan_INCLUDE_DIR=$(& $fwd (Join-Path $VkHeaders 'include'))",
    "-DVulkan_LIBRARY=$(& $fwd $VkLib)",
    "-DDREAM_SPIRV_DIR=$(& $fwd (Join-Path $Installer 'spirv'))",
    "-DFETCHCONTENT_SOURCE_DIR_DREAMCOMP_FREETYPE=$(& $fwd $FreeType)",
    "-DFETCHCONTENT_SOURCE_DIR_DREAMCOMP_RMLUI=$(& $fwd $RmlUi)",
    "-DFETCHCONTENT_SOURCE_DIR_DREAM_ASIO=$(& $fwd $Asio)",
    "-DFETCHCONTENT_FULLY_DISCONNECTED=ON")
$rc = Invoke-LongStep -Activity "Preparing the build" -File $CMake -Arguments $cfgArgs -Log (Join-Path $Logs "configure.log")
if ($rc -ne 0) { Stop-Install "CMake could not configure the build. The full log is in $Logs\configure.log." }
if (-not (Select-String -LiteralPath (Join-Path $Logs "configure.log") -Pattern "prebuilt SPIR-V" -Quiet)) {
    Stop-Install "the graphics part of the build was not configured (Vulkan or SDL3 not found). See $Logs\configure.log."
}

# ---------------------------------------------------------------------------------------------
Write-Step "6/7  Recompiling the game"
# The translated files need up to 700 MB of memory each while they compile: on a PC with many threads
# and little memory, fewer at a time.
$Jobs = [Environment]::ProcessorCount
try {
    $byMemory = [int][Math]::Floor((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 716800)
    $Jobs = [Math]::Max(1, [Math]::Min($Jobs, $byMemory))
} catch { }
Write-Note "Please wait, this part takes a while (about 2 to 15 minutes, depending on the PC)."
Write-Note "Compiling $Jobs files at a time."
$rc = Invoke-LongStep -Activity "Recompiling Jet Set Radio Retuned" -File $CMake -Ninja `
    -Arguments @("--build", $Build, "--target", "jetsetradio_boot", "--parallel", "$Jobs") -Log (Join-Path $Logs "build.log")
if ($rc -ne 0) { Stop-Install "the build failed. The full log is in $Logs\build.log." }
$Exe = Join-Path $Build "game\jetsetradio-recomp.exe"
if (-not (Test-Path -LiteralPath $Exe)) { Stop-Install "the build finished but $Exe is missing." }
# What this build was made from (see "Preparing the build").
$utf8 = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllLines($HashList, [string[]]($SourceHashes.Keys | Sort-Object | ForEach-Object { "$($SourceHashes[$_]) $_" }), $utf8)

# ---------------------------------------------------------------------------------------------
Write-Step "7/7  Making JetSetRadio-Retuned.exe"
$running = Get-Process -Name "JetSetRadio-Retuned" -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $GameExe }
if ($running) { Stop-Install "Jet Set Radio Retuned is running. Close it and run this again." }
New-Item -ItemType Directory -Force $GameDir | Out-Null
$built = Split-Path -Parent $Exe
Copy-Item -LiteralPath $Exe -Destination $GameExe -Force
Copy-Item -LiteralPath (Join-Path $built "SDL3.dll") -Destination $GameDir -Force
$map = Join-Path $built "jetsetradio-recomp.map"  # names functions in a crash report
if (Test-Path -LiteralPath $map) { Copy-Item -LiteralPath $map -Destination (Join-Path $GameDir "JetSetRadio-Retuned.map") -Force }
$fe = Join-Path $GameDir "frontend"
if (Test-Path -LiteralPath $fe) { Remove-Item -LiteralPath $fe -Recurse -Force }
if (Test-Path -LiteralPath (Join-Path $built "frontend")) {
    Copy-Item -LiteralPath (Join-Path $built "frontend") -Destination $fe -Recurse -Force
}
$hudIni = Join-Path $Root "game\hud_overrides.ini"
if (Test-Path -LiteralPath $hudIni) { Copy-Item -LiteralPath $hudIni -Destination $GameDir -Force }
Copy-Item -LiteralPath $Boot -Destination (Join-Path $GameDir "1ST_READ.BIN") -Force
$utf8 = New-Object System.Text.UTF8Encoding($false)
$text = [System.IO.File]::ReadAllText($Toml)
$text = [regex]::Replace($text, '(?m)^path = "[^"]*"', 'path = "1ST_READ.BIN"')
[System.IO.File]::WriteAllText((Join-Path $GameDir "jetsetradio.toml"), $text, $utf8)

# The game finds the disc through its settings (the menu can change it later). Other settings
# the player chose are kept.
$lines = @()
if (Test-Path -LiteralPath $SettingsFile) {
    $lines = @([System.IO.File]::ReadAllLines($SettingsFile) | Where-Object { $_ -notmatch '^\s*disc\s*=' })
} else {
    New-Item -ItemType Directory -Force (Split-Path -Parent $SettingsFile) | Out-Null
    $lines = @("# dreamcomp settings. Edited by the game's menus; safe to edit by hand while the",
               "# game is closed. Delete the file to return to the defaults.")
}
$lines += "disc = $Gdi"
[System.IO.File]::WriteAllLines($SettingsFile, [string[]]$lines, $utf8)
# The installed version, for update.ps1 (the source here may be newer if an update failed).
$verLine = Select-String -LiteralPath (Join-Path $Root "CMakeLists.txt") -Pattern 'project\(\S+ VERSION (\S+)' | Select-Object -First 1
if ($verLine) { [System.IO.File]::WriteAllText((Join-Path $GameDir "version.txt"), $verLine.Matches[0].Groups[1].Value, $utf8) }
Write-Note "Made $GameExe."
Write-Note "Settings and the memory card: $(Split-Path -Parent $SettingsFile)"

if (-not $NoShortcut -and -not $Launch -and (Confirm-Choice "   Put a Jet Set Radio Retuned shortcut on the desktop?")) {
    $shell = New-Object -ComObject WScript.Shell
    $link = $shell.CreateShortcut((Join-Path ([Environment]::GetFolderPath("Desktop")) "Jet Set Radio Retuned.lnk"))
    $link.TargetPath = $GameExe
    $link.WorkingDirectory = $GameDir
    $link.Save()
    Write-Note "Shortcut created."
}

Write-Host ""
Write-Host "Done. Start the game with 'JetSetRadio-Retuned\JetSetRadio-Retuned.exe'." -ForegroundColor Green
Write-Host "Keep the disc image where it is: the game reads it while it runs. Press Escape in game for the menu."
if ($Launch) { Start-Process -FilePath $GameExe -WorkingDirectory $GameDir }
