// Per-user settings for a port: one `key = value` text file in the platform's config directory
// (Windows %APPDATA%\dreamcomp\<port>\, macOS ~/Library/Application Support/dreamcomp/<port>/,
// Linux $XDG_CONFIG_HOME/dreamcomp/<port>/ or ~/.config/..., overridable with --settings FILE or
// DREAMCOMP_SETTINGS). Never inside the install directory, never in the repository.
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace dreamcomp {

class Settings {
public:
    // Loads `file` (missing is fine: everything falls back to defaults).
    void load(const std::filesystem::path& file);
    // Writes back atomically (temp file + rename). False if the directory cannot be written.
    bool save() const;

    std::string get(const std::string& key, const std::string& def = {}) const;
    bool get_bool(const std::string& key, bool def) const;
    int get_int(const std::string& key, int def) const;
    float get_float(const std::string& key, float def) const;
    void set(const std::string& key, const std::string& value);
    void set_bool(const std::string& key, bool v) { set(key, v ? "true" : "false"); }
    void set_int(const std::string& key, int v) { set(key, std::to_string(v)); }

    const std::filesystem::path& file() const noexcept { return file_; }
    bool dirty() const noexcept { return dirty_; }

private:
    std::filesystem::path file_;
    std::map<std::string, std::string> values_;
    bool dirty_ = false;
};

// What the setting `smooth60` means: "false" (the game's own pictures only), "true" (blended ones between them) or
// "redraw" (drawn by the game where it can, PortInfo::redraw60). A port with redraw60 offers false and redraw, and
// redraw is what it gets without a choice, or with the `true` of older versions; `blend` still forces "true", for tests.
template <class S>
std::string frame_rate(const S& s, bool redraw60) {
    const std::string v = s.get("smooth60", "");
    if (redraw60)
        return v == "blend" ? "true" : v == "false" || v == "0" || v == "off" || v == "no" ? "false" : "redraw";
    return s.get_bool("smooth60", false) || v == "redraw" || v == "blend" ? "true" : "false";
}
template <class S>
bool smooth60_on(const S& s, bool redraw60) { return frame_rate(s, redraw60) != "false"; }

// The platform config directory for `port_id` (created on demand by save()).
std::filesystem::path default_config_dir(const std::string& port_id);

}  // namespace dreamcomp
