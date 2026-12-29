// Pictures for the launcher's import page (dreamcomp docs/FRONTEND.md, "Picture import"): load any
// format Windows can read, fit a piece of it into a frame, write it as the plain JPEG that
// Dreamcast games read.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dreamcomp {

struct Picture {
    unsigned width = 0, height = 0;
    std::vector<std::uint32_t> px;  // r | g << 8 | b << 16 | a << 24, straight alpha, top row first
    bool empty() const noexcept { return px.empty(); }
};

// PNG, JPEG, BMP, GIF (first picture), TIFF, WebP and whatever else has a Windows codec; elsewhere
// PNG only. Turned the way its camera data says; larger than `max_side` is scaled down.
bool load_picture(const std::filesystem::path& path, Picture& out, std::string* error,
                  unsigned max_side = 2048);
bool decode_picture(const std::uint8_t* data, std::size_t size, Picture& out, std::string* error);

// Makes a plain background see-through: from the edges inwards, everything within `tolerance`
// (0 to 255) of the corners' colour.
void cut_background(Picture& p, int tolerance);

struct Placement {
    enum class Fit { Fill, Whole, Stretch } fit = Fit::Fill;
    int zoom = 100;              // percent of the fitted size
    float x = 0.0f, y = 0.0f;    // -100 to 100: 0 centred, the ends put picture and frame edge to edge
};
// The size the picture has in a frame of w x h.
void placed_size(const Picture& p, const Placement& at, unsigned w, unsigned h, float& pw, float& ph);
// The picture in the frame; what it does not reach is see-through.
Picture place(const Picture& p, const Placement& at, unsigned w, unsigned h);

// Baseline JPEG, 4:2:0, standard tables. Alpha is ignored; give fill_hidden() first.
std::vector<std::uint8_t> encode_jpeg(const Picture& p, int quality);
// Gives pixels with alpha under 128 the colour of their neighbours, so the JPEG does not smear
// what was behind them into the picture's edge.
void fill_hidden(Picture& p);

}  // namespace dreamcomp
