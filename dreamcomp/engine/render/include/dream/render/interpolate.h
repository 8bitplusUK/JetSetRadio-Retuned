// Geometry interpolation between two consecutive display lists (dreamcomp addition).
//
// Dreamcast games transform vertices on the CPU, so a display list holds screen-space geometry and
// no matrices. To draw a frame between two game frames, each strip of the newer frame is paired
// with the same strip of the older one and their vertex positions are blended. Strips carry no
// identity; pairing relies on games emitting their scene in a stable order, which
// docs/INTERPOLATION.md (dreamcomp) measures per game. A strip pairs with one of the same signature
// -- the parameter words (PCW/ISP/TSP/TCW) and vertex count -- in submission order, skipping at most
// `window` unmatched strips on either side (objects appearing, disappearing or clipped differently).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "dream/render/display_list.h"
#include "dream/render/track.h"

namespace dream::render {

struct StripPair {
    std::uint32_t list = 0;  // list index
    std::uint32_t a = 0;     // polygon index in the older frame's list
    std::uint32_t b = 0;     // polygon index in the newer frame's list
};

struct MatchStats {
    std::uint32_t strips_a = 0, strips_b = 0, matched = 0;
    std::uint32_t vertices_b = 0, matched_vertices = 0;
    std::uint32_t tagged_vertices = 0;  // of vertices_b, those whose object is known
};

MatchStats match_frames(const Frame& older, const Frame& newer, unsigned window,
                        std::vector<StripPair>& out);

struct BlendOptions {
    float t = 0.5f;               // 0 = older, 1 = newer
    unsigned window = 8;          // match lookahead
    float max_jump = 64.0f;       // a paired vertex moving further (guest px) is not blended
    float cut_median = 40.0f;     // median movement above this: a camera cut, no blending at all
    // With draw tags (track.h) pairs are certain, so only a real cut looks like one: the picture
    // moved further than this, or less than half of it was there before.
    float tagged_cut_median = 160.0f;
    float tagged_cut_share = 0.5f;
    // The camera itself, where known. Jet Set Radio: at most about 12 units and 11 degrees between
    // pictures in play and demos, cuts from 28 units (2026-12-22, 7100 pictures).
    float cut_turn = 20.0f, cut_travel = 20.0f;
    // A blended picture that shows, over more than this share of the screen, surfaces or shadow
    // that neither neighbour shows there is not used: it would be a flash.
    float strange_share = 0.018f;
    float strange_shadow_share = 0.006f;  // the same for light and shadow, which blend cleanly
    float tagged_cut_jump = 110.0f;  // a cut too: more than that share moved further than this
};

struct BlendStats {
    // Milliseconds since the start: copied, followed, moved, left behind, shadows, compared.
    float step_ms[6]{};
    MatchStats match;
    std::uint32_t blended_strips = 0, jumped_strips = 0;
    float median_motion = 0.0f;
    bool cut = false;
    bool flash = false;                // blended, but turned down by the check against a flash
    bool other_shadows = false;        // the shadow volumes are the older frame's, moved forward
    bool looked_closer = false;        // `strange` counted again against all the neighbours show
    float strange = 0, strange_shadow = 0;  // the shares of the screen it looked at
    TrackStats track;  // when the frames carry draw tags
};

// The nearest solid surface and whether it is in shadow, at the middle of each 16 x 16 square of the
// guest screen. Enough to notice a picture unlike both its neighbours, and quick.
struct Coverage {
    static constexpr int kW = 40, kH = 30;
    struct Point {
        float z = 0;
        float front = 0;         // the same, transparent surfaces included
        std::uint32_t what = 0;  // object and texture
        bool takes_shadow = false, shadow = false;
    };
    std::array<Point, kW * kH> at;
};
struct FineCoverage {  // the same without shadow, at the middle of each 4 x 4 square
    std::vector<Coverage::Point> at;
};
void cover(const Frame& f, Coverage& out);
// The share of the squares of `mid` whose surface neither frame shows anywhere near there (slower, finer).
float closer(const Frame& a, const Coverage& mid, const Frame& b, const Coverage& ca, const Coverage& cb,
             int reach = 2);
// Shares of the squares where `mid` shows a depth or surface, or shadow, found near there in neither.
// `reach`: how many squares away still counts as near, for movement between the pictures.
void compare(const Coverage& a, const Coverage& mid, const Coverage& b, float& surface, float& shadow,
             int reach = 2);

// `out` becomes `newer` with every paired, plausibly moving strip's positions (x, y and 1/w)
// blended towards `older`. Texture coordinates and colours come from `newer`. Returns false (and
// leaves `out` equal to `newer`) on a camera cut. `pairs` is scratch storage, kept by the caller.
bool blend_frames(const Frame& older, const Frame& newer, const BlendOptions& opt,
                  std::vector<StripPair>& pairs, Frame& out, BlendStats& stats);

}  // namespace dream::render
