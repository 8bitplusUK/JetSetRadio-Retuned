// Jet Set Radio (PAL): what this port tells dreamcomp. Game facts with sources: docs/GAME-INTERNALS.md.
#include "dreamcomp/hook.h"
#include "dreamcomp/port.h"
#include "dreamcomp/settings.h"

#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dream/runtime/host_ext.h"
#include "dream/runtime/pvr/draw_tags.h"
#include "dream/runtime/system.h"

namespace {

// Widescreen (anamorphic). Flycast's widescreen table (core/cheats.cpp, MK-5105850 Jet Set Radio
// PAL) writes two words for 16:9: 0x8C32F9BC = 480.0 and 0x8C32F9EC = 0.75. Measured in JET.BIN
// (--dump at frames 2500 and 6000, title and first street): the game keeps 640.0 and 1.0 there
// (beside 480 / 320 / 240 at 0x8C32F9C0..C8: the screen size and centre), i.e. the view's width
// and horizontal scale; in general 640 * (4/3) / aspect and (4/3) / aspect. They are beyond the
// file (zero-initialised memory the game fills at start), so a word is written only
// while it still holds the original or our own last value; at 4:3 the originals go back.
struct WideWord {
    std::uint32_t addr;
    float original;
    std::uint32_t written = 0;
};
WideWord g_view_width{0x8C32F9BCu, 640.0f};
WideWord g_view_cx{0x8C32F9C4u, 320.0f};
WideWord g_view_clip_x{0x8C32F9DCu, 639.0f};
WideWord g_view_scale{0x8C32F9ECu, 1.0f};

std::uint32_t f32_bits(float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// Writes want_f while the word holds the original, our last value, or `derived` (what the game
// itself computes from our width); anything else (0 before set-up) is left alone.
void put(dream::Memory& m, WideWord& w, float want_f, float derived = -1.0f) {
    const std::uint32_t now = m.read32(w.addr);
    const bool ours = now == f32_bits(w.original) || now == w.written ||
                      (derived >= 0.0f && std::fabs(std::bit_cast<float>(now) - derived) < 0.01f);
    if (!ours)
        return;
    const std::uint32_t want = f32_bits(want_f);
    if (now != want)
        m.write32(w.addr, want);
    w.written = want;
}

// The view's (4/3) / aspect as last set: 1 at 4:3 and on the screens kept 4:3.
float g_view_k = 1.0f;

void set_view(dream::Memory& m, float aspect) {
    // Exactly 1 at 4:3, so the originals come back bit for bit (639.99997 otherwise).
    const float k = std::fabs(aspect - 4.0f / 3.0f) < 1e-3f ? 1.0f : (4.0f / 3.0f) / aspect;
    g_view_k = k;
    // Flycast's two words (k = 0.75 at 16:9): the width widens the view, the scale undoes the zoom
    // the narrower width brings (scale alone zooms in: checked 2026-12-21). The game derives the
    // screen centre and the right clip edge from the width (--dump at 16:9: 240.0 and 479.0), which
    // put the picture left of centre (owner 2026-12-21: character and logo off centre; the
    // character at 37.5 % of the width): both are put back to the full screen's every vblank.
    const float width = g_view_width.original * k;
    put(m, g_view_width, width);
    put(m, g_view_scale, g_view_scale.original * k);
    put(m, g_view_cx, g_view_cx.original, width * 0.5f);
    put(m, g_view_clip_x, g_view_clip_x.original, width - 1.0f);
}

void apply_widescreen(dream::System& sys, float aspect) { set_view(sys.memory, aspect); }

// The memory card screen (LOAD / SAVE, "Please select VM") and the garage's SYSTEM menu that leads
// to it (Save, Stage Score, Options) stay 4:3: their art is exactly one 4:3 screen wide, so a wider
// view shows black beside it (owner, 2026-12-21). They are drawn as on the console and their flat
// background is carried to the picture's edges. The stage map too: its map is one screen-wide
// picture, and the bubble, its text and the 3D icons placed on it only line up at 4:3 (owner,
// 2026-12-22). The game keeps one pointer per live task, indexed by task id (lookup 0x8C0B3E10,
// 0xA06 ids). The card screen is made by 0x8C029000 for loading and saving alike, the SYSTEM menu
// by 0x8C02836C (it stays alive under its pages), the stage map by 0x8C022B04.
constexpr std::uint32_t kTasks = 0x8C2E89B4u;
constexpr std::uint32_t kStageMapTask = 0x21Cu;
constexpr std::uint32_t kSystemMenuTask = 0x21Du;
constexpr std::uint32_t kCardScreenTask = 0x21Fu;

bool screen_4x3(dream::System& sys) {
    return sys.memory.read32(kTasks + 4u * kStageMapTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kSystemMenuTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kCardScreenTask) != 0;
}

// Culling at the sides (owner, 2026-12-21: scenery and objects vanish at 21:9). The game decides
// what is in view from the camera's horizontal angle, a 65536-per-turn word at +28 that stays the
// 4:3 one: 0x8C0C2FC8 (camera in r4) turns it into the left and right edges of the scenery's view,
// 0x8C06DB60 drops an object further than about 1.1 times half of it from the main camera's
// direction. Both get the angle the picture really covers, for the length of the call only: the
// projection, which reads the same word, is widened by set_view.
constexpr std::uint32_t kMainCamera = 0x8C2EB1D0u;
constexpr std::uint32_t kCameraAngle = 28u;

struct WideAngle {
    std::uint32_t addr = 0;  // 0: nothing to put back
    std::uint32_t original = 0;

    void widen(dream::Memory& m, std::uint32_t camera) {
        addr = 0;
        if (g_view_k == 1.0f)
            return;
        constexpr float kUnitsPerRadian = 65536.0f / 6.2831853f;
        const std::uint32_t angle = m.read32(camera + kCameraAngle);
        if (angle == 0 || angle >= 0x8000u)
            return;  // not a view angle
        const float half = std::atan(std::tan(static_cast<float>(angle) * 0.5f / kUnitsPerRadian) / g_view_k);
        addr = camera + kCameraAngle;
        original = angle;
        m.write32(addr, static_cast<std::uint32_t>(2.0f * half * kUnitsPerRadian));
    }
    void restore(dream::Memory& m) {
        if (addr != 0)
            m.write32(addr, original);
        addr = 0;
    }
};
WideAngle g_scenery_angle, g_object_angle;

// Draw tags, for the setting `smooth60` (docs/GAME-INTERNALS.md "Frame rate") and for telling flat
// 3D art from the HUD at wide shapes ("Widescreen"): which object and which
// model each piece of the display list belongs to, and where the model's vertices are. The draw pass 0x8C0B34D0 walks the task tree in
// 0x8C0B3614 with the task in r11, pushing the matrix (0x8C27A558) before each task's draw function
// and popping it (0x8C27A400) after; a task can draw up to three times, told apart by the call.
std::uint32_t g_object = 0, g_object_draw = 0;  // its key, and its draw number in the engine

std::uint32_t tag_mix(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = (a ^ (b * 0x9E3779B1u)) * 0x85EBCA6Bu;
    h = (h ^ (h >> 15)) * 0xC2B2AE35u;
    h ^= h >> 13;
    return h ? h : 1u;
}

// Slots of the buffer the current object has filled. A character's parts share corners at the
// joints: a later model's strips use slots an earlier one filled.
constexpr std::uint32_t kSlots = 0x2000u;
std::bitset<kSlots> g_slots;
std::uint32_t g_slot_end = 0;

void set_object(std::uint32_t object) {
    auto& tags = dream::pvr::draw_tags();
    g_object = object;
    if (g_slot_end)
        g_slots.reset();
    g_slot_end = 0;
    if (object)
        g_object_draw = tags.begin(object);
    else
        tags.end(g_object_draw = 0);
}

// The model functions of the library take the model in r4 (+0 vertex chunks, +4 strip chunks). They
// transform its vertices into the buffer at *0x8C32FA20 and then copy them from there into strips.
constexpr std::uint32_t kVertexBuffer = 0x8C32FA20u;
std::uint32_t g_model = 0, g_model_draw = 0;

bool tag_model(const dream::sh4::Ctx& c) {
    auto& tags = dream::pvr::draw_tags();
    if (tags.enabled) {
        g_model = c.r[4];
        g_model_draw = tags.begin(tag_mix(g_object, g_model), /*projected=*/true);
    }
    return false;
}

// Afterwards the buffer still holds every vertex, also those of strips that face away. A vertex
// chunk: type (0xFF ends the list), size in words, first slot, number of vertices. `stride` is a
// slot's size and `at` where x, y and 1 / distance are in it. A model out of view returns before
// transforming anything (r0 != 0).
void untag_model(const dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t stride,
                 std::uint32_t at) {
    auto& tags = dream::pvr::draw_tags();
    if (!tags.enabled)
        return;
    const auto in_ram = [](std::uint32_t a) { return (a & 0x1F000000u) == 0x0C000000u; };
    const std::uint32_t buffer = m.read32(kVertexBuffer);
    std::uint32_t chunk = in_ram(g_model) ? m.read32(g_model) : 0;
    if (tags.keep_points && g_model_draw && c.r[0] == 0 && in_ram(chunk) && in_ram(buffer)) {
        for (unsigned guard = 0; guard < 64 && in_ram(chunk); ++guard) {
            const std::uint32_t head = m.read32(chunk), slots = m.read32(chunk + 4);
            if ((head & 0xFFFFu) == 0xFFu)
                break;
            const std::uint32_t first = slots & 0xFFFFu, count = slots >> 16;
            if (first + count > kSlots)
                break;
            for (std::uint32_t i = first; i < first + count; ++i) g_slots.set(i);
            g_slot_end = std::max(g_slot_end, first + count);
            chunk += 4 + (head >> 16) * 4;
        }
        // Point n is slot n; one this object has not filled has no distance.
        tags.begin_points(g_model_draw);
        for (std::uint32_t i = 0; i < g_slot_end; ++i) {
            const std::uint32_t p = buffer + i * stride + at;
            if (g_slots.test(i))
                tags.add_point(g_model_draw, {std::bit_cast<float>(m.read32(p)),
                                              std::bit_cast<float>(m.read32(p + 4)),
                                              std::bit_cast<float>(m.read32(p + 8))});
            else
                tags.add_point(g_model_draw, {0.0f, 0.0f, 0.0f});
        }
    }
    g_model_draw = 0;
    tags.end(g_object_draw);
}

// Outline thickness (setting `outline`, docs/GAME-INTERNALS.md "Outlines"). A cel-shaded body part
// carries its outline in the same model: a dark shell of its own vertices, 0.05 to 0.1 units off the
// body along their normals, which point inwards. While such a model is drawn its shell is moved
// further out; afterwards the model is put back, so the game only ever sees its own data.
class Outlines {
public:
    float thickness = 1.0f;  // times the game's own

    void before(dream::Memory& m, std::uint32_t model) {
        after(m);
        if (thickness <= 1.0f || !in_ram(model))
            return;
        const std::uint32_t vertices = m.read32(model), strips = m.read32(model + 4);
        if (!in_ram(vertices) || !in_ram(strips))
            return;
        Entry& e = models_[model];
        if (e.check == 0 || e.check != check(m, vertices, strips, e)) {
            e = Entry{};
            study(m, vertices, strips, e);
            e.check = check(m, vertices, strips, e);
        }
        for (const std::uint32_t at : e.starts) note_slots(m, model, at);
        // Corners at a joint are often stored with the part drawn before: that part moves them
        // from its next drawing on.
        for (const std::uint32_t slot : e.borrowed)
            if (slot < kSlots && slots_[slot].model && slots_[slot].model != model)
                if (auto it = models_.find(slots_[slot].model); it != models_.end())
                    it->second.shell.try_emplace(slots_[slot].at, e.offset);
        for (const auto& [at, offset] : e.shell) {
            const float nx = dreamcomp::read_f32(m, at + 12), ny = dreamcomp::read_f32(m, at + 16),
                        nz = dreamcomp::read_f32(m, at + 20);
            const float n = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (!(n > 0.1f && n < 10.0f))
                continue;
            const float by = offset * (thickness - 1.0f) / n;
            const float normal[3] = {nx, ny, nz};
            for (std::uint32_t k = 0; k < 3; ++k) {
                const std::uint32_t was = m.read32(at + 4 * k);
                moved_.push_back({at + 4 * k, was});
                dreamcomp::write_f32(m, at + 4 * k, std::bit_cast<float>(was) - normal[k] * by);
            }
        }
    }
    void after(dream::Memory& m) {
        for (auto it = moved_.rbegin(); it != moved_.rend(); ++it) m.write32(it->first, it->second);
        moved_.clear();
    }

private:
    struct Entry {
        std::uint32_t probe = 0;               // one of its shell's vertices
        std::uint32_t check = 0;               // what the model looked like when it was studied
        float offset = 0.0f;                   // how far off the body its shell is
        std::vector<std::uint32_t> starts;     // its vertex chunks
        std::map<std::uint32_t, float> shell;  // vertex address -> how far off the body it is
        std::vector<std::uint32_t> borrowed;   // slots its shell uses but another part fills
    };
    struct Slot {
        std::uint32_t model = 0, at = 0;
    };
    static bool in_ram(std::uint32_t a) { return (a & 0x1F000000u) == 0x0C000000u; }

    // Models are loaded over each other from stage to stage: a cheap look at the data.
    std::uint32_t check(dream::Memory& m, std::uint32_t vertices, std::uint32_t strips, const Entry& e) {
        std::uint32_t h = tag_mix(vertices, strips);
        for (std::uint32_t i = 0; i < 6; ++i)
            h = tag_mix(h, tag_mix(m.read32(vertices + 4 * i), m.read32(strips + 4 * i)));
        if (e.probe)
            h = tag_mix(h, m.read32(e.probe));
        return h ? h : 1u;
    }

    // Vertex chunks: type (0x29: position and normal, 6 floats; 0xFF ends), words; first slot, count.
    void note_slots(dream::Memory& m, std::uint32_t model, std::uint32_t chunk) {
        const std::uint32_t slots = m.read32(chunk + 4), first = slots & 0xFFFFu, count = slots >> 16;
        for (std::uint32_t i = 0; i < count && first + i < kSlots; ++i)
            slots_[first + i] = {model, chunk + 8 + 24 * i};
    }

    void study(dream::Memory& m, std::uint32_t chunk, std::uint32_t strips, Entry& e) {
        std::map<std::uint32_t, std::uint32_t> at;  // slot -> address
        for (unsigned guard = 0; guard < 64 && in_ram(chunk); ++guard) {
            const std::uint32_t head = m.read32(chunk), slots = m.read32(chunk + 4);
            if ((head & 0xFFu) == 0xFFu)
                break;
            const std::uint32_t count = slots >> 16;
            if ((head & 0xFFu) != 0x29u || (head >> 16) != 1 + 6 * count)
                return;
            e.starts.push_back(chunk);
            for (std::uint32_t i = 0; i < count; ++i) at[(slots & 0xFFFFu) + i] = chunk + 8 + 24 * i;
            chunk += 4 + (head >> 16) * 4;
        }
        // Strip chunks: type and flags (bit 0: not lit), words; the shell is not lit, the body is.
        std::set<std::uint32_t> body;
        std::vector<std::set<std::uint32_t>> unlit;
        const auto half = [&m](std::uint32_t a) {
            return static_cast<std::uint32_t>((m.read32(a & ~3u) >> ((a & 2u) * 8)) & 0xFFFFu);
        };
        for (unsigned guard = 0; guard < 512 && in_ram(strips); ++guard) {
            const std::uint32_t head = half(strips), type = head & 0xFFu;
            if (type == 0xFFu)
                break;
            if (type < 8) {
                strips += 2;
            } else if (type < 16) {
                strips += 4;
            } else if (type < 0x40) {
                if (type >= 0x20)
                    return;
                strips += 4 + 2 * half(strips + 2);
            } else {
                if (type > 0x42)
                    return;
                const std::uint32_t words = half(strips + 2), info = half(strips + 4);
                const std::uint32_t step = type == 0x40u ? 2u : 6u, extra = (info >> 14) * 2;
                const std::uint32_t end = strips + 4 + 2 * words;
                std::uint32_t p = strips + 6;
                std::set<std::uint32_t>& used =
                    (head & 0x100u) ? unlit.emplace_back() : body;
                for (std::uint32_t s = 0; s < (info & 0x3FFFu) && p < end; ++s) {
                    const int length = static_cast<std::int16_t>(half(p));
                    p += 2;
                    for (int i = 0; i < std::abs(length) && p < end; ++i) {
                        used.insert(half(p));
                        p += step + (i >= 2 ? extra : 0);
                    }
                }
                strips = end;
            }
        }
        for (const auto& part : unlit) study_shell(m, at, body, part, e);
    }

    // A shell: nearly every vertex has a body vertex close by, straight along its normal.
    static void study_shell(dream::Memory& m, const std::map<std::uint32_t, std::uint32_t>& at,
                            const std::set<std::uint32_t>& body, const std::set<std::uint32_t>& part,
                            Entry& e) {
        const auto place = [&m](std::uint32_t a) {
            return std::array<float, 3>{dreamcomp::read_f32(m, a), dreamcomp::read_f32(m, a + 4),
                                        dreamcomp::read_f32(m, a + 8)};
        };
        if (part.size() * body.size() > 400'000)
            return;
        std::vector<float> off;
        std::vector<std::uint32_t> own, borrowed;
        std::size_t straight = 0;
        for (const std::uint32_t slot : part) {
            const auto it = at.find(slot);
            if (it == at.end()) {
                borrowed.push_back(slot);
                continue;
            }
            if (body.count(slot))
                return;
            own.push_back(it->second);
            const auto p = place(it->second), n = place(it->second + 12);
            float best = 1e30f, along = 0.0f;
            for (const std::uint32_t b : body) {
                const auto to = at.find(b);
                if (to == at.end())
                    continue;
                const auto q = place(to->second);
                const float x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2];
                const float d = std::sqrt(x * x + y * y + z * z);
                if (d < best) {
                    best = d;
                    along = d > 0.0f ? (x * n[0] + y * n[1] + z * n[2]) / d : 0.0f;
                }
            }
            if (best < 1e30f)
                off.push_back(best);
            straight += along < -0.7f;
        }
        if (own.size() < 4 || off.size() < own.size() || straight * 3 < own.size() * 2)
            return;
        std::nth_element(off.begin(), off.begin() + static_cast<std::ptrdiff_t>(off.size() / 2), off.end());
        const float offset = off[off.size() / 2];
        if (!(offset > 0.01f && offset < 0.5f))
            return;
        e.offset = offset;
        e.probe = own.front();
        for (const std::uint32_t a : own) e.shell.try_emplace(a, offset);
        e.borrowed.insert(e.borrowed.end(), borrowed.begin(), borrowed.end());
    }

    std::unordered_map<std::uint32_t, Entry> models_;
    std::array<Slot, kSlots> slots_{};
    std::vector<std::pair<std::uint32_t, std::uint32_t>> moved_;  // address, the game's own value
};
Outlines g_outlines;

// Right-stick camera (docs/GAME-INTERNALS.md "The follow camera"). The normal follow routine
// 0x8C01F600 (r4 camera task, r5 player) keeps the direction the wanted eye already has from the
// player, holds it 30 to 43 units away and sets the heights; easing and the wall rays come after it.
// So the stick turns that direction on the way in, and raises or lowers the eye on the way out.
// Player states 3 to 6 (rails, walls) have a routine each, 0x8C01F9A0 to 0x8C020048, which ease the
// eye towards an angle fixed to the rail. There the stick's turn is an offset on top: the routine
// gets its own eye back every step, and the offset eases to nothing after release.
// Graffiti, events and replays use other routines and are not touched.
constexpr std::uint32_t kEye = 0x88u, kLook = 0xA0u;       // camera task: wanted, x y z
constexpr std::uint32_t kPlayerPos = 0xB8u, kSnap = 0x84u;  // player: x y z; L asks for the snap
constexpr float kDegree = 3.14159265f / 180.0f;

struct CameraStick {
    // Settings, read every vblank.
    bool on = true;
    float speed = 5.0f * kDegree;  // a step (1/30 s) at full push
    float sign_x = 1.0f, sign_y = 1.0f;
    std::uint64_t vblank = 0, live = 0, ran = 0;  // now; the pad last fed a player; last follow

    std::uint32_t camera = 0, player = 0;
    int hold = 0;                // steps the player's direction is still kept
    float dir_x = 0, dir_z = 1;  // it, from the player to the eye
    float pitch = 0;             // added to the eye's elevation, radians
    float moved_x = 0, moved_z = 0;  // what was added to the eye, taken back at the next step
    // Rails: the game's own eye, put back whole: the wall rays may have moved the one shown.
    bool turned = false, railed = false;
    float own_x = 0, own_y = 0, own_z = 0;
    float yaw = 0;               // rails: the turn added to the game's own direction, radians
    float last_x = 0, last_z = 0;    // the player, to tell skating from standing

    void clear() {
        hold = 0;
        pitch = yaw = moved_x = moved_z = 0.0f;
        turned = railed = false;
    }
};
CameraStick g_cam;

void camera_settings(dream::System&, dreamcomp::Settings& s) {
    ++g_cam.vblank;
    g_outlines.thickness = std::clamp(static_cast<float>(std::atof(s.get("outline", "1").c_str())), 1.0f, 4.0f);
    // JSR_CAMERA_DEMO=1: the stick also works in demos, which grind; for tests.
    static const bool demo = std::getenv("JSR_CAMERA_DEMO") != nullptr;
    if (demo)
        g_cam.live = g_cam.vblank;
    g_cam.on = s.get_bool("camera_stick", true);
    g_cam.speed = static_cast<float>(std::clamp(s.get_int("camera_speed", 50), 10, 100)) * 0.1f * kDegree;
    g_cam.sign_x = s.get_bool("camera_invert_x", false) ? -1.0f : 1.0f;
    g_cam.sign_y = s.get_bool("camera_invert_y", false) ? -1.0f : 1.0f;
}

void camera_before(dream::Memory& m, std::uint32_t camera, std::uint32_t player) {
    using dreamcomp::read_f32;
    using dreamcomp::write_f32;
    CameraStick& s = g_cam;
    // Another camera, or the follow routine was away: the eye is not where the last step left it.
    if (camera != s.camera || player != s.player || s.vblank - s.ran > 4)
        s.clear();
    s.camera = camera;
    s.player = player;
    s.ran = s.vblank;
    const float px = read_f32(m, player + kPlayerPos), pz = read_f32(m, player + kPlayerPos + 8);
    const bool still = std::hypot(px - s.last_x, pz - s.last_z) < 0.05f;
    s.last_x = px;
    s.last_z = pz;
    float ex = read_f32(m, camera + kEye), ez = read_f32(m, camera + kEye + 8);
    const bool lifted = s.moved_x != 0.0f || s.moved_z != 0.0f;
    ex = s.turned && s.railed ? s.own_x : ex - s.moved_x;
    ez = s.turned && s.railed ? s.own_z : ez - s.moved_z;
    s.moved_x = s.moved_z = 0.0f;
    s.turned = s.railed = false;
    if (s.yaw != 0.0f) {  // off a rail: go on from the direction shown
        const float cs = std::cos(s.yaw), sn = std::sin(s.yaw), x = ex - px, z = ez - pz;
        const float n = std::max(std::hypot(x, z), 0.001f);
        s.dir_x = (x * cs - z * sn) / n;
        s.dir_z = (x * sn + z * cs) / n;
        s.hold = std::max(s.hold, 1);
        s.yaw = 0.0f;
    }

    dream::host::CameraStick stick;
    if (s.on && s.vblank - s.live <= 4 && m.read32(player + kSnap) == 0)
        stick = dream::host::camera_stick();
    const float dx = ex - px, dz = ez - pz, far = std::hypot(dx, dz);
    if ((stick.x != 0.0f || stick.y != 0.0f) && far > 1.0f) {
        if (s.hold == 0) {
            s.dir_x = dx / far;
            s.dir_z = dz / far;
        }
        s.hold = 45;
        const float a = stick.x * s.sign_x * s.speed, cs = std::cos(a), sn = std::sin(a);
        const float x = s.dir_x * cs - s.dir_z * sn, z = s.dir_x * sn + s.dir_z * cs;
        const float n = std::hypot(x, z);
        s.dir_x = x / n;
        s.dir_z = z / n;
        s.pitch += stick.y * s.sign_y * s.speed * 0.6f;
    } else if (s.hold > 0 && !still) {
        --s.hold;
    } else if (s.hold == 0) {
        s.pitch = std::fabs(s.pitch) < 0.002f ? 0.0f : s.pitch * 0.92f;
    }
    if (s.hold > 0 && far > 1.0f) {
        ex = px + s.dir_x * far;
        ez = pz + s.dir_z * far;
    }
    if (s.hold > 0 || lifted) {
        write_f32(m, camera + kEye, ex);
        write_f32(m, camera + kEye + 8, ez);
    }
}

void camera_rail_before(dream::Memory& m, std::uint32_t camera, std::uint32_t player) {
    using dreamcomp::read_f32;
    using dreamcomp::write_f32;
    CameraStick& s = g_cam;
    if (camera != s.camera || player != s.player || s.vblank - s.ran > 4)
        s.clear();
    s.camera = camera;
    s.player = player;
    s.ran = s.vblank;
    s.last_x = read_f32(m, player + kPlayerPos);
    s.last_z = read_f32(m, player + kPlayerPos + 8);
    if (s.turned) {
        // The main step has just carried the eye along with what the player rides on (0x8C01E1FC)
        // and measured the distance to the look point (+0xBC) from the eye shown.
        const float x = s.own_x + read_f32(m, player + 0x820u), z = s.own_z + read_f32(m, player + 0x828u);
        write_f32(m, camera + kEye, x);
        write_f32(m, camera + kEye + 4, s.own_y + read_f32(m, player + 0x824u));
        write_f32(m, camera + kEye + 8, z);
        write_f32(m, camera + 0xBCu, std::hypot(x - read_f32(m, camera + kLook),
                                                z - read_f32(m, camera + kLook + 8)));
    }
    s.moved_x = s.moved_z = 0.0f;
    s.turned = s.railed = false;
    dream::host::CameraStick stick;
    if (s.on && s.vblank - s.live <= 4 && m.read32(player + kSnap) == 0)
        stick = dream::host::camera_stick();
    if (stick.x != 0.0f || stick.y != 0.0f) {
        s.hold = 45;
        s.yaw = std::remainder(s.yaw + stick.x * s.sign_x * s.speed, 360.0f * kDegree);
        s.pitch += stick.y * s.sign_y * s.speed * 0.6f;
    } else if (s.hold > 0) {
        --s.hold;
    } else {
        s.yaw = std::fabs(s.yaw) < 0.002f
                    ? 0.0f
                    : s.yaw - std::clamp(s.yaw * 0.08f, -5.0f * kDegree, 5.0f * kDegree);
        s.pitch = std::fabs(s.pitch) < 0.002f ? 0.0f : s.pitch * 0.92f;
    }
}

// `rail`: turn about the look point, as the rail routines do, by the yaw as well.
void camera_after(dream::Memory& m, bool rail) {
    using dreamcomp::read_f32;
    using dreamcomp::write_f32;
    CameraStick& s = g_cam;
    if (s.pitch == 0.0f && (!rail || s.yaw == 0.0f))
        return;
    const std::uint32_t centre = rail ? s.camera + kLook : s.player + kPlayerPos;
    const float px = read_f32(m, centre), pz = read_f32(m, centre + 8);
    const float ex = read_f32(m, s.camera + kEye), ez = read_f32(m, s.camera + kEye + 8);
    const float look = read_f32(m, s.camera + kLook + 4);
    const float up = read_f32(m, s.camera + kEye + 4) - look;
    const float dx = ex - px, dz = ez - pz, far = std::hypot(dx, dz);
    if (far < 1.0f)
        return;
    // Around the look point, 14 units above the feet: from just above the ground to well above.
    const float own = std::atan2(up, far);
    const float to = std::clamp(own + s.pitch, std::min(own, -12.0f * kDegree), std::max(own, 65.0f * kDegree));
    s.pitch = to - own;
    const float reach = std::hypot(up, far), scale = reach * std::cos(to) / far;
    const float yaw = rail ? s.yaw : 0.0f, cs = std::cos(yaw), sn = std::sin(yaw);
    s.turned = true;
    s.railed = rail;
    s.own_x = ex;
    s.own_y = look + up;
    s.own_z = ez;
    s.moved_x = (dx * cs - dz * sn) * scale - dx;
    s.moved_z = (dx * sn + dz * cs) * scale - dz;
    write_f32(m, s.camera + kEye, ex + s.moved_x);
    write_f32(m, s.camera + kEye + 4, look + reach * std::sin(to));
    write_f32(m, s.camera + kEye + 8, ez + s.moved_z);
}

const dreamcomp::PortInfo kInfo = [] {
    dreamcomp::PortInfo p;
    p.id = "jetsetradio";
    p.title = "Jet Set Radio Retuned";
    // The owner's "Action HUD" menu design (Action HUD-html.zip, 2026-12-21): dreamcomp's
    // "action" layout, styled in frontend/port.rcss. Launcher: Start Game, Settings, Quit, in the
    // same button style. A 5 s hint names the menu key (Escape: the game does not read the
    // keyboard). The game holds while the menu is open, as in Outtrigger.
    p.menu_layout = "action";
    p.launcher_minimal = true;
    p.menu_hint_seconds = 5.0f;
    p.pause_in_menu = true;
    // The Updates card checks this repository's releases (one request when someone plays; the
    // setting check_updates = false stops it). update.ps1 in a release installs one.
    p.update_repo = "8bitplusUK/JetSetRadio-Retuned";
    // Aspect ratio: 4:3, 16:10, 16:9 or 21:9 in the menu (the owner's choice, 2026-12-21, as
    // Outtrigger); new players start at 16:9, a saved choice wins.
    p.widescreen = &apply_widescreen;
    p.max_aspect = 21.0f / 9.0f;
    p.fixed_aspects = true;
    p.keep_4x3 = &screen_4x3;
    // The HUD keeps its 4:3 proportions: Jet Grind Radio's rule (dreamcomp docs/HUD.md), the same
    // engine and art: the HUD is flat polygons, not sprites, at 1/w 1.11-6.67, 3D below 0.05.
    p.hud.enabled = true;
    p.hud.polygons = true;
    // JSR: 1.0, not JGR's 1.05: the title screen's 2D layer (logo, PRESS START) is flat at exactly
    // 1/w 1.0 and stayed stretched (owner 2026-12-21). 3D pieces reach 1.0 only unflat (clipped).
    p.hud.overlay_z = 1.0f;
    // Depth alone decides (JSR, 2026-12-21): the loading screen's "NOW LOADING" is flat 3D polygons
    // at one 1/w (0.0118), which the shared-depth test took for HUD and squeezed a second time.
    p.hud.min_shared = 0xFFFFFFFFu;
    p.draw_tags = true;
    p.camera_stick = true;
    p.on_vblank = &camera_settings;
    // Not yet: idle skip (docs/PLAN.md phase 04).
    //
    // Frame interpolation off by default (fps = 60; a player can still choose auto or 120). On the
    // owner's 175 Hz display the default (auto) blended frames, and the blended frames tore moving
    // characters at their edges: only 72-76 % of vertices pair between consecutive frames in this
    // game (dreamcomp's gate is 95 %), and mispaired strips draw streaks and slivers. Real frames
    // are clean. Owner's report and DREAM_SHOT_INTERP captures, 2026-12-21 (docs/GAME-INTERNALS.md).
    p.outline = true;
    p.default_settings = "fps=60;aspect=16:9";
    return p;
}();
dreamcomp::RegisterPort g_register(kInfo);

}  // namespace

// Such a screen's first frame is built before the next vblank: the 4:3 view goes in as its task is
// made (without this, one frame showed it squeezed twice).
DC_HOOK_EXIT(stage_map_open) { set_view(m, 4.0f / 3.0f); }
DC_HOOK_EXIT(system_menu_open) { set_view(m, 4.0f / 3.0f); }
DC_HOOK_EXIT(card_screen_open) { set_view(m, 4.0f / 3.0f); }

static void camera_log(dream::Memory& m) {
    // JSR_CAMERA_LOG=1: the camera and player at every step, for tests.
    static const bool log = std::getenv("JSR_CAMERA_LOG") != nullptr;
    if (log) {
        const auto f = [&](std::uint32_t a) { return static_cast<double>(dreamcomp::read_f32(m, a)); };
        const CameraStick& s = g_cam;
        std::printf("camera %llu: player %.2f %.2f %.2f eye %.2f %.2f %.2f shown %.2f %.2f %.2f state %u "
                    "snap %u live %d hold %d pitch %.1f yaw %.1f look %.2f %.2f %.2f own %.2f %.2f %.2f\n",
                    static_cast<unsigned long long>(s.vblank), f(s.player + 0xB8), f(s.player + 0xBC),
                    f(s.player + 0xC0), f(s.camera + 0x88), f(s.camera + 0x8C), f(s.camera + 0x90),
                    f(s.camera + 0x7C), f(s.camera + 0x80), f(s.camera + 0x84),
                    m.read32(s.player + 0x80), m.read32(s.player + 0x84), s.vblank - s.live <= 4 ? 1 : 0,
                    s.hold, static_cast<double>(s.pitch / kDegree), static_cast<double>(s.yaw / kDegree),
                    f(s.camera + 0xA0), f(s.camera + 0xA4), f(s.camera + 0xA8),
                    static_cast<double>(s.own_x), static_cast<double>(s.own_y),
                    static_cast<double>(s.own_z));
    }
}
DC_HOOK_ENTRY(camera_follow) {
    camera_before(m, c.r[4], c.r[5]);
    return false;
}
DC_HOOK_EXIT(camera_follow) {
    camera_after(m, false);
    camera_log(m);
}
#define CAMERA_RAIL(name)                      \
    DC_HOOK_ENTRY(name) {                      \
        camera_rail_before(m, c.r[4], c.r[5]); \
        return false;                          \
    }                                          \
    DC_HOOK_EXIT(name) {                       \
        camera_after(m, true);                 \
        camera_log(m);                         \
    }
CAMERA_RAIL(camera_rail_a)
CAMERA_RAIL(camera_rail_b)
CAMERA_RAIL(camera_rail_c)
CAMERA_RAIL(camera_rail_d)
#undef CAMERA_RAIL
// L put the camera behind the character, or the game placed it anew: the stick's angle is gone.
DC_HOOK_ENTRY(camera_snap) {
    g_cam.clear();
    return false;
}
DC_HOOK_ENTRY(camera_reset) {
    g_cam.clear();
    return false;
}
// The pad feeds a player (r4: input object, +0x88 port); demos and replays do not come here.
DC_HOOK_ENTRY(live_pad) {
    if (m.read32(c.r[4] + 0x88u) == 0)
        g_cam.live = g_cam.vblank;
    return false;
}

DC_HOOK_ENTRY(draw_push) {
    if (dream::pvr::draw_tags().enabled) {
        const std::uint32_t from = c.pr & 0x1FFFFFFFu;
        const std::uint32_t pass =
            from == 0x0C0B36C6u ? 1u : from == 0x0C0B36FAu ? 2u : from == 0x0C0B37ACu ? 3u : 0u;
        if (pass)
            set_object((c.r[11] & 0x00FFFFFCu) | pass);
    }
    return false;
}
DC_HOOK_ENTRY(draw_pop) {
    if (dream::pvr::draw_tags().enabled) {
        const std::uint32_t from = c.pr & 0x1FFFFFFFu;
        if (from == 0x0C0B36E2u || from == 0x0C0B379Cu || from == 0x0C0B3832u)
            set_object(0);
    }
    return false;
}
bool draw_model(const dream::sh4::Ctx& c, dream::Memory& m) {
    g_outlines.before(m, c.r[4]);
    return tag_model(c);
}
DC_HOOK_ENTRY(model_a) { return draw_model(c, m); }
DC_HOOK_EXIT(model_a) { untag_model(c, m, 16, 0); g_outlines.after(m); }
DC_HOOK_ENTRY(model_b) { return draw_model(c, m); }
DC_HOOK_EXIT(model_b) { untag_model(c, m, 32, 4); g_outlines.after(m); }
DC_HOOK_ENTRY(model_c) { return draw_model(c, m); }
DC_HOOK_EXIT(model_c) { untag_model(c, m, 16, 0); g_outlines.after(m); }
DC_HOOK_ENTRY(model_d) { return draw_model(c, m); }
DC_HOOK_EXIT(model_d) { untag_model(c, m, 32, 4); g_outlines.after(m); }

DC_HOOK_ENTRY(scenery_view) {
    g_scenery_angle.widen(m, c.r[4]);
    return false;
}
DC_HOOK_EXIT(scenery_view) { g_scenery_angle.restore(m); }
DC_HOOK_ENTRY(object_in_view) {
    g_object_angle.widen(m, kMainCamera);
    return false;
}
DC_HOOK_EXIT(object_in_view) { g_object_angle.restore(m); }
