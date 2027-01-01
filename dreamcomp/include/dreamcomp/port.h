// What a port tells dreamcomp about its game. One registration per executable, from the port's
// own sources:
//
//     static const dreamcomp::PortInfo kInfo = [] {
//         dreamcomp::PortInfo p;
//         p.id = "soulcalibur";
//         p.title = "Soulcalibur";
//         p.widescreen = &apply_widescreen;
//         return p;
//     }();
//     static dreamcomp::RegisterPort reg(kInfo);
//
// Every field is optional except id/title; a missing capability simply hides that option.
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace dream {
class System;
}

namespace dreamcomp {

class Settings;
struct PictureImport;

struct PortInfo {
    const char* id = nullptr;     // settings folder name, e.g. "soulcalibur"
    const char* title = nullptr;  // shown in the window title and menus
    unsigned players = 4;         // player cards in the Controls tab (1..4, Maple ports A-D)
    // Settings panel layout (docs/FRONTEND.md). nullptr: the default tabbed modal. "console": a
    // full page with a header, section pills down the left, the options as a grid of
    // "< value >" tiles with the focused option's help under them, and a side column (an updates
    // card placeholder, build facts, the port's art.png). The port's port.rcss styles it.
    // "action": the console layout in the "Action HUD" frame -- one header row (title, a SETTINGS
    // heading, the sections as a tab bar on the right), the option rows, a side column (build card
    // with the port's version, updates card, art.png) and a footer with Apply, Restart, Back and
    // Quit. Same rows, help and behaviour as "console".
    const char* menu_layout = nullptr;
    // The launcher lists only Start Game, Settings and Quit (Controls and Mods stay tabs of
    // Settings). A port's frontend/title-logo.png, when present, replaces the title text on the
    // launcher and in the settings header, and the logo at the foot of the section column is left
    // out (docs/FRONTEND.md).
    bool launcher_minimal = false;
    // The key that opens the in-game menu, by SDL key name ("F1"). nullptr: Escape. A port whose
    // game reads the keyboard itself (Outtrigger) moves it off Escape so the game keeps Escape.
    // With F1 as the menu key the HUD editor moves to F2 (Shift+F2: its list).
    const char* menu_key = nullptr;
    // Seconds to show "Press <menu key> to open the menu" along the bottom of the screen when
    // the game starts (dreamcomp). 0: never.
    float menu_hint_seconds = 0.0f;
    // Settings used when the player's settings file does not have them yet, "key=value;..."
    // (dreamcomp), e.g. "fullscreen=true;aspect=16:9". Never written over a saved choice.
    const char* default_settings = nullptr;
    // Decorated side bars (dreamcomp): while a full-screen piece is kept at 4:3 on a wider picture
    // by a `full=1` HUD override (an FMV, 4:3 art), the overlay draws #pbox-l / #pbox-r over the
    // bars beside it, styled by the port's port.rcss. Off: plain black bars.
    bool pillarbox_decor = false;
    // Hold the game (clock, sound, logic) while the in-game menu is open (dreamcomp). The HUD
    // editor is not the menu: it keeps the game running and has its own pause.
    bool pause_in_menu = false;
    // The in-game menu's size while the game is fullscreen (dreamcomp): below 1 it is drawn that
    // much smaller, body gets the class "compact" and port.rcss places the panel over the game.
    // Never so small that its 720 dp come out under 640 pixels. In a window: always 1.
    float menu_fullscreen_scale = 1.0f;
    // Attach the Dreamcast mouse and keyboard (engine --kbm) whenever the game is played in a window
    // -- double-clicked, --launcher or --window -- for a game that supports them natively
    // (Outtrigger). A --kbm / --mouse-port / --keyboard-port flag on the command line still wins.
    bool kbm = false;
    // The GitHub repository ("owner/name") whose releases the menu's Updates card checks
    // (dreamcomp/update.h): one request at start unless the setting check_updates is false.
    // nullptr: no update service (the card says so).
    const char* update_repo = nullptr;
    // Online play through the emulated Broadband Adapter (engine --bba, Flycast's gateway): the
    // menu gets an Online tab with the settings `online` (default off) and `online_dns` (default
    // dns.flyca.st, Dreamcast Live). With `online` on, a game played in a window starts with
    // --bba --bba-dns <online_dns>, and the in-game menu (and HUD editor) stays closed for the
    // whole session: pausing would stall the match for the other players.
    bool online = false;

    // Widescreen. Called every vblank on the guest thread with the target aspect ratio (4/3 means
    // off: restore the original), so it can re-assert values the game recomputes. `anamorphic`
    // means the game still renders into its 640x480 framebuffer with a horizontally squeezed
    // view: the engine then draws into a render target of the target's shape (--render-aspect),
    // which undoes the squeeze at full horizontal resolution. `max_aspect` caps what the port has
    // been verified with.
    void (*widescreen)(dream::System& sys, float aspect) = nullptr;
    bool widescreen_anamorphic = true;
    float max_aspect = 32.0f / 9.0f;
    // Fixed shapes instead of Original / Expanded (dreamcomp): the Aspect ratio setting offers
    // 4:3, 16:10, 16:9 and 21:9 (up to max_aspect), and a saved "W:H" means exactly that shape,
    // whatever the window's (bars where they differ). Default 16:9. Without it a saved "16:9"
    // keeps its older meaning, Expanded (follow the window).
    bool fixed_aspects = false;

    // Screens that stay 4:3 on a wider picture (dreamcomp, anamorphic ports). Asked every vblank
    // on the guest thread, before `widescreen`: while it returns true, `widescreen` is called with
    // 4/3 and the whole frame is squeezed back about the centre (hud::fit_4x3), the untextured
    // art that reaches both sides of the screen carried on to the picture's edges.
    bool (*keep_4x3)(dream::System& sys) = nullptr;
    // Of those screens, the ones whose sides are covered with black (hud::fit_4x3).
    bool (*black_sides)(dream::System& sys) = nullptr;
    // And the ones whose background picture goes on to the sides in its own edge colours (hud::fit_4x3).
    bool (*fill_sides)(dream::System& sys) = nullptr;

    // Widescreen HUD correction (anamorphic ports). The game draws its 2D HUD in 640x480 screen
    // space, so the horizontal stretch that widens the 3D view also widens the HUD. Primitives
    // the rule matches are scaled back around the screen centre: the HUD keeps its original 4:3
    // layout and proportions, centred. Measured per game (docs/HUD.md); off when !enabled.
    // The rule: a sprite (PCW para type 5) drawn at a single depth is HUD when another sprite in
    // the same frame shares that exact depth (2D layers are drawn at a common 1/w; 3D particles
    // each have their own), or when its depth is at least `overlay_z` (a fixed overlay layer).
    struct HudRule {
        bool enabled = false;
        unsigned min_shared = 2;      // sprites at one depth for that depth to count as a 2D layer
        float overlay_z = 1000.0f;    // 1/w at or above this is always a 2D overlay
        float full_width = 600.0f;    // wider than this: a fade or flash covering the screen; left
        // Flat polygons too, not only sprites (dreamcomp): some 2D screens draw their pieces as
        // ordinary polygons at one depth (Soulcalibur's character select portraits).
        bool polygons = false;
        // A depth whose flat pieces together cover more than this share of the 640x480 screen is
        // a backdrop (tiled full-screen art, e.g. Soulcalibur's attract-mode character intros),
        // not HUD; it is left to fill the widened picture (dreamcomp).
        float backdrop_cover = 0.6f;
    };
    HudRule hud;

    // The port's hooks label what each object draws (engine pvr/draw_tags.h), and the game draws
    // every second vblank: the setting `smooth60` (frame_rate() in settings.h) puts a blended picture on the
    // vblanks between (engine --inbetween); the menu offers it as Frame rate. docs/INTERPOLATION.md. Draws labelled `projected` went
    // through the widened projection, so the HUD rule leaves them alone (docs/HUD.md).
    bool draw_tags = false;

    // The port can also draw the scene between two pictures itself (engine ExtraPass, docs/INTERPOLATION.md): the menu
    // then offers Original 30 and "Redraw 60", which is the default. The port sets ExtraPass::wanted while
    // frame_rate() is "redraw"; what it cannot draw between is blended.
    bool redraw60 = false;

    // The port's hooks turn the game's camera with the host pad's right stick
    // (dream/runtime/host_ext.h, camera_stick()): the menu's Controls page then offers the settings
    // `camera_stick` (default on), `camera_speed` (percent, default 50), `camera_invert_x` and
    // `camera_invert_y`. The port reads them, e.g. in on_vblank; they change at once.
    bool camera_stick = false;

    // How the triggers and the left stick answer, on the menu's Controls page (live): `trigger_ramp` (default off here: a key
    // or button on L or R is down at once), `stick_deadzone` = `original` (each axis by itself, the bindings file's size) or
    // the percentage of a round one. With `trigger_pull` also `trigger_pull` = `original` / `short`: how far an analogue
    // trigger is pulled before the game counts it, which the port must do. false: the bindings file decides.
    bool pad_feel = false;
    bool trigger_pull = false;
    const char* stick_deadzone = "original";  // the default of that setting

    // The port can draw its cel-shading outlines thicker: the menu's Display page then offers the
    // setting `outline` (times the game's own thickness, 1 to 3). The port reads it each vblank.
    bool outline = false;

    // Changes to the game itself that the port offers (its hooks do the work): one on / off row
    // each at the top of the menu's Mods page. The port reads the setting `key` each vblank; it
    // changes at once. Off unless the player turns it on, or `on` says otherwise.
    struct Extra {
        const char* key;
        const char* title;
        const char* help;  // RML
        bool on = false;   // the default; the port reads the setting with the same one
    };
    std::vector<Extra> extras;

    // The port has a photo mode (host_ext.h Still): the Mods page offers its button, the overlay shows its guides and
    // the HUD is left out of its pictures.
    bool photo_mode = false;

    // Languages the game itself has and picks by the console's own setting: the Mods page then offers
    // the setting `language` (the engine's --language names; default the first), from the next start.
    struct Language {
        const char* key;    // "english", "german", "french", "spanish", "italian", "japanese"
        const char* title;  // UTF-8
    };
    std::vector<Language> languages;

    // Textures the port recolours when they are decoded, known by shape and content hash
    // (docs/TEXTURE-PACKS.md); a texture pack's image wins. `paint` gets RGBA8 pixels. Only while
    // the on / off setting `key` is on (nullptr: always); a change shows at the next decode.
    struct Repaint {
        std::uint32_t width, height;
        std::uint64_t hash;
        void (*paint)(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
        const char* key = nullptr;
        bool on = true;  // the setting's default
        const char* format = nullptr;  // only textures of this format are hashed, as a pack names it ("4444")
    };
    std::vector<Repaint> repaints;

    // The launcher gets a page that turns the player's pictures into files on the memory card
    // (picture_import.h, docs/FRONTEND.md). Static storage. nullptr: no page.
    const PictureImport* pictures = nullptr;

    // Anything else the port wants each vblank (cheats, debug overlays...).
    void (*on_vblank)(dream::System& sys, Settings& settings) = nullptr;
    // Once, before the first guest instruction.
    void (*on_start)(dream::System& sys, Settings& settings) = nullptr;
};

const PortInfo* port();
Settings& settings();
// The memory card images this session runs with, socket 1 first. The engine writes them back after every block.
const std::vector<std::filesystem::path>& card_files();

struct RegisterPort {
    explicit RegisterPort(const PortInfo& info);
};

}  // namespace dreamcomp
