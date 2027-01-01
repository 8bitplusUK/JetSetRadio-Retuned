// Vertex tracking between two tagged display lists (dreamcomp).
//
// With draw tags (runtime pvr/draw_tags.h) every strip names the object and model that drew it.
// Where the port also hands over a model's transformed vertices, vertex n is vertex n in both
// frames and nothing is guessed; the rest applies to what is left. Inside one such group strips pair in order by material, vertex count, texture coordinates and edge
// lengths. Vertices of strips that did not pair follow the motion fitted to the paired ones when the
// model is rigid; otherwise they take over the old position of a paired vertex at the same place, or
// move with the nearest ones. The result says, for each vertex of the newer frame, where
// it was in the older one. docs/INTERPOLATION.md in dreamcomp.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "dream/render/display_list.h"

namespace dream::render {

enum class Track : std::uint8_t { None, Point, Strip, Rigid, Shared, Near };

struct TrackedVertex {
    float x = 0, y = 0, z = 0;  // position in the older frame
    Track how = Track::None;    // None: not in the older frame, drawn where it is now
};

struct TrackStats {
    std::uint32_t vertices = 0, tagged = 0;
    std::uint32_t point = 0;  // tracked by vertex number
    std::uint32_t strip = 0, rigid = 0, shared = 0, near_ = 0;  // tracked, by method
    // The camera between the two frames, when enough of the scenery says so (`camera`): how far it
    // turned, in degrees, and moved, in the game's own units.
    bool camera = false;
    float turn = 0, travel = 0;
    float unmoved = 0;  // after a jump: the share of the models' points that are exactly where they were
    // The same as a map from a point seen now to where the older camera saw it (rows x, y,
    // distance; x and y are screen position times distance over the focal length).
    double back[3][4] = {};
    std::uint32_t jumped = 0, lost = 0;              // not tracked: object jumped, or no partner
};

constexpr float kObjectJump = 200.0f;  // an object whose median vertex moved further jumped (px)

bool has_tags(const Frame& f);
void track_vertices(const Frame& older, const Frame& newer, std::vector<TrackedVertex>& out,
                    TrackStats& stats);
// Moves `newer` to the point t (0 = older, 1 = newer) between the two, in perspective.
void blend_vertex(const TrackedVertex& older, Vertex& newer, float t);
// The same for a whole frame, a copy of the newer one. Strips that reach behind the camera half
// way are cut at it, as the game cuts its own.
void blend_tracked(Frame& newer, const std::vector<TrackedVertex>& older, float t);
// Shadow volumes: the newer frame's, seen from half way with the scenery they fall on. Left where
// they were, a wall could be inside a shadow for one picture. Volumes of a known draw follow its
// points, so that the shadow of something that moves goes with it. `f` holds a copy of `now`'s.
void blend_modifiers(Frame& f, const Frame& now, const Frame& before, const TrackStats& stats, float t);

}  // namespace dream::render
