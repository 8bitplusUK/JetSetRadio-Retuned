// The word EXPLORE for the garage's sign, in place of INTERNET (owner's request, 2026-12-29). Our own
// letter outlines, drawn block letters with a dark and a bright edge to go with the signs beside it;
// nothing of the game's art is in here. docs/GAME-INTERNALS.md "The Explore sign".
#include "explore_sign.h"

#include <cstdlib>
#include <vector>

namespace {

struct Point {
    float x, y;
};
using Shape = std::vector<Point>;
struct Letter {
    std::vector<Shape> parts, holes;
};

// Each letter fills a square of 21, y downwards.
const std::vector<Letter>& word() {
    static const std::vector<Letter> letters = [] {
        const Letter e{{{{0, 0}, {15, 0}, {21, 6}, {21, 7}, {15, 7}, {15, 14}, {21, 14}, {21, 15}, {15, 21}, {0, 21}}},
                       {{{7, 7}, {15, 7}, {15, 8}, {7, 8}}, {{7, 13}, {15, 13}, {15, 14}, {7, 14}}}};
        const Letter x{{{{0, 4}, {4, 0}, {10.5f, 6}, {17, 0}, {21, 4}, {21, 5}, {15.5f, 10.5f}, {21, 16}, {21, 17},
                         {17, 21}, {10.5f, 15}, {4, 21}, {0, 17}, {0, 16}, {5.5f, 10.5f}, {0, 5}}}, {}};
        const Letter p{{{{0, 0}, {15, 0}, {21, 6}, {21, 9}, {15, 15}, {7, 15}, {0, 22}}}, {{{7, 7}, {14, 7}, {14, 8}, {7, 8}}}};
        const Letter l{{{{0, 0}, {7, 0}, {7, 14}, {21, 14}, {21, 15}, {15, 21}, {0, 21}}}, {}};
        const Letter o{{{{6, 0}, {15, 0}, {21, 6}, {21, 15}, {15, 21}, {6, 21}, {0, 15}, {0, 6}}},
                       {{{7, 7}, {14, 7}, {14, 14}, {7, 14}}}};
        const Letter r{{{{0, 0}, {15, 0}, {21, 6}, {21, 7}, {15, 13}, {21, 21}, {12, 21}, {7, 16}, {7, 21}, {0, 21}}},
                       {{{7, 7}, {14, 7}, {14, 8}, {7, 8}}}};
        return std::vector<Letter>{e, x, p, l, o, r, e};
    }();
    return letters;
}
constexpr float kPitch = 22.0f, kWordWidth = 6.0f * kPitch + 21.0f;
// In the dark edge only: a point up out of the X, and one to the right after the last letter.
const std::vector<Shape>& spikes() {
    static const std::vector<Shape> s{{{38, 0}, {38, -9}, {47, 0}}, {{148, -3}, {166, 12}, {148, 12}},
                                      {{95, 7}, {102, 7}, {102, 14}, {95, 14}}, {{14, 5}, {30, 5}, {30, 16}, {14, 16}}};  // two gaps, kept dark
    return s;
}

bool inside(const Shape& s, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = s.size() - 1; i < s.size(); j = i++)
        if ((s[i].y > y) != (s[j].y > y) && x < (s[j].x - s[i].x) * (y - s[i].y) / (s[j].y - s[i].y) + s[i].x)
            in = !in;
    return in;
}
bool in_any(const std::vector<Shape>& all, float x, float y) {
    for (const Shape& s : all)
        if (inside(s, x, y)) return true;
    return false;
}

struct Box {
    int left, top, right, bottom;  // cleared: where the old word was, right and bottom not included
};
using Mask = std::vector<std::uint8_t>;

// `m` grown by r pixels with cut corners.
Mask grown(const Mask& m, int w, int h, int r) {
    Mask out(m.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int dy = -r; dy <= r && !out[y * w + x]; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    const int px = x + dx, py = y + dy;
                    if (std::abs(dx) + std::abs(dy) <= r + 1 && px >= 0 && py >= 0 && px < w && py < h && m[py * w + px]) {
                        out[y * w + x] = 1;
                        break;
                    }
                }
    return out;
}

constexpr std::uint32_t rgba(std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t a) {
    return r | g << 8 | b << 16 | a << 24;
}

// The word with its letters' top left corner at (x0, y0), `scale` times the outlines' size. The fill
// has the bright edge's colour in the blue sign; the white one has a single grey edge.
void paint(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height, const Box& b, float x0, float y0, float scale,
           std::uint32_t fill, std::uint32_t inner, int inner_width, std::uint32_t outer, int outer_width) {
    if (static_cast<int>(width) < b.right || static_cast<int>(height) < b.bottom) return;
    const int w = b.right - b.left, h = b.bottom - b.top;
    Mask letters(static_cast<std::size_t>(w) * h), edge(letters.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float u = (static_cast<float>(x + b.left) + 0.5f - x0) / scale, v = (static_cast<float>(y + b.top) + 0.5f - y0) / scale;
            for (std::size_t i = 0; i < word().size(); ++i) {
                const float lu = u - kPitch * static_cast<float>(i);
                if (in_any(word()[i].parts, lu, v) && !in_any(word()[i].holes, lu, v)) letters[y * w + x] = 1;
            }
            if (in_any(spikes(), u, v)) edge[y * w + x] = 1;
        }
    const Mask around = grown(letters, w, h, inner_width);
    for (std::size_t i = 0; i < edge.size(); ++i) edge[i] |= around[i];
    const Mask bright = outer_width ? grown(edge, w, h, outer_width) : edge;
    const std::uint32_t none = (outer_width ? outer : inner) & 0x00FFFFFFu;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int i = y * w + x;
            pixels[(y + b.top) * static_cast<int>(width) + x + b.left] =
                letters[i] ? fill : edge[i] ? inner : bright[i] ? outer : none;
        }
}

}  // namespace

void paint_sign_white(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height) {
    constexpr float kScale = 17.5f / 21.0f;
    paint(pixels, width, height, {4, 82, 146, 110}, 75.0f - kWordWidth * kScale / 2.0f, 87.0f, kScale,
          rgba(255, 255, 255, 255), rgba(153, 153, 153, 255), 2, 0, 0);
}
void paint_sign_blue(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height) {
    paint(pixels, width, height, {211, 254, 396, 298}, 300.0f - kWordWidth / 2.0f, 265.0f, 1.0f, rgba(0, 170, 204, 255),
          rgba(17, 34, 68, 255), 3, rgba(0, 170, 204, 255), 2);
}
