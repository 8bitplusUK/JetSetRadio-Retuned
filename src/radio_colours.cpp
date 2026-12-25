// Colours for the garage's music player (owner's request, 2026-12-23). The game draws a radio in
// greys: one 1024x1024 picture, 640x478 of it used, and a 128x128 tuning dial. This file holds
// only our own outlines and colours; the shading is the brightness of the player's own picture,
// so nothing of the game's art is in here. docs/GAME-INTERNALS.md "Music player".
#include "radio_colours.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace {

struct Rgb {
    float r, g, b;
};
using Shape = std::vector<std::pair<float, float>>;

// Pixels of `shapes` whose grey is within low..high get `colour`, as bright as grey / full.
struct Layer {
    std::vector<Shape> shapes;
    float low, high, full;
    Rgb colour;
};

constexpr Rgb kOrange{255, 112, 30}, kYellow{255, 205, 40}, kTeal{38, 176, 170}, kRed{226, 52, 60};
constexpr Rgb kWhite{255, 255, 255};
constexpr std::uint32_t kPictureWidth = 640, kPictureHeight = 478;

Shape knob(float x) {  // the shaft, then its round face
    return {{x - 7, 233}, {x + 8, 231}, {x + 24, 245}, {x - 8, 260}};
}
Shape knob_face(float x) {
    Shape s;
    for (int i = 0; i < 32; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / 32.0f;
        s.push_back({x + 12.0f + 12.5f * std::cos(a), 251.0f + 12.5f * std::sin(a)});
    }
    return s;
}

const std::vector<Layer>& radio_layers() {
    static const std::vector<Layer> layers = [] {
        const Shape all{{0, 0}, {640, 0}, {640, 478}, {0, 478}};
        const Shape top{{65, 48}, {89, 103}, {186, 84}, {447, 112}, {586, 101}, {608, 87}, {560, 30}, {300, 30}};
        const Shape band{{89, 103},  {186, 84},  {447, 112}, {586, 101}, {571, 205},
                         {375, 214}, {158, 204}, {65, 215},  {54, 186}};
        const Shape front{{65, 215},  {158, 204}, {375, 214}, {571, 205}, {564, 282},
                          {579, 440}, {375, 421}, {72, 427},  {82, 320},  {87, 278}};
        const std::vector<Shape> bolts{
            {{78, 54}, {107, 75}, {93, 74}, {108, 103}, {113, 99}, {134, 101}, {111, 86}, {129, 84}},
            {{548, 117}, {568, 76}, {563, 97}, {595, 41}, {566, 93}, {568, 98}, {553, 123}, {563, 105}, {562, 95}},
            {{30, 308}, {95, 297}, {75, 308}, {104, 308}, {77, 310}, {82, 320}, {55, 310}, {66, 308}, {56, 301}},
            {{564, 284}, {588, 291}, {585, 280}, {618, 293}, {596, 291}, {602, 299}, {575, 299}, {583, 294}},
            {{175, 400}, {158, 424}, {168, 424}, {158, 437}, {188, 414}, {176, 411}, {190, 396}},
            {{291, 400}, {288, 421}, {293, 421}, {289, 442}, {305, 403}, {299, 406}, {303, 390}},
            {{421, 389}, {442, 416}, {420, 410}, {434, 425}, {457, 443}, {446, 424}, {458, 424}, {439, 397}}};
        const std::vector<Shape> aerial{
            {{60, 28}, {180, 28}, {181, 60}, {118, 46}, {66, 48}},
            {{170, 30}, {505, 30}, {545, 60}, {541, 86}, {515, 86}, {514, 68}, {500, 46}, {440, 58}, {360, 46},
             {216, 56}, {170, 56}}};
        const Shape switches{{424, 52}, {470, 48}, {488, 50}, {496, 96}, {418, 98}};
        const Shape switch_feet{{418, 82}, {498, 78}, {498, 98}, {418, 98}};
        const Shape speaker{{118, 214}, {338, 214}, {338, 418}, {118, 418}};
        const Shape name{{98, 107}, {219, 107}, {219, 126}, {98, 126}};
        const Shape heart{{452, 220}, {482, 220}, {484, 244}, {476, 258}, {466, 258}, {454, 244}};
        const Shape flames{{478, 240}, {500, 228}, {548, 240}, {540, 268}, {500, 284}, {484, 262}};
        const Shape sticker{{76, 214}, {118, 214}, {118, 272}, {76, 272}};
        const Shape sticker_sign{{76, 214}, {118, 214}, {118, 272}, {104, 250}, {76, 250}};
        const Shape scrawl{{343, 340}, {425, 340}, {425, 410}, {343, 410}};
        const Shape tune{{480, 408}, {542, 408}, {542, 424}, {480, 424}};
        return std::vector<Layer>{
            {{all}, 40, 91, 75, {44, 40, 74}},  // behind the radio, and its thin lines
            {{all}, 92, 255, 195, kOrange},     // the sides
            {{top}, 92, 255, 195, kRed},
            {{band}, 92, 255, 195, kYellow},
            {{front}, 92, 255, 195, kTeal},
            {bolts, 92, 255, 195, {255, 244, 120}},
            {aerial, 100, 170, 157, {196, 206, 226}},
            {{switches}, 206, 255, 222, kWhite},
            {{switch_feet}, 100, 185, 175, {120, 40, 70}},
            {{speaker}, 92, 172, 195, {14, 74, 92}},
            {{knob(351), knob_face(351)}, 200, 255, 203, {120, 220, 255}},
            {{knob(382), knob_face(382)}, 200, 255, 203, {255, 150, 190}},
            {{knob(413), knob_face(413)}, 200, 255, 203, {170, 240, 110}},
            {{name}, 206, 255, 255, kWhite},
            {{flames}, 76, 184, 116, {255, 120, 20}},
            {{flames}, 30, 75, 60, {120, 10, 20}},
            {{heart}, 100, 184, 157, {255, 84, 140}},
            {{heart}, 0, 99, 60, {110, 10, 50}},
            {{flames}, 206, 255, 255, kWhite},
            {{heart}, 206, 255, 255, kWhite},
            {{sticker}, 201, 255, 235, {255, 240, 250}},
            {{sticker_sign}, 92, 186, 170, {230, 60, 120}},
            {{scrawl}, 92, 188, 195, {255, 214, 60}},
            {{tune}, 0, 120, 255, {20, 20, 20}},
        };
    }();
    return layers;
}

bool inside(const Shape& s, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = s.size() - 1; i < s.size(); j = i++)
        if ((s[i].second > y) != (s[j].second > y) &&
            x < (s[j].first - s[i].first) * (y - s[i].second) / (s[j].second - s[i].second) + s[i].first)
            in = !in;
    return in;
}

float grey(std::uint32_t p) {
    return 0.299f * static_cast<float>(p & 0xFFu) + 0.587f * static_cast<float>(p >> 8 & 0xFFu) +
           0.114f * static_cast<float>(p >> 16 & 0xFFu);
}
std::uint32_t shaded(Rgb c, float light, std::uint32_t alpha) {
    const auto part = [&](float v) { return static_cast<std::uint32_t>(std::clamp(v * light, 0.0f, 255.0f)); };
    return part(c.r) | part(c.g) << 8 | part(c.b) << 16 | (alpha & 0xFF000000u);
}

}  // namespace

void paint_radio(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height) {
    const std::uint32_t w = std::min(width, kPictureWidth), h = std::min(height, kPictureHeight);
    std::vector<float> greys(static_cast<std::size_t>(w) * h);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x)
            greys[static_cast<std::size_t>(y) * w + x] = grey(pixels[static_cast<std::size_t>(y) * width + x]);
    for (const Layer& l : radio_layers())
        for (const Shape& s : l.shapes) {
            float x0 = 1e9f, y0 = 1e9f, x1 = 0, y1 = 0;
            for (const auto& [px, py] : s) {
                x0 = std::min(x0, px), y0 = std::min(y0, py);
                x1 = std::max(x1, px), y1 = std::max(y1, py);
            }
            const auto xe = std::min(w, static_cast<std::uint32_t>(x1) + 1u);
            const auto ye = std::min(h, static_cast<std::uint32_t>(y1) + 1u);
            for (auto y = static_cast<std::uint32_t>(std::max(y0, 0.0f)); y < ye; ++y)
                for (auto x = static_cast<std::uint32_t>(std::max(x0, 0.0f)); x < xe; ++x) {
                    // The song title's display keeps its own dark lines.
                    if (x >= 96 && x < 544 && y >= 128 && y < 192)
                        continue;
                    const float g = greys[static_cast<std::size_t>(y) * w + x];
                    std::uint32_t& p = pixels[static_cast<std::size_t>(y) * width + x];
                    if (g >= l.low && g < l.high + 1.0f &&
                        inside(s, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f))
                        p = shaded(l.colour, std::min(1.12f, g / l.full), p);
                }
        }
}

void paint_radio_dial(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height) {
    const float cx = static_cast<float>(width) * 0.5f, cy = static_cast<float>(height) * 0.5f;
    for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint32_t& p = pixels[static_cast<std::size_t>(y) * width + x];
            const float r = std::hypot(static_cast<float>(x) + 0.5f - cx, static_cast<float>(y) + 0.5f - cy);
            p = shaded(r < 0.75f * cx ? kYellow : kOrange, grey(p) / 187.0f, p);
        }
}
