// Redrawn 60 (docs/findings/redrawn-60-phase-2.md): the scene between two steps of the game. capture() keeps where
// things are before a step; after it, apply() moves them part of the way back, for one extra draw whose changes
// to memory are all undone (dreamcomp ExtraPass).
#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "dream/runtime/memory.h"

class Halfway {
public:
    void capture(dream::Memory& m);
    // Why there can be no picture between the captured state and now; null when there can.
    const char* hold(dream::Memory& m);
    // t: 0 is the captured state, 1 the state now. Only after hold() returned null.
    void apply(dream::Memory& m, float t);
    // What to add to the animation frame a pedestrian (its task) is drawn with. Whole frames in the game.
    float walk(std::uint32_t task) const;

    struct Counts {
        std::uint64_t matrices = 0, cuts = 0, poses = 0, poses_not = 0, traffic = 0, walkers = 0;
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
    std::vector<Moved> moved_;
    std::vector<Pose> poses_;
    std::vector<Phase> cars_, lifts_, walkers_;
    std::unordered_map<std::uint32_t, float> walk_;
};
