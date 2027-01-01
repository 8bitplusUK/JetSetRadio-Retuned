// Edge smoothing of saved pictures (dreamcomp).
#include <cstdint>
#include <vector>

#include "dream/render/edges.h"

#include "doctest.h"

TEST_CASE("edges: flat areas and straight edges stay, a staircase is softened") {
    constexpr std::uint32_t kW = 32, kH = 24, kBlack = 0xFF000000u, kWhite = 0xFFFFFFFFu;
    std::vector<std::uint32_t> flat(kW * kH, 0x80336699u);
    const auto same = dream::render::smooth_edges(flat.data(), kW, kH);
    REQUIRE(same.size() == flat.size());
    for (const auto p : same) CHECK(p == 0xFF336699u);

    std::vector<std::uint32_t> steps(kW * kH);
    for (std::uint32_t y = 0; y < kH; ++y)
        for (std::uint32_t x = 0; x < kW; ++x) steps[y * kW + x] = x > y ? kWhite : kBlack;
    const auto soft = dream::render::smooth_edges(steps.data(), kW, kH);
    unsigned between = 0;
    for (std::uint32_t y = 4; y < 20; ++y)
        for (std::uint32_t x = 0; x < kW; ++x) {
            const std::uint32_t p = soft[y * kW + x];
            CHECK((p >> 24) == 255u);
            CHECK((p & 255u) == (p >> 8 & 255u));  // grey stays grey
            if (p != kWhite && p != kBlack) ++between;
            if (x + 12 < y || x > y + 12) CHECK(p == steps[y * kW + x]);
        }
    CHECK(between >= 16);
}
