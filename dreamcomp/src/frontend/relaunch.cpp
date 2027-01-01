// Restart Game (in-game menu): start this program again with the same command line once this
// process has exited, so the new one never overlaps the old one's shutdown (settings, memory card
// and window are all released first). Windows and Linux; elsewhere the menu hides the button.
#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>
#elif defined(__linux__)
#include <spawn.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

extern char** environ;
#endif

namespace dreamcomp::frontend {

#ifdef _WIN32
namespace {

std::wstring g_exe, g_cmdline, g_cwd;

void relaunch_now() {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = g_cmdline;  // CreateProcessW may write into it
    // A double-clicked game closed its console (core.cpp): the new one starts without one too.
    // A scripted test run (docs/FRONTEND.md) must not replay its script in the new process.
    SetEnvironmentVariableW(L"DREAMCOMP_OVERLAY_KEYS", nullptr);
    if (CreateProcessW(g_exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                       GetConsoleWindow() ? 0 : CREATE_NO_WINDOW, nullptr,
                       g_cwd.empty() ? nullptr : g_cwd.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

}  // namespace

bool can_relaunch_self() { return true; }

void relaunch_self_at_exit() {
    static bool armed = false;
    if (armed)
        return;
    armed = true;
    wchar_t buf[32768];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    g_exe.assign(buf, n);
    g_cmdline = GetCommandLineW();
    const DWORD c = GetCurrentDirectoryW(static_cast<DWORD>(std::size(buf)), buf);
    g_cwd.assign(buf, c);
    std::atexit(relaunch_now);
}
#elif defined(__linux__)
namespace {

std::string g_exe, g_cwd;
std::vector<std::string> g_args;

void relaunch_now() {
    unsetenv("DREAMCOMP_OVERLAY_KEYS");
    std::vector<char*> argv;
    for (auto& a : g_args)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    if (!g_cwd.empty())
        posix_spawn_file_actions_addchdir_np(&fa, g_cwd.c_str());
    posix_spawnattr_t at;
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);
    pid_t pid = 0;
    posix_spawn(&pid, g_exe.c_str(), &fa, &at, argv.data(), environ);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
}

}  // namespace

bool can_relaunch_self() { return true; }

void relaunch_self_at_exit() {
    static bool armed = false;
    if (armed)
        return;
    armed = true;
    std::error_code ec;
    g_exe = std::filesystem::read_symlink("/proc/self/exe", ec).string();
    g_cwd = std::filesystem::current_path(ec).string();
    std::ifstream in("/proc/self/cmdline", std::ios::binary);
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::size_t b = 0;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i] == '\0') {
            g_args.push_back(all.substr(b, i - b));
            b = i + 1;
        }
    if (g_exe.empty() || g_args.empty())
        return;
    std::atexit(relaunch_now);
}
#else
bool can_relaunch_self() { return false; }
void relaunch_self_at_exit() {}
#endif

}  // namespace dreamcomp::frontend
