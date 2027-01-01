#!/usr/bin/env bash
# Jet Set Radio Retuned updater (Linux): installs the latest release over this folder and rebuilds the game.
#
# Started by the game's menu (Updates card, "Update now"), or by hand: bash update.sh
# It downloads the release's source from GitHub, replaces this folder's source files with it,
# and runs install.sh, which compiles the new version from your disc and starts the game. Kept
# as they are: your disc image, the memory card and settings (~/.config/dreamcomp/jetsetradio),
# the downloaded build tools (.tools) and the build folder, so only what changed recompiles.
# If the new version does not build, the game you had stays in JetSetRadio-Retuned/ and still works.
#
# Usage:  bash update.sh                    check GitHub and update if a newer release exists
#         bash update.sh --tag v1.3.1-linux       install that release
#         bash update.sh --source x.zip     install a release's source zip from disk
set -uo pipefail

# Step 3 replaces this very file, and bash reads a script while it runs it: run from a copy.
if [ -z "${JSR_UPDATE_ROOT:-}" ]; then
    root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
    copy="$(mktemp "${TMPDIR:-/tmp}/jetsetradio-update.XXXXXX")" || exit 1
    cp "${BASH_SOURCE[0]}" "$copy" || exit 1
    JSR_UPDATE_ROOT="$root" exec bash "$copy" "$@"
fi
trap 'rm -f "${BASH_SOURCE[0]}"' EXIT

Tag=""; WaitPid=0; Source=""; Yes=0; SettingsFile=""
while [ $# -gt 0 ]; do
    case "$1" in
        --tag) Tag="${2:-}"; shift ;;
        --wait-pid) WaitPid="${2:-0}"; shift ;;
        --source) Source="${2:-}"; shift ;;
        --yes|-y) Yes=1 ;;
        --settings-file) SettingsFile="${2:-}"; shift ;;
        -h|--help) sed -n '2,14p' "$JSR_UPDATE_ROOT/update.sh"; exit 0 ;;
        *) echo "unknown option $1 (see --help)"; exit 2 ;;
    esac
    shift
done

Repo="8bitplusUK/JetSetRadio-Retuned"
Root="$JSR_UPDATE_ROOT"
unset JSR_UPDATE_ROOT  # install.sh and the game do not need it
Work="$Root/.update"
GameDir="$Root/JetSetRadio-Retuned"
GameExe="$GameDir/JetSetRadio-Retuned"
Helper="$Root/installer/install_helper.py"
# A scripted test of the game must not replay its script in the game this starts again.
unset DREAMCOMP_OVERLAY_KEYS
[ -z "$Source" ] && [ -n "${DREAMCOMP_UPDATE_SOURCE:-}" ] && Source="$DREAMCOMP_UPDATE_SOURCE"  # tests
if [ -z "$SettingsFile" ]; then
    SettingsFile="${DREAMCOMP_SETTINGS:-${XDG_CONFIG_HOME:-$HOME/.config}/dreamcomp/jetsetradio/settings.ini}"
fi

if [ -t 1 ]; then C_STEP=$'\e[36m'; C_ERR=$'\e[31m'; C_OK=$'\e[32m'; C_HI=$'\e[33m'; C_0=$'\e[0m'
else C_STEP=""; C_ERR=""; C_OK=""; C_HI=""; C_0=""; fi
step() { echo; echo "${C_STEP}== $1${C_0}"; }
note() { echo "   $1"; }
pause_close() { [ "$Yes" = 1 ] || { read -r -p "Press Enter to close " _ || true; }; }
stop_update() {
    echo; echo "${C_ERR}Update stopped: $1${C_0}"
    echo "${2:-Your installed game was not changed.}"
    pause_close; exit 1
}
# The version of the game installed in JetSetRadio-Retuned/ (install.sh writes version.txt), else of the
# source in this folder.
installed_version() {
    if [ -f "$GameDir/version.txt" ]; then tr -d ' \r\n' < "$GameDir/version.txt"
    else python3 -B "$Helper" cmake-version "$Root/CMakeLists.txt"; fi
}
game_running() {
    local p
    for p in /proc/[0-9]*; do [ "$(readlink "$p/exe" 2>/dev/null)" = "$GameExe" ] && return 0; done
    return 1
}

# A record of this run beside the installer's logs (include it when reporting a problem).
mkdir -p "$Root/install-logs"
exec > >(tee "$Root/install-logs/update.log") 2>&1

echo
echo "  Jet Set Radio Retuned - updater"
echo "  ${C_HI}Brought to you by 8bitplus (www.8bitplus.co.uk)${C_0}"

# ---------------------------------------------------------------------------------------------
step "1/4  Waiting for the game to close"
if [ "$WaitPid" -gt 0 ]; then
    for _ in $(seq 1 120); do kill -0 "$WaitPid" 2>/dev/null || break; sleep 0.5; done
    kill -0 "$WaitPid" 2>/dev/null && stop_update "the game did not close."
fi
if game_running; then
    note "Jet Set Radio Retuned is still running. Close it to continue."
    while game_running; do sleep 1; done
fi
Have="$(installed_version)"
note "Installed: v$Have"

# ---------------------------------------------------------------------------------------------
step "2/4  Finding the release"
rm -rf "$Work"; mkdir -p "$Work"
Zip="$Work/source.zip"
if [ -n "$Source" ]; then
    [ -f "$Source" ] || stop_update "$Source does not exist."
    cp -f "$Source" "$Zip"
    note "Source: $Source"
else
    command -v curl > /dev/null || stop_update "curl is needed to download updates (install the curl package)."
    # The Linux releases are the ones whose tag ends in "-linux"; GitHub's "latest" is the Windows one.
    if [ -n "$Tag" ]; then Api="https://api.github.com/repos/$Repo/releases/tags/$Tag"
    else Api="https://api.github.com/repos/$Repo/releases?per_page=30"; fi
    Json="$(curl -fsSL --connect-timeout 10 -A jetsetradio-updater -H "Accept: application/vnd.github+json" "$Api")" \
        || stop_update "GitHub could not be reached. Check the internet connection and try again."
    Tag="$(printf '%s' "$Json" | python3 -B "$Helper" release)"
    [ -n "$Tag" ] || stop_update "GitHub names no Linux release."
    note "Latest release: $Tag"
    if ! python3 -B "$Helper" newer "$Tag" "$Have"; then
        echo; echo "${C_OK}You already have the latest version (v$Have).${C_0}"
        pause_close; exit 0
    fi
    Url="https://github.com/$Repo/archive/refs/tags/$Tag.zip"
    note "Downloading $Url ..."
    curl -fsSL --connect-timeout 10 -A jetsetradio-updater -o "$Zip" "$Url" || stop_update "the download failed."
fi
New="$(python3 -B "$Helper" unzip "$Zip" "$Work/src" 2>/dev/null)" || stop_update "the download is not a readable zip."
for need in install.sh update.sh CMakeLists.txt dreamcomp/CMakeLists.txt game/jetsetradio.toml installer/install_helper.py; do
    [ -e "$New/$need" ] || stop_update "the download is not a Jet Set Radio Retuned release for Linux (no $need)."
done
NewVer="$(python3 -B "$New/installer/install_helper.py" cmake-version "$New/CMakeLists.txt")"
note "Version in the download: v$NewVer"

# ---------------------------------------------------------------------------------------------
step "3/4  Replacing the source files"
# Everything in the release replaces what is here. What the release does not carry -- the disc
# image, build, .tools, install-logs, JetSetRadio-Retuned/ and game/extracted -- is left alone. Files keep
# the release's dates (cp -p): today's date would make the build recompile everything.
shopt -s dotglob nullglob
for item in "$New"/*; do
    name="$(basename "$item")"
    dest="$Root/$name"
    if [ -d "$item" ]; then
        if [ "$name" = "game" ]; then
            mkdir -p "$dest"
            for old in "$dest"/*; do [ "$(basename "$old")" = "extracted" ] || rm -rf "$old"; done
            cp -rp "$item"/* "$dest"/
        else
            rm -rf "$dest"
            cp -rp "$item" "$dest"
        fi
    else
        cp -fp "$item" "$dest"
    fi
done
shopt -u dotglob nullglob
note "Source files are now v$NewVer."

# ---------------------------------------------------------------------------------------------
step "4/4  Building the new version (install.sh)"
Args=(--yes --no-shortcut --launch --settings-file "$SettingsFile")
Disc="$(python3 -B "$Root/installer/install_helper.py" get-disc "$SettingsFile")"
[ -n "$Disc" ] && [ -f "$Disc" ] && Args+=(--gdi "$Disc")
bash "$Root/install.sh" "${Args[@]}" \
    || stop_update "the new version did not build." \
       "Your previous game is still in JetSetRadio-Retuned/ and still works. The logs are in install-logs/; run update.sh to try again."
rm -rf "$Work"
echo
echo "${C_OK}Updated to v$NewVer. The game is starting.${C_0}"
sleep 3
exit 0
