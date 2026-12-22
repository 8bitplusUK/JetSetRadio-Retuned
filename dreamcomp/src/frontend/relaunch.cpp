// Restart Game (in-game menu): start this program again with the same command line once this
// process has exited, so the new one never overlaps the old one's shutdown (settings, memory card
// and window are all released first). Windows only for now; elsewhere the menu hides the button.
#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>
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
#else
bool can_relaunch_self() { return false; }
void relaunch_self_at_exit() {}
#endif

}  // namespace dreamcomp::frontend
