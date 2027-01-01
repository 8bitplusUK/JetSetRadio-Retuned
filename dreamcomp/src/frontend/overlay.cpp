// The frontend menu over the running game (docs/FRONTEND.md): MenuUi in InGame mode, drawn by
// the CPU renderer (soft_render.h) into an RGBA image that the engine blends over the game on the
// GPU (Extension::overlay_image), or composites into the frame for a test screenshot. Escape or a
// pad's Select/Back opens and closes it; the game keeps running. F1 opens the HUD editor
// (hud_editor.h) in the same overlay instead of the engine's binding screen.
//
// Threads: everything RmlUi does -- input, layout, rasterising -- runs on the overlay's own worker
// thread, so a redraw (10-15 ms at window size) never holds up a game frame. The game thread
// only queues events, picks up the latest finished image, and runs what the menu asks of the
// game (Apply, Quit, the binding screen) at its next vblank or present, where the game expects
// such calls. The two share a small mutex for that hand-over and nothing else.
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <optional>
#include <utility>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "dream/render/png.h"
#include "dreamcomp/port.h"
#include "dream/render/vk/present.h"
#include "dream/runtime/host_ext.h"
#include "dreamcomp/frontend.h"
#include "dreamcomp/update.h"
#include "dreamcomp/settings.h"
#include "frontend_common.h"
#include "hud_editor.h"
#include "menu_ui.h"
#include "photo_guides.h"
#include "soft_render.h"

namespace dreamcomp::frontend {

namespace {

class OverlaySystem final : public Rml::SystemInterface {
public:
    double GetElapsedTime() override { return static_cast<double>(SDL_GetTicksNS()) * 1e-9; }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type <= Rml::Log::LT_WARNING)
            std::fprintf(stderr, "overlay: %s\n", message.c_str());
        return true;
    }
};

std::string esc(const std::string& s) {
    std::string out;
    for (const char c : s) out += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
    return out;
}

std::vector<std::string> split(const char* s, char sep) {
    std::vector<std::string> out;
    if (!s)
        return out;
    std::string all = s;
    std::size_t at = 0;
    while (at < all.size()) {
        std::size_t e = all.find(sep, at);
        if (e == std::string::npos)
            e = all.size();
        if (e > at)
            out.push_back(all.substr(at, e - at));
        at = e + 1;
    }
    return out;
}

// What the game thread wants drawn: the window's size (blended on the GPU), or a frame of w x h
// shown in a vw x vh window (composited on the CPU, for a test screenshot).
struct DrawMode {
    unsigned w = 0, h = 0, vw = 0, vh = 0;
    bool frame = false;
    bool small = false;  // the menu at PortInfo::menu_fullscreen_scale
    bool operator==(const DrawMode& o) const noexcept {
        return w == o.w && h == o.h && vw == o.vw && vh == o.vh && frame == o.frame &&
               small == o.small;
    }
    bool operator!=(const DrawMode& o) const noexcept { return !(*this == o); }
};

// The finished menu image, handed from the worker to the game thread.
struct Image {
    std::vector<std::uint32_t> px;
    DrawMode mode;
    unsigned w = 0, h = 0, x = 0, y = 0;  // where it sits in the frame (frame mode)
    std::uint64_t seq = 0;
};

}  // namespace

// Implemented in relaunch.cpp (Windows): start this program again, with the same command line,
// once this process exits.
bool can_relaunch_self();
void relaunch_self_at_exit();

namespace {

bool consumed_while_open(const SDL_Event& ev) {
    switch (ev.type) {
    case SDL_EVENT_KEY_DOWN:
        // Alt+Enter is the window's fullscreen toggle. (F1 is the overlay's: the HUD editor.)
        if (ev.key.key == SDLK_RETURN && (ev.key.mod & SDL_KMOD_ALT))
            return false;
        return true;
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return true;
    default:
        return false;
    }
}

}  // namespace

struct Overlay::Impl {
    OverlayContext ctx;

    // ---- shared between the game thread and the worker, under `q` ----------------------------
    std::mutex q;
    std::condition_variable cv;
    std::deque<SDL_Event> events;
    std::vector<std::function<void()>> guest_actions;  // run on the game thread
    DrawMode want;
    Image front;
    bool want_open = false, want_hud = false, stop = false;
    // The port's list (list_page.h), under q: the one to show, and the answer to the last one.
    std::optional<ListPage> want_list;
    std::optional<std::string> list_result;
    std::atomic<bool> list_up{false};
    void answer_list(const std::string& id) {
        if (!list_up.exchange(false))
            return;
        std::printf("overlay: list answered (%s)\n", id.empty() ? "closed" : id.c_str());
        std::lock_guard<std::mutex> lock(q);
        list_result = id;
    }
    std::uint64_t vblank_frame = 0;
    bool shot_pending = false;
    std::string pending_shot;
    std::atomic<bool> open{false};
    bool icon_set = false;  // the port's icon put on the game window (first event naming it)
    std::atomic<bool> hud_mode{false};  // the HUD editor (F1) rather than the menu
    std::atomic<bool> hud_list{false};  // opened with F2: the list of elements with dropdowns
    // The menu key (PortInfo::menu_key, default Escape) and the start-up hint.
    SDL_Keycode menu_key = SDLK_ESCAPE;
    std::string menu_key_name = "Esc";
    float hint_seconds = 0.0f;
    std::atomic<bool> hint_on{false};
    std::atomic<std::uint64_t> hint_end_ms{0};
    bool hint_started = false;  // game thread
    std::atomic<bool> pillar_on{false};  // 4:3 art on a wider picture: decorate the bars
    // Photo mode's guides, or a flash or a line of text over the game (photo_guides.h).
    std::atomic<bool> photo_on{false}, photo_guides{false};
    std::atomic<std::uint64_t> flash_end_ms{0}, toast_end_ms{0};
    std::string toast_text;  // under q
    std::vector<std::uint32_t> blank;  // game thread: shown until a notice's first image is ready
    bool toast_bad = false;
    static constexpr std::uint64_t kFlashMs = 300;

    // The HUD editor's keys: 1 the outlines, 2 the list; 0 not one. F1 / F2, or with F1 as the
    // menu key, F2 / Shift+F2.
    int hud_key(const SDL_Event& ev) const {
        if (ev.type != SDL_EVENT_KEY_DOWN || ev.key.repeat)
            return 0;
        if (menu_key == SDLK_F1 || menu_key == SDLK_F2) {
            if (ev.key.key != SDLK_F2 || menu_key == SDLK_F2)
                return 0;
            return (ev.key.mod & SDL_KMOD_SHIFT) ? 2 : 1;
        }
        return ev.key.key == SDLK_F1 ? 1 : ev.key.key == SDLK_F2 ? 2 : 0;
    }

    // The figures in the corner (Overlay::set_stats): text and window height wanted, and the finished image. Under q.
    StatsText stats_want;
    unsigned stats_view = 0;
    bool stats_new = false;
    Image stats_front;

    // ---- game thread only ------------------------------------------------------------------------
    Image shown;
    Image stats_shown;

    // ---- worker only -----------------------------------------------------------------------------
    std::thread worker;
    bool failed = false, ready = false;
    std::unique_ptr<Utf8FileInterface> files;
    std::unique_ptr<OverlaySystem> system;
    std::unique_ptr<SoftRenderer> soft;
    std::unique_ptr<MenuUi> ui;
    std::unique_ptr<HudEditor> hud;
    Rml::Context* context = nullptr;
    Rml::Context* stats_context = nullptr;
    Rml::ElementDocument* stats_doc = nullptr;
    Rml::ElementDocument* hint_doc = nullptr;
    PhotoGuides guides;
    bool hint_shown = false;
    int hint_alpha = -1;  // tenths, as last rendered
    std::string notice_state;  // what the notice document last rendered (hint, bars, geometry)
    unsigned fw = 0, fh = 0, vis_x = 0, vis_y = 0, vis_w = 0, vis_h = 0;
    float draw_w = 0, draw_h = 0, draw_x = 0, draw_y = 0;  // the frame's rectangle, window pixels
    DrawMode laid_out;
    bool need_render = true;
    bool profile = std::getenv("DREAMCOMP_OVERLAY_PROFILE") != nullptr;
    std::uint64_t prof_mark = 0, prof_renders = 0, prof_render_ns = 0;
    // Test script (DREAMCOMP_OVERLAY_KEYS="@FRAME,esc,shot:F.png,down,...").
    std::vector<std::string> script;
    std::uint64_t script_frame = 0, script_at = 0, script_done_at = 0;
    bool script_started = false;
    bool has_script = false;  // fixed at construction: safe to read from either thread

    explicit Impl(const OverlayContext& c) : ctx(c) {
        if (ctx.port && ctx.port->menu_key) {
            const SDL_Keycode k = SDL_GetKeyFromName(ctx.port->menu_key);
            if (k != SDLK_UNKNOWN) {
                menu_key = k;
                menu_key_name = ctx.port->menu_key;
            }
        }
        if (ctx.port)
            hint_seconds = ctx.port->menu_hint_seconds;
        script = split(std::getenv("DREAMCOMP_OVERLAY_KEYS"), ',');
        if (!script.empty() && script.front().size() > 1 && script.front()[0] == '@') {
            script_frame = std::strtoull(script.front().c_str() + 1, nullptr, 10);
            script.erase(script.begin());
        }
        has_script = !script.empty();
        worker = std::thread([this] { run(); });
    }

    ~Impl() {
        {
            std::lock_guard<std::mutex> lock(q);
            stop = true;
        }
        cv.notify_all();
        if (worker.joinable())
            worker.join();
        // Every document owner goes before Rml::Shutdown, which frees the elements: the HUD
        // editor detaches its listeners from its document when destroyed (a crash on Quit Game
        // when it outlived the shutdown, 2026-10-06).
        hud.reset();
        ui.reset();
        if (ready)
            Rml::Shutdown();
    }

    // ---- hand-over -------------------------------------------------------------------------------
    void post(std::function<void()> f) {
        std::lock_guard<std::mutex> lock(q);
        guest_actions.push_back(std::move(f));
    }

    void run_guest_actions() {
        std::vector<std::function<void()>> todo;
        {
            std::lock_guard<std::mutex> lock(q);
            todo.swap(guest_actions);
        }
        for (auto& f : todo) f();
    }

    // ---- worker ----------------------------------------------------------------------------------
    void run() {
        std::unique_lock<std::mutex> lock(q);
        while (!stop) {
            // Awake often while there is something to animate or a script to step; otherwise
            // only when the game thread has news.
            const bool busy = open.load() || hint_on.load() || pillar_on.load() || hint_shown ||
                              photo_on.load() || guides.shown() ||
                              (!script.empty() && !script_started) || script_started;
            if (busy)
                cv.wait_for(lock, std::chrono::milliseconds(15));
            else
                cv.wait(lock);
            if (stop)
                break;
            std::deque<SDL_Event> evs;
            evs.swap(events);
            const bool do_open = want_open, do_hud = want_hud;
            want_open = want_hud = false;
            auto list = std::exchange(want_list, std::nullopt);
            const DrawMode mode = want;
            const bool do_stats = std::exchange(stats_new, false);
            const StatsText stats = do_stats ? stats_want : StatsText{};
            const unsigned stats_h = stats_view;
            const std::uint64_t frame = vblank_frame;
            lock.unlock();
            if (do_hud)
                open_hud(hud_list.load());
            if (list && !open_list(std::move(*list)))
                answer_list({});
            if (do_stats)
                draw_stats(stats, stats_h);
            work(evs, do_open, mode, frame);
            lock.lock();
        }
    }

    void work(std::deque<SDL_Event>& evs, bool do_open, const DrawMode& mode, std::uint64_t frame) {
        if (do_open)
            open_menu();
        if (!script_started && !script.empty() && frame >= script_frame && frame > 0) {
            script_started = true;
            script_at = SDL_GetTicks();
            std::printf("overlay: script starts at frame %llu\n",
                        static_cast<unsigned long long>(frame));
        }
        step_script();
        if (hint_shown && (open.load() || photo_on.load() || (!hint_on.load() && !pillar_on.load())))
            hide_hint();
        if (guides.shown() && (open.load() || !photo_on.load())) {
            guides.hide();
            if (ui)
                ui->set_visible(true);
            laid_out = DrawMode{};
        }
        if (!open.load() && photo_on.load()) {
            work_guides(mode);
            return;
        }
        if (!open.load() && (hint_on.load() || pillar_on.load())) {
            work_hint(mode);
            return;
        }
        if (!open.load() || !ready || failed)
            return;
        for (const SDL_Event& ev : evs) {
            const unsigned wid = ev.type == SDL_EVENT_MOUSE_MOTION ? ev.motion.windowID : 0;
            auto mouse = [this, wid](float x, float y, float& cx, float& cy) {
                return map(x, y, wid, cx, cy);
            };
            if (hud_mode.load()) {
                hud->handle(ev, mouse);
            } else if (int h = hud_key(ev)) {
                open_hud(h == 2);  // from the menu straight to the HUD editor
            } else if (menu_key != SDLK_ESCAPE && ev.type == SDL_EVENT_KEY_DOWN &&
                       ev.key.key == menu_key && !ev.key.repeat) {
                close();  // the menu key closes the menu too
                need_render = true;
            } else if (ui->handle(ev, mouse)) {
                need_render = true;
            }
            if (!open.load())
                return;  // closed by this event
        }
        if (mode.w == 0 || mode.h == 0)
            return;
        if (mode != laid_out) {
            if (mode.frame)
                layout(mode.w, mode.h, mode.vw, mode.vh);
            else
                layout_window(mode.w, mode.h);
            if (!hud_mode.load())
                size_menu(mode.small);
            laid_out = mode;
            need_render = true;
        }
        if (std::string path; folder_answer().take(path) && !path.empty())
            ui->folder_picked(path);
        bool redraw = need_render;
        if (hud_mode.load()) {
            hud->tick();
            redraw |= hud->take_redraw();
        } else {
            ui->tick();
            redraw |= ui->take_redraw();
        }
        if (!redraw)
            return;
        render_image(mode);
    }

    // Overlay thread. A context of its own, only as large as two lines of text: the game goes on while this is drawn.
    void draw_stats(const StatsText& s, unsigned view_h) {
        if (s.figures.empty() || view_h == 0 || !init())
            return;
        if (!stats_doc) {
            stats_context = Rml::CreateContext("stats", Rml::Vector2i(860, 56));
            const auto fe = ctx.exe_dir / "frontend";
            std::string rml =
                "<rml><head><title>stats</title><style>"
                "body#st-body { width: 100%; height: 100%; font-family: Inter; font-size: 14dp; color: #ffffff;"
                " background-color: rgba(0, 0, 0, 0); }"
                "#st-box { position: absolute; left: 6dp; top: 4dp; padding: 2dp 10dp; border-radius: 4dp; white-space: nowrap;"
                " background-color: rgba(10, 14, 20, 175); }"
                "#st-f { display: block; height: 20dp; line-height: 20dp; font-weight: bold; }"
                "#st-f span { display: inline-block; margin-right: 16dp; }"
                "#st-f span.last { margin-right: 0; }"
                "#st-s { display: block; height: 18dp; line-height: 18dp; font-size: 12dp; color: #c9ccd1; }"
                "</style>";
            std::error_code ec;
            if (std::filesystem::exists(fe / "port.rcss", ec))
                rml += "<link type=\"text/rcss\" href=\"port.rcss\"/><style>body#st-body { background-color: rgba(0, 0, 0, 0); }</style>";
            rml += "</head><body id=\"st-body\"><div id=\"st-box\"><div id=\"st-f\"></div><div id=\"st-s\"></div></div></body></rml>";
            const auto g = (fe / "stats.rml").generic_u8string();
            std::string source(reinterpret_cast<const char*>(g.data()), g.size());
            std::replace(source.begin(), source.end(), ':', '|');
            stats_doc = stats_context ? stats_context->LoadDocumentFromMemory(rml, source) : nullptr;
            if (!stats_doc)
                return;
            stats_doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        }
        const float dp = std::max(1.0f, static_cast<float>(view_h) / 720.0f);  // readable in a small window too
        const unsigned w = static_cast<unsigned>(860.0f * dp), h = static_cast<unsigned>(56.0f * dp);
        stats_context->SetDimensions(Rml::Vector2i(static_cast<int>(w), static_cast<int>(h)));
        stats_context->SetDensityIndependentPixelRatio(dp);
        std::string f;
        for (std::size_t i = 0; i < s.figures.size(); ++i)
            f += (i + 1 == s.figures.size() ? "<span class=\"last\">" : "<span>") + esc(s.figures[i]) + "</span>";
        if (Rml::Element* e = stats_doc->GetElementById("st-f"))
            e->SetInnerRML(f);
        if (Rml::Element* e = stats_doc->GetElementById("st-s")) {
            e->SetInnerRML(esc(s.settings));
            e->SetProperty("display", s.settings.empty() ? "none" : "block");
        }
        stats_context->Update();
        soft->begin(w, h);
        stats_context->Render();
        need_render = true;  // the renderer's picture was used for this
        std::lock_guard<std::mutex> lock(q);
        stats_front.px = soft->pixels();
        stats_front.w = w;
        stats_front.h = h;
        stats_front.y = view_h;
        ++stats_front.seq;
    }

    void render_image(const DrawMode& mode) {
        const std::uint64_t t0 = SDL_GetTicksNS();
        context->Update();
        soft->begin(vis_w, vis_h);
        context->Render();
        need_render = false;
        {
            std::lock_guard<std::mutex> lock(q);
            front.px = soft->pixels();
            front.mode = mode;
            front.w = soft->width();
            front.h = soft->height();
            front.x = vis_x;
            front.y = vis_y;
            ++front.seq;
        }
        ++prof_renders;
        prof_render_ns += SDL_GetTicksNS() - t0;
        const std::uint64_t now = SDL_GetTicks();
        if (profile && now - prof_mark > 2000) {
            std::printf("overlay: %llu renders, %.2f ms each (on the overlay thread)\n",
                        static_cast<unsigned long long>(prof_renders),
                        prof_render_ns / 1e6 / std::max<std::uint64_t>(1, prof_renders));
            prof_mark = now;
            prof_renders = prof_render_ns = 0;
        }
    }

    void work_guides(const DrawMode& mode) {
        if (mode.w == 0 || mode.h == 0 || !init())
            return;
        if (!guides.shown()) {
            ui->set_visible(false);
            if (!guides.show(*context, *ui, ctx.exe_dir / "frontend"))
                return;
            laid_out = DrawMode{};
        }
        if (mode != laid_out) {
            if (mode.frame)
                layout(mode.w, mode.h, mode.vw, mode.vh);
            else
                layout_window(mode.w, mode.h);
            laid_out = mode;
            need_render = true;
        }
        PhotoGuides::State s;
        const std::uint64_t now = SDL_GetTicks(), flash = flash_end_ms.load();
        s.guides = photo_guides.load();
        s.flash = now < flash ? static_cast<int>((flash - now) * 10 / kFlashMs) : 0;
        if (now < toast_end_ms.load()) {
            std::lock_guard<std::mutex> lock(q);
            s.toast = toast_text;
            s.bad = toast_bad;
        }
        picture_rect(mode, s.x, s.y, s.w, s.h);
        if (guides.update(s) || need_render)
            render_image(mode);
    }

    // Where the game's picture is, in context pixels. In frame mode the context is the picture; in window mode the
    // picture is letterboxed into the window at its own shape.
    void picture_rect(const DrawMode& mode, float& px, float& py, float& pw, float& ph) const {
        px = py = 0;
        pw = static_cast<float>(vis_w), ph = static_cast<float>(vis_h);
        if (mode.frame || !ctx.picture_aspect)
            return;
        const float pa = ctx.picture_aspect(), wa = pw / std::max(1.0f, ph);
        if (wa > pa) {
            const float w = ph * pa;
            px = (pw - w) * 0.5f;
            pw = w;
        } else {
            const float h = pw / pa;
            py = (ph - h) * 0.5f;
            ph = h;
        }
    }

    // Game thread: true while there is something of it to draw.
    bool photo_active() {
        const auto& still = dream::host::still();
        const std::uint64_t now = SDL_GetTicks();
        photo_guides = still.active && still.guides;
        const bool on = still.active || now < flash_end_ms.load() || now < toast_end_ms.load();
        if (photo_on.exchange(on) != on) {
            if (on && !open.load()) {  // not the picture of the last time
                shown = Image{};
                std::lock_guard<std::mutex> lock(q);
                front.px.clear();
            }
            cv.notify_one();
        }
        return on;
    }

    // ---- the start-up hint ("Press F1 to open the menu") ------------------------------------
    void work_hint(const DrawMode& mode) {
        if (mode.w == 0 || mode.h == 0)
            return;  // the game thread has not asked for an image yet
        if (!init()) {
            hint_on = false;
            return;
        }
        if (!hint_doc) {
            const auto fe = ctx.exe_dir / "frontend";
            std::string rml =
                "<rml><head><title>hint</title><style>"
                "body#mhint-body { width: 100%; height: 100%; font-family: Inter;"
                " background-color: rgba(0, 0, 0, 0); }"
                "#mhint { position: absolute; left: 0; right: 0; bottom: 0; height: 54dp;"
                " line-height: 54dp; text-align: center; font-size: 19dp; color: #ffffff;"
                " background-color: rgba(10, 14, 20, 170); }"
                "#mhint .mkey { padding: 2dp 10dp; margin: 0 4dp; border: 1dp rgba(255,255,255,170);"
                " border-radius: 6dp; font-weight: bold; background-color: rgba(255,255,255,40); }"
                "</style>";
            std::error_code ec;
            if (std::filesystem::exists(fe / "port.rcss", ec))
                rml += "<link type=\"text/rcss\" href=\"port.rcss\"/><style>body#mhint-body {"
                       " background-color: rgba(0, 0, 0, 0); }</style>";
            rml += "</head><body id=\"mhint-body\"><div id=\"pbox-l\" class=\"pbox\"></div>"
                   "<div id=\"pbox-r\" class=\"pbox\"></div><div id=\"mhint\">" +
                   (ctx.online ? std::string("Online play: the menu is off until you quit "
                                             "(close the window or press Alt+F4)")
                               : "Press <span class=\"mkey\">" + menu_key_name +
                                     "</span> to open the menu") +
                   "<span id=\"mupd\"></span></div></body></rml>";
            const auto g = (fe / "hint.rml").generic_u8string();
            std::string source(reinterpret_cast<const char*>(g.data()), g.size());
            std::replace(source.begin(), source.end(), ':', '|');
            hint_doc = context->LoadDocumentFromMemory(rml, source);
            if (!hint_doc) {
                hint_on = false;
                return;
            }
        }
        if (!hint_shown) {
            ui->set_visible(false);
            hint_doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
            hint_shown = true;
            hint_alpha = -1;
            laid_out = DrawMode{};
            notice_state.clear();
            std::printf("overlay: notice shown (%s)\n",
                        hint_on.load() ? "menu hint" : "4:3 bars");
        }
        if (mode != laid_out) {
            if (mode.frame)
                layout(mode.w, mode.h, mode.vw, mode.vh);
            else
                layout_window(mode.w, mode.h);
            laid_out = mode;
            hint_alpha = -1;
        }
        // The hint fades out over its last 0.6 s, in tenths, so it redraws only ten times.
        const std::uint64_t now = SDL_GetTicks(), end = hint_end_ms.load();
        const int alpha = !hint_on.load() || now >= end
                              ? 0
                              : static_cast<int>(std::min<std::uint64_t>(10, (end - now) / 60));
        // The bars beside 4:3 art: where the 4:3 middle of the picture is.
        const bool bars = pillar_on.load() && ctx.picture_aspect;
        float px, py, pw, ph;
        picture_rect(mode, px, py, pw, ph);
        const float side = bars ? std::max(0.0f, (pw - ph * 4.0f / 3.0f) * 0.5f) : 0.0f;
        // A newer release (dreamcomp/update.h) is named on the hint; the check usually answers
        // before the game's first frame, and the hint redraws if it answers later.
        const update::Status ust = update::status();
        const bool upd = ust.state == update::State::Available;
        char key[128];
        std::snprintf(key, sizeof key, "%d %d %.0f %.0f %.0f %.0f %u", alpha, bars ? 1 : 0, px, py,
                      side, ph, upd ? ust.generation : 0u);
        if (notice_state == key)
            return;
        notice_state = key;
        hint_alpha = alpha;
        if (Rml::Element* e = hint_doc->GetElementById("mupd"))
            e->SetInnerRML(upd ? "  \xC2\xB7  Update available: <span class=\"mupd-v\">" + ust.latest +
                                     "</span> (in the menu)"
                               : std::string());
        if (Rml::Element* e = hint_doc->GetElementById("mhint")) {
            e->SetProperty("opacity", std::to_string(alpha / 10.0f));
            e->SetProperty("display", alpha > 0 ? "block" : "none");
        }
        auto place = [&](const char* id, float x) {
            if (Rml::Element* e = hint_doc->GetElementById(id)) {
                e->SetProperty("display", side >= 1.0f ? "block" : "none");
                e->SetProperty("position", "absolute");
                e->SetProperty("left", std::to_string(x) + "px");
                e->SetProperty("top", std::to_string(py) + "px");
                e->SetProperty("width", std::to_string(side) + "px");
                e->SetProperty("height", std::to_string(ph) + "px");
            }
        };
        place("pbox-l", px);
        place("pbox-r", px + pw - side);
        need_render = true;
        render_image(mode);
    }

    void hide_hint() {
        if (hint_doc)
            hint_doc->Hide();
        if (ui)
            ui->set_visible(true);
        hint_shown = false;
        laid_out = DrawMode{};
        need_render = true;
    }

    // The game thread's side: true while the hint is to be drawn. Starts with the first frame.
    bool hint_active() {
        // Scripted runs leave it out (screenshots stay comparable) unless DREAMCOMP_OVERLAY_HINT=1.
        static const bool hint_in_script = std::getenv("DREAMCOMP_OVERLAY_HINT") != nullptr;
        if (hint_seconds <= 0.0f || (has_script && !hint_in_script))
            return false;
        const std::uint64_t now = SDL_GetTicks();
        if (!hint_started) {
            hint_started = true;
            hint_end_ms = now + static_cast<std::uint64_t>(hint_seconds * 1000.0f);
            hint_on = true;
            cv.notify_one();
        }
        if (now >= hint_end_ms.load()) {
            if (hint_on.exchange(false))
                cv.notify_one();
            return false;
        }
        return hint_on.load();
    }

    bool pillar_active() {
        const bool on = ctx.pillarbox && ctx.pillarbox();
        if (pillar_on.exchange(on) != on)
            cv.notify_one();
        return on;
    }

    bool init() {
        if (ready)
            return !failed;
        if (failed)
            return false;
        files = std::make_unique<Utf8FileInterface>();
        system = std::make_unique<OverlaySystem>();
        soft = std::make_unique<SoftRenderer>();
        Rml::SetFileInterface(files.get());
        Rml::SetSystemInterface(system.get());
        Rml::SetRenderInterface(soft.get());
        Rml::Initialise();
        ready = true;
        std::string err;
        if (!load_fonts(ctx.exe_dir, &err)) {
            std::fprintf(stderr, "overlay: %s\n", err.c_str());
            failed = true;
            return false;
        }
        context = Rml::CreateContext("overlay", Rml::Vector2i(1280, 720));
        UiConfig cfg{ctx.settings, ctx.port, ctx.config, ctx.exe_dir, ctx.version};
        UiHost host;
        host.close_panel = [this] { close(); };
        host.exit_game = [this] {
            std::printf("overlay: exit game\n");
            post([] {
                if (dream::host::host_controls().quit)
                    dream::host::host_controls().quit();
            });
        };
        if (can_relaunch_self())
            host.restart_game = [this] {
                std::printf("overlay: restart game\n");
                post([] {
                    relaunch_self_at_exit();
                    if (dream::host::host_controls().quit)
                        dream::host::host_controls().quit();
                });
            };
        host.open_bindings = [this] {
            std::printf("overlay: opening the binding screen\n");
            close();
            post([] {
                if (dream::host::host_controls().open_bindings)
                    dream::host::host_controls().open_bindings();
            });
        };
        host.applied = [this] {
            post([this] {
                if (ctx.applied)
                    ctx.applied();
            });
        };
        host.pick_folder = [this](const std::string& start) { post([start] { pick_folder(start); }); };
        host.list_picked = [this](const std::string& id) {
            answer_list(id);
            close();
        };
        host.bindings_path = [] {
            const auto& hc = dream::host::host_controls();
            return hc.bindings_path ? hc.bindings_path() : std::string();
        };
        host.bindings_changed = [this] {
            post([] {
                if (dream::host::host_controls().reload_bindings)
                    dream::host::host_controls().reload_bindings();
            });
        };
        ui = std::make_unique<MenuUi>(cfg, Mode::InGame, host);
        if (!context || !ui->load(context, &err)) {
            std::fprintf(stderr, "overlay: %s\n", err.c_str());
            failed = true;
            return false;
        }
        hud = std::make_unique<HudEditor>(
            ctx, [this](std::function<void()> f) { post(std::move(f)); }, [this] { close(); });
        if (!hud->load(context, &err)) {
            std::fprintf(stderr, "overlay: %s\n", err.c_str());
            hud.reset();
        }
        return true;
    }

    // The system's dialog runs on its own, and may answer after the overlay is gone.
    static DialogResult& folder_answer() {
        static DialogResult r;
        return r;
    }
    static void pick_folder(const std::string& start) {
        int n = 0;
        SDL_Window** list = SDL_GetWindows(&n);
        SDL_ShowOpenFolderDialog(dialog_done, &folder_answer(), list && n > 0 ? list[0] : nullptr,
                                 start.empty() ? nullptr : start.c_str(), false);
        SDL_free(list);
    }

    // The HUD editor (F1 outlines, F2 the list): the menu's page hidden, the editor's shown, over
    // the running game.
    void open_hud(bool list = false) {
        if (!init() || !hud) {
            open = false;
            hud_mode = false;
            return;
        }
        open = true;
        hud_mode = true;
        ui->set_visible(false);
        hud->show(list);
        need_render = true;
        laid_out = DrawMode{};
        std::printf("overlay: HUD editor open\n");
    }

    bool open_list(ListPage page) {
        if (!init()) {
            open = false;
            return false;
        }
        if (hud_mode.exchange(false) && hud) {
            hud->hide();
            ui->set_visible(true);
        }
        need_render = true;
        laid_out = DrawMode{};
        ui->refresh_pads();
        ui->open_list(std::move(page));
        std::printf("overlay: list open\n");
        return true;
    }

    void open_menu() {
        if (!init()) {
            // No menu to show: Escape still has to end the game somehow.
            open = false;
            post([] {
                if (dream::host::host_controls().quit)
                    dream::host::host_controls().quit();
            });
            return;
        }
        need_render = true;
        laid_out = DrawMode{};
        ui->refresh_pads();
        ui->open_panel();  // the last tab used
        std::printf("overlay: open\n");
    }

    void close() {
        if (hud_mode.exchange(false) && hud) {
            hud->hide();
            if (ui)
                ui->set_visible(true);
        }
        if (!open.exchange(false))
            return;
        std::printf("overlay: closed\n");
        answer_list({});
    }

    bool map(float wx, float wy, unsigned window_id, float& cx, float& cy) const {
        float d = 1.0f;
        if (SDL_Window* w = SDL_GetWindowFromID(window_id))
            d = SDL_GetWindowPixelDensity(w);
        const float px = wx * d, py = wy * d;
        if (draw_w <= 0 || draw_h <= 0 || fw == 0)
            return false;
        const float fx = (px - draw_x) / draw_w * static_cast<float>(fw);
        const float fy = (py - draw_y) / draw_h * static_cast<float>(fh);
        cx = fx - static_cast<float>(vis_x);
        cy = fy - static_cast<float>(vis_y);
        return true;
    }

    // The panel covers the window 1:1 (the GPU path), so the mouse maps straight through.
    void layout_window(unsigned vw, unsigned vh) {
        fw = vis_w = vw;
        fh = vis_h = vh;
        vis_x = vis_y = 0;
        draw_x = draw_y = 0.0f;
        draw_w = static_cast<float>(vw);
        draw_h = static_cast<float>(vh);
        context->SetDimensions(Rml::Vector2i(static_cast<int>(vw), static_cast<int>(vh)));
        context->SetDensityIndependentPixelRatio(static_cast<float>(vh) / 720.0f);
        if (hud)
            hud->set_window(static_cast<float>(vw), static_cast<float>(vh));
    }

    // Fullscreen with PortInfo::menu_fullscreen_scale: a smaller menu, the paused game around it.
    void size_menu(bool small) {
        const float h = static_cast<float>(vis_h);
        const float least = std::min(1.0f, 640.0f / std::max(1.0f, h));
        const float scale = small ? std::clamp(ctx.port->menu_fullscreen_scale, least, 1.0f) : 1.0f;
        context->SetDensityIndependentPixelRatio(h / 720.0f * scale);
        ui->set_compact(scale < 1.0f);
    }
    // Game thread. DREAMCOMP_MENU_SMALL=1: in a window too, for tests.
    bool small_menu() const {
        static const bool always = std::getenv("DREAMCOMP_MENU_SMALL") != nullptr;
        const auto& hc = dream::host::host_controls();
        return ctx.port && ctx.port->menu_fullscreen_scale < 1.0f && open.load() && !hud_mode.load() &&
               (always || (hc.fullscreen && hc.fullscreen()));
    }

    // The part of the frame the window shows, as the presenter fits it (present.cpp).
    void layout(unsigned w, unsigned h, unsigned vw, unsigned vh) {
        const auto& o = dream::render::vk::present_options();
        const float ia = o.display_aspect > 0.0f ? o.display_aspect
                                                 : static_cast<float>(w) / static_cast<float>(h);
        const float ta = static_cast<float>(vw) / static_cast<float>(std::max(1u, vh));
        float s0 = 1.0f, s1 = 1.0f;
        using Fit = dream::render::vk::PresentOptions::Fit;
        if (o.fit == Fit::Letterbox) {
            if (ta > ia)
                s0 = ia / ta;
            else
                s1 = ta / ia;
        } else if (o.fit == Fit::Crop) {
            if (ta > ia)
                s1 = ta / ia;
            else
                s0 = ia / ta;
        }
        draw_w = static_cast<float>(vw) * s0;
        draw_h = static_cast<float>(vh) * s1;
        draw_x = (static_cast<float>(vw) - draw_w) * 0.5f;
        draw_y = (static_cast<float>(vh) - draw_h) * 0.5f;
        const unsigned nw = std::min(w, static_cast<unsigned>(static_cast<float>(w) / s0 + 0.5f));
        const unsigned nh = std::min(h, static_cast<unsigned>(static_cast<float>(h) / s1 + 0.5f));
        fw = w;
        fh = h;
        vis_w = std::max(1u, nw);
        vis_h = std::max(1u, nh);
        vis_x = (w - vis_w) / 2;
        vis_y = (h - vis_h) / 2;
        context->SetDimensions(Rml::Vector2i(static_cast<int>(vis_w), static_cast<int>(vis_h)));
        context->SetDensityIndependentPixelRatio(static_cast<float>(vis_h) / 720.0f);
        if (hud)  // the context is the visible part of the frame, which is the picture
            hud->set_frame(-static_cast<float>(vis_x), -static_cast<float>(vis_y),
                           static_cast<float>(fw), static_cast<float>(fh));
    }

    // One scripted input every 150 ms: keys and pad buttons go into SDL's queue, so they take the
    // same path as real ones (event pump -> engine poll -> event filter -> on_event).
    void step_script() {
        if (!script_started)
            return;
        const std::uint64_t now = SDL_GetTicks();
        if (script.empty()) {
            if (open.load() && script_done_at && now > script_done_at + 5000) {
                std::printf("overlay: script finished with the menu open; resuming\n");
                close();
            }
            return;
        }
        {
            std::lock_guard<std::mutex> lock(q);
            if (now < script_at || shot_pending)
                return;
        }
        const std::string k = script.front();
        script.erase(script.begin());
        script_at = now + 150;
        if (script.empty())
            script_done_at = now;
        const bool showing = ui && open.load();
        std::printf("overlay: script %s (screen %s, focus %s)\n", k.c_str(),
                    showing ? ui->screen_name().c_str() : "-",
                    showing ? ui->focus_id().c_str() : "-");
        if (k.rfind("shot:", 0) == 0) {
            std::lock_guard<std::mutex> lock(q);
            pending_shot = k.substr(5);
            shot_pending = true;
            need_render = true;
            return;
        }
        // select:<id>:<value> -- a dropdown set as if chosen (the HUD editor's F2 list).
        if (k.rfind("select:", 0) == 0) {
            const std::string rest = k.substr(7);
            const auto c = rest.find(':');
            if (c != std::string::npos && showing && hud_mode.load() && hud)
                hud->choose(rest.substr(0, c), rest.substr(c + 1));
            return;
        }
        // click:<id>, or drag:<id>:<dx>:<dy> -- press near the element's top-left corner and
        // move by dx, dy context pixels before releasing.
        const bool drag = k.rfind("drag:", 0) == 0;
        if (k.rfind("click:", 0) == 0 || drag) {
            std::string id = k.substr(drag ? 5 : 6);
            float ddx = 0, ddy = 0;
            if (drag) {
                const auto c1 = id.find(':');
                if (c1 == std::string::npos)
                    return;
                std::sscanf(id.c_str() + c1 + 1, "%f:%f", &ddx, &ddy);
                id.resize(c1);
            }
            Rml::Element* el = !showing ? nullptr
                               : hud_mode.load() && hud ? hud->element(id)
                                                        : ui->element(id);
            if (!el || draw_w <= 0)
                return;
            const Rml::Vector2f pos = el->GetAbsoluteOffset(Rml::BoxArea::Border);
            const Rml::Vector2f size = el->GetBox().GetSize(Rml::BoxArea::Border);
            const float fx = static_cast<float>(vis_x) + pos.x + (drag ? 20.0f : size.x * 0.5f);
            const float fy = static_cast<float>(vis_y) + pos.y + (drag ? 20.0f : size.y * 0.5f);
            SDL_Window* win = SDL_GetKeyboardFocus();
            if (!win) {
                int n = 0;
                SDL_Window** list = SDL_GetWindows(&n);
                if (list && n > 0)
                    win = list[0];
                SDL_free(list);
            }
            const float d = win ? std::max(0.1f, SDL_GetWindowPixelDensity(win)) : 1.0f;
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_MOTION;
            e.motion.windowID = win ? SDL_GetWindowID(win) : 0;
            e.motion.x = (draw_x + fx / static_cast<float>(fw) * draw_w) / d;
            e.motion.y = (draw_y + fy / static_cast<float>(fh) * draw_h) / d;
            SDL_PushEvent(&e);
            e = SDL_Event{};
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = true;
            SDL_PushEvent(&e);
            if (drag) {
                SDL_Event m{};
                m.type = SDL_EVENT_MOUSE_MOTION;
                m.motion.windowID = win ? SDL_GetWindowID(win) : 0;
                m.motion.x = (draw_x + (fx + ddx) / static_cast<float>(fw) * draw_w) / d;
                m.motion.y = (draw_y + (fy + ddy) / static_cast<float>(fh) * draw_h) / d;
                SDL_PushEvent(&m);
            }
            e.type = SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.down = false;
            SDL_PushEvent(&e);
            return;
        }
        SDL_Event e;
        if (k == "wait")
            return;  // 150 ms of nothing
        if (!MenuUi::script_event(k, e)) {
            std::fprintf(stderr, "overlay: unknown script step %s\n", k.c_str());
            return;
        }
        SDL_PushEvent(&e);
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            e.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
            e.gbutton.down = false;
        } else {
            e.type = SDL_EVENT_KEY_UP;
            e.key.down = false;
        }
        SDL_PushEvent(&e);
    }

    // ---- game thread -----------------------------------------------------------------------------
    bool on_event(const SDL_Event& ev) {
        // The engine creates the game window; its first event is the earliest point dreamcomp
        // sees it, on the thread that polls it.
        if (!icon_set) {
            if (SDL_Window* w = SDL_GetWindowFromEvent(&ev)) {
                apply_port_icon(w);
                icon_set = true;
            }
        }
        if (ctx.online && !open.load())
            return false;  // online play: no menu, no HUD editor (PortInfo::online)
        if (int h = open.load() ? 0 : hud_key(ev)) {
            hud_list = h == 2;
            // F1: the HUD editor (it used to be the engine's binding screen; the Controls tab
            // edits bindings now). Consumed, so the engine never sees it.
            std::printf("overlay: HUD editor opened%s\n", hud_list.load() ? " (list)" : "");
            open = true;
            shown = Image{};
            {
                std::lock_guard<std::mutex> lock(q);
                want_hud = true;
                events.clear();
            }
            cv.notify_one();
            return true;
        }
        if (!open.load()) {
            const bool esc = ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == menu_key &&
                             !ev.key.repeat;
            const bool select = ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                                ev.gbutton.button == SDL_GAMEPAD_BUTTON_BACK;
            if (!esc && !select)
                return false;
            std::printf("overlay: opened by %s\n", esc ? menu_key_name.c_str() : "a pad's Select/Back");
            open = true;  // the game's input stops at once; the first image follows
            shown = Image{};  // never show the panel as it was when last closed
            {
                std::lock_guard<std::mutex> lock(q);
                want_open = true;
                events.clear();
            }
            cv.notify_one();
            return true;
        }
        const bool used = consumed_while_open(ev);
        if (used || ev.type == SDL_EVENT_GAMEPAD_ADDED || ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
            {
                std::lock_guard<std::mutex> lock(q);
                if (events.size() < 512)
                    events.push_back(ev);
            }
            cv.notify_one();
        }
        return used;
    }

    // The newest finished image for `mode`, if it is newer than what `shown` holds.
    bool take_image(const DrawMode& mode) {
        bool notify = false;
        bool got = false;
        {
            std::lock_guard<std::mutex> lock(q);
            if (want != mode) {
                want = mode;
                notify = true;
            }
            if (front.seq != shown.seq && front.mode == mode && !front.px.empty()) {
                shown.px.swap(front.px);
                shown.mode = front.mode;
                shown.w = front.w;
                shown.h = front.h;
                shown.x = front.x;
                shown.y = front.y;
                shown.seq = front.seq;
                got = true;
            }
        }
        if (notify)
            cv.notify_one();
        return got;
    }

    const std::uint32_t* render_window(unsigned vw, unsigned vh, bool& changed) {
        changed = false;
        run_guest_actions();
        const bool notice = hint_active() | pillar_active() | photo_active();
        if ((!open.load() && !notice) || vw == 0 || vh == 0)
            return nullptr;
        {
            std::lock_guard<std::mutex> lock(q);
            if (shot_pending)
                return nullptr;  // the screenshot is taken through draw()
        }
        const DrawMode mode{vw, vh, vw, vh, false, small_menu()};
        changed = take_image(mode);
        if (shown.mode != mode || shown.px.size() != static_cast<std::size_t>(vw) * vh) {
            // Not drawn at this size yet. Over a running game an empty image, not "none": that would send the picture
            // through draw(), which asks for another size, and the two would undo each other's image for seconds.
            if (open.load())
                return nullptr;
            changed = true;
            blank.assign(static_cast<std::size_t>(vw) * vh, 0u);
            return blank.data();
        }
        if (!blank.empty()) {
            changed = true;
            blank = {};
        }
        return shown.px.data();
    }

    void draw(std::uint32_t* px, unsigned w, unsigned h, unsigned vw, unsigned vh) {
        run_guest_actions();
        const bool notice = hint_active() | pillar_active() | photo_active();
        if ((!open.load() && !notice) || !px || w == 0 || h == 0)
            return;
        const DrawMode mode{w, h, vw, vh, true, small_menu()};
        take_image(mode);
        if (shown.mode != mode || shown.px.empty())
            return;
        composite(px, w, h, shown.px.data(), shown.w, shown.h, shown.x, shown.y);
        std::string shot;
        {
            std::lock_guard<std::mutex> lock(q);
            if (shot_pending) {
                shot = pending_shot;
                shot_pending = false;
                pending_shot.clear();
            }
        }
        if (!shot.empty()) {
            if (dream::render::png::write_file(std::filesystem::u8path(shot), px, w, h))
                std::printf("overlay: wrote %s (%ux%u)\n", shot.c_str(), w, h);
            else
                std::fprintf(stderr, "overlay: cannot write %s\n", shot.c_str());
        }
    }

    void on_vblank(std::uint64_t frame) {
        run_guest_actions();
        {
            std::lock_guard<std::mutex> lock(q);
            vblank_frame = frame;
        }
        if (has_script && frame == script_frame)
            cv.notify_one();
    }
};

Overlay::Overlay(const OverlayContext& ctx) : impl_(new Impl(ctx)) {}
Overlay::~Overlay() { delete impl_; }

void Overlay::show_list(ListPage page) {
    {
        std::lock_guard<std::mutex> lock(impl_->q);
        impl_->want_list = std::move(page);
        impl_->list_result.reset();
        impl_->list_up = true;
        impl_->open = true;  // the game is held from here on
    }
    impl_->cv.notify_one();
}
bool Overlay::list_answer(std::string& id) {
    std::lock_guard<std::mutex> lock(impl_->q);
    if (!impl_->list_result)
        return false;
    id = *std::exchange(impl_->list_result, std::nullopt);
    return true;
}

bool Overlay::on_event(const void* sdl_event) {
    if (!sdl_event)
        return false;
    return impl_->on_event(*static_cast<const SDL_Event*>(sdl_event));
}
bool Overlay::is_open() const { return impl_->open.load(); }
bool Overlay::menu_open() const { return impl_->open.load() && !impl_->hud_mode.load(); }
bool Overlay::is_visible() {
    const bool notice = impl_->hint_active() | impl_->pillar_active() | impl_->photo_active();
    return impl_->open.load() || notice;
}
void Overlay::draw(std::uint32_t* rgba, unsigned w, unsigned h, unsigned view_w, unsigned view_h) {
    impl_->draw(rgba, w, h, view_w, view_h);
}
const std::uint32_t* Overlay::render_window(unsigned view_w, unsigned view_h, bool& changed) {
    return impl_->render_window(view_w, view_h, changed);
}
void Overlay::on_vblank(std::uint64_t frame) { impl_->on_vblank(frame); }
void Overlay::flash() {
    impl_->flash_end_ms = SDL_GetTicks() + Impl::kFlashMs;
}
void Overlay::toast(std::string text, bool bad, unsigned ms) {
    {
        std::lock_guard<std::mutex> lock(impl_->q);
        impl_->toast_text = std::move(text);
        impl_->toast_bad = bad;
    }
    impl_->toast_end_ms = SDL_GetTicks() + (ms ? ms : bad ? 6000 : 2000);
}
void Overlay::set_stats(StatsText text) {
    {
        std::lock_guard<std::mutex> lock(impl_->q);
        if (text == impl_->stats_want)
            return;
        impl_->stats_want = std::move(text);
        impl_->stats_new = true;
        if (impl_->stats_want.figures.empty())
            impl_->stats_front.px.clear(), impl_->stats_shown.px.clear();
    }
    impl_->cv.notify_one();
}
const std::uint32_t* Overlay::stats_image(unsigned view_h, unsigned& w, unsigned& h, bool& changed) {
    auto& i = *impl_;
    changed = false;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(i.q);
        if (i.stats_want.figures.empty())
            return nullptr;
        if (i.stats_view != view_h)
            i.stats_view = view_h, i.stats_new = notify = true;
        if (i.stats_front.seq != i.stats_shown.seq && !i.stats_front.px.empty()) {
            std::swap(i.stats_shown.px, i.stats_front.px);
            i.stats_shown.w = i.stats_front.w, i.stats_shown.h = i.stats_front.h;
            i.stats_shown.seq = i.stats_front.seq;
            changed = true;
        }
    }
    if (notify)
        i.cv.notify_one();
    w = i.stats_shown.w, h = i.stats_shown.h;
    return i.stats_shown.px.empty() ? nullptr : i.stats_shown.px.data();
}
void Overlay::on_paused_tick() { impl_->run_guest_actions(); }

}  // namespace dreamcomp::frontend
