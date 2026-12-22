// Jet Set Radio (PAL): what this port tells dreamcomp. Game facts with sources: docs/GAME-INTERNALS.md.
#include "dreamcomp/hook.h"
#include "dreamcomp/port.h"

#include <bit>
#include <cmath>
#include <cstring>

#include "dream/runtime/system.h"

namespace {

// Widescreen (anamorphic). Flycast's widescreen table (core/cheats.cpp, MK-5105850 Jet Set Radio
// PAL) writes two words for 16:9: 0x8C32F9BC = 480.0 and 0x8C32F9EC = 0.75. Measured in JET.BIN
// (--dump at frames 2500 and 6000, title and first street): the game keeps 640.0 and 1.0 there
// (beside 480 / 320 / 240 at 0x8C32F9C0..C8: the screen size and centre), i.e. the view's width
// and horizontal scale; in general 640 * (4/3) / aspect and (4/3) / aspect. They are beyond the
// file (zero-initialised memory the game fills at start), so a word is written only
// while it still holds the original or our own last value; at 4:3 the originals go back.
struct WideWord {
    std::uint32_t addr;
    float original;
    std::uint32_t written = 0;
};
WideWord g_view_width{0x8C32F9BCu, 640.0f};
WideWord g_view_cx{0x8C32F9C4u, 320.0f};
WideWord g_view_clip_x{0x8C32F9DCu, 639.0f};
WideWord g_view_scale{0x8C32F9ECu, 1.0f};

std::uint32_t f32_bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// Writes want_f while the word holds the original, our last value, or `derived` (what the game
// itself computes from our width); anything else (0 before set-up) is left alone.
void put(dream::Memory& m, WideWord& w, float want_f, float derived = -1.0f) {
    const std::uint32_t now = m.read32(w.addr);
    const bool ours = now == f32_bits(w.original) || now == w.written ||
                      (derived >= 0.0f && std::fabs(std::bit_cast<float>(now) - derived) < 0.01f);
    if (!ours)
        return;
    const std::uint32_t want = f32_bits(want_f);
    if (now != want)
        m.write32(w.addr, want);
    w.written = want;
}

// The view's (4/3) / aspect as last set: 1 at 4:3 and on the screens kept 4:3.
float g_view_k = 1.0f;

void set_view(dream::Memory& m, float aspect) {
    // Exactly 1 at 4:3, so the originals come back bit for bit (639.99997 otherwise).
    const float k = std::fabs(aspect - 4.0f / 3.0f) < 1e-3f ? 1.0f : (4.0f / 3.0f) / aspect;
    g_view_k = k;
    // Flycast's two words (k = 0.75 at 16:9): the width widens the view, the scale undoes the zoom
    // the narrower width brings (scale alone zooms in: checked 2026-12-21). The game derives the
    // screen centre and the right clip edge from the width (--dump at 16:9: 240.0 and 479.0), which
    // put the picture left of centre (owner 2026-12-21: character and logo off centre; the
    // character at 37.5 % of the width): both are put back to the full screen's every vblank.
    const float width = g_view_width.original * k;
    put(m, g_view_width, width);
    put(m, g_view_scale, g_view_scale.original * k);
    put(m, g_view_cx, g_view_cx.original, width * 0.5f);
    put(m, g_view_clip_x, g_view_clip_x.original, width - 1.0f);
}

void apply_widescreen(dream::System& sys, float aspect) { set_view(sys.memory, aspect); }

// The memory card screen (LOAD / SAVE, "Please select VM") and the garage's SYSTEM menu that leads
// to it (Save, Stage Score, Options) stay 4:3: their art is exactly one 4:3 screen wide, so a wider
// view shows black beside it (owner, 2026-12-21). They are drawn as on the console and their flat
// background is carried to the picture's edges. The stage map too: its map is one screen-wide
// picture, and the bubble, its text and the 3D icons placed on it only line up at 4:3 (owner,
// 2026-12-22). The game keeps one pointer per live task, indexed by task id (lookup 0x8C0B3E10,
// 0xA06 ids). The card screen is made by 0x8C029000 for loading and saving alike, the SYSTEM menu
// by 0x8C02836C (it stays alive under its pages), the stage map by 0x8C022B04.
constexpr std::uint32_t kTasks = 0x8C2E89B4u;
constexpr std::uint32_t kStageMapTask = 0x21Cu;
constexpr std::uint32_t kSystemMenuTask = 0x21Du;
constexpr std::uint32_t kCardScreenTask = 0x21Fu;

bool screen_4x3(dream::System& sys) {
    return sys.memory.read32(kTasks + 4u * kStageMapTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kSystemMenuTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kCardScreenTask) != 0;
}

// Culling at the sides (owner, 2026-12-21: scenery and objects vanish at 21:9). The game decides
// what is in view from the camera's horizontal angle, a 65536-per-turn word at +28 that stays the
// 4:3 one: 0x8C0C2FC8 (camera in r4) turns it into the left and right edges of the scenery's view,
// 0x8C06DB60 drops an object further than about 1.1 times half of it from the main camera's
// direction. Both get the angle the picture really covers, for the length of the call only: the
// projection, which reads the same word, is widened by set_view.
constexpr std::uint32_t kMainCamera = 0x8C2EB1D0u;
constexpr std::uint32_t kCameraAngle = 28u;

struct WideAngle {
    std::uint32_t addr = 0;  // 0: nothing to put back
    std::uint32_t original = 0;

    void widen(dream::Memory& m, std::uint32_t camera) {
        addr = 0;
        if (g_view_k == 1.0f)
            return;
        constexpr float kUnitsPerRadian = 65536.0f / 6.2831853f;
        const std::uint32_t angle = m.read32(camera + kCameraAngle);
        if (angle == 0 || angle >= 0x8000u)
            return;  // not a view angle
        const float half = std::atan(std::tan(static_cast<float>(angle) * 0.5f / kUnitsPerRadian) / g_view_k);
        addr = camera + kCameraAngle;
        original = angle;
        m.write32(addr, static_cast<std::uint32_t>(2.0f * half * kUnitsPerRadian));
    }
    void restore(dream::Memory& m) {
        if (addr != 0)
            m.write32(addr, original);
        addr = 0;
    }
};
WideAngle g_scenery_angle, g_object_angle;

const dreamcomp::PortInfo kInfo = [] {
    dreamcomp::PortInfo p;
    p.id = "jetsetradio";
    p.title = "Jet Set Radio Retuned";
    // The owner's "Action HUD" menu design (Action HUD-html.zip, 2026-12-21): dreamcomp's
    // "action" layout, styled in frontend/port.rcss. Launcher: Start Game, Settings, Quit, in the
    // same button style. A 5 s hint names the menu key (Escape: the game does not read the
    // keyboard). The game holds while the menu is open, as in Outtrigger.
    p.menu_layout = "action";
    p.launcher_minimal = true;
    p.menu_hint_seconds = 5.0f;
    p.pause_in_menu = true;
    // The Updates card checks this repository's releases (one request when someone plays; the
    // setting check_updates = false stops it). update.ps1 in a release installs one.
    p.update_repo = "8bitplusUK/JetSetRadio-Retuned";
    // Aspect ratio: 4:3, 16:10, 16:9 or 21:9 in the menu (the owner's choice, 2026-12-21, as
    // Outtrigger); new players start at 16:9, a saved choice wins.
    p.widescreen = &apply_widescreen;
    p.max_aspect = 21.0f / 9.0f;
    p.fixed_aspects = true;
    p.keep_4x3 = &screen_4x3;
    // The HUD keeps its 4:3 proportions: Jet Grind Radio's rule (dreamcomp docs/HUD.md), the same
    // engine and art: the HUD is flat polygons, not sprites, at 1/w 1.11-6.67, 3D below 0.05.
    p.hud.enabled = true;
    p.hud.polygons = true;
    // JSR: 1.0, not JGR's 1.05: the title screen's 2D layer (logo, PRESS START) is flat at exactly
    // 1/w 1.0 and stayed stretched (owner 2026-12-21). 3D pieces reach 1.0 only unflat (clipped).
    p.hud.overlay_z = 1.0f;
    // Depth alone decides (JSR, 2026-12-21): the loading screen's "NOW LOADING" is flat 3D polygons
    // at one 1/w (0.0118), which the shared-depth test took for HUD and squeezed a second time.
    p.hud.min_shared = 0xFFFFFFFFu;
    // Not yet: idle skip (docs/PLAN.md phase 04).
    //
    // Frame interpolation off by default (fps = 60; a player can still choose auto or 120). On the
    // owner's 175 Hz display the default (auto) blended frames, and the blended frames tore moving
    // characters at their edges: only 72-76 % of vertices pair between consecutive frames in this
    // game (dreamcomp's gate is 95 %), and mispaired strips draw streaks and slivers. Real frames
    // are clean. Owner's report and DREAM_SHOT_INTERP captures, 2026-12-21 (docs/GAME-INTERNALS.md).
    p.default_settings = "fps=60;aspect=16:9";
    return p;
}();
dreamcomp::RegisterPort g_register(kInfo);

}  // namespace

// Such a screen's first frame is built before the next vblank: the 4:3 view goes in as its task is
// made (without this, one frame showed it squeezed twice).
DC_HOOK_EXIT(stage_map_open) { set_view(m, 4.0f / 3.0f); }
DC_HOOK_EXIT(system_menu_open) { set_view(m, 4.0f / 3.0f); }
DC_HOOK_EXIT(card_screen_open) { set_view(m, 4.0f / 3.0f); }

DC_HOOK_ENTRY(scenery_view) {
    g_scenery_angle.widen(m, c.r[4]);
    return false;
}
DC_HOOK_EXIT(scenery_view) { g_scenery_angle.restore(m); }
DC_HOOK_ENTRY(object_in_view) {
    g_object_angle.widen(m, kMainCamera);
    return false;
}
DC_HOOK_EXIT(object_in_view) { g_object_angle.restore(m); }
