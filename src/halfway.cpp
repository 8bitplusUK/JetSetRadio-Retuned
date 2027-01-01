#include "halfway.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "dreamcomp/hook.h"

using dreamcomp::read_f32;
using dreamcomp::write_f32;

namespace {
constexpr std::uint32_t kTasks = 0x8C2E89B4u, kReplaced = 0x8C2E619Cu, kTaskIds = 2566u;  // by id; set: given up this step
constexpr std::uint32_t kPaused = 0x8C2EB234u, kBusy = 0x8C2EB238u, kDisabled = 0x8C2EB23Cu;
constexpr std::uint32_t kShown = 0x8C2EB5A4u;         // 0: the step draws nothing
constexpr std::uint32_t kCameraTask = 0x8C2EB51Cu, kPlayerCameraDraw = 0x8C01E120u, kCameraNow = 0x190u;
constexpr std::uint32_t kToTexture = 0x8C1CEF78u;     // bit 0
constexpr std::uint32_t kTimerTask = 33u, kPlayers = 0x6Au;
constexpr std::uint32_t kHasMatrix = 4u, kNew = 0x40u;
constexpr std::uint32_t kMatrix = 0x2Cu;
constexpr std::uint32_t kModel = 0x560u, kPose = 0x594u, kHeadOn = 0x620u, kHead = 0x62Cu;  // of a player
constexpr std::uint32_t kCarDraw = 0x8C06B8C4u, kWalkerDraw = 0x8C08A13Cu, kWalkerDrawEnd = 0x8C08A80Cu;
constexpr std::uint32_t kTrailsDraw = 0x8C04676Cu, kTrailsOn = 0x6Cu, kTrailsAt = 0x78u;  // two trails, the ends of each now
constexpr std::uint32_t kLinesDraw = 0x8C0464B8u, kLinesOn = 0x6Cu, kLinesPairs = 0x70u, kLinesAt = 0x254u;  // two lines of up to 10 pairs
// Numbers of a task that its draw routine uses as they are: the size of a flash. (Not the video screen of Shibuya, draw
// 0x8C05C4DC, frame at +0xA0: its pictures are swapped by moving them, half a frame shows none.)
struct Own {
    std::uint32_t draw, at;
    float most;
};
constexpr Own kOwn[] = {{0x8C044BA4u, 0x7Cu, 0.5f}};
constexpr float kCut = 120.0f;  // farther than this in one step is no movement
constexpr float kFrames = 4.0f;  // nor are more frames of an animation than this

bool in_ram(std::uint32_t a) { return (a & 0x1F000000u) == 0x0C000000u && (a & 3u) == 0; }

// The short way round a turn of 65536.
std::uint32_t turn(std::uint32_t a, std::uint32_t b, float t) {
    const auto by = static_cast<std::int16_t>(static_cast<std::uint16_t>(b - a));
    return static_cast<std::uint32_t>(static_cast<std::int16_t>(static_cast<std::uint16_t>(
        a + static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(static_cast<float>(by) * t))))));
}

using Quat = std::array<float, 4>;  // w x y z
Quat mix(const Quat& a, const Quat& b, float t) {
    float dot = 0;
    for (std::size_t i = 0; i < 4; ++i) dot += a[i] * b[i];
    const float s = dot < 0 ? -t : t;
    Quat q{};
    float n = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        q[i] = a[i] * (1 - t) + b[i] * s;
        n += q[i] * q[i];
    }
    n = n > 0 ? 1 / std::sqrt(n) : 0;
    for (float& v : q) v *= n;
    return q;
}
// Rows 0 to 2 of a task's matrix are its axes.
Quat quat_of(const std::array<float, 16>& r) {
    const float a = r[0], b = r[5], c = r[10];
    Quat q{};
    if (a + b + c > 0) {
        const float s = std::sqrt(a + b + c + 1) * 2;
        q = {s / 4, (r[6] - r[9]) / s, (r[8] - r[2]) / s, (r[1] - r[4]) / s};
    } else if (a > b && a > c) {
        const float s = std::sqrt(1 + a - b - c) * 2;
        q = {(r[6] - r[9]) / s, s / 4, (r[1] + r[4]) / s, (r[8] + r[2]) / s};
    } else if (b > c) {
        const float s = std::sqrt(1 + b - a - c) * 2;
        q = {(r[8] - r[2]) / s, (r[1] + r[4]) / s, s / 4, (r[6] + r[9]) / s};
    } else {
        const float s = std::sqrt(1 + c - a - b) * 2;
        q = {(r[1] - r[4]) / s, (r[8] + r[2]) / s, (r[6] + r[9]) / s, s / 4};
    }
    return q;
}
void axes_of(const Quat& q, std::array<float, 16>& r) {
    const auto [w, x, y, z] = q;
    r[0] = 1 - 2 * (y * y + z * z), r[1] = 2 * (x * y + w * z), r[2] = 2 * (x * z - w * y);
    r[4] = 2 * (x * y - w * z), r[5] = 1 - 2 * (x * x + z * z), r[6] = 2 * (y * z + w * x);
    r[8] = 2 * (x * z + w * y), r[9] = 2 * (y * z - w * x), r[10] = 1 - 2 * (x * x + y * y);
}
// Turned, but neither scaled, skewed nor mirrored.
bool rigid(const std::array<float, 16>& r) {
    const auto dot = [&r](int i, int k) {
        return r[static_cast<std::size_t>(4 * i)] * r[static_cast<std::size_t>(4 * k)] +
               r[static_cast<std::size_t>(4 * i + 1)] * r[static_cast<std::size_t>(4 * k + 1)] +
               r[static_cast<std::size_t>(4 * i + 2)] * r[static_cast<std::size_t>(4 * k + 2)];
    };
    for (int i = 0; i < 3; ++i)
        if (!(std::fabs(dot(i, i) - 1) < 0.002f) || !(std::fabs(dot(i, (i + 1) % 3)) < 0.002f))
            return false;
    const float det = r[0] * (r[5] * r[10] - r[6] * r[9]) - r[1] * (r[4] * r[10] - r[6] * r[8]) +
                      r[2] * (r[4] * r[9] - r[5] * r[8]);
    return det > 0.9f && r[3] == 0 && r[7] == 0 && r[11] == 0;
}
// Does a part of the model jump, appear or vanish between these two frames of the animation? Then nothing lies between them.
// Kinds of animation with a place, a turn and a size for every frame: 0x10, 0x11, 0x14, 0x15, a track of 16 bytes for each joint.
bool switches(dream::Memory& m, std::uint32_t model, std::uint32_t motion, std::uint32_t from, std::uint32_t to) {
    const std::uint32_t kind = m.read32(motion) & 0xFFFFu, length = m.read32(motion) >> 16, tracks = m.read32(motion + 4);
    if ((kind & 0xFFFAu) != 0x10u || !in_ram(tracks) || from >= length || to >= length) return false;
    std::vector<std::uint32_t> open{model};
    for (std::uint32_t joint = 0; !open.empty() && joint < 100;) {
        const std::uint32_t j = open.back();
        open.pop_back();
        if (!in_ram(j)) continue;
        open.push_back(m.read32(j + 0x30u));
        open.push_back(m.read32(j + 0x2Cu));
        const std::uint32_t track = tracks + 16 * joint++, channels = m.read32(track), at = m.read32(track + 4), size = m.read32(track + 12);
        for (std::uint32_t i = 0; i < 3 && (channels & 4u) && in_ram(size); ++i) {
            const float a = std::fabs(read_f32(m, size + 12 * from + 4 * i)), b = std::fabs(read_f32(m, size + 12 * to + 4 * i));
            if (std::min(a, b) < 0.1f * std::max(a, b)) return true;
        }
        if (!(channels & 1u) || !in_ram(at)) continue;
        const auto step = [&](std::uint32_t a, std::uint32_t b) {
            float by = 0;
            for (std::uint32_t i = 0; i < 3; ++i) by += std::fabs(read_f32(m, at + 12 * a + 4 * i) - read_f32(m, at + 12 * b + 4 * i));
            return by;
        };
        const float by = step(from, to);
        if (by > 2 && by > 5 * step((from + length - 1) % length, from) && by > 5 * step(to, (to + 1) % length)) return true;
    }
    return false;
}
bool is_walker(std::uint32_t draw) { return draw >= kWalkerDraw && draw < kWalkerDrawEnd; }

const char* no_play_now(dream::Memory& m) {
    if (!m.read32(kShown) || m.read32(kDisabled)) return "no play";
    if (m.read32(kPaused)) return "paused";
    if (m.read32(kBusy)) return "scene";
    if (m.read32(kToTexture) & 1u) return "render to texture";
    const std::uint32_t camera = m.read32(kCameraTask);
    if (!in_ram(camera) || camera != m.read32(kTasks + 4u) || m.read32(camera + 0x14u) != kPlayerCameraDraw)
        return "not the player's camera";
    if (const std::uint32_t timer = m.read32(kTasks + 4u * kTimerTask);
        in_ram(timer) && m.read32(timer + 0x7Cu) != 0 && m.read32(timer + 0x80u) < 108u)
        return "countdown";
    return nullptr;
}
}  // namespace

const char* Halfway::no_play(dream::Memory& m) { return no_play_now(m); }
std::uint32_t Halfway::camera_now(dream::Memory& m) { return m.read32(kCameraTask) + kCameraNow; }

Halfway::Matrix Halfway::matrix_at(dream::Memory& m, std::uint32_t at) {
    Matrix r;
    for (std::uint32_t i = 0; i < 16; ++i) r[i] = read_f32(m, at + 4 * i);
    return r;
}

bool Halfway::blend_matrix(dream::Memory& m, std::uint32_t at, const Matrix& from, float t) {
    const Matrix to = matrix_at(m, at);
    if (std::equal(from.begin(), from.end(), to.begin())) return true;
    const float x = to[12] - from[12], y = to[13] - from[13], z = to[14] - from[14];
    if (!(x * x + y * y + z * z < kCut * kCut)) return false;
    Matrix out = to;
    if (!std::equal(from.begin(), from.begin() + 12, to.begin()) && rigid(from) && rigid(to))
        axes_of(mix(quat_of(from), quat_of(to), t), out);
    for (std::size_t i = 12; i < 15; ++i) out[i] = from[i] + (to[i] - from[i]) * t;
    for (std::uint32_t i = 0; i < 16; ++i)
        if (out[i] != to[i]) write_f32(m, at + 4 * i, out[i]);
    return true;
}

void Halfway::capture(dream::Memory& m) {
    captured_ = false;
    moved_.clear();
    poses_.clear();
    cars_.clear();
    walkers_.clear();
    numbers_.clear();
    lines_.clear();
    trails_.clear();
    if (no_play(m)) {
        steady_ = 0;
        return;
    }
    camera_ = m.read32(kCameraTask);
    for (std::uint32_t i = 0; i < 6; ++i) eye_[i] = read_f32(m, camera_ + kCameraNow + 4 * i);
    roll_ = m.read32(camera_ + kCameraNow + 24);
    angle_ = m.read32(camera_ + kCameraNow + 28);
    for (std::uint32_t id = 0; id < kTaskIds; ++id) {
        const std::uint32_t task = m.read32(kTasks + 4 * id);
        if (!in_ram(task)) continue;
        const std::uint32_t draw = m.read32(task + 0x14u);
        if (draw && !(m.read32(task) & kNew)) {
            for (const Own& o : kOwn)
                if (draw == o.draw) numbers_.push_back({task, draw, o.at, read_f32(m, task + o.at), o.most});
            if (const std::uint32_t pairs = m.read32(task + kLinesPairs); draw == kLinesDraw && m.read32(task + kLinesOn) && pairs <= 10) {
                Lines l{task, pairs, {}};
                for (std::uint32_t i = 0; i < 120; ++i) l.corners.push_back(read_f32(m, task + kLinesAt + 4 * i));
                lines_.push_back(std::move(l));
            }
            if (draw == kTrailsDraw && m.read32(task + kTrailsOn)) {
                Trails o{task, {}};
                for (std::uint32_t i = 0; i < 12; ++i) o.ends[i] = read_f32(m, task + kTrailsAt + 4 * i);
                trails_.push_back(o);
            }
        }
        if (!draw || (m.read32(task) & (kHasMatrix | kNew)) != kHasMatrix) continue;
        moved_.push_back({id, task, draw, matrix_at(m, task + kMatrix)});
        if (draw == kCarDraw)
            cars_.push_back({task, m.read32(task + 0x7Cu), m.read32(task + 0x8Cu), m.read32(task + 0x6Cu),
                             m.read32(task + 0xACu), 0});
        else if (is_walker(draw))
            walkers_.push_back({task, m.read32(task + 0xD4u), m.read32(task + 0xE0u), m.read32(task + 0x9Cu),
                                m.read32(task + 0xE4u), m.read32(task + 0xACu)});
        if (id < kPlayers || id >= kPlayers + 4) continue;
        Pose p{id, task, m.read32(task + kModel), m.read32(task + kPose), 0, 0, matrix_at(m, task + kHead), {}};
        if (!in_ram(p.model) || !in_ram(p.motion)) continue;
        p.index = m.read32(p.motion);
        p.tracks = m.read32(p.motion + 4);
        if ((p.index >> 16) != 1 || !in_ram(p.tracks)) continue;
        // A track for each joint of the model: a tree, child at +0x2C, sibling at +0x30.
        std::vector<std::uint32_t> open{p.model};
        std::uint32_t joints = 0;
        while (!open.empty() && joints < 400) {
            const std::uint32_t j = open.back();
            open.pop_back();
            if (!in_ram(j)) continue;
            ++joints;
            open.push_back(m.read32(j + 0x30u));
            open.push_back(m.read32(j + 0x2Cu));
        }
        if (joints >= 400) continue;
        for (std::uint32_t j = 0; j < joints; ++j) {
            const std::uint32_t track = p.tracks + 16 * j;
            Joint k{m.read32(track), {}, {}, {}};
            const std::uint32_t at = m.read32(track + 4), turned = m.read32(track + 8), sized = m.read32(track + 12);
            for (std::uint32_t i = 0; i < 3; ++i) {
                if (k.channels & 1u) k.position[i] = read_f32(m, at + 4 * i);
                if (k.channels & 4u) k.scale[i] = read_f32(m, sized + 4 * i);
            }
            // 2: three angles, 8: a quaternion, 16: three short angles
            if ((k.channels & 0x1Au) == 0x10u)
                for (std::uint32_t i = 0; i < 3; ++i) k.rotation[i] = m.read16(turned + 2 * i);
            else if ((k.channels & 0x1Au) != 0)
                for (std::uint32_t i = 0; i < ((k.channels & 8u) ? 4u : 3u); ++i) k.rotation[i] = m.read32(turned + 4 * i);
            p.joints.push_back(k);
        }
        poses_.push_back(std::move(p));
    }
    captured_ = true;
}

const char* Halfway::hold(dream::Memory& m) {
    const char* why = captured_ ? no_play(m) : "nothing captured";
    if (!why) {
        const std::uint32_t now = m.read32(kCameraTask) + kCameraNow;
        float moved = 0, along = 0;
        std::array<float, 3> mid{};
        for (std::uint32_t i = 0; i < 3; ++i) {
            const float by = read_f32(m, now + 4 * i) - eye_[i], d = read_f32(m, now + 12 + 4 * i);
            moved += by * by;
            along += d * eye_[3 + i];
            mid[i] = d + eye_[3 + i];
        }
        if (m.read32(kCameraTask) != camera_ || m.read32(kReplaced + 4u) || !(moved < kCut * kCut) || !(along > 0))
            why = "camera cut";
        else if (!(mid[0] * mid[0] + mid[2] * mid[2] > 1e-6f))
            why = "straight up or down";
    }
    if (why)
        steady_ = 0;
    else if (steady_++ == 0)
        why = "first after a cut";
    return why;
}

void Halfway::apply(dream::Memory& m, float t) {
    calls_.clear();
    t_ = t;
    const std::uint32_t now = camera_ + kCameraNow;
    std::array<float, 6> eye{};
    for (std::uint32_t i = 0; i < 6; ++i) eye[i] = eye_[i] + (read_f32(m, now + 4 * i) - eye_[i]) * t;
    if (t < 1) {
        const float n = std::sqrt(eye[3] * eye[3] + eye[4] * eye[4] + eye[5] * eye[5]);
        for (std::uint32_t i = 0; i < 6; ++i) write_f32(m, now + 4 * i, i < 3 ? eye[i] : eye[i] / n);
        m.write32(now + 24, turn(roll_, m.read32(now + 24), t));
        const auto from = static_cast<float>(angle_), to = static_cast<float>(m.read32(now + 28));
        m.write32(now + 28, static_cast<std::uint32_t>(std::lround(from + (to - from) * t)));
    } else {
        return;  // the state as it is
    }
    std::set<std::uint32_t> cut;
    for (const Moved& o : moved_) {
        const bool same = !m.read32(kReplaced + 4 * o.slot) && m.read32(kTasks + 4 * o.slot) == o.task &&
                          m.read32(o.task + 0x14u) == o.draw &&
                          (m.read32(o.task) & (kHasMatrix | kNew)) == kHasMatrix;
        if (same && blend_matrix(m, o.task + kMatrix, o.matrix, t))
            ++counts.matrices;
        else
            cut.insert(o.task), ++counts.cuts;
    }
    // JSR_REDRAW_LOG=1: every skater and everything that was not moved.
    static const bool log = std::getenv("JSR_REDRAW_LOG") != nullptr;
    if (log)
        for (const Moved& o : moved_) {
            const Matrix to = matrix_at(m, o.task + kMatrix);
            if (cut.count(o.task) || o.slot == kPlayers)
                std::printf("half: %x task %x draw %x %s: flags %x now %x/%x/%x, y %.2f %.2f, rigid %d %d\n", o.slot,
                            o.task, o.draw, cut.count(o.task) ? "CUT" : "moved", m.read32(o.task),
                            m.read32(kReplaced + 4 * o.slot), m.read32(kTasks + 4 * o.slot), m.read32(o.task + 0x14u),
                            o.matrix[13], to[13], rigid(o.matrix), rigid(to));
        }
    for (const Pose& p : poses_)
        if (!cut.count(p.task)) blend_pose(m, p, t);
    // A car of the traffic runs along an animation, by a speed of its own. One that starts again at the other end of
    // town, stops or changes its model stays where it is now.
    for (const Phase& c : cars_) {
        const float from = std::bit_cast<float>(c.frame), to = read_f32(m, c.task + 0xACu);
        if (cut.count(c.task) || m.read32(c.task + 0x7Cu) != c.model || m.read32(c.task + 0x8Cu) != c.motion ||
            m.read32(c.task + 0x6Cu) != c.state || !(to > from) ||
            std::fabs(to - from - read_f32(m, c.task + 0xB0u)) > 0.01f)
            continue;
        write_f32(m, c.task + 0xACu, from + (to - from) * t);
        ++counts.traffic;
    }
    for (const Number& o : numbers_) {
        const float to = read_f32(m, o.task + o.at);
        if (m.read32(o.task + 0x14u) == o.draw && to != o.was && std::fabs(to - o.was) <= o.most) write_f32(m, o.task + o.at, o.was + (to - o.was) * t);
    }
    // Every step a line gets a new first pair and the others move on by one: half way along each is the line half a step ago.
    for (const Lines& l : lines_) {
        if (m.read32(l.task + 0x14u) != kLinesDraw || !m.read32(l.task + kLinesOn) || m.read32(l.task + kLinesPairs) > 10) continue;
        const std::uint32_t pairs = std::min(l.pairs, m.read32(l.task + kLinesPairs));
        for (std::uint32_t line = 0; line < 2; ++line)
            for (std::uint32_t i = 0; i < 2 * pairs; ++i) {
                const std::uint32_t k = 60 * line + 3 * i, at = l.task + kLinesAt + 4 * k;
                float to[3], far = 0;
                for (std::uint32_t j = 0; j < 3; ++j) to[j] = read_f32(m, at + 4 * j), far += std::fabs(to[j] - l.corners[k + j]);
                if (!(far < kCut)) continue;
                for (std::uint32_t j = 0; j < 3; ++j) write_f32(m, at + 4 * j, l.corners[k + j] + (to[j] - l.corners[k + j]) * t);
            }
    }
    // A trail behind a skater's hand or foot: each draw adds its newest pair from here, the older ones stay on the screen.
    for (const Trails& o : trails_) {
        if (m.read32(o.task + 0x14u) != kTrailsDraw || !m.read32(o.task + kTrailsOn)) continue;
        for (std::uint32_t i = 0; i < 4; ++i) {
            const std::uint32_t at = o.task + kTrailsAt + 12 * i;
            float to[3], far = 0;
            for (std::uint32_t j = 0; j < 3; ++j) to[j] = read_f32(m, at + 4 * j), far += std::fabs(to[j] - o.ends[3 * i + j]);
            if (!(far < kCut)) continue;
            for (std::uint32_t j = 0; j < 3; ++j) write_f32(m, at + 4 * j, o.ends[3 * i + j] + (to[j] - o.ends[3 * i + j]) * t);
        }
    }
    for (const Phase& w : walkers_) {
        const std::uint32_t motion = m.read32(w.task + 0xE0u);
        if (cut.count(w.task) || m.read32(w.task + 0xD4u) != w.model || motion != w.motion || !in_ram(motion) ||
            m.read32(w.task + 0x9Cu) != w.state)
            continue;
        const std::uint32_t frames = m.read32(motion) >> 16, to = m.read32(w.task + 0xE4u);
        if (frames < 2 || to != (w.frame + 1) % frames) continue;
        m.write32(w.task + 0xACu, turn(w.yaw, m.read32(w.task + 0xACu), t));
        ++counts.walkers;
    }
}

// Nearly everything that moves by itself is drawn here: arrows, cans, souls, the lift of Grind Square, sparks, shots, the people's walk. A frame has a
// fraction, and behind the last one comes the first.
void Halfway::frame(dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t task, bool extra) {
    const std::pair key{task, calls_[task]++};
    const float now = c.fr[4];
    if (!extra) {
        frames_[key] = {c.r[4], c.r[5], now};
        return;
    }
    const auto it = frames_.find(key);
    if (t_ >= 1 || it == frames_.end() || it->second.motion != c.r[5] || it->second.model != c.r[4] || !in_ram(c.r[5])) return;
    const auto length = static_cast<float>(m.read32(c.r[5]) >> 16);
    float by = now - it->second.frame;
    if (by < -length / 2) by += length;
    if (by > length / 2) by -= length;
    if (by == 0 || !(std::fabs(by) <= kFrames)) return;
    if (switches(m, c.r[4], c.r[5], static_cast<std::uint32_t>(std::max(it->second.frame, 0.0f)), static_cast<std::uint32_t>(std::max(now, 0.0f)))) return;
    float at = now - by * (1 - t_);
    if (at < 0) at += length;
    if (at >= length) at -= length;
    c.fr[4] = at;
    ++counts.frames;
}

// The pose shown is a one-frame animation of the skater's own, rewritten in place every step.
void Halfway::blend_pose(dream::Memory& m, const Pose& p, float t) {
    if (m.read32(p.task + kModel) != p.model || m.read32(p.task + kPose) != p.motion ||
        m.read32(p.motion) != p.index || m.read32(p.motion + 4) != p.tracks) {
        ++counts.poses_not;
        return;
    }
    std::set<std::uint32_t> done;  // two joints may share a key
    const auto blend3 = [&](std::uint32_t at, const std::array<float, 3>& from) {
        if (!in_ram(at) || !done.insert(at).second) return;
        for (std::uint32_t i = 0; i < 3; ++i)
            write_f32(m, at + 4 * i, from[i] + (read_f32(m, at + 4 * i) - from[i]) * t);
    };
    for (std::uint32_t j = 0; j < p.joints.size(); ++j) {
        const Joint& k = p.joints[j];
        const std::uint32_t track = p.tracks + 16 * j, now = m.read32(track), both = now & k.channels;
        if (both & 1u) blend3(m.read32(track + 4), k.position);
        if (both & 4u) blend3(m.read32(track + 12), k.scale);
        const std::uint32_t kind = now & 0x1Au, at = m.read32(track + 8);
        if (!kind || kind != (k.channels & 0x1Au) || (at & 1u) || !done.insert(at).second) continue;
        if (kind == 0x10u) {
            for (std::uint32_t i = 0; i < 3; ++i)
                m.write16(at + 2 * i, static_cast<std::uint16_t>(turn(k.rotation[i], m.read16(at + 2 * i), t)));
        } else if (kind == 2u) {
            for (std::uint32_t i = 0; i < 3; ++i) m.write32(at + 4 * i, turn(k.rotation[i], m.read32(at + 4 * i), t));
        } else if (kind == 8u) {
            Quat a{}, b{};
            for (std::uint32_t i = 0; i < 4; ++i) a[i] = std::bit_cast<float>(k.rotation[i]), b[i] = read_f32(m, at + 4 * i);
            const Quat q = mix(a, b, t);
            for (std::uint32_t i = 0; i < 4; ++i) write_f32(m, at + 4 * i, q[i]);
        }
    }
    // What is fixed to the head (face, headphones) is drawn by the head's own matrix.
    if (static_cast<std::int32_t>(m.read32(p.task + kHeadOn)) >= 0) blend_matrix(m, p.task + kHead, p.head, t);
    ++counts.poses;
}
