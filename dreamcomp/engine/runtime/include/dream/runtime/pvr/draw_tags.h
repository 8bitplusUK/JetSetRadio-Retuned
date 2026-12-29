// Draw tags (dreamcomp): which game object produced each 32-byte chunk of a display list.
//
// Geometry interpolation has to find the same vertex in two consecutive frames, and a display list
// carries no identity. A port that knows where its game draws an object names it: a hook calls
// begin(key) before the object (or a model in it) draws and end() after. The label follows the
// data: a store-queue burst into system RAM (where Kamui builds its lists) labels that chunk, the
// channel-2 DMA hands the label over with the chunk, and pvr::Ta keeps one per chunk beside its
// stream. A label is the number of the draw; the draw records the key, which is the same in every
// frame. A game that transforms a model's vertices into a buffer first can hand over that buffer
// too (add_point, in a fixed order): vertex n of a model is then vertex n in the other frame.
//
// Off by default; while off, the only cost is one test per burst. Guest-visible state is never
// touched. docs/INTERPOLATION.md in dreamcomp.
#pragma once

#include <cstdint>
#include <vector>

namespace dream::pvr {

struct DrawTags {
    struct Point {
        float x, y, z;  // as the display list has them: screen position and 1 / distance
    };
    struct Draw {
        std::uint32_t id = 0, key = 0;
        std::uint32_t count = 0;
        std::uint64_t first = 0;  // in `points`, before wrapping
        bool projected = false;   // drawn through the game's 3D projection, not in screen pixels
    };
    static constexpr std::uint32_t kDraws = 1u << 16, kPoints = 1u << 20;  // dozens of frames

    bool enabled = false;
    bool keep_points = false;  // blending is on: ports hand the vertices over too
    std::uint32_t current = 0;  // the draw going on, 0 = none known
    std::uint32_t feeding = 0;  // the label of the chunk now entering the TA
    std::vector<std::uint32_t> ram;  // one label per 32 bytes of system RAM and its first mirror
    std::vector<Draw> draws;         // ring, by id
    std::vector<Point> points;       // ring
    std::uint32_t last_id = 0;
    std::uint64_t point_head = 0;

    void enable(bool with_points = true) {
        keep_points = with_points;
        ram.assign(0x02000000u / 32, 0);
        draws.assign(kDraws, Draw{});
        points.assign(with_points ? kPoints : 0, Point{});
        enabled = true;
    }
    // Starts recording vertices without losing the labels already given (switched on in play).
    void record_points() {
        if (points.empty())
            points.assign(kPoints, Point{});
        keep_points = true;
    }
    // A new draw with this key becomes the current one.
    std::uint32_t begin(std::uint32_t key, bool projected = false) {
        if (++last_id == 0)
            ++last_id;
        draws[last_id % kDraws] = {last_id, key, 0, point_head, projected};
        return current = last_id;
    }
    void end(std::uint32_t outer = 0) { current = outer; }
    // The next transformed vertex of draw `id`; all of a draw's points are added in one go.
    void begin_points(std::uint32_t id) { draws[id % kDraws].first = point_head; }
    void add_point(std::uint32_t id, const Point& p) {
        if (!keep_points)
            return;
        points[point_head++ % kPoints] = p;
        ++draws[id % kDraws].count;
    }
    // Room for `count` vertices side by side, to be filled by the caller; null when there is none
    // (not recording, or the ring's end is too near: add_point() then).
    Point* add_points(std::uint32_t id, std::uint32_t count) {
        const auto at = static_cast<std::uint32_t>(point_head % kPoints);
        if (!keep_points || count > kPoints - at)
            return nullptr;
        point_head += count;
        draws[id % kDraws].count += count;
        return &points[at];
    }
    const Draw* find(std::uint32_t id) const {
        const Draw& d = draws[id % kDraws];
        return id != 0 && d.id == id ? &d : nullptr;
    }
    bool has_points(const Draw& d) const {
        return d.count != 0 && d.first + kPoints >= point_head;
    }

    void label(std::uint32_t phys) { ram[(phys & 0x01FFFFFFu) >> 5] = current; }
    std::uint32_t at(std::uint32_t phys) const { return ram[(phys & 0x01FFFFFFu) >> 5]; }
};

// One console per process, and ports reach it from hooks that only get the CPU and memory.
inline DrawTags& draw_tags() {
    static DrawTags tags;
    return tags;
}

}  // namespace dream::pvr
