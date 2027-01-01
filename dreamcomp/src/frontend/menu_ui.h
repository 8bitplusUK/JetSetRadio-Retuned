// The frontend itself (docs/FRONTEND.md), laid out like Daniel's N64 recomp ports:
//
//   launcher   (Pregame only) backdrop, title, a centred list: Load Game / Start Game, Controls,
//              Settings, Mods, Quit; version bottom-left
//   panel      the settings panel: a large centred modal with tabs along the top (General,
//              Controls, Graphics, Sound, Mods), an X close button, option rows on the left and a
//              description pane on the right, prompts and Apply at the bottom
//
// Pregame shows both in the launcher's own window (launcher.cpp); InGame shows only the panel,
// composited over the running game (overlay.cpp). Both feed SDL events to handle() and draw the
// same frontend/launcher.rml + dreamcomp.rcss. Values take effect on Apply; closing the panel
// keeps unapplied edits, still marked, for next time.
#pragma once

#include <RmlUi/Core.h>

#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <vector>

#include "dream/render/input.h"
#include "dream/translator/config/game_config.h"
#include "dreamcomp/list_page.h"
#include "dreamcomp/picture_import.h"
#include "launcher_model.h"

union SDL_Event;

namespace dreamcomp {
class Settings;
struct PortInfo;
}  // namespace dreamcomp

namespace dreamcomp::frontend {

enum class Mode { Pregame, InGame };

struct UiHost {
    std::function<void()> pick_disc;      // Pregame: open the file dialog (result: disc_picked)
    std::function<void()> pick_picture;   // Pregame: the same for picture_picked
    std::function<void()> start;          // Pregame: Start Game
    std::function<void()> close_panel;    // InGame: the panel was closed (X, Esc, B, Select)
    std::function<void(const std::string& start)> pick_folder;  // a folder dialog (result: folder_picked)
    std::function<void()> exit_game;      // quit the program
    std::function<void()> restart_game;   // InGame: quit and start again (empty: no button)
    std::function<void()> open_bindings;  // InGame: the engine's controller screen
    std::function<void()> applied;        // after Apply: settings that apply live
    // The controller bindings file (empty: the engine's default) and, after the Controls tab
    // rewrote it, a call to make the running game use it.
    std::function<std::string()> bindings_path;
    std::function<void()> bindings_changed;
    std::function<void(const std::string&)> list_picked;  // InGame: a row of open_list()
};

struct UiConfig {
    Settings* settings = nullptr;
    const PortInfo* port = nullptr;
    std::filesystem::path config;   // the game's TOML
    std::filesystem::path exe_dir;  // frontend/ lives here
    std::string version;            // "dreamcomp 0.1.0 · Soulcalibur 0.1.0"
    std::filesystem::path card;     // Pregame: the memory card (PortInfo::pictures)
};

class MenuUi final : public Rml::EventListener {
public:
    MenuUi(const UiConfig& cfg, Mode mode, UiHost host);
    ~MenuUi() override;

    bool load(Rml::Context* ctx, std::string* error);

    // Screens: "launcher", "settings/<tab>" (general, controls, graphics, sound, mods).
    void show(const std::string& screen);
    static std::vector<std::string> all_screens();
    std::string screen_name() const;
    void open_panel(const std::string& tab = {});  // empty: the last tab used
    void open_list(ListPage page);  // the port's list (list_page.h) in place of the settings
    // The page itself, hidden while the HUD editor (F1) shares the overlay.
    void set_visible(bool on);
    void set_compact(bool on);  // body.compact: PortInfo::menu_fullscreen_scale
    bool panel_open() const noexcept { return panel_; }

    using MouseMap = std::function<bool(float wx, float wy, float& cx, float& cy)>;
    bool handle(const SDL_Event& ev, const MouseMap& map);
    void tick();
    bool dirty() const noexcept { return dirty_; }
    bool take_redraw() {
        const bool r = redraw_;
        redraw_ = false;
        return r;
    }

    void disc_picked(const std::string& path);
    // The picture import page (menu_pictures.cpp, PortInfo::pictures).
    void open_pictures();
    void picture_picked(const std::string& path);   // empty: cancelled
    void picture_dropped(const std::string& path);  // also opens the page
    void folder_picked(const std::string& path);    // for screenshots
    void verify_now();
    bool playable() const;
    void set_pads(std::vector<std::string> names);
    // For other pages of the overlay: a key or button as the font's symbol, or its name.
    bool has_pad() const noexcept { return !pads_.empty(); }
    static std::string glyph_html(dream::render::BindSource source, const std::string& code);
    std::string control_html(dream::render::PadControl c) const;  // of the pad, or the keyboard without one
    void load_bindings();
    void refresh_pads();
    Rml::Element* focused() const;
    std::string focus_id() const;
    Rml::Element* element(const std::string& id) const;
    void draft_set(const std::string& key, const std::string& value) { draft_.set(key, value); }
    static bool script_event(const std::string& name, SDL_Event& out);

    void ProcessEvent(Rml::Event& ev) override;

private:
    ListPage list_;
    bool listing_ = false;
    struct Pictures {
        bool open = false;
        bool manage = false;  // the list of what is on the card
        bool dialog = false;
        Picture source;       // as loaded
        Picture cut;          // with the background taken out (the chosen strength)
        std::string name;     // the file's, without its ending
        unsigned size = 0;
        Placement at;
        int background = 0;   // tolerance; 0: left alone
        Picture shown;        // in the frame
        std::vector<std::uint8_t> file;
        std::vector<PictureImport::Item> items;
        unsigned free = 0;
        std::string card_error;
        std::string removing;  // the file the open question is about
        bool drag = false;
        float drag_x = 0, drag_y = 0;
    } pic_;
    std::string page_pictures();
    std::string pic_slider(const std::string& key, const std::string& name, float share, const std::string& label, const std::string& help);
    void pic_card();     // reads the card again
    void pic_changed();  // the source, size or placement did
    void pic_move(float dx, float dy);
    bool pic_adjust(const std::string& key, int step);   // left / right on a slider
    bool pic_slide(const std::string& key, float share);  // a click on one
    bool pic_select(const std::string& key, const std::string& value);
    bool pic_act(const std::string& kind, const std::string& arg);
    void pic_save();
    bool pic_mouse(const SDL_Event& ev, float x, float y);
    struct Desc {
        std::string title, text;
        bool live = true;
    };
    std::string title() const;
    bool title_logo() const;  // the port ships frontend/title-logo.png (replaces the title text)
    void rebuild();
    std::string page_launcher() const;
    std::string page_panel();
    std::string page_list();           // list_ in the console layout's frame
    std::string page_panel_console();  // PortInfo::menu_layout == "console"
    std::string page_modal() const;
    void radio_step(const std::string& key, int step);  // console tiles: next enabled choice
    std::string tab_general();
    std::string rows_rumble();  // Rumble strength (General; Controls in the console layout)
    std::string rows_timing();  // Frame rate + Frame timing (General; Display in the console layout)
    std::string tab_controls();
    std::string tab_graphics();
    std::string tab_sound();
    std::string tab_mods();
    std::string tab_online();
    bool tab_shown(int tab) const;
    std::string row_cycle(const std::string& key, const std::string& name, const std::string& value,
                          const std::string& help, bool live);
    // RecompFrontend's option row: the name, then every choice in a row; the selected one white
    // and underlined, the others dim, unavailable ones greyed out. Click (or Enter / A) selects.
    std::string row_radio(const std::string& key, const std::string& name,
                          const std::vector<Choice>& choices, const std::string& current,
                          const std::string& help, bool live,
                          const std::vector<bool>& enabled = {});
    std::string row_onoff(const std::string& key, const std::string& name, bool on,
                          const std::string& help, bool live);
    void select(const std::string& key, const std::string& value);
    std::string row_toggle(const std::string& key, const std::string& name, bool on,
                           const std::string& help, bool live);
    std::string row_slider(const std::string& key, const std::string& name, int percent,
                           const std::string& help, bool live);
    std::string row_button(const std::string& id, const std::string& act, const std::string& name,
                           const std::string& button, const std::string& help,
                           bool enabled = true);
    std::string name_html(const std::string& key, const std::string& name, bool live) const;
    void describe(Rml::Element* e);
    float draft_aspect() const;
    bool draft_expanded() const;
    std::string draft_fixed_aspect() const;
    bool tab_has_settings(int tab) const;

    void run_act(const std::string& act, Rml::Event* ev);
    void adjust(const std::string& key, int step);
    void toggle(const std::string& key, int dir);
    void mod_action(const std::string& kind, const std::string& name);
    void apply();
    void close_panel();
    void back();
    void set_tab(int t);
    void navigate(Rml::Element* focus, Rml::Input::KeyIdentifier key);
    void key(Rml::Input::KeyIdentifier k);
    void pad_dir(Rml::Input::KeyIdentifier k);
    void start_verify(bool sync);
    void open_folder(const std::filesystem::path& dir);

    // Controls tab (N64 recomp layout): player cards, then one profile's mappings with two slots
    // per input. Bindings are edited in place and saved at once, as RecompFrontend does.
    std::string controls_cards();
    std::string rows_pad();     // triggers and left stick (PortInfo::pad_feel)
    std::string rows_photo();   // photo mode and screenshots (PortInfo::photo_mode)
    std::filesystem::path shots_folder() const;
    std::string rows_camera();  // the right stick (PortInfo::camera_stick)
    std::string controls_mappings();
    std::string controls_footer();
    void save_bindings();
    dream::render::DeviceBindings& editing();
    bool capture_event(const SDL_Event& ev);
    void finish_capture(const dream::render::Binding* b);

    UiConfig cfg_;
    Mode mode_;
    UiHost host_;
    Draft draft_;
    std::filesystem::path config_dir_;
    dream::translator::GameConfig game_;
    bool game_ok_ = false;
    std::string game_error_;

    Rml::Context* ctx_ = nullptr;
    Rml::ElementDocument* doc_ = nullptr;
    bool panel_ = false;
    int tab_ = 0;
    bool console_ = false;  // PortInfo::menu_layout == "console" (or "action")
    bool action_ = false;   // PortInfo::menu_layout == "action": console + the Action HUD frame
    // Console layout: each option row's choices, so a tile can step through them.
    struct Radio {
        std::vector<std::string> values;
        std::vector<bool> enabled;
        std::string current;
    };
    std::map<std::string, Radio> radios_;
    std::string panel_from_;  // launcher item to return focus to
    std::map<std::string, Desc> descs_;
    std::string desc_shown_;

    struct Modal {
        std::string title, text, extra;
        bool confirm_quit = false;  // "Quit <game>?" with Quit / Cancel
        bool confirm_restart = false;  // "Restart <game>?" with Restart / Cancel
        bool confirm_update = false;   // "Update to vX?" with Update / Cancel (update_tag_)
        std::string yes, act;          // any other question: the first button and what it does
    };
    bool modal_open_ = false;
    Modal modal_;

    DiscCheck disc_;
    bool verifying_ = false;
    std::future<DiscCheck> verify_;
    bool dialog_open_ = false;

    std::vector<std::string> pads_;
    dream::render::Bindings bindings_;
    bool bindings_loaded_ = false;
    int ctl_view_ = 0;    // 0 player cards, 1 mappings
    int ctl_device_ = 1;  // 0 keyboard, 1 controller
    struct Capture {
        bool active = false;
        unsigned control = 0, slot = 0;
    } capture_;
    Rml::Input::KeyIdentifier held_ = Rml::Input::KI_UNKNOWN;
    std::uint64_t repeat_at_ = 0;
    int stick_x_ = 0, stick_y_ = 0;

    std::string toast_;
    // The Updates card (dreamcomp/update.h): the status generation last drawn, and the release
    // the open "Update to ...?" dialog is about.
    unsigned update_gen_ = ~0u;
    std::string update_tag_;
    std::string update_card() const;
    std::uint64_t toast_until_ = 0;
    std::string last_focus_, want_focus_;
    bool dirty_ = true, redraw_ = true, focus_first_ = true;
};

}  // namespace dreamcomp::frontend
