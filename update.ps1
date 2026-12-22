# Jet Set Radio Retuned updater: installs the latest release over this folder and rebuilds the game.
#
# Started by the game's menu (Updates card, "Update now"), or by double-clicking update.cmd.
# It downloads the release's source from GitHub, replaces this folder's source files with it,
# and runs install.ps1, which compiles the new version from your disc and starts the game. Kept
# as they are: your disc image, the memory card and settings (%APPDATA%\dreamcomp\jetsetradio),
# the downloaded build tools (.tools) and the build folder, so only what changed recompiles.
# If the new version does not build, the game you had stays in JetSetRadio-Retuned\ and still works.
#
# Usage:  update.cmd                  check GitHub and update if a newer release exists
#         update.cmd -Tag v1.0.1      install that release
#         update.cmd -Source x.zip    install a release's source zip from disk
param(
    [string]$Tag = "",
    [int]$WaitPid = 0,
    [string]$Source = "",
    [switch]$Yes,
    [string]$SettingsFile = ""
)

$ErrorActionPreference = "Stop"
$Repo = "8bitplusUK/JetSetRadio-Retuned"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Work = Join-Path $Root ".update"
$GameDir = Join-Path $Root "JetSetRadio-Retuned"
# A scripted test of the game must not replay its script in the game this starts again.
Remove-Item Env:DREAMCOMP_OVERLAY_KEYS -ErrorAction SilentlyContinue
if (-not $Source -and $env:DREAMCOMP_UPDATE_SOURCE) { $Source = $env:DREAMCOMP_UPDATE_SOURCE }  # tests
if (-not $SettingsFile) {
    $SettingsFile = if ($env:DREAMCOMP_SETTINGS) { $env:DREAMCOMP_SETTINGS }
                    else { Join-Path $env:APPDATA "dreamcomp\jetsetradio\settings.ini" }
}

function Write-Step([string]$text) { Write-Host ""; Write-Host "== $text" -ForegroundColor Cyan }
function Write-Note([string]$text) { Write-Host "   $text" }
function Stop-Update([string]$text, [string]$state = "Your installed game was not changed.") {
    Write-Host ""
    Write-Host "Update stopped: $text" -ForegroundColor Red
    Write-Host $state
    if (-not $Yes) { Read-Host "Press Enter to close" | Out-Null }
    exit 1
}
# "v1.0.10" -> 1.0.10 (numeric fields only).
function ConvertTo-Version([string]$s) {
    if ($s -match '(\d+(\.\d+){0,3})') { return [version]($matches[1] + $(if ($matches[1] -notmatch '\.') { ".0" } else { "" })) }
    return [version]"0.0"
}
# The version of the game installed in JetSetRadio-Retuned\ (install.ps1 writes version.txt), else of the
# source in this folder.
function Get-InstalledVersion {
    $vt = Join-Path $GameDir "version.txt"
    if (Test-Path -LiteralPath $vt) { return ([System.IO.File]::ReadAllText($vt)).Trim() }
    $m = Select-String -LiteralPath (Join-Path $Root "CMakeLists.txt") -Pattern 'project\(\S+ VERSION (\S+)' | Select-Object -First 1
    if ($m) { return $m.Matches[0].Groups[1].Value }
    return "0.0.0"
}

# A record of this run beside the installer's logs (include it when reporting a problem).
$logs = Join-Path $Root "install-logs"
New-Item -ItemType Directory -Force $logs | Out-Null
try { Start-Transcript -LiteralPath (Join-Path $logs "update.log") -Force | Out-Null } catch { }

Write-Host ""
Write-Host "  Jet Set Radio Retuned - updater" -ForegroundColor White
Write-Host "  Brought to you by 8bitplus (www.8bitplus.co.uk)" -ForegroundColor Yellow

# ---------------------------------------------------------------------------------------------
Write-Step "1/4  Waiting for the game to close"
if ($WaitPid -gt 0) {
    $p = Get-Process -Id $WaitPid -ErrorAction SilentlyContinue
    if ($p -and -not $p.WaitForExit(60000)) { Stop-Update "the game did not close." }
}
$exe = Join-Path $GameDir "JetSetRadio-Retuned.exe"
$running = @(Get-Process -Name "JetSetRadio-Retuned" -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe })
if ($running.Count -gt 0) {
    Write-Note "Jet Set Radio Retuned is still running. Close it to continue."
    foreach ($r in $running) { $r.WaitForExit() }
}
$have = Get-InstalledVersion
Write-Note "Installed: v$have"

# ---------------------------------------------------------------------------------------------
Write-Step "2/4  Finding the release"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$ProgressPreference = "SilentlyContinue"  # Windows PowerShell downloads very slowly with it on
if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
New-Item -ItemType Directory -Force $Work | Out-Null
$zip = Join-Path $Work "source.zip"
if ($Source) {
    if (-not (Test-Path -LiteralPath $Source)) { Stop-Update "$Source does not exist." }
    Copy-Item -LiteralPath $Source -Destination $zip
    Write-Note "Source: $Source"
} else {
    $api = if ($Tag) { "https://api.github.com/repos/$Repo/releases/tags/$Tag" } else { "https://api.github.com/repos/$Repo/releases/latest" }
    try { $rel = Invoke-RestMethod -Uri $api -Headers @{ "User-Agent" = "jetsetradio-retuned-updater"; "Accept" = "application/vnd.github+json" } -UseBasicParsing }
    catch { Stop-Update "GitHub could not be reached ($($_.Exception.Message)). Check the internet connection and try again." }
    $Tag = $rel.tag_name
    if (-not $Tag) { Stop-Update "GitHub did not name a release." }
    Write-Note "Latest release: $Tag"
    if ((ConvertTo-Version $Tag) -le (ConvertTo-Version $have)) {
        Write-Host ""
        Write-Host "You already have the latest version (v$have)." -ForegroundColor Green
        if (-not $Yes) { Read-Host "Press Enter to close" | Out-Null }
        exit 0
    }
    $url = "https://github.com/$Repo/archive/refs/tags/$Tag.zip"
    Write-Note "Downloading $url ..."
    try { Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing -Headers @{ "User-Agent" = "jetsetradio-retuned-updater" } }
    catch { Stop-Update "the download failed ($($_.Exception.Message))." }
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$src = Join-Path $Work "src"
try { [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $src) }
catch { Stop-Update "the download is not a readable zip ($($_.Exception.Message))." }
# GitHub puts everything in one folder named after the repository and tag.
$top = @(Get-ChildItem -LiteralPath $src -Directory)
$new = if ($top.Count -eq 1 -and -not (Test-Path -LiteralPath (Join-Path $src "install.ps1"))) { $top[0].FullName } else { $src }
foreach ($need in "install.ps1", "update.ps1", "CMakeLists.txt", "dreamcomp\CMakeLists.txt", "game\jetsetradio.toml") {
    if (-not (Test-Path -LiteralPath (Join-Path $new $need))) { Stop-Update "the download is not a Jet Set Radio Retuned release (no $need)." }
}
$m = Select-String -LiteralPath (Join-Path $new "CMakeLists.txt") -Pattern 'project\(\S+ VERSION (\S+)' | Select-Object -First 1
$newVer = if ($m) { $m.Matches[0].Groups[1].Value } else { "?" }
Write-Note "Version in the download: v$newVer"

# ---------------------------------------------------------------------------------------------
Write-Step "3/4  Replacing the source files"
# Everything in the release replaces what is here. What the release does not carry -- the disc
# image, build, .tools, install-logs, JetSetRadio-Retuned\ and game\extracted -- is left alone.
foreach ($item in Get-ChildItem -LiteralPath $new -Force) {
    $dest = Join-Path $Root $item.Name
    if ($item.PSIsContainer) {
        if ($item.Name -eq "game") {
            New-Item -ItemType Directory -Force $dest | Out-Null
            Get-ChildItem -LiteralPath $dest -Force | Where-Object { $_.Name -ne "extracted" } |
                ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force }
            Get-ChildItem -LiteralPath $item.FullName -Force |
                ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $dest -Recurse -Force }
        } else {
            if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
            Copy-Item -LiteralPath $item.FullName -Destination $dest -Recurse -Force
        }
    } else {
        Copy-Item -LiteralPath $item.FullName -Destination $dest -Force
    }
}
Write-Note "Source files are now v$newVer."

# ---------------------------------------------------------------------------------------------
Write-Step "4/4  Building the new version (install.ps1)"
$installArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $Root "install.ps1"),
                 "-Yes", "-NoShortcut", "-Launch", "-SettingsFile", $SettingsFile)
if (Test-Path -LiteralPath $SettingsFile) {
    $d = Select-String -LiteralPath $SettingsFile -Pattern '^\s*disc\s*=\s*(.+)$' | Select-Object -Last 1
    if ($d) {
        $disc = $d.Matches[0].Groups[1].Value.Trim()
        if (Test-Path -LiteralPath $disc) { $installArgs += @("-Gdi", $disc) }
    }
}
& powershell.exe @installArgs
if ($LASTEXITCODE -ne 0) {
    Stop-Update "the new version did not build." `
        "Your previous game is still in JetSetRadio-Retuned\ and still works. The logs are in install-logs\; run update.cmd to try again."
}
Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
Write-Host ""
Write-Host "Updated to v$newVer. The game is starting." -ForegroundColor Green
Start-Sleep -Seconds 3
