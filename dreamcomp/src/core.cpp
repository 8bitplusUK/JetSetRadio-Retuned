// The dreamcomp core launcher extension: settings, bare-launch defaults, widescreen and
// presentation. Linked into every port executable (cmake/DreamcompPort.cmake).
//
// Flags it adds (`--help` lists them under "dreamcomp"):
//   --widescreen / --no-widescreen   override the saved setting for this run
//   --fit letterbox|crop|stretch     how the picture fills the window
//   --set KEY=VALUE                  override any setting for this run
//   --save-settings                  write this run's overrides back to the settings file
//   --settings FILE                  use FILE instead of the per-user settings file
//   --launcher / --no-launcher       open (or skip) the launcher window (docs/FRONTEND.md)
//   --launcher-screenshot FILE.png   render the frontend's screens to PNGs and exit
//   --launcher-screen NAME           the screen to open / to capture (--launcher-tab: alias)
// In a window, Escape or a pad's Select/Back opens the settings panel over the running game.
//   --launcher-size WxH              the launcher window's size (default 1280x720)
// Settings it turns into engine flags: texture_pack, dump_textures (docs/TEXTURE-PACKS.md),
// rumble (--rumble), mods (--mod, docs/MODS.md), aspect, fullscreen, scale.
#include <atomic>
#include <chrono>
#include <mutex>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "dream/render/display_list.h"
#include "dream/render/texture_pack.h"
#include "dream/runtime/host_ext.h"
#include "dream/runtime/pvr/draw_tags.h"
#include "dream/runtime/system.h"
#include "dreamcomp/list_page.h"
#include "dreamcomp/port.h"
#include "dreamcomp/hud.h"
#include "dreamcomp/screenshots.h"
#include "dreamcomp/sharp2d.h"
#include "dreamcomp/settings.h"
#include "dreamcomp/slow_watch.h"
#include "dreamcomp/update.h"

#include "dreamcomp/frontend.h"

#ifndef DREAMCOMP_VERSION
#define DREAMCOMP_VERSION "?"
#endif

#if __has_include("dream/render/vk/present.h") && defined(DREAM_WITH_RENDERER)
#include "dream/render/vk/present.h"
#define DREAMCOMP_HAS_PRESENTER 1
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dreamcomp {

namespace {

const PortInfo* g_port = nullptr;
std::atomic<std::uint32_t> g_repaints_on{0};  // PortInfo::repaints, one bit each
Settings g_settings;
std::vector<std::filesystem::path> g_cards;
// Function-local: the port's generated initialiser may run before this file's globals.
std::string& port_version_ref() {
    static std::string v;
    return v;
}

// "dreamcomp 0.1.0 · Soulcalibur 0.1.0", bottom-left in the launcher.
std::string version_line() {
    std::string v = std::string("dreamcomp ") + DREAMCOMP_VERSION;
    if (g_port && g_port->title)
        v += std::string("  \xC2\xB7  ") + g_port->title +
             (port_version_ref().empty() ? std::string() : " " + port_version_ref());
    return v;
}

std::filesystem::path exe_dir(const std::string& argv0) {
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH)
        return std::filesystem::path(buf).parent_path();
#elif defined(__linux__)
    // Started from a desktop entry or a symlink, argv[0] need not be the real file.
    std::error_code lec;
    const auto self = std::filesystem::read_symlink("/proc/self/exe", lec);
    if (!lec && !self.empty())
        return self.parent_path();
#endif
    std::error_code ec;
    auto p = std::filesystem::absolute(argv0, ec);
    return ec ? std::filesystem::current_path() : p.parent_path();
}

bool has_flag(const std::vector<std::string>& a, const char* f) {
    return std::find(a.begin(), a.end(), f) != a.end();
}

std::string flag_value(const std::vector<std::string>& a, const char* f) {
    for (std::size_t i = 1; i + 1 < a.size(); ++i)
        if (a[i] == f)
            return a[i + 1];
    return {};
}

// Removes every `f` (and its value when `takes_value`) so the engine never sees the flag.
void drop_flag(std::vector<std::string>& a, const char* f, bool takes_value) {
    for (std::size_t i = 1; i < a.size();) {
        if (a[i] == f)
            a.erase(a.begin() + static_cast<std::ptrdiff_t>(i),
                    a.begin() + static_cast<std::ptrdiff_t>(std::min(a.size(), i + (takes_value ? 2 : 1))));
        else
            ++i;
    }
}

// `rumble` (0-100, default 100) -> --rumble N; `volume` (0-100) -> --volume N; `mods = a,b` -> --mod <config dir>/mods/a ...
// (first wins, docs/MODS.md). A flag the user passed wins over the setting.
void add_input_and_mod_flags(std::vector<std::string>& args,
                             const std::filesystem::path& config_dir) {
    if (!has_flag(args, "--rumble") && !g_settings.get("rumble").empty()) {
        args.push_back("--rumble");
        args.push_back(std::to_string(std::clamp(g_settings.get_int("rumble", 100), 0, 100)));
    }
    if (!has_flag(args, "--volume") && !g_settings.get("volume").empty()) {
        args.push_back("--volume");
        args.push_back(std::to_string(std::clamp(g_settings.get_int("volume", 100), 0, 100)));
    }
    if (!has_flag(args, "--soft-clip") && g_settings.get("clip", "hard") == "soft")
        args.push_back("--soft-clip");
    if (has_flag(args, "--mod"))
        return;
    const std::string mods = g_settings.get("mods");
    std::size_t at = 0;
    while (at < mods.size()) {
        std::size_t comma = mods.find(',', at);
        if (comma == std::string::npos)
            comma = mods.size();
        std::string name = mods.substr(at, comma - at);
        at = comma + 1;
        const auto b = name.find_first_not_of(" \t");
        if (b == std::string::npos)
            continue;
        name = name.substr(b, name.find_last_not_of(" \t") - b + 1);
        const auto dir = config_dir / "mods" / name;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) {
            std::fprintf(stderr, "dreamcomp: mod %s: no folder %s\n", name.c_str(),
                         dir.string().c_str());
            continue;
        }
        args.push_back("--mod");
        args.push_back(dir.string());
    }
}

// Texture packs and dumps (docs/TEXTURE-PACKS.md). `texture_pack` names the pack directory;
// unset, `<config dir>/textures` is used when it exists, and "off" turns packs off.
// `dump_textures = true` writes every new texture to `<config dir>/texture_dump/`. The config dir
// is the settings file's own directory, so `--settings` moves both with it. A flag the user passed
// wins over the setting.
void add_texture_flags(std::vector<std::string>& args, const std::filesystem::path& config_dir) {
    if (!has_flag(args, "--texture-pack")) {
        std::string pack = g_settings.get("texture_pack");
        std::error_code ec;
        if (pack.empty() && std::filesystem::is_directory(config_dir / "textures", ec))
            pack = (config_dir / "textures").string();
        if (pack == "off" || pack == "none" || pack == "false")
            pack.clear();
        if (!pack.empty()) {
            args.push_back("--texture-pack");
            args.push_back(pack);
        }
    }
    if (!has_flag(args, "--dump-textures") && g_settings.get_bool("dump_textures", false)) {
        args.push_back("--dump-textures");
        args.push_back((config_dir / "texture_dump").string());
    }
}

// "16:9" -> 1.7778. The setting `aspect` (default 16:9) applies to ports that implement
// PortInfo::widescreen; others stay 4:3. The older `widescreen = false` key still means 4:3.
float parse_aspect(const std::string& s) {
    const auto colon = s.find(':');
    if (colon == std::string::npos)
        return 4.0f / 3.0f;
    const float w = std::strtof(s.c_str(), nullptr);
    const float h = std::strtof(s.c_str() + colon + 1, nullptr);
    return (w > 0.0f && h > 0.0f) ? std::clamp(w / h, 4.0f / 3.0f, 4.0f) : 4.0f / 3.0f;
}

// Aspect ratio, as in the N64 recomps: `aspect = original` always shows the 4:3 picture (bars
// on a wider window), `expanded` widens the game's view to the window's own shape, never
// stretching. Older values ("4:3", "16:9", ...) read as original / expanded.
bool expanded_aspect() {
    if (!g_port || !g_port->widescreen)
        return false;
    const std::string a = g_settings.get("aspect", g_port->fixed_aspects ? "16:9" : "expanded");
    if (a == "original" || a == "4:3")
        return false;
    if (g_settings.get("aspect").empty() && !g_settings.get("widescreen").empty())
        return g_settings.get_bool("widescreen", true);
    return true;
}

// The shape in effect now: 4:3, or with Expanded the window's (clamped to what the port has been
// verified with); kept by Core::follow_window(), read by the widescreen hook and the HUD fix.
float g_aspect_now = 4.0f / 3.0f;

float target_aspect() { return g_aspect_now; }

// `--aspect W:H` wider than 4:3 on the command line: that fixed shape for this run, whatever the
// window's (headless shots and tests at 21:9 without a 21:9 screen). 0: follow the window. Not a
// setting: the saved `aspect` keeps meaning original / expanded.
float g_fixed_aspect = 0.0f;

float parse_ratio(const std::string& s) {
    float w = 0.0f, h = 0.0f;
    if (std::sscanf(s.c_str(), "%f:%f", &w, &h) == 2 && w > 0.0f && h > 0.0f)
        return w / h;
    return 0.0f;
}

// A port with PortInfo::fixed_aspects: the saved shape ("16:9"), 0 for anything else.
float saved_fixed_aspect() {
    if (!g_port || !g_port->fixed_aspects)
        return 0.0f;
    const float r = parse_ratio(g_settings.get("aspect", "16:9"));
    return r > 4.0f / 3.0f + 0.01f ? r : 0.0f;
}

// The shape Expanded asks for from a window of `window_aspect` (0: not known yet).
float expanded_target(float window_aspect) {
    const float saved = saved_fixed_aspect();
    const float a = g_fixed_aspect > 0.0f ? g_fixed_aspect
                    : saved > 0.0f        ? saved
                    : window_aspect > 0.0f ? window_aspect
                                           : 16.0f / 9.0f;
    return std::clamp(a, 4.0f / 3.0f, g_port ? g_port->max_aspect : 4.0f / 3.0f);
}

#ifdef DREAMCOMP_WITH_FRONTEND
frontend::Overlay* g_overlay = nullptr;  // Core's, for list_page.h; guest thread
#endif
bool g_list_closed = false;  // no menu to show a list in: closed at once

class Core final : public dream::host::Extension {
public:
    const char* name() const override { return "dreamcomp"; }

    void adjust_args(std::vector<std::string>& args) override {
        const bool bare = args.size() == 1;
        const std::string id = g_port && g_port->id ? g_port->id : "dreamcomp";
#ifdef _WIN32
        // Double-clicked (a console made for this process alone): the console window would sit
        // behind the game. Its output goes to last-session.log in the settings folder instead
        // (for bug reports) and the window closes. Started from a terminal: unchanged.
        if (bare) {
            DWORD procs[2];
            // No console window at all: restarted from the menu (relaunch.cpp).
            if (!GetConsoleWindow() || GetConsoleProcessList(procs, 2) == 1) {
                const auto dir = default_config_dir(id);
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                const auto log = dir / "last-session.log";
                // The console goes first, then descriptors 1 and 2 and the Windows standard
                // handles all point at the file (a freopen before FreeConsole lost every line
                // written after it). Unbuffered: a crash must not lose the lines that explain it.
                const HANDLE h = CreateFileW(log.wstring().c_str(), GENERIC_WRITE,
                                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                FreeConsole();
                if (h != INVALID_HANDLE_VALUE) {
                    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_WRONLY);
                    if (fd >= 0) {
                        _dup2(fd, 1);
                        _dup2(fd, 2);
                    }
                    SetStdHandle(STD_OUTPUT_HANDLE, h);
                    SetStdHandle(STD_ERROR_HANDLE, h);
                    std::setvbuf(stdout, nullptr, _IONBF, 0);
                    std::setvbuf(stderr, nullptr, _IONBF, 0);
                    std::printf("dreamcomp: this session's log (%s)\n", log.string().c_str());
                }
            }
        }
#else
        // Started from the desktop (menu entry, file manager, Restart): no terminal shows the
        // output, so it goes to last-session.log in the settings folder, as on Windows. Started
        // from a terminal, or with its output already redirected somewhere: unchanged.
        if (bare && !isatty(1) && !isatty(2)) {
            struct stat st {};
            const bool redirected_to_file = fstat(1, &st) == 0 && S_ISREG(st.st_mode);
            if (!redirected_to_file) {
                const auto dir = default_config_dir(id);
                std::error_code ec;
                std::filesystem::create_directories(dir, ec);
                const auto log = dir / "last-session.log";
                const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
                if (fd >= 0) {
                    std::fflush(stdout);
                    std::fflush(stderr);
                    dup2(fd, 1);
                    dup2(fd, 2);
                    close(fd);
                    std::setvbuf(stdout, nullptr, _IONBF, 0);
                    std::setvbuf(stderr, nullptr, _IONBF, 0);
                    std::printf("dreamcomp: this session's log (%s)\n", log.string().c_str());
                }
            }
        }
#endif
        // Launcher flags are dreamcomp's alone: take them out before the engine parses.
        const bool want_launcher = has_flag(args, "--launcher");
        const char* env_nl = std::getenv("DREAMCOMP_NO_LAUNCHER");
        const bool no_launcher =
            has_flag(args, "--no-launcher") || (env_nl && *env_nl && *env_nl != '0');
        const std::string shot = flag_value(args, "--launcher-screenshot");
        std::string shot_tab = flag_value(args, "--launcher-screen");
        if (shot_tab.empty())
            shot_tab = flag_value(args, "--launcher-tab");
        const std::string shot_size = flag_value(args, "--launcher-size");
        drop_flag(args, "--launcher", false);
        drop_flag(args, "--no-launcher", false);
        drop_flag(args, "--launcher-screenshot", true);
        drop_flag(args, "--launcher-tab", true);
        drop_flag(args, "--launcher-screen", true);
        drop_flag(args, "--launcher-size", true);
        // Double-clicked, or the launcher asked for: the play path with the saved settings.
        const bool play = bare || want_launcher;

        std::filesystem::path file = flag_value(args, "--settings");
        if (file.empty())
            if (const char* env = std::getenv("DREAMCOMP_SETTINGS"))
                file = env;
        if (file.empty())
            file = default_config_dir(id) / "settings.ini";
        g_settings.load(file);
        // The port's defaults for keys the player has not chosen yet (PortInfo::default_settings).
        if (g_port && g_port->default_settings) {
            std::string all = g_port->default_settings;
            std::size_t at = 0;
            while (at < all.size()) {
                std::size_t end = all.find(';', at);
                if (end == std::string::npos)
                    end = all.size();
                const std::string kv = all.substr(at, end - at);
                const auto eq = kv.find('=');
                if (eq != std::string::npos && g_settings.get(kv.substr(0, eq)).empty())
                    g_settings.set(kv.substr(0, eq), kv.substr(eq + 1));
                at = end + 1;
            }
        }

        if (!has_flag(args, "--config")) {
            // A packaged port keeps its config next to the executable; a build tree one level up.
            const auto dir = exe_dir(args[0]);
            for (const auto& cand : {dir / (id + ".toml"), dir / "game" / (id + ".toml"),
                                     dir.parent_path().parent_path() / "game" / (id + ".toml")}) {
                if (std::filesystem::exists(cand)) {
                    args.push_back("--config");
                    args.push_back(cand.string());
                    break;
                }
            }
        }
        // The launcher runs before anything is derived from the settings: Start saves the
        // player's choices, and everything below builds the engine's flags from them.
        // Updates (dreamcomp/update.h): one background request when someone plays -- not in
        // scripted reports or menu screenshots -- unless the player switched checks off.
        // The check lives in the frontend library (update_check.cpp): a headless build has no menu
        // to show it in, and does not link it.
#ifdef DREAMCOMP_WITH_FRONTEND
        if (g_port && g_port->update_repo) {
            update::configure(g_port->update_repo, port_version_ref());
            const char* over = std::getenv("DREAMCOMP_UPDATE_URL");
            const bool playing = (play || has_flag(args, "--window")) && shot.empty();
            if ((over && *over) || (playing && g_settings.get("check_updates") != "false"))
                update::start_check();
        }
#endif
        if (!shot.empty() || (play && !no_launcher))
            run_launcher(args, shot, shot_tab, shot_size);
        // `--set` is parsed after this, but the texture keys decide which engine flags to add
        // here, so those two are applied now. parse_arg sets them again to the same value, and a
        // setting only becomes dirty once, so --save-settings behaves as it does for any key.
        for (std::size_t i = 1; i + 1 < args.size(); ++i) {
            if (args[i] != "--set")
                continue;
            const std::string& kv = args[i + 1];
            const auto eq = kv.find('=');
            const std::string key = kv.substr(0, eq);
            if (eq != std::string::npos &&
                (key == "texture_pack" || key == "dump_textures" || key == "aspect" ||
                 key == "fullscreen" || key == "scale" || key == "rumble" || key == "mods" || key == "volume" || key == "clip" || key == "aa" || key == "stats" ||
                 key == "fps" || key == "smooth60" || key == "frame_timing" || key == "latency" || key == "gpu" || key == "language" ||
                 key == "online" || key == "online_dns"))  // online: decides --bba below
                g_settings.set(key, kv.substr(eq + 1));
        }
        // The aspect flags decide the render target's shape, which the engine needs before it
        // parses anything: apply them now too (parse_arg consumes them later).
        for (std::size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "--widescreen")
                g_settings.set("aspect", "16:9");
            else if (args[i] == "--no-widescreen")
                g_settings.set("aspect", "4:3");
            else if (args[i] == "--aspect" && i + 1 < args.size()) {
                g_settings.set("aspect", args[i + 1]);
                const float r = parse_ratio(args[i + 1]);
                g_fixed_aspect = r > 4.0f / 3.0f + 0.01f ? r : 0.0f;
            }
        }
        add_texture_flags(args, g_settings.file().parent_path());
        add_input_and_mod_flags(args, g_settings.file().parent_path());
        // Expanded starts at 16:9 (the window opens at that shape) and then follows the window.
        g_aspect_now = expanded_aspect() ? expanded_target(0.0f) : 4.0f / 3.0f;
        const float aspect = target_aspect();
        if (aspect > 4.0f / 3.0f + 0.01f && g_port->widescreen_anamorphic &&
            !has_flag(args, "--render-aspect")) {
            args.push_back("--render-aspect");
            args.push_back(std::to_string(aspect));
        }
        if (g_settings.get_bool("fullscreen", false) && !has_flag(args, "--fullscreen"))
            args.push_back("--fullscreen");
        // Frame rate (docs/INTERPOLATION.md): auto blends a frame between game frames on displays
        // above 60 Hz; 120 forces it; 60 is the game's own rate only.
        // The labels are also what tells 3D art from HUD pieces (hud::correct), so they are always
        // on; the vertex lists only blending needs come with --inbetween.
        if (g_port->draw_tags)
            dream::pvr::draw_tags().enable(/*with_points=*/false);
        if (g_port->draw_tags && smooth60_on(g_settings, g_port->redraw60)) {
            if (!has_flag(args, "--inbetween"))
                args.push_back("--inbetween");
        } else if (!has_flag(args, "--interpolate") && !has_flag(args, "--interpolate-auto")) {
            const std::string fps = g_settings.get("fps", "auto");
            if (fps == "auto")
                args.push_back("--interpolate-auto");
            else if (fps == "120")
                args.push_back("--interpolate");
        }
        // Frame timing (docs/PACING.md): "display" (default) paces the game at the display's
        // rate when it is within 0.5 % of the game's, so a 60 Hz panel never repeats a frame;
        // "exact" keeps the Dreamcast's 59.94 Hz.
        if (g_settings.get("frame_timing", "display") != "exact" && !has_flag(args, "--sync-display"))
            args.push_back("--sync-display");
        // The graphics card to draw with, by name; "auto" (default) leaves it to the engine.
        if (const std::string gpu = g_settings.get("gpu", "auto");
            !gpu.empty() && gpu != "auto" && !has_flag(args, "--gpu")) {
            args.push_back("--gpu");
            args.push_back(gpu);
        }
        // The console's language, for a game that follows it (PortInfo::languages).
        if (const std::string lang = g_settings.get("language");
            g_port && !lang.empty() && !has_flag(args, "--language") &&
            std::any_of(g_port->languages.begin(), g_port->languages.end(), [&](const auto& l) { return lang == l.key; })) {
            args.push_back("--language");
            args.push_back(lang);
        }
        // Latency (docs/PACING.md): "low" presents through DXGI on Windows (about 13 ms less where
        // every frame is finished in time); "standard" (default) through the Vulkan swapchain.
#ifdef _WIN32
        if (g_settings.get("latency", "standard") == "low" && !has_flag(args, "--present-path")) {
            args.push_back("--present-path");
            args.push_back("dxgi");
        }
#endif

        // For the in-game menu (wants_overlay()).
        config_path_ = flag_value(args, "--config");
        exe_dir_ = exe_dir(args[0]);
        // HUD overrides: the port's beside its config, the player's beside the settings.
        if (!config_path_.empty())
            hud_port_file_ = config_path_.parent_path() / "hud_overrides.ini";
        if (!g_settings.file().empty())
            hud_user_file_ = g_settings.file().parent_path() / "hud_overrides.ini";
        load_hud_overrides();

        if (!has_flag(args, "--disc")) {
            const std::string disc = g_settings.get("disc");
            if (!disc.empty()) {
                args.push_back("--disc");
                args.push_back(disc);
            }
        }
        // Played in a window -- double-clicked, --launcher, or `--window` (tools/dc.py run) -- with
        // the player's saved choices. A flag given on the command line wins (scenarios pass their
        // own --scale and --vmu). Until 2026-10-07 only the first two got them: `dc.py run
        // --window` started at 1x and with no memory card, so the game could not save.
        if (play || has_flag(args, "--window")) {
            if (!has_flag(args, "--window"))
                args.push_back("--window");
            if (!has_flag(args, "--scale")) {
                args.push_back("--scale");
                args.push_back(std::to_string(std::clamp(g_settings.get_int("scale", 2), 1, 8)));
            }
            if (g_port && g_port->kbm && !has_flag(args, "--kbm") &&
                !has_flag(args, "--mouse-port") && !has_flag(args, "--keyboard-port"))
                args.push_back("--kbm");
            // Online play (PortInfo::online): the Broadband Adapter and its gateway.
            if (g_port && g_port->online && g_settings.get_bool("online", false) &&
                !has_flag(args, "--bba") && !has_flag(args, "--bba-offline")) {
                args.push_back("--bba");
                const std::string dns = g_settings.get("online_dns", "dns.flyca.st");
                if (!has_flag(args, "--bba-dns") && !dns.empty()) {
                    args.push_back("--bba-dns");
                    args.push_back(dns);
                }
            }
            if (!has_flag(args, "--vmu")) {
                const std::string vmu = card_file();
                // The engine creates a missing card, but not the folder it lives in, which on a
                // first launch does not exist yet.
                std::error_code ec;
                std::filesystem::create_directories(std::filesystem::path(vmu).parent_path(), ec);
                args.push_back("--vmu");
                args.push_back(vmu);
                // A second card for the controller's other socket, when the player has put one there.
                const auto second = std::filesystem::path(vmu).parent_path() / "vmu_a2.bin";
                if (!has_flag(args, "--vmu2") && std::filesystem::path(vmu).filename() != second.filename() &&
                    std::filesystem::is_regular_file(second, ec)) {
                    args.push_back("--vmu2");
                    args.push_back(second.string());
                }
            }
        }
        g_cards.clear();
        for (const char* flag : {"--vmu", "--vmu2"})
            if (const std::string file = flag_value(args, flag); !file.empty())
                g_cards.emplace_back(file);
        // Online (the setting above, or --bba on the command line): the in-game menu stays closed.
        online_ = has_flag(args, "--bba") && !has_flag(args, "--bba-offline");
        if (online_)
            std::printf("dreamcomp: online play: the in-game menu is off for this session\n");
    }

    int parse_arg(int i, int argc, char** argv) override {
        const char* a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[i + 1] : nullptr; };
        if (!std::strcmp(a, "--widescreen") || !std::strcmp(a, "--no-widescreen"))
            return 1;  // applied in adjust_args
        if (!std::strcmp(a, "--aspect") && next())
            return 2;  // applied in adjust_args
        if (!std::strcmp(a, "--fit") && next()) {
            g_settings.set("fit", next());
            return 2;
        }
        if (!std::strcmp(a, "--settings") && next())
            return 2;  // consumed in adjust_args
        if (!std::strcmp(a, "--save-settings")) {
            save_on_exit_ = true;
            return 1;
        }
        if (!std::strcmp(a, "--set") && next()) {
            const std::string kv = next();
            const auto eq = kv.find('=');
            if (eq != std::string::npos)
                g_settings.set(kv.substr(0, eq), kv.substr(eq + 1));
            return 2;
        }
        return 0;
    }

    // The launcher window (docs/FRONTEND.md). Quit ends the process; Start returns with the
    // settings saved; a launcher that cannot open says why and the game starts as before.
    // The memory card a windowed game gets when the command line names none.
    static std::string card_file() {
        const std::string id = g_port && g_port->id ? g_port->id : "dreamcomp";
        return g_settings.get("vmu", (default_config_dir(id) / "vmu_a1.bin").string());
    }

    static void run_launcher(const std::vector<std::string>& args, const std::string& shot,
                             const std::string& tab, const std::string& size) {
#ifdef DREAMCOMP_WITH_FRONTEND
        frontend::LaunchContext ctx;
        ctx.settings = &g_settings;
        ctx.port = g_port;
        ctx.config = flag_value(args, "--config");
        ctx.exe_dir = exe_dir(args[0]);
        ctx.card = has_flag(args, "--vmu") ? std::filesystem::path(flag_value(args, "--vmu"))
                                             : std::filesystem::path(card_file());
        ctx.screenshot = shot;
        ctx.tab = tab;
        ctx.version = version_line();
        if (const auto x = size.find('x'); x != std::string::npos) {
            ctx.width = std::clamp(std::atoi(size.c_str()), 640, 7680);
            ctx.height = std::clamp(std::atoi(size.c_str() + x + 1), 360, 4320);
        }
        std::string err;
        const auto out = frontend::run_launcher(ctx, &err);
        if (!shot.empty()) {
            if (out == frontend::Outcome::Error)
                std::fprintf(stderr, "launcher: %s\n", err.c_str());
            std::fflush(stdout);
            std::exit(out == frontend::Outcome::Error ? 1 : 0);
        }
        if (out == frontend::Outcome::Quit) {
            std::fflush(stdout);
            std::exit(0);
        }
        if (out == frontend::Outcome::Error)
            std::fprintf(stderr, "launcher: %s; starting the game directly\n", err.c_str());
#else
        (void)args, (void)tab, (void)size;
        if (!shot.empty()) {
            std::fprintf(stderr, "launcher: this build has no launcher (SDL3 not found)\n");
            std::exit(1);
        }
#endif
    }

    void usage(std::FILE* out) override {
        std::fprintf(out,
                     "\ndreamcomp:\n"
                     "  --aspect W:H           4:3 (original), 16:9, 21:9 or 32:9: a wider view, not\n"
                     "                         a stretch (ports with widescreen support), fixed for\n"
                     "                         this run (clamped to the port's maximum); `expanded`\n"
                     "                         follows the window\n"
                     "  --widescreen / --no-widescreen  shorthand for --aspect 16:9 / 4:3\n"
                     "  --fit MODE             letterbox, crop or stretch (default crop: no bars)\n"
                     "  --set KEY=VALUE        override one setting for this run\n"
                     "  --save-settings        keep this run's overrides\n"
                     "  --settings FILE        settings file (default: %s)\n"
                     "  --launcher             open the launcher window first (the default\n"
                     "                         when started with no arguments)\n"
                     "  --no-launcher          skip it (also DREAMCOMP_NO_LAUNCHER=1)\n"
                     "  --launcher-screenshot FILE.png  write the frontend's screens as PNGs, exit\n"
                     "  --launcher-screen NAME launcher, or settings/TAB (general, controls,\n"
                     "                         graphics, sound, mods)\n"
                     "  In a window, Escape or a pad's Select/Back opens the settings panel over\n"
                     "  the running game; DREAMCOMP_NO_OVERLAY=1 turns that off.\n"
                     "  --launcher-size WxH    launcher window size (default 1280x720)\n"
                     "  Settings rumble=0..100, volume=0..100 and mods=a,b add --rumble,\n"
                     "  --volume and --mod\n"
                     "  <settings dir>/mods/<name> (first wins).\n"
                     "  Settings texture_pack=DIR|off and dump_textures=true add --texture-pack\n"
                     "  and --dump-textures (default pack: <settings dir>/textures if present).\n"
                     "  Started with no arguments, the launcher opens; Start Game plays in a\n"
                     "  window with the saved settings (disc, scale, memory card).\n",
                     g_settings.file().string().c_str());
    }

    void on_start(dream::System& sys) override {
        // Settings changed by flags this run are not saved unless asked: a test run must not
        // leave its choices behind in the player's file.
        launch_dirty_ = g_settings.dirty();
        // Always on: a widened picture never stretches the HUD (Daniel's rule).
        // DREAMCOMP_NO_HUD_FIX=1 shows the stretched HUD, for comparison.
        hud_fix_ = std::getenv("DREAMCOMP_NO_HUD_FIX") == nullptr;
        hud_edges_ = g_settings.get("hud_layout", "edges") != "center";
        // `sharp_2d` (default true): 1:1 2D quads point sampled, as the console showed them at 1x
        // (include/dreamcomp/sharp2d.h). DREAMCOMP_NO_SHARP_2D=1 forces it off, for comparison.
        sharp_2d_ = g_settings.get_bool("sharp_2d", true) &&
                    std::getenv("DREAMCOMP_NO_SHARP_2D") == nullptr;
        apply_presentation();
        if (g_port && !g_port->repaints.empty()) {
            update_repaints();
            auto& painter = dream::render::texture_painter();
            painter.wants = [](const dream::render::TextureInfo& t) {
                for (const auto& r : g_port->repaints)
                    if (r.width == t.width && r.height == t.height &&
                        (!r.format || dream::render::texture_format_name(t) == r.format))
                        return true;
                return false;
            };
            painter.paint = [](const dream::render::TextureInfo& t, std::uint64_t hash,
                               std::vector<std::uint32_t>& pixels) {
                const auto& all = g_port->repaints;
                for (std::size_t i = 0; i < all.size() && i < 32; ++i)
                    if (all[i].hash == hash && all[i].width == t.width && all[i].height == t.height &&
                        (g_repaints_on.load(std::memory_order_relaxed) >> i & 1u) &&
                        pixels.size() >= static_cast<std::size_t>(t.width) * t.height)
                        all[i].paint(pixels.data(), t.width, t.height);
            };
        }
        if (g_port && g_port->on_start)
            g_port->on_start(sys, g_settings);
        std::printf("dreamcomp: %s, settings %s%s\n", g_port && g_port->title ? g_port->title : "?",
                    g_settings.file().string().c_str(),
                    expanded_aspect() ? ", aspect expanded" : ", aspect original");
    }

    // Expanded: the view follows the window's shape. A new shape is taken once the window has
    // kept it for a quarter of a second, so dragging an edge does not rebuild the render target
    // every frame. Original: back to 4:3.
    void follow_window() {
        if (!g_port || !g_port->widescreen)
            return;
        auto& hc = dream::host::host_controls();
        const float want = expanded_aspect()
                               ? expanded_target(hc.window_aspect ? hc.window_aspect() : 0.0f)
                               : 4.0f / 3.0f;
        if (std::fabs(want - g_aspect_now) < 0.005f) {
            settle_ = 0;
            return;
        }
        if (std::fabs(want - settle_aspect_) > 0.002f) {
            settle_aspect_ = want;
            settle_ = 0;
            return;
        }
        if (++settle_ < 15)
            return;
        settle_ = 0;
        g_aspect_now = want;
        if (g_port->widescreen_anamorphic && hc.set_render_aspect)
            hc.set_render_aspect(want);
    }

    void on_vblank(dream::System& sys) override {
#ifdef DREAMCOMP_WITH_FRONTEND
        if (overlay_)
            overlay_->on_vblank(vblanks_);
#endif
        ++vblanks_;
#ifdef DREAMCOMP_WITH_FRONTEND
        watch_speed();
#endif
        follow_window();
        keep_4x3_ = widescreen() && g_port->widescreen_anamorphic && g_port->keep_4x3 &&
                    g_port->keep_4x3(sys);
        black_sides_ = keep_4x3_ && g_port->black_sides && g_port->black_sides(sys);
        fill_sides_ = keep_4x3_ && g_port->fill_sides && g_port->fill_sides(sys);
        if (g_port && g_port->widescreen)
            g_port->widescreen(sys, widescreen() && !keep_4x3_ ? target_aspect() : 4.0f / 3.0f);
        update_repaints();
        update_stats();
        if (g_port && g_port->pad_feel) {
            const std::string dead = g_settings.get("stick_deadzone", g_port->stick_deadzone);
            auto& feel = dream::host::pad_feel();
            feel.trigger_ramp = g_settings.get_bool("trigger_ramp", false) ? 1 : 0;
            feel.round_stick = dead == "original" ? -1 : std::clamp(std::atoi(dead.c_str()), 0, 50);
        }
        if (g_port && g_port->photo_mode) {
            auto& still = dream::host::still();
            still.button = g_settings.get("photo_button", "leftshoulder");
            still.key = still.button == "off" ? "" : "P";
        }
        if (g_port && g_port->on_vblank)
            g_port->on_vblank(sys, g_settings);
    }

#ifdef DREAMCOMP_WITH_FRONTEND
    // The setting `stats`: "off", "fps" or "full" (docs/FRONTEND.md "Stats").
    void update_stats() {
        const std::string want = g_settings.get("stats", "off");
        auto& s = dream::host::stats();
        s.on = overlay_ && (want == "fps" || want == "full");
        if (!s.on) {
            if (overlay_ && std::exchange(stats_key_, {}) != std::string{})
                overlay_->set_stats({});
            return;
        }
        const std::string key = want + std::to_string(s.seq);
        if (s.seq == 0 || key == stats_key_)
            return;
        stats_key_ = key;
        const auto text = [](const char* form, double v) {
            char b[64];
            std::snprintf(b, sizeof b, form, v);
            return std::string(b);
        };
        frontend::Overlay::StatsText t;
        t.figures.push_back(text("%.0f FPS", s.fps));
        if (want == "full") {
            t.figures.push_back(text("Speed %.0f %%", s.speed * 100.0));
            t.figures.push_back(text("Slowest frame %.0f ms", s.longest_ms));
            if (s.response_ms > 0.0f)
                t.figures.push_back(text("Response %.0f ms", s.response_ms));
            t.figures.push_back(text("CPU %.0f %%", s.cpu * 100.0));
            t.figures.push_back(text("Game thread %.0f %%", s.main_thread * 100.0));
            if (s.gpu >= 0.0f)
                t.figures.push_back(text("GPU %.0f %%", s.gpu * 100.0));
            const auto add = [&t](const std::string& what) { t.settings += (t.settings.empty() ? "" : "  \xC2\xB7  ") + what; };
            if (g_port && g_port->draw_tags) {
                const std::string rate = frame_rate(g_settings, g_port->redraw60);
                add(rate == "false" ? "Original 30" : rate == "redraw" ? "Redraw 60" : "Smooth 60");
            }
            add(std::to_string(s.width) + "\xC3\x97" + std::to_string(s.height));
            if (g_port && g_port->fixed_aspects)
                add(g_settings.get("aspect", "16:9"));
            add(g_settings.get("aa", "off") == "edges" ? "Smooth edges" : "No anti-aliasing");
            if (!s.card.empty())
                add(s.card);
        }
        overlay_->set_stats(std::move(t));
    }
    std::string stats_key_;

    // The added pictures of `smooth60` can be too much for a slower processor: say so once, and what helps.
    void watch_speed() {
        static const char* slow = std::getenv("DREAMCOMP_TEST_SLOW");  // milliseconds more per vblank
        if (slow)
            std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(slow)));
        if (!overlay_ || !g_port->draw_tags || overlay_->is_open() || dream::host::still().active ||
            !smooth60_on(g_settings, g_port->redraw60))
            return slow_watch_.reset();
        using namespace std::chrono;
        if (!slow_watch_.vblank(duration<double>(steady_clock::now().time_since_epoch()).count()))
            return;
        // A slow screen (32 Hz over a remote session) holds the game back too, and there Original 30 would not help.
        const auto& hz = dream::host::host_controls().refresh_rate;
        const float rate = hz ? hz() : 0.0f;
        std::printf("dreamcomp: the game runs too slowly at vblank %llu (screen %.0f Hz)\n",
                    static_cast<unsigned long long>(vblanks_), rate);
        if (rate == 0.0f || rate > 55.0f)
            overlay_->toast("Game running slowly? Menu > Display > Frame rate > Original 30", false, 10000);
    }
    SlowWatch slow_watch_;
#endif
    // PortInfo::repaints: which are on, for the thread that decodes textures.
    static void update_repaints() {
        if (!g_port || g_port->repaints.empty())
            return;
        std::uint32_t on = 0;
        for (std::size_t i = 0; i < g_port->repaints.size() && i < 32; ++i) {
            const auto& r = g_port->repaints[i];
            if (!r.key || g_settings.get_bool(r.key, r.on))
                on |= 1u << i;
        }
        g_repaints_on.store(on, std::memory_order_relaxed);
    }

    // Widescreen HUD correction (PortInfo::hud, docs/HUD.md, src/hud.cpp) with the port's and the
    // player's overrides. While the F1 editor watches, every frame also leaves a snapshot of the
    // HUD for it -- with a 4:3 picture too, where nothing is moved.
    void on_frame(dream::render::Frame& frame) override {
        // Before the HUD correction, which moves pieces off whole console pixels.
        if (sharp_2d_)
            sharpened_ += sharpen_2d(frame);
        if (dream::host::still().active && g_port)
            hud::remove(frame, g_port->hud);
        if (keep_4x3_) {
            hud::fit_4x3(frame, target_aspect(), black_sides_, fill_sides_);
            return;
        }
        if (!g_port || !g_port->hud.enabled)
            return;
        const bool watching = hud_watch_.load(std::memory_order_relaxed);
        const bool apply = widescreen() && hud_fix_;
        if (!apply && !watching)
            return;
        hud::Snapshot snap;
        hud::Stats stats;
        hud::correct(frame, g_port->hud, apply ? target_aspect() : 4.0f / 3.0f, hud_edges_, apply,
                     hud_overrides_, watching ? &snap : nullptr, stats);
        hud_corrected_ += stats.corrected;
        if (apply && stats.full_pieces)
            pillar_ms_.store(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count(),
                             std::memory_order_relaxed);
        if (!watching)
            return;
        snap.image_aspect = widescreen() ? target_aspect() : 4.0f / 3.0f;
        snap.frame = ++hud_snap_seq_;  // not vblanks_: a paused game redraws without a vblank
        snap.port_overrides = hud_port_overrides_.items.size();
        snap.user_overrides = hud_user_overrides_.items.size();
        snap.unsaved = hud_unsaved_;
        snap.status = hud_status_;
        snap.user_file = hud_user_file_.string();
        std::lock_guard<std::mutex> lock(hud_mutex_);
        hud_snapshot_ = std::move(snap);
        hud_snapshot_ready_ = true;
    }

    // --- HUD overrides (game thread) ---
    void load_hud_overrides() {
        hud_port_overrides_.items.clear();
        hud_user_overrides_.items.clear();
        std::string err;
        if (!hud_port_file_.empty() && !hud_port_overrides_.load(hud_port_file_, &err))
            std::fprintf(stderr, "dreamcomp: %s\n", err.c_str());
        err.clear();
        if (!hud_user_file_.empty() && !hud_user_overrides_.load(hud_user_file_, &err))
            std::fprintf(stderr, "dreamcomp: %s\n", err.c_str());
        rebuild_hud_overrides();
        if (!hud_overrides_.items.empty())
            std::printf("dreamcomp: HUD overrides: %zu from the port, %zu from the player\n",
                        hud_port_overrides_.items.size(), hud_user_overrides_.items.size());
    }
    void rebuild_hud_overrides() {
        hud_overrides_.items = hud_port_overrides_.items;
        hud_overrides_.items.insert(hud_overrides_.items.end(), hud_user_overrides_.items.begin(),
                                    hud_user_overrides_.items.end());
    }
    // The player's override for `box`: the one that decided it if that is the player's, else a
    // new one covering the element (2 px of slack) and its textures.
    // An element wider than the rule's full_width spans the screen: a grouping accident (pieces
    // chained across it), and a new override from it would catch everything with its textures
    // everywhere. Large but narrower elements are real (Jet Grind Radio: a 486x484 picture Daniel
    // could not edit when the guard also refused anything over half the screen's area).
    static bool too_large(const hud::Box& box) {
        const float full = g_port ? g_port->hud.full_width : 600.0f;
        return box.ox1 - box.ox0 > full;
    }
    hud::Override& user_override_for(const hud::Box& box) {
        const int port_n = static_cast<int>(hud_port_overrides_.items.size());
        if (box.override_index >= port_n &&
            box.override_index - port_n < static_cast<int>(hud_user_overrides_.items.size()))
            return hud_user_overrides_.items[static_cast<std::size_t>(box.override_index - port_n)];
        hud::Override o;
        o.x0 = std::floor(box.ox0) - 2.0f;
        o.y0 = std::floor(box.oy0) - 2.0f;
        o.x1 = std::ceil(box.ox1) + 2.0f;
        o.y1 = std::ceil(box.oy1) + 2.0f;
        o.tcws = box.tcws;
        // A piece the port moves only on one screen (`if=`) is edited for that screen only.
        if (box.override_index >= 0 && box.override_index < port_n)
            o.when = hud_port_overrides_.items[static_cast<std::size_t>(box.override_index)].when;
        hud_user_overrides_.items.push_back(std::move(o));
        return hud_user_overrides_.items.back();
    }
    void hud_edit(const hud::Box& box, hud::Edit edit) {
        using hud::Anchor;
        const int port_n = static_cast<int>(hud_port_overrides_.items.size());
        const bool own = box.override_index >= port_n;  // edits the player's own override
        if (edit != hud::Edit::Reset && !own && too_large(box)) {
            hud_status_ = "this outline spans most of the screen: it is several elements the "
                          "grouping chained together. Right click resets an override that made it; "
                          "edit the pieces once they show separately.";
            std::printf("hud editor: refused an override over %.0f,%.0f-%.0f,%.0f (too large)\n",
                        box.ox0, box.oy0, box.ox1, box.oy1);
            return;
        }
        switch (edit) {
            case hud::Edit::Cycle: {
                const Anchor next = box.anchor == Anchor::Left     ? Anchor::Center
                                    : box.anchor == Anchor::Center ? Anchor::Right
                                    : box.anchor == Anchor::Right  ? Anchor::Stretch
                                                                   : Anchor::Left;
                user_override_for(box).anchor = next;
                hud_status_ = std::string("element set to ") + hud::name(next);
                break;
            }
            case hud::Edit::Add:
                user_override_for(box).anchor = Anchor::Auto;
                hud_status_ = "piece added to the HUD (automatic anchor)";
                break;
            case hud::Edit::Reset:
                if (box.override_index >= port_n) {
                    hud_user_overrides_.items.erase(hud_user_overrides_.items.begin() +
                                                    (box.override_index - port_n));
                    hud_status_ = "override removed";
                } else if (box.override_index >= 0) {
                    user_override_for(hud::Box{box}).anchor = Anchor::Auto;  // masks the port's
                    hud_status_ = "port override masked: automatic anchor";
                } else {
                    hud_status_ = "nothing to reset: this element is automatic";
                    return;
                }
                break;
        }
        hud_unsaved_ = true;
        rebuild_hud_overrides();
    }
    // The F2 list: an anchor chosen from a dropdown rather than cycled by clicks.
    void hud_set(const hud::Box& box, const std::string& value) {
        using hud::Anchor;
        const int port_n = static_cast<int>(hud_port_overrides_.items.size());
        if (value == "none")
            return;  // a grey piece left out of the HUD: nothing to record
        if (value == "auto" && box.hud) {
            if (box.override_index < 0) {
                hud_status_ = "already automatic";
                return;
            }
            hud_edit(box, hud::Edit::Reset);
            return;
        }
        Anchor a = Anchor::Auto;
        if (value != "auto" && !hud::parse(value, a))
            return;
        if (box.override_index < port_n && too_large(box)) {
            hud_status_ = "this outline spans the screen: it is several elements chained together";
            std::printf("hud editor: refused an override over %.0f,%.0f-%.0f,%.0f (too large)\n",
                        box.ox0, box.oy0, box.ox1, box.oy1);
            return;
        }
        user_override_for(box).anchor = a;
        hud_status_ = std::string(box.hud ? "element set to " : "piece added: ") + hud::name(a);
        std::printf("hud editor: set %s at %.0f,%.0f-%.0f,%.0f\n", hud::name(a), box.ox0, box.oy0,
                    box.ox1, box.oy1);
        hud_unsaved_ = true;
        rebuild_hud_overrides();
    }

    void hud_save() {
        std::string err;
        if (hud_user_overrides_.save(hud_user_file_, &err)) {
            hud_unsaved_ = false;
            hud_status_ = "saved " + std::to_string(hud_user_overrides_.items.size()) +
                          " override(s); tools/hud_promote.py moves them into the port";
            std::printf("dreamcomp: HUD overrides saved to %s\n", hud_user_file_.string().c_str());
        } else {
            hud_status_ = "save failed: " + err;
            std::fprintf(stderr, "dreamcomp: %s\n", err.c_str());
        }
    }

    // --- the in-game menu (docs/FRONTEND.md) ---
    bool wants_overlay() override {
#ifdef DREAMCOMP_WITH_FRONTEND
        const char* off = std::getenv("DREAMCOMP_NO_OVERLAY");
        if (off && *off && *off != '0')
            return false;
        if (!overlay_) {
            frontend::OverlayContext oc;
            oc.settings = &g_settings;
            oc.port = g_port;
            oc.config = config_path_;
            oc.exe_dir = exe_dir_;
            oc.version = version_line();
            oc.applied = [this] { apply_live(); };
            oc.online = online_;
            // The F1 HUD editor (src/frontend/hud_editor.cpp). hud_edit and hud_save are run on
            // the game thread by the overlay (posted), the snapshot is handed over under a mutex.
            oc.hud_watch = [this](bool on) { hud_watch_ = on; };
            oc.hud_snapshot = [this](hud::Snapshot& out) {
                std::lock_guard<std::mutex> lock(hud_mutex_);
                if (!hud_snapshot_ready_)
                    return false;
                out = hud_snapshot_;
                return true;
            };
            oc.hud_edit = [this](const hud::Box& box, hud::Edit edit) { hud_edit(box, edit); };
            oc.hud_save = [this] { hud_save(); };
            oc.hud_pause = [this](bool on) { hud_paused_ = on; };
            oc.hud_set = [this](const hud::Box& box, const std::string& v) { hud_set(box, v); };
            if (g_port && g_port->pillarbox_decor) {
                // 4:3 art kept by a full=1 override in the last 150 ms (src/hud.cpp full_pieces).
                oc.pillarbox = [this] {
                    const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::steady_clock::now().time_since_epoch())
                                              .count();
                    return widescreen() && now - pillar_ms_.load(std::memory_order_relaxed) < 150;
                };
            }
            oc.picture_aspect = [] { return target_aspect(); };
            set_screenshots();
            overlay_ = std::make_unique<frontend::Overlay>(oc);
            g_overlay = overlay_.get();
        }
        return true;
#else
        return false;
#endif
    }
#ifdef DREAMCOMP_WITH_FRONTEND
    bool on_event(const void* ev) override { return overlay_ && overlay_->on_event(ev); }
    bool overlay_open() override { return overlay_ && overlay_->is_open(); }
    bool overlay_visible() override { return overlay_ && overlay_->is_visible(); }
    // The HUD editor's pause (P key / Pause button): the game holds at its vblank and the last
    // frame is redrawn with each HUD change (host_ext.h guest_paused).
    bool guest_paused() override {
        if (hud_paused_.load(std::memory_order_relaxed))
            return true;
        // PortInfo::pause_in_menu: the game holds while the menu is open.
        return g_port && g_port->pause_in_menu && overlay_ && overlay_->menu_open();
    }
    void on_paused_tick() override {
        if (overlay_)
            overlay_->on_paused_tick();
    }
    const std::uint32_t* overlay_image(unsigned vw, unsigned vh, bool& changed) override {
#ifdef DREAMCOMP_WITH_FRONTEND
        if (overlay_)
            return overlay_->render_window(vw, vh, changed);
#endif
        (void)vw, (void)vh;
        changed = false;
        return nullptr;
    }

    const std::uint32_t* corner_image(unsigned, unsigned vh, unsigned& w, unsigned& h, bool& changed) override {
        changed = false;
        return overlay_ ? overlay_->stats_image(vh, w, h, changed) : nullptr;
    }
    bool next_stats() override {
        if (!overlay_)
            return false;
        const std::string now = g_settings.get("stats", "off");
        g_settings.set("stats", now == "fps" ? "full" : now == "full" ? "off" : "fps");
        return true;
    }

    void draw_overlay(std::uint32_t* rgba, unsigned w, unsigned h, unsigned vw,
                      unsigned vh) override {
        if (overlay_)
            overlay_->draw(rgba, w, h, vw, vh);
    }
#endif

#ifdef DREAMCOMP_WITH_FRONTEND
    // F12 and photos (host_ext.h Screenshots): into the player's folder, or the usual one when that cannot be used.
    void set_screenshots() {
        auto& shots = dream::host::screenshots();
        shots.name = [this](const char* kind) {
            const auto usual = screenshots::default_folder(g_port && g_port->title ? g_port->title : "",
                                                           g_settings.file().parent_path());
            auto folder = std::filesystem::u8path(g_settings.get("screenshot_folder"));
            bool other = false;
            if (folder.empty() || !screenshots::usable(folder)) {
                other = !folder.empty();
                folder = usual;
                if (!screenshots::usable(folder))
                    return std::filesystem::path{};
            }
            shots_elsewhere_ = other;
            const std::time_t t = std::time(nullptr);
            return screenshots::new_file(folder, kind, *std::localtime(&t));
        };
        shots.taken = [this](const char*) {
            if (overlay_)
                overlay_->flash();
        };
        shots.done = [this](const char* kind, const std::filesystem::path&, bool ok) {
            const std::string what = kind;
            std::lock_guard<std::mutex> lock(shots_mutex_);  // a thread of its own
            if (overlay_)
                overlay_->toast(!ok                ? what + " could not be saved: choose another folder on the Mods page"
                                : shots_elsewhere_ ? what + " saved in your Pictures folder: the chosen one cannot be used"
                                                   : what + " saved",
                                !ok || shots_elsewhere_);
        };
    }
    std::atomic<bool> shots_elsewhere_{false};
    std::mutex shots_mutex_;
#endif

    // After Apply in the in-game menu: what can change without a restart does so now (fit, HUD,
    // rumble, fullscreen). Everything else is marked "Next start" in the menu.
    void apply_live() {
        // Always on: a widened picture never stretches the HUD (Daniel's rule).
        // DREAMCOMP_NO_HUD_FIX=1 shows the stretched HUD, for comparison.
        hud_fix_ = std::getenv("DREAMCOMP_NO_HUD_FIX") == nullptr;
        hud_edges_ = g_settings.get("hud_layout", "edges") != "center";
        // `sharp_2d` (default true): 1:1 2D quads point sampled, as the console showed them at 1x
        // (include/dreamcomp/sharp2d.h). DREAMCOMP_NO_SHARP_2D=1 forces it off, for comparison.
        sharp_2d_ = g_settings.get_bool("sharp_2d", true) &&
                    std::getenv("DREAMCOMP_NO_SHARP_2D") == nullptr;
        apply_presentation();
        auto& hc = dream::host::host_controls();
        if (hc.set_rumble)
            hc.set_rumble(static_cast<float>(std::clamp(g_settings.get_int("rumble", 100), 0, 100)) /
                          100.0f);
        if (hc.set_volume)
            hc.set_volume(static_cast<float>(std::clamp(g_settings.get_int("volume", 100), 0, 100)) /
                          100.0f);
        if (hc.set_soft_clip)
            hc.set_soft_clip(g_settings.get("clip", "hard") == "soft");
        // Resolution: the render target is rebuilt at the next vblank (no restart).
        if (hc.set_render_scale)
            hc.set_render_scale(static_cast<unsigned>(std::clamp(g_settings.get_int("scale", 2), 1, 8)));
        if (g_port->draw_tags && hc.set_inbetween)
            hc.set_inbetween(smooth60_on(g_settings, g_port->redraw60));
        if (hc.set_fullscreen && hc.fullscreen &&
            hc.fullscreen() != g_settings.get_bool("fullscreen", false))
            hc.set_fullscreen(g_settings.get_bool("fullscreen", false));
        launch_dirty_ = false;  // the file now holds what is in effect
        std::printf("dreamcomp: applied in game: aspect %s, hud %s/%s, rumble %d%%, fullscreen %s\n",
                    expanded_aspect() ? "expanded" : "original", hud_fix_ ? "on" : "off",
                    hud_edges_ ? "edges" : "center", g_settings.get_int("rumble", 100),
                    g_settings.get_bool("fullscreen", false) ? "on" : "off");
    }

    void on_stop(dream::System& sys, const char* why) override {
#ifdef DREAMCOMP_WITH_FRONTEND
        g_overlay = nullptr;
        {
            std::lock_guard<std::mutex> lock(shots_mutex_);
            overlay_.reset();
        }
#endif
        if (hud_corrected_)
            std::printf("dreamcomp: widescreen HUD: %llu primitives corrected\n",
                        static_cast<unsigned long long>(hud_corrected_));
        if (sharpened_)
            std::printf("dreamcomp: sharp 2D: %llu one-texel-per-pixel quads point sampled\n",
                        static_cast<unsigned long long>(sharpened_));
        (void)sys, (void)why;
        if (save_on_exit_ || (g_settings.dirty() && !launch_dirty_))
            g_settings.save();
    }

private:
    static bool widescreen() { return target_aspect() > 4.0f / 3.0f + 0.01f; }

    static void apply_presentation() {
#ifdef DREAMCOMP_HAS_PRESENTER
        auto& o = dream::render::vk::present_options();
        o.smooth_edges = g_settings.get("aa", "off") == "edges";
        // Never stretched or cropped: the picture keeps its shape and the rest of the window is
        // black (with Expanded the shapes match, so there are no bars).
        o.fit = dream::render::vk::PresentOptions::Fit::Letterbox;
        // The render target already has the picture's shape: show it as is.
        o.display_aspect = 0.0f;
#endif
    }

    bool save_on_exit_ = false;
    bool online_ = false;  // this session plays online (--bba): no in-game menu
    std::filesystem::path config_path_, exe_dir_;
    std::uint64_t vblanks_ = 0;
#ifdef DREAMCOMP_WITH_FRONTEND
    std::unique_ptr<frontend::Overlay> overlay_;
#endif
    bool hud_fix_ = true, hud_edges_ = true;
    float settle_aspect_ = 0.0f;
    unsigned settle_ = 0;
    std::uint64_t hud_corrected_ = 0;
    bool keep_4x3_ = false;  // PortInfo::keep_4x3, as of the last vblank
    bool black_sides_ = false, fill_sides_ = false;
    std::atomic<long long> pillar_ms_{-1000000};  // last frame with 4:3 art kept (ms)
    std::uint64_t sharpened_ = 0;
    bool sharp_2d_ = true;
    // HUD overrides: the port's (read only), the player's (edited with F1), and both in order.
    hud::Overrides hud_port_overrides_, hud_user_overrides_, hud_overrides_;
    std::filesystem::path hud_port_file_, hud_user_file_;
    bool hud_unsaved_ = false;
    std::string hud_status_;
    std::atomic<bool> hud_watch_{false};
    std::atomic<bool> hud_paused_{false};
    std::uint64_t hud_snap_seq_ = 0;
    std::mutex hud_mutex_;  // hud_snapshot_ for the overlay thread
    hud::Snapshot hud_snapshot_;
    bool hud_snapshot_ready_ = false;
    bool launch_dirty_ = false;
};

Core g_core;
dream::host::Register g_reg_core(g_core);

}  // namespace

const PortInfo* port() { return g_port; }

void set_port_version(const char* version) { port_version_ref() = version ? version : ""; }

namespace {
const unsigned char* g_icon_png = nullptr;
std::size_t g_icon_size = 0;
}  // namespace
void set_port_icon(const unsigned char* png, std::size_t size) {
    g_icon_png = png;
    g_icon_size = size;
}
bool port_icon(const unsigned char** png, std::size_t* size) {
    if (!g_icon_png || !g_icon_size)
        return false;
    *png = g_icon_png;
    *size = g_icon_size;
    return true;
}
Settings& settings() { return g_settings; }
const std::vector<std::filesystem::path>& card_files() { return g_cards; }

RegisterPort::RegisterPort(const PortInfo& info) { g_port = &info; }

namespace frontend {
void show_list(ListPage page) {
#ifdef DREAMCOMP_WITH_FRONTEND
    if (g_overlay) {
        g_overlay->show_list(std::move(page));
        return;
    }
#endif
    (void)page;
    g_list_closed = true;
}
bool list_answer(std::string& id) {
#ifdef DREAMCOMP_WITH_FRONTEND
    if (g_overlay && g_overlay->list_answer(id))
        return true;
#endif
    id.clear();
    return std::exchange(g_list_closed, false);
}
}  // namespace frontend

}  // namespace dreamcomp
