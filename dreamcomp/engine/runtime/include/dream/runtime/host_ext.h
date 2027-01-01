// Launcher extensions (dreamcomp addition): code linked into a title's executable can add
// command-line flags and run at fixed points of a run without editing the launcher.
//
// An extension is any object that registers itself during static initialisation:
//
//     struct Widescreen final : dream::host::Extension { ... };
//     static Widescreen ws;
//     static dream::host::Register reg_ws(ws);
//
// Points, in run order: parse_arg (each argv entry the launcher does not know), on_start (RAM
// loaded, devices installed, before the first guest instruction), on_vblank (every vblank-out, in
// the guest thread, before the frame is presented), on_stop (after the guest stopped, before the
// report). All run on the guest thread; none may block.
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace dream {
class System;
}
namespace dream::render {
struct Frame;
}

namespace dream::host {

class Extension {
public:
    virtual ~Extension() = default;
    virtual const char* name() const = 0;
    // Before anything is parsed: the whole command line (args[0] is the program) may be edited,
    // e.g. to turn a bare double-click into a configured windowed run from saved settings.
    virtual void adjust_args(std::vector<std::string>& args) { (void)args; }
    // argv[i] is a flag the launcher did not recognise. Return how many argv entries this
    // extension consumed (0: not mine).
    virtual int parse_arg(int i, int argc, char** argv) {
        (void)i, (void)argc, (void)argv;
        return 0;
    }
    virtual void usage(std::FILE* out) { (void)out; }
    virtual void on_start(System& sys) { (void)sys; }
    virtual void on_vblank(System& sys) { (void)sys; }
    // Each decoded display list, before it is drawn (window builds only). Vertices are in the
    // guest's 640x480 screen space and may be edited: widescreen HUD correction, debug overlays.
    virtual void on_frame(render::Frame& frame) { (void)frame; }
    virtual void on_stop(System& sys, const char* why) { (void)sys, (void)why; }

    // --- in-game overlay (window builds) -------------------------------------------------------
    // An extension that draws a menu over the game returns true from wants_overlay(). The
    // launcher then stops Escape from quitting and the pad's Back button from opening the binding
    // screen (F1 still does), and offers every SDL event to on_event() first (`sdl_event` is a
    // `const SDL_Event*`; return true to consume it). While overlay_open() is true the guest keeps
    // running but its pads read as released, and each presented frame goes through
    // draw_overlay(): `rgba` is the frame (RGBA, red in the low byte, `w` x `h`, row 0 at the
    // top), `view_w` x `view_h` the window it is shown in. on_event() runs inside the window's
    // event poll, draw_overlay() inside the present: an extension must not assume both are on the
    // guest thread.
    virtual bool wants_overlay() { return false; }
    virtual bool on_event(const void* sdl_event) {
        (void)sdl_event;
        return false;
    }
    virtual bool overlay_open() { return false; }
    // dreamcomp: the overlay is drawn (draw_overlay / overlay_image) while this is true, which
    // may be longer than it is open: a notice over the running game that takes no input.
    virtual bool overlay_visible() { return overlay_open(); }
    // dreamcomp: true holds the guest at its next vblank until it turns false again -- the clock,
    // sound and game logic stop. Meanwhile the last display list is drawn again every pass (so
    // on_frame() changes show on the still picture), the window keeps presenting, and
    // on_paused_tick() runs on the guest thread for work that would otherwise wait for a vblank.
    virtual bool guest_paused() { return false; }
    virtual void on_paused_tick() {}
    // The overlay as an image of the window's size (premultiplied RGBA, red in the low byte),
    // blended over the game on the GPU: the game frame never has to come back to the CPU.
    // `changed` says whether it differs from the last call, so it is uploaded only then.
    // Returning null falls back to draw_overlay().
    virtual const std::uint32_t* overlay_image(unsigned view_w, unsigned view_h, bool& changed) {
        (void)view_w, (void)view_h;
        changed = false;
        return nullptr;
    }
    // A small image of its own in the window's top left corner (dreamcomp; premultiplied RGBA, `w` x `h` window pixels),
    // for figures that change while the game runs: only this much is sent to the GPU. Null: none now.
    virtual const std::uint32_t* corner_image(unsigned view_w, unsigned view_h, unsigned& w, unsigned& h, bool& changed) {
        (void)view_w, (void)view_h, (void)w, (void)h;
        changed = false;
        return nullptr;
    }
    // F10. False: not mine, the engine shows its own counter.
    virtual bool next_stats() { return false; }
    virtual void draw_overlay(std::uint32_t* rgba, unsigned w, unsigned h, unsigned view_w,
                              unsigned view_h) {
        (void)rgba, (void)w, (void)h, (void)view_w, (void)view_h;
    }
};

// What an overlay may ask of the running launcher. Set by the launcher once its window is open;
// empty otherwise (headless), so callers check before calling.
struct HostControls {
    std::function<void()> quit;                  // end the run, as closing the window does
    std::function<void()> open_bindings;         // the controller binding screen (F1)
    std::function<void(float)> set_rumble;       // 0..1
    std::function<void(bool)> set_fullscreen;
    std::function<bool()> fullscreen;
    std::function<void(float)> set_volume;       // 0..1, master output level
    std::function<void(bool)> set_soft_clip;     // the AICA output's soft limiter (enhancement)
    // Live aspect (dreamcomp): the window's width / height in pixels, and a new shape for the
    // render target (the widened view of an anamorphic title; 4/3 or less is the original). The
    // target is rebuilt at the next vblank.
    std::function<float()> window_aspect;
    std::function<float()> refresh_rate;  // of the screen the window is on, 0 when not known (dreamcomp)
    std::function<void(float)> set_render_aspect;
    // A new resolution multiple (1-8) for the render target, rebuilt at the next vblank like
    // set_render_aspect (dreamcomp: Resolution changes without a restart).
    std::function<void(unsigned)> set_render_scale;
    // --inbetween on or off, from the next vblank (dreamcomp).
    std::function<void(bool)> set_inbetween;
    // The controller bindings file (dreamcomp): an overlay that edits bindings writes this file,
    // then calls reload_bindings so the game uses them at once.
    std::function<std::string()> bindings_path;
    std::function<void()> reload_bindings;
};

inline HostControls& host_controls() {
    static HostControls c;
    return c;
}

// The host pad's right stick (dreamcomp): the Dreamcast pad has none, so it is not part of the
// guest's controller; a port's hooks may turn the game's camera with it. -1..1 with the dead zone
// taken out, right and down positive; 0 while an overlay has the input, and when the player has
// bound a control of the game to that stick. Updated when the pads are read, on the guest thread.
struct CameraStick {
    float x = 0.0f, y = 0.0f;
};
inline CameraStick& camera_stick() {
    static CameraStick s;
    return s;
}

// How the host's keys and pads become the guest's controller, where a port or its settings decide it instead of the
// bindings file, which all games share (dreamcomp). -1: as the file says. Read before each poll.
struct PadFeel {
    int trigger_ramp = -1;  // 0: a key or button on a trigger is fully down at once, 1: rises over 150 ms
    int round_stick = -1;   // percent: a round dead zone for the left stick instead of one per axis
};
inline PadFeel& pad_feel() {
    static PadFeel f;
    return f;
}

// The pads as they are at the very start of a game's step (dreamcomp). A game reads its controller through a transfer
// that began a vblank earlier or more; a port whose hook sits where the step takes its pads can have them from now.
struct StepPads {
    struct Now {
        std::uint16_t buttons = 0;  // held, in the controller's bit order, 1 = down
        std::uint16_t tapped = 0;   // went down since the last call, whether still down or not
        std::uint8_t l = 0, r = 0, l_most = 0, r_most = 0;  // the triggers now, and their furthest since the last call
        std::uint8_t x = 0x80, y = 0x80;
    };
    // Also show the picture and wait for the next frame's time here, just before reading, when the step starts between
    // vblank-in and vblank-out; otherwise that wait falls inside the step, after its pads were read.
    bool wait_here = false;
    // Set by the launcher with a window. False: no fresh pads (scripted presses are held, no window).
    std::function<bool(Now&)> begin;
};
inline StepPads& step_pads() {
    static StepPads s;
    return s;
}

// A moment of the game held still while the port draws it again and again (dreamcomp), e.g. a photo mode. A port's hook
// calls begin() at a point where its game can wait, then show() for each picture, then end(). Meanwhile no time passes
// for the console: no interrupts, no sound, no logic. Only with a window; otherwise the functions are empty.
struct Still {
    struct Input {
        float turn = 0.0f, tilt = 0.0f;  // both sticks together, -1..1, right and down positive
        float nearer = 0.0f;             // the right trigger less the left one, -1..1
        float seconds = 0.0f;            // since the last picture
        bool shoot = false, leave = false, guides = false;  // A, B or the extra button, Y went down
    };
    // The extra button that starts it (engine Window::set_extra); pressed(): it went down since the last call.
    std::string button = "leftshoulder", key = "P";
    std::function<bool()> pressed;
    std::function<void()> begin;
    // Draws and presents one picture (its labels belong to ExtraPass::tags) and reads the pads. False: leave now, because
    // a menu was opened.
    std::function<bool(const std::vector<std::uint32_t>& words, const std::vector<std::uint32_t>& labels, Input& in)> show;
    std::function<void()> end;
    bool active = false;  // between begin() and end()
    bool guides = true;   // the port's: whether the overlay explains the controls
};
inline Still& still() {
    static Still s;
    return s;
}

// How the game runs, over the last second (dreamcomp). Measured only while `on`. Game thread.
struct Stats {
    bool on = false;
    unsigned seq = 0;           // counts up with every new set
    float fps = 0.0f;           // new pictures shown per second; one shown twice counts once
    float speed = 0.0f;         // console time per real time, 1 = full speed
    float longest_ms = 0.0f;    // between two new pictures
    float response_ms = 0.0f;   // from reading the pads to handing the picture made with them to the screen
    float cpu = 0.0f;           // this program, of all processors, 0..1
    float main_thread = 0.0f;   // the thread the game runs on, 0..1: at 1 the PC cannot keep up
    float gpu = -1.0f;          // the graphics card's time for this program, 0..1; below 0 not known
    unsigned width = 0, height = 0;  // the picture as it is drawn
    std::string card;
};
inline Stats& stats() {
    static Stats s;
    return s;
}

// The player's screenshots (dreamcomp): F12, and take() for the port. With `name` they are PNG files where it says, at the
// resolution the game is drawn at and with the edge smoothing of the screen; without, numbered PPM files in the working
// folder, as --screenshot-at always writes.
struct Screenshots {
    std::function<std::filesystem::path(const char* kind)> name;  // set by an extension; the folder exists
    std::function<void(const char* kind)> taken;                  // at once
    // Written, or not. On a thread of its own.
    std::function<void(const char* kind, const std::filesystem::path& file, bool ok)> done;
    std::function<void(const char* kind)> take;  // set by the launcher: the game's picture on the screen now
};
inline Screenshots& screenshots() {
    static Screenshots s;
    return s;
}

inline std::vector<Extension*>& extensions() {
    static std::vector<Extension*> list;
    return list;
}

struct Register {
    explicit Register(Extension& e) { extensions().push_back(&e); }
};

}  // namespace dream::host
