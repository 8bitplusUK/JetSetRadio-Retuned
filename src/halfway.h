// Redrawn 60 (docs/findings/redrawn-60-phase-2.md): the scene between two steps of the game. capture() keeps where
// things are before a step; after it, apply() moves them part of the way back, for one extra draw whose changes
// to memory are all undone (dreamcomp ExtraPass).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

#include "dream/runtime/memory.h"
#include "dream/runtime/sh4/ctx.h"

class Halfway {
public:
    void capture(dream::Memory& m);
    // Why this is no moment of play seen by the player's own camera; null when it is.
    static const char* no_play(dream::Memory& m);
    // Where that camera keeps its place, direction, roll and angle, 8 words.
    static std::uint32_t camera_now(dream::Memory& m);
    // Why there can be no picture between the captured state and now; null when there can.
    const char* hold(dream::Memory& m);
    // t: 0 is the captured state, 1 the state now. Only after hold() returned null.
    void apply(dream::Memory& m, float t);
    // At the library's "draw this animation at frame fr4" (0x8C0B90D4, motion in r5): the game's own draw keeps the
    // frame, the extra one gets the one in between. `task`: who draws.
    void frame(dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t task, bool extra);
    void begin_draw() { calls_.clear(), frames_.clear(), t_ = 1; }  // the game's own

    struct Counts {
        std::uint64_t matrices = 0, cuts = 0, poses = 0, poses_not = 0, traffic = 0, walkers = 0, frames = 0;
    } counts;

private:
    using Matrix = std::array<float, 16>;
    struct Moved {
        std::uint32_t slot, task, draw;
        Matrix matrix;
    };
    struct Joint {
        std::uint32_t channels;
        std::array<float, 3> position, scale;
        std::array<std::uint32_t, 4> rotation;
    };
    struct Pose {
        std::uint32_t slot, task, model, motion, tracks, index;
        Matrix head;
        std::vector<Joint> joints;
    };
    struct Phase {  // a pedestrian's or a car's place in its animation
        std::uint32_t task, model, motion, state, frame;
        std::uint32_t yaw;
    };
    static Matrix matrix_at(dream::Memory& m, std::uint32_t at);
    static bool blend_matrix(dream::Memory& m, std::uint32_t at, const Matrix& from, float t);
    void blend_pose(dream::Memory& m, const Pose& p, float t);

    bool captured_ = false;
    unsigned steady_ = 0;  // steps in a row without a cut
    std::uint32_t camera_ = 0;
    std::array<float, 6> eye_{};  // position, direction
    std::uint32_t roll_ = 0, angle_ = 0;
    struct Drawn {  // one call of the animation routine
        std::uint32_t model, motion;
        float frame;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, Drawn> frames_;  // by task and count
    std::unordered_map<std::uint32_t, std::uint32_t> calls_;                    // by task, in this pass
    float t_ = 1;
    std::vector<Moved> moved_;
    std::vector<Pose> poses_;
    std::vector<Phase> cars_, walkers_;
    struct Number {  // a task's own number that counts on by at most `most` a step
        std::uint32_t task, draw, at;
        float was, most;
    };
    std::vector<Number> numbers_;
    struct Lines {  // a skater's lines of movement, corners in the world
        std::uint32_t task, pairs;
        std::vector<float> corners;
    };
    std::vector<Lines> lines_;
    struct Trails {
        std::uint32_t task;
        std::array<float, 12> ends;
    };
    std::vector<Trails> trails_;
};
