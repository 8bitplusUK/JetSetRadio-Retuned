// Update check and hand-off to the port's updater: dreamcomp/update.h.
#include "dreamcomp/update.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace dreamcomp::update {
namespace {

std::mutex g_mu;
Status g_status;
std::string g_repo;
std::string g_version;
bool g_running = false;

void set_status(State s, std::string latest = {}, std::string page = {}, std::string error = {}) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_status.state = s;
    g_status.latest = std::move(latest);
    g_status.page = std::move(page);
    g_status.error = std::move(error);
    ++g_status.generation;
}

// The string value of the first "key": "..." in a JSON text (enough for GitHub's release object,
// whose top-level tag_name and html_url come before any nested object's).
std::string json_string(const std::string& body, const char* key) {
    const std::string k = std::string("\"") + key + "\"";
    auto at = body.find(k);
    if (at == std::string::npos)
        return {};
    at = body.find(':', at + k.size());
    if (at == std::string::npos)
        return {};
    at = body.find('"', at);
    if (at == std::string::npos)
        return {};
    std::string out;
    for (std::size_t i = at + 1; i < body.size(); ++i) {
        const char c = body[i];
        if (c == '"')
            return out;
        if (c == '\\' && i + 1 < body.size()) {
            const char n = body[++i];
            out += n == 'n' ? '\n' : n == 't' ? '\t' : n;  // \uXXXX is not expected in tags
            continue;
        }
        out += c;
    }
    return {};
}

#ifdef _WIN32
std::wstring widen(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// GET over WinHTTP (system proxy settings, TLS from Windows). Short timeouts: an offline PC
// reports "could not check" within seconds and the game never waits on it.
bool http_get(const std::string& url, std::string& body, unsigned long& code, std::string& err) {
    const std::wstring wurl = widen(url);
    wchar_t host[256] = {}, path[2048] = {};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        err = "bad URL";
        return false;
    }
    HINTERNET s = WinHttpOpen(L"dreamcomp-update-check", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) {
        err = "WinHTTP unavailable";
        return false;
    }
    WinHttpSetTimeouts(s, 5000, 5000, 5000, 8000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                    : nullptr;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1),
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, nullptr)) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
        code = status;
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(r, &avail) || avail == 0)
                break;
            std::string chunk(avail, '\0');
            DWORD got = 0;
            if (!WinHttpReadData(r, chunk.data(), avail, &got) || got == 0)
                break;
            body.append(chunk.data(), got);
            if (body.size() > (1u << 20))  // a release object is a few kB
                break;
        }
        ok = true;
    } else {
        err = "no connection (error " + std::to_string(GetLastError()) + ")";
    }
    if (r)
        WinHttpCloseHandle(r);
    if (c)
        WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return ok;
}
#else
bool http_get(const std::string&, std::string&, unsigned long&, std::string& err) {
    err = "update checks are only implemented on Windows";
    return false;
}
#endif

void run_check(std::string repo, std::string version) {
    std::string url = "https://api.github.com/repos/" + repo + "/releases/latest";
    std::string body, err;
    unsigned long code = 0;
    bool ok = false;
    const char* over = std::getenv("DREAMCOMP_UPDATE_URL");
    if (over && *over && std::string(over).rfind("http", 0) != 0) {
        std::ifstream in(over, std::ios::binary);  // tests: a file holding the JSON
        std::ostringstream ss;
        ss << in.rdbuf();
        body = ss.str();
        ok = static_cast<bool>(in);
        code = ok ? 200 : 404;
        url = over;
    } else {
        if (over && *over)
            url = over;
        ok = http_get(url, body, code, err);
    }
    if (!ok) {
        std::printf("update: could not check %s: %s\n", url.c_str(), err.c_str());
        set_status(State::Failed, {}, {}, err);
    } else if (code == 404) {
        std::printf("update: %s has no release yet\n", repo.c_str());
        set_status(State::NoRelease);
    } else if (code != 200) {
        std::printf("update: %s answered HTTP %lu\n", url.c_str(), code);
        set_status(State::Failed, {}, {}, "HTTP " + std::to_string(code));
    } else {
        const std::string tag = json_string(body, "tag_name");
        const std::string page = json_string(body, "html_url");
        if (tag.empty()) {
            set_status(State::Failed, {}, {}, "no tag in the answer");
        } else if (compare_versions(tag, version) > 0) {
            std::printf("update: %s is available (this is %s)\n", tag.c_str(), version.c_str());
            set_status(State::Available, tag, page);
        } else {
            std::printf("update: up to date (%s; latest release %s)\n", version.c_str(), tag.c_str());
            set_status(State::UpToDate, tag, page);
        }
    }
    std::lock_guard<std::mutex> lock(g_mu);
    g_running = false;
}

}  // namespace

void configure(const std::string& repo, const std::string& version) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_repo = repo;
    g_version = version;
    g_status.state = repo.empty() ? State::NoService : State::Idle;
    ++g_status.generation;
}

void start_check() {
    std::string repo, version;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_repo.empty() || g_running)
            return;
        g_running = true;
        repo = g_repo;
        version = g_version;
        g_status.state = State::Checking;
        ++g_status.generation;
    }
    // Detached: a request still waiting when the game quits simply ends with the process.
    std::thread(run_check, repo, version).detach();
}

Status status() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_status;
}

std::string current_version() {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_version;
}

int compare_versions(const std::string& a, const std::string& b) {
    auto fields = [](const std::string& s) {
        std::vector<long> out;
        std::size_t i = s.find_first_of("0123456789");
        while (i != std::string::npos && i < s.size()) {
            long v = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9')
                v = v * 10 + (s[i++] - '0');
            out.push_back(v);
            if (i >= s.size() || s[i] != '.')
                break;  // "1.0.1-rc1": the numeric part only
            ++i;
        }
        return out;
    };
    const auto fa = fields(a), fb = fields(b);
    for (std::size_t i = 0; i < std::max(fa.size(), fb.size()); ++i) {
        const long x = i < fa.size() ? fa[i] : 0, y = i < fb.size() ? fb[i] : 0;
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

std::filesystem::path updater_script(const std::filesystem::path& exe_dir) {
    std::error_code ec;
    const auto root = exe_dir.parent_path();
    const auto script = root / "update.ps1";
    if (std::filesystem::exists(script, ec) && std::filesystem::exists(root / "install.ps1", ec))
        return script;
    return {};
}

bool launch_updater(const std::filesystem::path& exe_dir, const std::string& tag) {
#ifdef _WIN32
    const auto script = updater_script(exe_dir);
    if (script.empty())
        return false;
    // A scripted test run must not replay its script in the game the updater starts again.
    SetEnvironmentVariableW(L"DREAMCOMP_OVERLAY_KEYS", nullptr);
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" +
                       script.wstring() + L"\" -WaitPid " + std::to_wstring(GetCurrentProcessId());
    if (!tag.empty())
        cmd += L" -Tag " + widen(tag);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    const std::wstring dir = script.parent_path().wstring();
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr,
                        dir.c_str(), &si, &pi)) {
        std::printf("update: could not start %s (error %lu)\n", script.string().c_str(),
                    GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::printf("update: started %s for %s\n", script.string().c_str(), tag.c_str());
    return true;
#else
    (void)exe_dir;
    (void)tag;
    return false;
#endif
}

}  // namespace dreamcomp::update
