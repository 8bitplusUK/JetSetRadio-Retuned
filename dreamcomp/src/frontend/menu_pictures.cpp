// The picture import page (docs/FRONTEND.md "Picture import"; PortInfo::pictures): choose or drop
// a picture, a size, what part of it to use, save it to the memory card; and the list of what is
// on the card, with Remove. In the launcher only: a running game would write its own copy of the
// card over the change.
#include "menu_ui.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "dream/render/png.h"
#include "dreamcomp/port.h"
#include "dreamcomp/settings.h"
#include "frontend_common.h"

namespace dreamcomp::frontend {

namespace {
#ifdef _WIN32
constexpr const char* kFormats = "PNG, JPEG, BMP, GIF, WebP or TIFF, any size. You can also drop a file onto this window.";
#else
constexpr const char* kFormats = "PNG, JPEG, BMP or GIF, any size. You can also drop a file onto this window.";
#endif

constexpr const char* kView = "mem-view.png";
constexpr int kZoomMin = 50, kZoomMax = 400;

std::string esc(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string upper_first(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z')
        s[0] = static_cast<char>(s[0] - 32);
    return s;
}

std::string blocks(unsigned n) { return std::to_string(n) + (n == 1 ? " block" : " blocks"); }

std::string thumb(std::size_t i) { return "mem-card-" + std::to_string(i) + ".png"; }

// Forgets the drawn texture of a memory file. RmlUi knows it by its full path.
void forget(const std::string& name) {
    for (const auto& s : Rml::GetTextureSourceList())
        if (s.size() >= name.size() && s.compare(s.size() - name.size(), name.size(), name) == 0)
            Rml::ReleaseTexture(s);
}

// Hidden pixels as `hidden` paints them: the page shows what the game will show, a pixel is there
// or it is not.
template <class F>
void publish(const std::string& name, const Picture& p, F hidden) {
    std::vector<std::uint32_t> px(p.px.size());
    for (std::size_t i = 0; i < px.size(); ++i)
        px[i] = p.px[i] >> 24 >= 128 ? p.px[i] | 0xFF000000u : hidden(static_cast<unsigned>(i) % p.width, static_cast<unsigned>(i) / p.width);
    memory_files()[name] = dream::render::png::encode(px.data(), p.width, p.height);
}

}  // namespace

void MenuUi::open_pictures() {
    if (mode_ != Mode::Pregame || !cfg_.port || !cfg_.port->pictures)
        return;
    open_panel();
    pic_.open = true;
    pic_.manage = false;
    pic_card();
    pic_changed();
}

void MenuUi::pic_card() {
    pic_.items.clear();
    pic_.free = 0;
    pic_.card_error.clear();
    CardImage card;
    if (!card.open(cfg_.card, &pic_.card_error))
        return;
    pic_.items = cfg_.port->pictures->list(card);
    pic_.free = card.free_blocks();
    for (std::size_t i = 0; i < pic_.items.size(); ++i) {
        publish(thumb(i), pic_.items[i].picture, [](unsigned, unsigned) { return 0u; });
        forget(thumb(i));
    }
    dirty_ = true;
}

void MenuUi::pic_changed() {
    dirty_ = true;
    if (pic_.source.empty())
        return;
    const PictureImport& in = *cfg_.port->pictures;
    const auto& z = in.sizes[pic_.size];
    pic_.shown = place(pic_.background ? pic_.cut : pic_.source, pic_.at, z.width, z.height);
    // A chequered ground, as paint programs show see-through parts.
    publish(kView, pic_.shown, [](unsigned x, unsigned y) { return (x / 8 + y / 8) & 1 ? 0xFF4A443Fu : 0xFF5E5751u; });
    pic_.file = in.make(pic_.size, pic_.shown, pic_.name);
}

void MenuUi::picture_picked(const std::string& path) {
    pic_.dialog = false;
    dirty_ = true;
    if (path.empty() || !pic_.open)
        return;
    std::filesystem::path file;
    Picture p;
    std::string why;
    bool ok = false;
    try {  // a name that is not UTF-8, a picture too large for the memory
        file = std::filesystem::u8path(path);
        ok = load_picture(file, p, &why);
    } catch (const std::exception&) {
        why = "it cannot be read";
    }
    if (!ok) {
        modal_open_ = true;
        modal_ = {"Cannot use this file", (file.empty() ? std::string("This file") : u8_path(file.filename())) + ": " + why + ".", ""};
        want_focus_ = "modal-ok";
        std::printf("launcher: picture refused: %s\n", why.c_str());
        return;
    }
    std::printf("launcher: picture %ux%u\n", p.width, p.height);
    if (const std::string dir = u8_path(file.parent_path()); cfg_.settings->get("picture_folder") != dir) {
        cfg_.settings->set("picture_folder", dir);
        cfg_.settings->save();
    }
    pic_.source = std::move(p);
    pic_.cut = {};
    pic_.name = u8_path(file.stem());
    pic_.at = {};
    // One drawn on nothing is meant to be seen whole; anything else fills the frame.
    const auto& px = pic_.source.px;
    if (px.front() >> 24 < 128 && px.back() >> 24 < 128)
        pic_.at.fit = Placement::Fit::Whole;
    pic_.background = 0;
    pic_.manage = false;
    want_focus_ = "r-pic-size";
    pic_changed();
}

void MenuUi::picture_dropped(const std::string& path) {
    if (modal_open_ || pic_.dialog || !cfg_.port || !cfg_.port->pictures)
        return;
    if (!pic_.open || !panel_)
        open_pictures();
    picture_picked(path);
}

// ---- the page -------------------------------------------------------------------------------------

std::string MenuUi::pic_slider(const std::string& key, const std::string& name, float share, const std::string& label,
                               const std::string& help) {
    const std::string id = "r-" + key;
    descs_[id] = {name, help, true};
    char fill[16];
    std::snprintf(fill, sizeof fill, "%.1f", std::clamp(share, 0.0f, 1.0f) * 100.0f);
    return "<div id=\"" + id + "\" class=\"prow focusable\" act=\"slider:" + key + "\"><div class=\"plabel\">" + esc(name) +
           "</div><div class=\"pvalue\"><div class=\"slider\" id=\"" + key +
           "-slider\"><div class=\"track\"><div class=\"fill\" style=\"width: " + fill +
           "%;\"></div></div></div><span class=\"slider-val\">" + label + "</span></div><span class=\"pend\"></span></div>";
}

std::string MenuUi::page_pictures() {
    descs_.clear();
    radios_.clear();
    const PictureImport& in = *cfg_.port->pictures;
    const std::string one = in.one;
    const bool have = !pic_.source.empty();
    std::string s = std::string("<div id=\"shade\"></div><div id=\"panel\" class=\"console pictures") + (action_ ? " action" : "") +
                    (pic_.manage ? " manage" : "") + "\"><div id=\"chead\"><div id=\"ctitle\">" + esc(title()) +
                    "</div><div id=\"cheading\">" + esc(pic_.manage ? "On the memory card" : in.label) +
                    "</div></div><div id=\"cbody\"><div id=\"pmain\"><div id=\"prows\">";

    if (pic_.manage) {
        bool any = false;
        for (std::size_t i = 0; i < pic_.items.size(); ++i) {
            const auto& it = pic_.items[i];
            const auto& z = in.sizes[it.size];
            const std::string id = "r-pic-" + it.file;
            descs_[id] = {it.name, it.own ? "Made in the game. The game itself replaces it when you save a new one of this size."
                                          : "Takes this " + one + " off the memory card and frees " + blocks(it.blocks) + ".", true};
            s += "<div id=\"" + id + "\" class=\"prow item" + (it.own ? "" : " focusable") + "\" act=\"" +
                 (it.own ? "" : "pic-ask:" + it.file) + "\"><div class=\"tbox\"><img class=\"tpic\" src=\"" + thumb(i) + "\" style=\"width: " +
                 std::to_string(z.width * 44 / z.height) + "dp;\"/></div><div class=\"tname\">" + esc(it.name) + "</div><div class=\"tinfo\">" +
                 esc(z.name) + ", " + blocks(it.blocks) + "</div>" +
                 (it.own ? "<span class=\"tnone\"></span>" : "<span class=\"inline-button\">Remove</span>") + "<span class=\"pend\"></span></div>";
            any = true;
        }
        if (!any)
            s += "<div class=\"pnote\">" + (pic_.card_error.empty() ? "Nothing has been saved here yet." : "The memory card cannot be used: " + esc(pic_.card_error) + ".") + "</div>";
    } else {
        s += row_button("r-pic-choose", "pic-choose", "Picture", have ? "Choose another" : "Choose a file",
                        kFormats);
        std::vector<Choice> sizes;
        for (std::size_t i = 0; i < in.sizes.size(); ++i)
            sizes.push_back({std::to_string(i), in.sizes[i].name});
        s += row_radio("pic-size", "Size", sizes, std::to_string(pic_.size),
                       "The game has a different " + one + " for each size of tag spot. You can save the same picture in every size.", true);
        s += row_radio("pic-fit", "Fit", {{"0", "Fill, crop the rest"}, {"1", "Whole picture"}, {"2", "Stretch"}},
                       std::to_string(static_cast<int>(pic_.at.fit)),
                       "<b>Fill</b> covers the whole frame and cuts off what does not fit. <b>Whole picture</b> leaves see-through "
                       "space beside it. <b>Stretch</b> changes its proportions.", true);
        s += pic_slider("pic-zoom", "Zoom", static_cast<float>(pic_.at.zoom - kZoomMin) / (kZoomMax - kZoomMin),
                        std::to_string(pic_.at.zoom) + " %", "Enlarge the picture to crop it more closely. The mouse wheel over the preview does the same.");
        s += pic_slider("pic-x", "Left / right", (pic_.at.x + 100.0f) / 200.0f, std::to_string(std::lround(pic_.at.x)),
                        "Moves the picture in the frame. You can also drag it in the preview.");
        s += pic_slider("pic-y", "Up / down", (pic_.at.y + 100.0f) / 200.0f, std::to_string(std::lround(pic_.at.y)),
                        "Moves the picture in the frame. You can also drag it in the preview.");
        s += row_radio("pic-back", "Background", {{"0", "Keep"}, {"12", "Remove, exact colour"}, {"40", "Remove, similar"}, {"80", "Remove, wide range"}},
                       std::to_string(pic_.background),
                       "Makes a plain background see-through, from the edges inwards. A PNG that already has see-through parts "
                       "keeps them.", true);
        const std::size_t n = static_cast<std::size_t>(std::count_if(pic_.items.begin(), pic_.items.end(), [](const auto& i) { return !i.own; }));
        s += row_button("r-pic-card", "pic-manage", "Memory card", n == 0 ? "Show" : "Show " + std::to_string(n) + " saved",
                        "What is on the memory card, and removing it.");
        s += row_button("r-pic-folder", "pic-folder", "Card folder", "Open",
                        "Opens the folder with the memory card file (<b>" + esc(cfg_.card.filename().string()) + "</b>), to copy or back it up. "
                        "The copies made before each change are in <b>card-backups</b> there.");
    }
    s += "</div><div id=\"pdesc\"><div id=\"pdesc-title\"></div><div id=\"pdesc-text\"></div><div id=\"pdesc-note\"></div></div></div>";

    if (!pic_.manage) {
        // Shown as large as the column allows, whole steps of the real pixels.
        const auto& z = in.sizes[pic_.size];
        const unsigned k = std::max(1u, std::min(512u / z.width, 256u / z.height));
        const std::string box = "width: " + std::to_string(z.width * k) + "dp; height: " + std::to_string(z.height * k) + "dp;";
        s += "<div id=\"paside\"><div id=\"g-frame\">";
        if (have) {
            forget(kView);
            s += "<div id=\"g-view\" style=\"" + box + "\"><img id=\"g-img\" src=\"" + std::string(kView) + "\" style=\"" + box + "\"/></div>";
        } else {
            s += "<div id=\"g-view\" class=\"none\" style=\"" + box + "\"><div id=\"g-none\">Drop a picture here</div></div>";
        }
        s += "</div><div id=\"g-info\">";
        if (have)
            s += "<div class=\"cline\"><b>" + esc(pic_.name) + "</b></div><div class=\"cline\">" + std::to_string(z.width) + " x " + std::to_string(z.height) +
                 " pixels, " + blocks(static_cast<unsigned>((pic_.file.size() + CardImage::kBlock - 1) / CardImage::kBlock)) +
                 ". Chequered parts are see-through.</div>";
        s += "<div class=\"cline\">" + (pic_.card_error.empty() ? "Memory card: " + blocks(pic_.free) + " free."
                                                                 : "The memory card cannot be used: " + esc(pic_.card_error) + ".") + "</div></div></div>";
    }
    s += "</div><div id=\"pfoot\"><div id=\"phints\">";
    const auto g = [](const char* c) { return std::string("<span class=\"glyph\">") + c + "</span>"; };
    const auto t = [](const char* c) { return std::string("<span class=\"hint-text\">") + c + "</span>"; };
    s += pads_.empty() ? g("\xE2\x90\xAE") + t("Confirm") + g("\xE2\x90\xAF") + t("Back") : g("\xE2\x86\xA7") + t("Confirm") + g("\xE2\x86\xA6") + t("Back");
    s += "</div><div id=\"pending\">" + (toast_.empty() ? pic_.manage ? blocks(pic_.free) + " free" : std::string() : esc(toast_)) + "</div>";
    if (!pic_.manage && have)
        s += "<div id=\"p-save\" class=\"button pquit focusable\" act=\"pic-save\">Save to card</div>";
    return s + "<div id=\"p-close\" class=\"button focusable\" act=\"" + (pic_.manage ? "pic-back" : "close") + "\">Back</div></div></div>";
}

// ---- what the player does ---------------------------------------------------------------------------

bool MenuUi::pic_select(const std::string& key, const std::string& value) {
    const int v = std::atoi(value.c_str());
    if (key == "pic-size") {
        pic_.size = static_cast<unsigned>(std::clamp(v, 0, static_cast<int>(cfg_.port->pictures->sizes.size()) - 1));
        pic_.at.x = pic_.at.y = 0.0f;
    } else if (key == "pic-fit") {
        pic_.at = {};
        pic_.at.fit = static_cast<Placement::Fit>(std::clamp(v, 0, 2));
    } else if (key == "pic-back") {
        pic_.background = v;
        if (v && !pic_.source.empty()) {
            pic_.cut = pic_.source;
            cut_background(pic_.cut, v);
        }
    } else {
        return false;
    }
    pic_changed();
    return true;
}

bool MenuUi::pic_adjust(const std::string& key, int step) {
    if (key == "pic-zoom")
        pic_.at.zoom = std::clamp(pic_.at.zoom + step * 5, kZoomMin, kZoomMax);
    else if (key == "pic-x")
        pic_.at.x = std::clamp(std::round(pic_.at.x) + static_cast<float>(step * 5), -100.0f, 100.0f);
    else if (key == "pic-y")
        pic_.at.y = std::clamp(std::round(pic_.at.y) + static_cast<float>(step * 5), -100.0f, 100.0f);
    else
        return false;
    pic_changed();
    return true;
}

bool MenuUi::pic_slide(const std::string& key, float share) {
    if (share < 0.0f) {  // Enter / A: back to the middle
        if (key == "pic-zoom")
            pic_.at.zoom = 100;
        else
            (key == "pic-x" ? pic_.at.x : pic_.at.y) = 0.0f;
    } else if (key == "pic-zoom") {
        pic_.at.zoom = kZoomMin + static_cast<int>(std::lround(share * (kZoomMax - kZoomMin) / 5.0f)) * 5;
    } else {
        (key == "pic-x" ? pic_.at.x : pic_.at.y) = std::round(share * 40.0f) * 5.0f - 100.0f;
    }
    pic_changed();
    return true;
}

// By `dx`, `dy` of the frame's own pixels.
void MenuUi::pic_move(float dx, float dy) {
    const auto& z = cfg_.port->pictures->sizes[pic_.size];
    float pw = 0, ph = 0;
    placed_size(pic_.source, pic_.at, z.width, z.height, pw, ph);
    const auto move = [](float& at, float d, float room) {
        if (room > 0.25f)
            at = std::clamp(at + d / room * 100.0f, -100.0f, 100.0f);
    };
    move(pic_.at.x, dx, std::fabs(static_cast<float>(z.width) - pw) * 0.5f);
    move(pic_.at.y, dy, std::fabs(static_cast<float>(z.height) - ph) * 0.5f);
    pic_changed();
}

bool MenuUi::pic_mouse(const SDL_Event& ev, float x, float y) {
    if (!pic_.open || !panel_ || modal_open_ || pic_.manage || pic_.source.empty()) {
        pic_.drag = false;
        return false;
    }
    Rml::Element* view = element("g-view");
    if (!view)
        return false;
    const Rml::Vector2f at = view->GetAbsoluteOffset(Rml::BoxArea::Border), size = view->GetBox().GetSize(Rml::BoxArea::Border);
    const auto over = [&] { return pic_.drag_x >= at.x && pic_.drag_y >= at.y && pic_.drag_x < at.x + size.x && pic_.drag_y < at.y + size.y; };
    if (ev.type == SDL_EVENT_MOUSE_MOTION) {
        const float dx = x - pic_.drag_x, dy = y - pic_.drag_y;
        pic_.drag_x = x;
        pic_.drag_y = y;
        if (!pic_.drag)
            return false;
        const float k = static_cast<float>(cfg_.port->pictures->sizes[pic_.size].width) / std::max(1.0f, size.x);
        pic_move(dx * k, dy * k);
        return true;
    }
    if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        const bool was = pic_.drag;
        pic_.drag = false;
        return was;
    }
    if (!over())
        return false;
    if (ev.type == SDL_EVENT_MOUSE_WHEEL)
        return pic_adjust("pic-zoom", ev.wheel.y > 0 ? 1 : -1);
    pic_.drag = ev.button.button == SDL_BUTTON_LEFT;
    return pic_.drag;
}

void MenuUi::pic_save() {
    const PictureImport& in = *cfg_.port->pictures;
    CardImage card;  // read again: the game may have saved since the page opened
    std::string why;
    bool ok = card.open(cfg_.card, &why);
    if (!ok)
        why = "The memory card cannot be used: " + why + ".";
    ok = ok && in.add(card, pic_.size, pic_.file, &why);
    if (ok && !card.write(cfg_.card, cfg_.card.parent_path() / "card-backups", &why)) {
        ok = false;
        why = "Nothing was saved: " + why + ".";
    }
    modal_open_ = true;
    modal_ = ok ? Modal{"Saved to the memory card", in.saved, ""} : Modal{"Not saved", why, ""};
    want_focus_ = "modal-ok";
    std::printf("launcher: picture %s\n", ok ? "saved" : ("not saved: " + why).c_str());
    pic_card();
}

bool MenuUi::pic_act(const std::string& kind, const std::string& arg) {
    if (kind == "pic-choose") {
        if (!pic_.dialog && host_.pick_picture) {
            pic_.dialog = true;
            host_.pick_picture();
        }
    } else if (kind == "pic-save") {
        if (!pic_.source.empty())
            pic_save();
    } else if (kind == "pic-folder") {
        open_folder(cfg_.card.parent_path());
    } else if (kind == "pic-manage") {
        pic_.manage = true;
        focus_first_ = true;
        pic_card();
    } else if (kind == "pic-back") {
        back();
    } else if (kind == "pic-ask") {
        for (const auto& it : pic_.items)
            if (it.file == arg) {
                pic_.removing = arg;
                modal_open_ = true;
                modal_ = {"Remove " + it.name + "?", upper_first(std::string("the ")) + cfg_.port->pictures->one +
                          " is taken off the memory card. Your progress in the game is not touched.", ""};
                modal_.yes = "Remove";
                modal_.act = "pic-remove";
                want_focus_ = "modal-cancel";
                dirty_ = true;
            }
    } else if (kind == "pic-remove") {
        CardImage card;
        std::string why;
        const bool ok = card.open(cfg_.card, &why) && card.remove(pic_.removing) &&
                        card.write(cfg_.card, cfg_.card.parent_path() / "card-backups", &why);
        std::printf("launcher: picture %s %s\n", pic_.removing.c_str(), ok ? "removed" : "not removed");
        modal_open_ = !ok;
        if (!ok)
            modal_ = {"Not removed", "The card was not changed: " + (why.empty() ? std::string("the file is gone") : why) + ".", ""};
        focus_first_ = true;
        pic_card();
    } else {
        return false;
    }
    dirty_ = true;
    return true;
}

}  // namespace dreamcomp::frontend
