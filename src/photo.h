// Photo Mode's camera (docs/GAME-INTERNALS.md "Photo Mode"): it goes round the player while the game is held still.
// Only reads the game's memory, but for place(), which belongs into an extra draw whose changes are undone.
#pragma once

#include <array>
#include <cstdint>

#include "dream/runtime/host_ext.h"
#include "dream/runtime/memory.h"

class PhotoCamera {
public:
    static void solids(dream::Memory& m);  // when the step's collision pass begins
    // From the picture on the screen: the first one is the same.
    void start(dream::Memory& m, std::uint32_t player);
    // `speed`: radians a second at full tilt, signed for each direction. True when the camera moved.
    bool move(dream::Memory& m, const dream::host::Still::Input& in, float speed_x, float speed_y);
    void place(dream::Memory& m) const;
    void log(unsigned picture) const;

private:
    using Vec = std::array<float, 3>;
    float free_way(dream::Memory& m, const Vec& from, const Vec& way, float length) const;
    Vec outward(float pitch) const;  // from the centre to the eye, 1 long
    std::uint32_t at_ = 0;       // the camera's place in memory
    Vec chest_{}, centre_{};     // of the player; what the camera goes round, which moves there
    float yaw_ = 0, pitch_ = 0;  // from the centre to the eye
    float lift_ = 0, rise_ = 0;  // more pitch and height, for a wall behind the camera
    float wanted_ = 0, far_ = 0;  // distance asked for, and as shown: a wall may be in the way
    bool moved_ = false;
};
