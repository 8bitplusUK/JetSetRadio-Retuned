// Edge smoothing on a picture in memory (dreamcomp): what present.frag's smooth_edges does on the graphics card, for
// pictures that are saved rather than shown.
#pragma once

#include <cstdint>
#include <vector>

namespace dream::render {
// RGBA8, red in the low byte; the alpha comes out as 255.
std::vector<std::uint32_t> smooth_edges(const std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
}  // namespace dream::render
