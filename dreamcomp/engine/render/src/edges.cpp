#include "dream/render/edges.h"

#include <algorithm>
#include <cmath>

namespace dream::render {
namespace {
struct Rgb {
    float r = 0, g = 0, b = 0;
};
Rgb operator+(Rgb a, Rgb b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
Rgb operator*(Rgb a, float s) { return {a.r * s, a.g * s, a.b * s}; }
float brightness(Rgb c) { return c.r * 0.299f + c.g * 0.587f + c.b * 0.114f; }
}  // namespace

// Kept line by line as in engine/render/shaders/present.frag.
std::vector<std::uint32_t> smooth_edges(const std::uint32_t* pixels, std::uint32_t width, std::uint32_t height) {
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    std::vector<std::uint32_t> out(static_cast<std::size_t>(width) * height);
    const auto pixel = [&](int x, int y) {
        const std::uint32_t p = pixels[static_cast<std::size_t>(std::clamp(y, 0, h - 1)) * width +
                                       static_cast<std::size_t>(std::clamp(x, 0, w - 1))];
        constexpr float s = 1.0f / 255.0f;
        return Rgb{static_cast<float>(p & 255u) * s, static_cast<float>(p >> 8 & 255u) * s,
                   static_cast<float>(p >> 16 & 255u) * s};
    };
    const auto between = [&](float x, float y) {
        const float qx = x - 0.5f, qy = y - 0.5f, ix = std::floor(qx), iy = std::floor(qy), fx = qx - ix, fy = qy - iy;
        const int i = static_cast<int>(ix), j = static_cast<int>(iy);
        return (pixel(i, j) * (1 - fx) + pixel(i + 1, j) * fx) * (1 - fy) +
               (pixel(i, j + 1) * (1 - fx) + pixel(i + 1, j + 1) * fx) * fy;
    };
    const auto smooth = [&](int px, int py) {
        const Rgb here = pixel(px, py);
        const float x = static_cast<float>(px) + 0.5f, y = static_cast<float>(py) + 0.5f, m = brightness(here);
        const float nw = brightness(between(x - 0.5f, y - 0.5f)), ne = brightness(between(x + 0.5f, y - 0.5f));
        const float sw = brightness(between(x - 0.5f, y + 0.5f)), se = brightness(between(x + 0.5f, y + 0.5f));
        const float lo = std::min({m, nw, ne, sw, se}), hi = std::max({m, nw, ne, sw, se});
        if (hi - lo < std::max(0.04f, hi * 0.1f)) return here;
        float dx = -((nw + ne) - (sw + se)), dy = (nw + sw) - (ne + se);
        const float least = std::max((nw + ne + sw + se) * 0.03125f, 0.0078125f);
        const float by = 1.0f / (std::min(std::fabs(dx), std::fabs(dy)) + least);
        dx = std::clamp(dx * by, -8.0f, 8.0f), dy = std::clamp(dy * by, -8.0f, 8.0f);
        const auto pair = [&](float t) { return between(x - dx * t, y - dy * t) + between(x + dx * t, y + dy * t); };
        const Rgb close = pair(1.0f / 6.0f) * 0.5f, wide = close * 0.5f + pair(0.5f) * 0.25f;
        const float b = brightness(wide);
        return b < lo || b > hi ? close : wide;
    };
    const auto byte = [](float v) { return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Rgb c = smooth(x, y);
            out[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] =
                byte(c.r) | byte(c.g) << 8 | byte(c.b) << 16 | 0xFF000000u;
        }
    return out;
}

}  // namespace dream::render
