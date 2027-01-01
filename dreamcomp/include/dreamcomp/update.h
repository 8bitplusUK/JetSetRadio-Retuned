#pragma once
// Update check and hand-off to the port's updater (docs/FRONTEND.md, "Updates").
//
// A port that names its GitHub repository (PortInfo::update_repo) gets one background request at
// start to https://api.github.com/repos/<repo>/releases/latest -- the only network access
// dreamcomp makes (on Linux: the list of releases, of which the newest tag ending in "-linux" counts),
// switched off by the setting `check_updates = false` -- and the menu's Updates
// card and the start-up hint show a newer release. "Update now" starts the release folder's
// update.ps1 (beside the game folder) in its own console and the game quits; the script
// downloads the release's source, rebuilds it from the player's disc and starts the game again.
//
// Tests: DREAMCOMP_UPDATE_URL replaces the request -- an http(s) URL, or a file holding the JSON.
#include <filesystem>
#include <string>

namespace dreamcomp::update {

enum class State {
    NoService,  // the port names no repository
    Idle,       // automatic checks are off and none was asked for
    Checking,
    UpToDate,   // the latest release is not newer than this build
    Available,  // a newer release: Status::latest
    NoRelease,  // the repository has no release yet
    Failed,     // no answer (offline, rate limit, ...): Status::error
};

struct Status {
    State state = State::NoService;
    std::string latest;   // "v1.0.1": the latest release's tag
    std::string page;     // its web page
    std::string error;
    unsigned generation = 0;  // changes whenever the status does
};

// The repository ("owner/name", PortInfo::update_repo) and this build's version ("1.0.0", the
// port's CMake project version). Called once by dreamcomp's core at start; without a repository
// every check reports NoService.
void configure(const std::string& repo, const std::string& version);
// Starts a check in the background unless one is running (core: at start, if the setting
// check_updates allows; the menu's "Check for updates": always).
void start_check();
Status status();
std::string current_version();

// -1, 0, 1: numeric fields compared in order, any text before the first digit ignored
// ("v1.0.10" > "1.0.9", "release-3.4" > "v1.0").
int compare_versions(const std::string& a, const std::string& b);

// The release folder's updater: <exe dir>/../update.ps1, present in an install made by
// install.cmd. Empty when absent (a developer build).
std::filesystem::path updater_script(const std::filesystem::path& exe_dir);

// Starts the updater in a console window of its own, told to wait for this process and to
// install `tag`. The caller quits the game next. False if it could not be started.
bool launch_updater(const std::filesystem::path& exe_dir, const std::string& tag);

}  // namespace dreamcomp::update
