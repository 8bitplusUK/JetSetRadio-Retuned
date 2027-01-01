// What a photo mode shows over the held game (host_ext.h Still): camera icon, viewfinder, the controls; and, in play too,
// the flash and the line of text of a saved picture. Overlay thread (overlay.cpp). Styled by port.rcss (#ph-...).
#pragma once

#include <RmlUi/Core.h>

#include <filesystem>
#include <string>

namespace dreamcomp::frontend {

class MenuUi;

class PhotoGuides {
public:
    struct State {
        bool guides = false;  // icon, viewfinder and controls
        int flash = 0;        // tenths
        std::string toast;
        bool bad = false;
        float x = 0, y = 0, w = 0, h = 0;  // the picture in the window
        bool operator==(const State&) const = default;
    };
    bool show(Rml::Context& context, MenuUi& ui, const std::filesystem::path& frontend_dir);
    void hide();
    bool shown() const noexcept { return shown_; }
    // True: something changed, draw again.
    bool update(const State& s);

private:
    Rml::ElementDocument* doc_ = nullptr;
    bool shown_ = false, fresh_ = false;
    State last_;
};

}  // namespace dreamcomp::frontend
