#include "photo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "dreamcomp/hook.h"
#include "halfway.h"

using dreamcomp::read_f32;
using dreamcomp::write_f32;

namespace {
constexpr float kDegree = 3.14159265f / 180.0f;
// Units; the game's own camera keeps 30 to 43. Farther away the city is not all there.
constexpr float kNearest = 14.0f, kFarthest = 70.0f, kClosest = 4.0f;  // the last: with a wall behind the camera
constexpr float kLowest = -20.0f * kDegree, kHighest = 75.0f * kDegree;
constexpr float kMargin = 2.0f;  // kept between the camera and a wall

// JSR_PHOTO_FAR=n: another limit, for tests.
float farthest() {
    static const char* e = std::getenv("JSR_PHOTO_FAR");
    return e ? static_cast<float>(std::atof(e)) : kFarthest;
}

using Vec = std::array<float, 3>;
Vec operator+(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec operator-(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec operator*(const Vec& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec vec(dream::Memory& m, std::uint32_t at) { return {read_f32(m, at), read_f32(m, at + 4), read_f32(m, at + 8)}; }

// The solid world, as the game's own collision pass 0x8C0B41E4 reads it, all of it triangle strips. Two sets of lists
// of 50 entries (root, owner, task): things, each a tree of boxes (kind 1) with meshes (kind 5), and things in parts,
// which move. And the city: a grid of 32 x 32 cells 128 units wide, used again every 4,096 units.
struct Lists {
    std::uint32_t at, full_at, last_at, full = 0, last = 0;  // the counts as the pass found them: 0 when the step is drawn
};
Lists g_things{0x8C2F79D4u, 0x8C2F7A9Cu, 0x8C2F7AA0u}, g_parts{0x8C2F7AA4u, 0x8C2F7B6Cu, 0x8C2F7B70u};
constexpr std::uint32_t kCity = 0x8C2F7B74u, kOff = 0x8C2E619Cu;
std::uint32_t g_city = 0;
constexpr std::uint32_t kForCameras = 3u;  // what the game's camera is tested against

struct Ray {
    dream::Memory& m;
    Vec from, way;
    float length;
    unsigned nodes = 0;

    static bool ok(std::uint32_t a) { return (a & 0x1F000000u) == 0x0C000000u && (a & 3u) == 0; }
    // Whether the ray meets a box, kept as its smallest and its largest corner.
    bool meets_box(std::uint32_t at) const {
        const Vec low = vec(m, at), high = vec(m, at + 12);
        float in = 0, out = length;
        for (int k = 0; k < 3; ++k) {
            const float lo = low[k] - 0.1f, hi = high[k] + 0.1f;
            if (std::fabs(way[k]) < 1e-6f) {
                if (from[k] < lo || from[k] > hi) return false;
                continue;
            }
            const float a = (lo - from[k]) / way[k], b = (hi - from[k]) / way[k];
            in = std::max(in, std::min(a, b)), out = std::min(out, std::max(a, b));
        }
        return in <= out;
    }
    void triangle(const Vec& a, const Vec& b, const Vec& c) {
        const Vec u = b - a, v = c - a, p = cross(way, v);
        const float det = dot(u, p);
        if (std::fabs(det) < 1e-6f) return;
        const Vec s = from - a, q = cross(s, u);
        const float x = dot(s, p) / det, y = dot(way, q) / det, t = dot(v, q) / det;
        if (x >= 0 && y >= 0 && x + y <= 1 && t > 0.05f && t < length) length = t;
    }
    void one_strip(std::uint32_t points, std::uint32_t strip) {
        const std::uint32_t index = m.read32(strip + 24), triangles = m.read32(strip + 28) & 0xFFFFu;
        if ((index & 0x1F000000u) != 0x0C000000u || triangles > 2000 || !meets_box(strip)) return;
        const auto point = [&](std::uint32_t k) {
            return vec(m, points + 12u * static_cast<std::uint32_t>(static_cast<std::int16_t>(m.read16(index + 2 * k))));
        };
        Vec a = point(0), b = point(1);
        for (std::uint32_t k = 0; k < triangles; ++k) {
            const Vec c = point(k + 2);
            triangle(a, b, c);
            a = b, b = c;
        }
    }
    void strips(std::uint32_t points, std::uint32_t strip, std::uint32_t count) {
        if (!ok(points) || !ok(strip)) return;
        for (std::uint32_t i = 0; i < count; ++i, strip += 36)
            if (m.read16(strip + 32) & kForCameras) one_strip(points, strip);
    }
    void mesh(std::uint32_t at) {
        if (ok(at)) strips(m.read32(at), m.read32(at + 4), m.read16(at + 10));
    }
    void grid(std::uint32_t root) {
        const Vec to = from + way * length;
        const auto cell = [&](int axis, bool high) {
            return static_cast<int>(std::floor((high ? std::max(from[axis], to[axis]) : std::min(from[axis], to[axis])) / 128.0f));
        };
        const float low = std::min(from[1], to[1]), high = std::max(from[1], to[1]);
        const int x_end = cell(0, true), z_end = cell(2, true);
        for (int z = cell(2, false); z <= z_end; ++z)
            for (int x = cell(0, false); x <= x_end; ++x) {
                const std::uint32_t at = root + 8u * static_cast<std::uint32_t>((z & 31) * 32 + (x & 31));
                const std::uint32_t count = m.read32(at + 4), key = static_cast<std::uint32_t>((z >> 5 & 255) << 8 | (x >> 5 & 255));
                std::uint32_t one = m.read32(at);
                if (!ok(one) || count > 20000) continue;
                for (std::uint32_t i = 0; i < count; ++i, one += 16) {
                    const auto y = [&](std::uint32_t o) { return static_cast<float>(static_cast<std::int16_t>(m.read16(one + o))); };
                    if (m.read16(one + 14) != key || !(m.read16(one + 12) & kForCameras) || y(8) > high || y(10) < low) continue;
                    if (ok(m.read32(one)) && ok(m.read32(one + 4))) one_strip(m.read32(one), m.read32(one + 4));
                }
            }
    }
    void parts(std::uint32_t root) {
        if (!meets_box(root + 16)) return;
        std::uint32_t part = m.read32(root + 8);
        const std::uint32_t count = m.read32(root + 12);
        if (!ok(part) || count > 1000) return;
        for (std::uint32_t i = 0; i < count; ++i, part += 24) {
            const std::uint32_t at = m.read32(part + 4);
            if ((m.read16(part + 2) & kForCameras) && ok(at))
                strips(m.read32(m.read32(at + 16) ? at + 4 : at), m.read32(at + 8), m.read16(at + 14));
        }
    }
    void tree(std::uint32_t node, int depth) {
        for (; ok(node) && depth < 40 && ++nodes < 200000; node = m.read32(node + 8)) {
            if (!(m.read16(node + 2) & kForCameras)) continue;
            const std::uint32_t kind = m.read16(node);
            if (kind == 5)
                mesh(m.read32(node + 4));
            else if (kind == 1 && meets_box(node + 12))
                tree(m.read32(node + 4), depth + 1);
        }
    }
    void world() {
        for (const Lists* set : {&g_things, &g_parts})
            for (std::uint32_t l = 0; l <= set->full && set->full < 50; ++l) {
                const std::uint32_t list = m.read32(set->at + 4 * l);
                if (!ok(list)) continue;
                for (std::uint32_t i = 0; i < (l < set->full ? 50u : std::min(set->last, 50u)); ++i) {
                    const std::uint32_t root = m.read32(list + 12 * i), id = m.read32(list + 12 * i + 8);
                    if (id >= 4096 || m.read32(kOff + 4 * id) || !ok(root)) continue;
                    if (set == &g_parts)
                        parts(root);
                    else
                        tree(root, 0);
                }
            }
        if (const std::uint32_t id = m.read32(kCity + 4); ok(g_city) && id < 4096 && !m.read32(kOff + 4 * id))
            grid(g_city);
    }
};
}  // namespace

// How far a camera can go from here: the least of five lines, for the sides of the picture.
float PhotoCamera::free_way(dream::Memory& m, const Vec& from, const Vec& way, float length) const {
    const Vec side{std::cos(yaw_), 0, -std::sin(yaw_)}, up = cross(way, side);
    float free = length;
    const Vec off[] = {{0, 0, 0}, side * kMargin, side * -kMargin, up * kMargin, up * -kMargin};
    for (const Vec& o : off) {
        const Vec end = way * (length + kMargin) + o;
        const float n = std::sqrt(dot(end, end));
        Ray r{m, from, end * (1 / n), n};
        r.world();
        if (r.length < n) free = std::min(free, r.length - kMargin);
    }
    // Water is not solid: with nothing under it the camera stays above the player's feet.
    if (const float low = chest_[1] - 10.0f + kMargin; way[1] < 0 && from[1] + way[1] * free < low) {
        Ray r{m, from + way * free, {0, -1, 0}, 1000.0f};
        r.world();
        if (r.length == 1000.0f) free = std::max(0.0f, (from[1] - low) / -way[1]);
    }
    return free;
}

void PhotoCamera::solids(dream::Memory& m) {
    for (Lists* set : {&g_things, &g_parts}) set->full = m.read32(set->full_at), set->last = m.read32(set->last_at);
    g_city = m.read32(kCity);
}

void PhotoCamera::start(dream::Memory& m, std::uint32_t player) {
    at_ = Halfway::camera_now(m);
    chest_ = vec(m, player + 0x854u);  // where the game's own lines from player to camera begin
    const Vec eye = vec(m, at_), way = vec(m, at_ + 12);
    wanted_ = far_ = std::clamp(dot(chest_ - eye, way), kNearest, farthest());
    centre_ = eye + way * far_;
    yaw_ = std::atan2(-way[0], -way[2]);
    pitch_ = std::asin(std::clamp(-way[1], -1.0f, 1.0f));
    lift_ = rise_ = 0;
    moved_ = false;
}

bool PhotoCamera::move(dream::Memory& m, const dream::host::Still::Input& in, float speed_x, float speed_y) {
    const float turn = in.turn * speed_x * in.seconds, tilt = in.tilt * speed_y * in.seconds, by = in.nearer * in.seconds;
    if (turn == 0 && tilt == 0 && by == 0 && far_ == wanted_ && lift_ == 0) return false;
    if (turn != 0 || tilt != 0 || by != 0) {
        yaw_ = std::remainder(yaw_ - turn, 360.0f * kDegree);
        pitch_ = std::clamp(pitch_ + tilt, std::min(pitch_, kLowest), std::max(pitch_, kHighest));
        // The same share of the way each second, near or far.
        wanted_ = std::clamp(wanted_ * std::exp(-by * 1.2f), kNearest, farthest());
        // Near by the camera looks at the head, farther away at the whole figure.
        const Vec aim = chest_ + Vec{0, 6.0f * std::clamp((40.0f - wanted_) / 26.0f, 0.0f, 1.0f), 0};
        centre_ = centre_ + (aim - centre_) * std::min(1.0f, 4.0f * in.seconds);
        moved_ = true;
    }
    if (!moved_) return false;
    // With a wall so near that only clothes would be seen, the camera goes up, over the player.
    const float enough = std::min(kNearest, wanted_), step = 5.0f * kDegree;
    float lift = 0, best = free_way(m, centre_, outward(pitch_), wanted_);
    for (float more = step; best < enough && pitch_ + more <= kHighest; more += step)
        if (const float room = free_way(m, centre_, outward(pitch_ + more), wanted_); room > best + 0.5f) best = room, lift = more;
    const float was_lift = lift_, was_far = far_, was_rise = rise_;
    lift_ += (lift - lift_) * std::min(1.0f, 8.0f * in.seconds);
    if (std::fabs(lift - lift_) < 0.1f * kDegree) lift_ = lift;
    const float room = std::max(kClosest, free_way(m, centre_, outward(pitch_ + lift_), wanted_));
    // At once out of a wall, slowly back.
    far_ = room < far_ ? room : std::min(room, far_ + (20.0f + far_) * in.seconds);
    // No way out at any height: over the head, as far as the ceiling lets it.
    rise_ = 0;
    if (const float missing = kNearest - far_; missing > 0) {
        Ray r{m, centre_ + outward(pitch_ + lift_) * far_, {0, 1, 0}, missing + kMargin};
        r.world();
        rise_ = std::max(0.0f, r.length - kMargin);
    }
    return turn != 0 || tilt != 0 || by != 0 || lift_ != was_lift || far_ != was_far || rise_ != was_rise;
}

PhotoCamera::Vec PhotoCamera::outward(float pitch) const {
    return {std::sin(yaw_) * std::cos(pitch), std::sin(pitch), std::cos(yaw_) * std::cos(pitch)};
}

void PhotoCamera::place(dream::Memory& m) const {
    if (!moved_) return;
    const Vec out = outward(pitch_ + lift_);
    const Vec eye = centre_ + out * far_ + Vec{0, rise_, 0};
    const Vec back = eye - centre_, look = rise_ > 0 ? back * (-1 / std::sqrt(dot(back, back))) : out * -1;
    for (std::uint32_t i = 0; i < 3; ++i) {
        write_f32(m, at_ + 4 * i, eye[i]);
        write_f32(m, at_ + 12 + 4 * i, look[i]);
    }
}

void PhotoCamera::log(unsigned picture) const {
    std::printf("photo %u: yaw %.1f pitch %.1f + %.1f far %.1f of %.1f centre %.1f %.1f %.1f\n", picture, yaw_ / kDegree,
                pitch_ / kDegree, lift_ / kDegree, far_, wanted_, centre_[0], centre_[1], centre_[2]);
}
