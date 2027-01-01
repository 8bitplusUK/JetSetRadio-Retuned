#include "photo_guides.h"

#include <algorithm>

#include "dream/runtime/host_ext.h"
#include "menu_ui.h"

namespace dreamcomp::frontend {

namespace {
constexpr const char* kStyle =
    "body#ph-body { width: 100%; height: 100%; font-family: Inter; color: #ffffff; background-color: rgba(0, 0, 0, 0); }"
    "#ph-frame { position: absolute; }"
    "#ph-tag { position: absolute; left: 28dp; top: 24dp; height: 40dp; line-height: 40dp; padding: 0 16dp; font-size: 18dp;"
    " background-color: rgba(10, 14, 20, 190); white-space: nowrap; }"
    "#ph-icon { font-family: promptfont; font-size: 30dp; vertical-align: middle; margin-right: 10dp; }"
    "#ph-view { position: absolute; left: 50%; top: 50%; width: 0; height: 0; }"
    ".ph-l { position: absolute; box-sizing: border-box; background-color: #ffffff; border: 1dp rgba(0, 0, 0, 120); }"
    "#ph-bar { position: absolute; left: 0; right: 0; bottom: 24dp; height: 44dp; display: flex; justify-content: center; }"
    "#ph-keys { height: 44dp; line-height: 44dp; padding: 0 22dp; font-size: 17dp; background-color: rgba(10, 14, 20, 190);"
    " white-space: nowrap; }"
    "#ph-keys .glyph, #ph-keys .bglyph { font-family: promptfont; font-size: 28dp; line-height: 44dp; vertical-align: middle;"
    " color: #ffffff; margin-right: 5dp; }"
    "#ph-keys .ph-t { margin-right: 20dp; }"
    "#ph-keys .ph-last { margin-right: 0; }"
    "#ph-toast { position: absolute; left: 0; right: 0; top: 24dp; height: 40dp; display: flex; justify-content: center; }"
    "#ph-text { height: 40dp; line-height: 40dp; padding: 0 20dp; font-size: 18dp; background-color: rgba(10, 14, 20, 210);"
    " white-space: nowrap; }"
    "#ph-toast.bad #ph-text { background-color: rgba(150, 30, 20, 235); }"
    "#ph-flash { position: absolute; left: 0; top: 0; width: 100%; height: 100%; background-color: #ffffff; }";

// The viewfinder, in dp from the middle: the corners of a frame and a small open cross.
std::string viewfinder() {
    std::string s;
    const auto line = [&s](float x, float y, float w, float h) {
        const auto dp = [](float v) { return std::to_string(static_cast<int>(v)) + "dp; "; };
        s += "<div class=\"ph-l\" style=\"left: " + dp(x) + "top: " + dp(y) + "width: " + dp(w) + "height: " + dp(h) + "\"></div>";
    };
    constexpr float w = 250, h = 165, arm = 40, t = 4;
    for (const float sx : {-1.0f, 1.0f})
        for (const float sy : {-1.0f, 1.0f}) {
            const float x = sx < 0 ? -w : w - t, y = sy < 0 ? -h : h - t;
            line(sx < 0 ? x : w - arm, y, arm, t);
            line(x, sy < 0 ? y : h - arm, t, arm);
        }
    line(-22, -2, 14, t), line(8, -2, 14, t), line(-2, -22, t, 14), line(-2, 8, t, 14);
    return s;
}

std::string controls(MenuUi& ui) {
    using dream::render::BindSource;
    using dream::render::PadControl;
    const auto& still = dream::host::still();
    const bool pad = ui.has_pad();
    const auto item = [](const std::string& glyphs, const char* text, bool last = false) {
        return glyphs + "<span class=\"ph-t" + (last ? " ph-last" : "") + "\">" + text + "</span>";
    };
    const std::string move = pad ? "<span class=\"glyph\">\xE2\x87\xB1\xE2\x87\xB2</span>"  // U+21F1, U+21F2: the sticks
                                 : ui.control_html(PadControl::StickLeft) + ui.control_html(PadControl::StickRight) +
                                       ui.control_html(PadControl::StickUp) + ui.control_html(PadControl::StickDown);
    return item(move, "Move") + item(ui.control_html(PadControl::RightTrigger), "Closer") +
           item(ui.control_html(PadControl::LeftTrigger), "Farther") + item(ui.control_html(PadControl::A), "Take photo") +
           item(ui.control_html(PadControl::Y), "Hide guides") +
           item(ui.glyph_html(pad ? BindSource::Button : BindSource::Key, pad ? still.button : still.key), "Back to the game", true);
}
}  // namespace

bool PhotoGuides::show(Rml::Context& context, MenuUi& ui, const std::filesystem::path& frontend_dir) {
    if (!doc_) {
        std::string rml = std::string("<rml><head><title>photo</title><style>") + kStyle + "</style>";
        std::error_code ec;
        if (std::filesystem::exists(frontend_dir / "port.rcss", ec))
            rml += "<link type=\"text/rcss\" href=\"port.rcss\"/><style>body#ph-body { background-color: rgba(0, 0, 0, 0); }</style>";
        rml += "</head><body id=\"ph-body\"><div id=\"ph-frame\"><div id=\"ph-guides\"><div id=\"ph-tag\">"
               "<span id=\"ph-icon\">\xF0\x9F\x93\xB8</span>Photo Mode</div>"  // U+1F4F8, a camera
               "<div id=\"ph-view\">" + viewfinder() + "</div>"
               "<div id=\"ph-bar\"><div id=\"ph-keys\"></div></div></div>"
               "<div id=\"ph-flash\"></div><div id=\"ph-toast\"><div id=\"ph-text\"></div></div></div></body></rml>";
        const auto g = (frontend_dir / "photo.rml").generic_u8string();
        std::string source(reinterpret_cast<const char*>(g.data()), g.size());
        std::replace(source.begin(), source.end(), ':', '|');
        doc_ = context.LoadDocumentFromMemory(rml, source);
        if (!doc_)
            return false;
    }
    ui.refresh_pads();
    ui.load_bindings();
    if (Rml::Element* e = doc_->GetElementById("ph-keys"))
        e->SetInnerRML(controls(ui));
    doc_->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    shown_ = fresh_ = true;
    return true;
}

void PhotoGuides::hide() {
    if (doc_)
        doc_->Hide();
    shown_ = false;
}

bool PhotoGuides::update(const State& s) {
    if (!doc_ || (!fresh_ && s == last_))
        return false;
    const auto display = [this](const char* id, bool on, const char* as = "block") {
        if (Rml::Element* e = doc_->GetElementById(id))
            e->SetProperty("display", on ? as : "none");
    };
    display("ph-guides", s.guides);
    display("ph-flash", s.flash > 0);
    display("ph-toast", !s.toast.empty(), "flex");
    if (Rml::Element* e = doc_->GetElementById("ph-flash"))
        e->SetProperty("opacity", std::to_string(static_cast<float>(s.flash) * 0.08f));
    if (Rml::Element* e = doc_->GetElementById("ph-toast"))
        e->SetClass("bad", s.bad);
    if (Rml::Element* e = doc_->GetElementById("ph-text"); e && (fresh_ || s.toast != last_.toast))
        e->SetInnerRML(s.toast);
    if (Rml::Element* e = doc_->GetElementById("ph-frame")) {
        e->SetProperty("left", std::to_string(s.x) + "px");
        e->SetProperty("top", std::to_string(s.y) + "px");
        e->SetProperty("width", std::to_string(s.w) + "px");
        e->SetProperty("height", std::to_string(s.h) + "px");
    }
    last_ = s;
    fresh_ = false;
    return true;
}

}  // namespace dreamcomp::frontend
