// Jet Set Radio (PAL): what this port tells dreamcomp. Game facts with sources: docs/GAME-INTERNALS.md.
#include "radio_colours.h"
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

namespace dream::gen {
// Generated: matrix pop, push and multiply (r4 0, r5 a matrix); draw a skate's star (r4 its task).
void fn_0c27a400(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c27a558(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c27a08c(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c044874(dream::sh4::Ctx& c, dream::Memory& m);
}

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
constexpr std::uint32_t kGraffitiTask = 0x223u;     // choose or make graffiti; opened and
constexpr std::uint32_t kMusicPlayerTask = 0xA04u;  // left through black, so no hook is needed

// JSR_TASK_LOG=1: which of the 0xA06 tasks come and go; for finding a screen's.
void log_tasks(dream::System& sys, std::uint64_t vblank) {
    static const bool on = std::getenv("JSR_TASK_LOG") != nullptr;
    static std::array<bool, 0xA06> alive{};
    for (std::uint32_t i = 0; on && i < alive.size(); ++i) {
        const bool now = sys.memory.read32(kTasks + 4u * i) != 0;
        if (now != std::exchange(alive[i], now))
            std::printf("task %llu: 0x%x %s\n", static_cast<unsigned long long>(vblank), i,
                        now ? "made" : "gone");
    }
}

bool screen_4x3(dream::System& sys) {
    return sys.memory.read32(kTasks + 4u * kStageMapTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kSystemMenuTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kCardScreenTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kGraffitiTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kMusicPlayerTask) != 0;
}

// The graffiti pages park unused keys beside the screen; saving one is the card screen, whose
// background goes on to the sides.
bool screen_black_sides(dream::System& sys) {
    return sys.memory.read32(kTasks + 4u * kGraffitiTask) != 0 &&
           sys.memory.read32(kTasks + 4u * kCardScreenTask) == 0;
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

void close_model(dream::Memory& m, bool drawn = true);

void set_object(dream::Memory& m, std::uint32_t object) {
    close_model(m);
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
std::uint32_t g_slot_size = 16, g_slot_place = 0;  // of the function drawing it, see close_model()

bool tag_model(const dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t stride, std::uint32_t at) {
    auto& tags = dream::pvr::draw_tags();
    if (tags.enabled) {
        close_model(m);
        g_slot_size = stride;
        g_slot_place = at;
        g_model = c.r[4];
        g_model_draw = tags.begin(tag_mix(g_object, g_model), /*projected=*/true);
    }
    return false;
}

// Afterwards the buffer still holds every vertex, also those of strips that face away. A vertex
// chunk: type (0xFF ends the list), size in words, first slot, number of vertices. `stride` is a
// slot's size and `at` where x, y and 1 / distance are in it. A model out of view returns before
// transforming anything (r0 != 0).
//
// Now and then the console switches threads inside a model function, and the engine then finishes it by
// another way, without the hook at its end: about one model in 1,500.
// Such a model had no points, and in the picture half way it moved a little differently from what
// lies on it: the garage's floor covered the artwork painted on it. So the next model or object
// closes one that is still open. Models are never drawn inside one another, and until the next one
// the buffer still holds this one's vertices.
void close_model(dream::Memory& m, bool drawn) {
    auto& tags = dream::pvr::draw_tags();
    if (!tags.enabled || !g_model_draw)
        return;
    const std::uint32_t stride = g_slot_size, at = g_slot_place;
    const auto in_ram = [](std::uint32_t a) { return (a & 0x1F000000u) == 0x0C000000u; };
    const std::uint32_t buffer = m.read32(kVertexBuffer);
    std::uint32_t chunk = in_ram(g_model) ? m.read32(g_model) : 0;
    if (tags.keep_points && drawn && in_ram(chunk) && in_ram(buffer)) {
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

// Grind Boost (docs/GAME-INTERNALS.md "Grinding"): X on a rail adds a fifth to the speed, up to the
// character's own top speed there, with another of the game's six grind stances and a spray of its
// own grind spark. The game reads A, B, L and R in play, never X.
constexpr std::uint32_t kPads = 0x8C2E616Cu, kPadX = 0x400u;  // 12 bytes a port: buttons held
constexpr std::uint32_t kPlayerInput = 0x18u, kPlayerAnim = 0x78u, kPlayerStats = 0x88u;
constexpr std::uint32_t kPlayerVelocity = 0xD0u, kPlayerSpeed = 0xDCu, kPlayerStance = 0x1E4u;
constexpr std::uint32_t kPlayerSkates = 0x768u;  // left, right: x y z
constexpr std::uint32_t kStanceAnims = 0x8C10E260u;
// The pose step mixes a new animation in: weight at +0x5B8, raised each step by the rate in the
// animation's row (64 bytes, the second half when the player's +0x1DC is set).
constexpr std::uint32_t kAnimRows = 0x8C10C0C8u, kPlayerPosed = 0x600u, kPlayerFade = 0x5B8u;

struct GrindBoost {
    bool on = false;
    std::uint64_t vblank = 0;
    std::uint32_t input = 0;  // the player's input object the pad last fed, and when
    std::uint64_t fed = 0;
    bool held = false, pressed = false;
    std::uint32_t player = 0;  // in the speed step now
    std::uint32_t seed = 0x2545F491u;
    struct Spark {
        float x, y, z, vx, vy, vz, size;
        int life;
        std::uint32_t id;
        float a, b;  // turned by
    };
    std::vector<Spark> sparks;
    std::uint32_t sparks_of = 0, next_id = 0;
    bool drawing = false;
    std::uint32_t fade_of = 0, fade_anim = 0, row = 0, row_rate = 0;
    int fade = 0;  // steps into it

    // The grind stances have rate 1, a cut, where most moves take 6 steps. After a boost the
    // game's own mix is used, eased in over kFadeSteps; landing on a rail stays a cut.
    static int fade_steps() {  // JSR_BOOST_FADE=N, for tests; 0: the cut
        static const int n = [] {
            const char* e = std::getenv("JSR_BOOST_FADE");
            return e ? std::atoi(e) : 8;
        }();
        return n;
    }
    void pose_begin(dream::Memory& m, std::uint32_t p) {
        if (!fade_of || p != fade_of)
            return;
        const bool changes = m.read32(p + kPlayerPosed) != m.read32(p + kPlayerAnim);
        if (m.read32(p + kPlayerAnim) != fade_anim || changes != (fade == 0) || fade >= fade_steps()) {
            fade_of = 0;  // done, or the game has gone on to another move: its own rate again
            return;
        }
        const float t = static_cast<float>(++fade) / static_cast<float>(fade_steps() + 1);
        const float weight = t * t * (3.0f - 2.0f * t);
        if (changes) {  // the step takes its first weight from the row: lent, put back at the end
            row = kAnimRows + 64u * fade_anim + (m.read32(p + 0x1DCu) ? 32u : 0u) + 0x10u;
            row_rate = m.read32(row);
            dreamcomp::write_f32(m, row, weight);
        } else {
            dreamcomp::write_f32(m, p + kPlayerFade, weight);
        }
    }
    void pose_end(dream::Memory& m) {
        if (row)
            m.write32(std::exchange(row, 0u), row_rate);
    }

    float random() {  // 0 to 1, its own: the game's sequence stays as it was
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    }
    // JSR_BOOST_AT=F,F,...: presses at these vblanks, in demos too; for tests.
    bool test_press() {
        static std::vector<std::uint64_t> at = [] {
            std::vector<std::uint64_t> v;
            const char* e = std::getenv("JSR_BOOST_AT");
            while (e && *e) {
                char* end = nullptr;
                v.push_back(std::strtoull(e, &end, 10));
                e = end && *end == ',' ? end + 1 : nullptr;
            }
            return v;
        }();
        if (at.empty() || vblank < at.front())
            return false;
        at.erase(at.begin());
        return true;
    }
    void pad(dream::Memory& m, std::uint32_t object) {
        const std::uint32_t port = m.read32(object + 0x88u);
        if (port != 0)
            return;
        const bool now = (m.read32(kPads) & kPadX) != 0;
        pressed = now && !held;
        held = now;
        input = object;
        fed = vblank;
    }
    void after_speed(dream::Memory& m) {
        using dreamcomp::read_f32;
        const std::uint32_t p = std::exchange(player, 0u);
        if (!on || !p)
            return;
        const bool live = fed && vblank - fed <= 4 && m.read32(p + kPlayerInput) == input;
        const bool press = (live && std::exchange(pressed, false)) || test_press();
        const float speed = read_f32(m, p + kPlayerSpeed);
        static const bool log = std::getenv("JSR_BOOST_LOG") != nullptr;
        const float top = read_f32(m, m.read32(p + kPlayerStats) + 0x70u);
        if (log)
            std::printf("grind %llu: speed %.4f top %.4f stance %u%s\n",
                        static_cast<unsigned long long>(vblank), static_cast<double>(speed),
                        static_cast<double>(top), m.read32(p + kPlayerStance), press ? " press" : "");
        if (!press || speed == 0.0f || std::fabs(speed) >= top * 0.999f)
            return;
        dreamcomp::write_f32(m, p + kPlayerSpeed,
                             std::copysign(std::min(std::fabs(speed) * 1.2f, top), speed));
        const std::uint32_t stance =
            (m.read32(p + kPlayerStance) + 1u + std::min(4u, static_cast<std::uint32_t>(random() * 5.0f))) % 6u;
        m.write32(p + kPlayerStance, stance);
        m.write32(p + kPlayerAnim, m.read32(kStanceAnims + 4u * stance));
        fade_of = p;
        fade_anim = m.read32(p + kPlayerAnim);
        fade = 0;
        spray(m, p);
    }
    void spray(dream::Memory& m, std::uint32_t p) {
        using dreamcomp::read_f32;
        if (sparks_of != p)
            sparks.clear();
        sparks_of = p;
        stepped = vblank;
        const float vx = read_f32(m, p + kPlayerVelocity), vy = read_f32(m, p + kPlayerVelocity + 4),
                    vz = read_f32(m, p + kPlayerVelocity + 8);
        for (int i = 0; i < 16 && sparks.size() < 48; ++i) {
            const std::uint32_t at = p + kPlayerSkates + 12u * static_cast<std::uint32_t>(i & 1);
            const float carry = 0.35f + 0.45f * random();  // they fall behind the skates
            sparks.push_back({read_f32(m, at), read_f32(m, at + 4), read_f32(m, at + 8),
                              vx * carry + (random() - 0.5f) * 1.6f, vy * carry + 0.5f + random() * 1.1f,
                              vz * carry + (random() - 0.5f) * 1.6f, 0.25f + 0.35f * random(),
                              8 + static_cast<int>(random() * 8.0f), next_id++,
                              random() * 6.283f, random() * 6.283f});
        }
    }
    // Once a step, from the task that places the left skate's star (+0x18 the player, +0x6C the
    // skate): the sparks fly on. Two steps without it (another scene, a cut) and they are gone.
    void step(dream::Memory& m, std::uint32_t task) {
        if (sparks.empty() || m.read32(task + 0x6Cu) != 0 || m.read32(task + 0x18u) != sparks_of)
            return;
        if (!on || vblank - stepped > 12)
            sparks.clear();
        stepped = vblank;
        for (Spark& s : sparks) {
            s.x += s.vx;
            s.y += s.vy;
            s.z += s.vz;
            s.vy -= 0.14f;
            --s.life;
        }
        std::erase_if(sparks, [](const Spark& s) { return s.life <= 0; });
    }
    // The game has drawn that star: view pushed, the task's matrix (+0x2C) multiplied on, then the
    // draw function. The same again for each spark with a matrix of its own, lent to the task.
    void draw(dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t task) {
        if (drawing || sparks.empty() || m.read32(task + 0x6Cu) != 0 || m.read32(task + 0x18u) != sparks_of ||
            vblank - stepped > 12)
            return;
        std::array<std::uint32_t, 16> own{};
        for (std::uint32_t i = 0; i < 16; ++i)
            own[i] = m.read32(task + 0x2Cu + 4u * i);
        const std::uint32_t shown = m.read32(task + 0x70u), object = g_object;
        drawing = true;
        m.write32(task + 0x70u, 1);
        for (const Spark& s : sparks) {
            const float size = s.size * std::min(1.0f, static_cast<float>(s.life) / 5.0f);
            const float ca = std::cos(s.a) * size, sa = std::sin(s.a) * size, cb = std::cos(s.b), sb = std::sin(s.b);
            const float t[16] = {ca,      sa * cb,  sa * sb, 0, -sa, ca * cb, ca * sb, 0,
                                 0,       -sb * size, cb * size, 0, s.x, s.y,   s.z,     1};
            for (std::uint32_t i = 0; i < 16; ++i)
                dreamcomp::write_f32(m, task + 0x2Cu + 4u * i, t[i]);
            if (dream::pvr::draw_tags().enabled)
                set_object(m, 0x00F00000u | (s.id & 0x3FFFu) << 2 | (object & 3u));
            dream::gen::fn_0c27a400(c, m);  // back to the view, pushed again for the next one
            dream::gen::fn_0c27a558(c, m);
            c.r[4] = 0;
            c.r[5] = task + 0x2Cu;
            dream::gen::fn_0c27a08c(c, m);
            c.r[4] = task;
            dream::gen::fn_0c044874(c, m);
        }
        for (std::uint32_t i = 0; i < 16; ++i)
            m.write32(task + 0x2Cu + 4u * i, own[i]);
        m.write32(task + 0x70u, shown);
        if (dream::pvr::draw_tags().enabled)
            set_object(m, object);
        drawing = false;
    }
    std::uint32_t star = 0;  // the task being drawn
    std::uint64_t stepped = 0;
};
GrindBoost g_boost;

void camera_settings(dream::System& sys, dreamcomp::Settings& s) {
    ++g_cam.vblank;
    g_boost.vblank = g_cam.vblank;
    log_tasks(sys, g_cam.vblank);
    g_boost.on = s.get_bool("grind_boost", false);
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
    p.menu_fullscreen_scale = 0.7f;  // the paused game shows around it (owner, 2026-12-23)
    // The Updates card checks this repository's releases (one request when someone plays; the
    // setting check_updates = false stops it). update.ps1 in a release installs one.
    p.update_repo = "8bitplusUK/JetSetRadio-Retuned";
    // Aspect ratio: 4:3, 16:10, 16:9 or 21:9 in the menu (the owner's choice, 2026-12-21, as
    // Outtrigger); new players start at 16:9, a saved choice wins.
    p.widescreen = &apply_widescreen;
    p.max_aspect = 21.0f / 9.0f;
    p.fixed_aspects = true;
    p.keep_4x3 = &screen_4x3;
    p.black_sides = &screen_black_sides;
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
    p.extras = {{"grind_boost", "Grind Boost (X)",
                 "While grinding, press <b>X</b> to go a fifth faster, with a spray of sparks and a "
                 "new stance. Press it again and again until you reach your top grinding speed. Rails "
                 "that climb still slow you down."},
                {"radio_colour", "Colourful radio",
                 "Paints the garage's music player, which the original game shows in grey. A change shows "
                 "the next time you open it.", true}};
    p.repaints = {{1024, 1024, 0x5DB958A2BFC884C1ull, &paint_radio, "radio_colour"},
                  {128, 128, 0x721F808DFCB171E1ull, &paint_radio_dial, "radio_colour"}};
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
// Rivals run on the player's code, each with an unseen camera of their own (r4; the skater is r5), and they
// steer by it: turned by our stick, it sent them off their routes, into walls and water (owner, 2026-12-27).
// So only the camera of the player's own task is touched.
static bool g_own_camera = false;  // in one of these routines now, for the player
static bool own_camera(dream::Memory& m, std::uint32_t skater) { return skater == m.read32(kTasks + 4u * 0x6Au); }

DC_HOOK_ENTRY(camera_follow) {
    g_own_camera = own_camera(m, c.r[5]);
    if (g_own_camera)
        camera_before(m, c.r[4], c.r[5]);
    return false;
}
DC_HOOK_EXIT(camera_follow) {
    if (!std::exchange(g_own_camera, false))
        return;
    camera_after(m, false);
    camera_log(m);
}
#define CAMERA_RAIL(name)                      \
    DC_HOOK_ENTRY(name) {                      \
        g_own_camera = own_camera(m, c.r[5]);  \
        if (g_own_camera)                      \
            camera_rail_before(m, c.r[4], c.r[5]); \
        return false;                          \
    }                                          \
    DC_HOOK_EXIT(name) {                       \
        if (!std::exchange(g_own_camera, false)) \
            return;                            \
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
    if (own_camera(m, c.r[5]))
        g_cam.clear();
    return false;
}
DC_HOOK_ENTRY(camera_reset) {
    if (c.r[4] == g_cam.camera)  // here r5 is something else
        g_cam.clear();
    return false;
}
// The pad feeds a player (r4: input object, +0x88 port); demos and replays do not come here.
DC_HOOK_ENTRY(live_pad) {
    if (m.read32(c.r[4] + 0x88u) == 0)
        g_cam.live = g_cam.vblank;
    g_boost.pad(m, c.r[4]);
    return false;
}

DC_HOOK_ENTRY(grind_speed) {
    g_boost.player = c.r[4];
    return false;
}
DC_HOOK_EXIT(grind_speed) { g_boost.after_speed(m); }
DC_HOOK_ENTRY(player_pose) {
    g_boost.pose_begin(m, c.r[4]);
    return false;
}
DC_HOOK_EXIT(player_pose) { g_boost.pose_end(m); }
DC_HOOK_ENTRY(grind_spark) {
    g_boost.step(m, c.r[4]);
    return false;
}
DC_HOOK_ENTRY(grind_star) {
    if (!g_boost.drawing)
        g_boost.star = c.r[4];
    return false;
}
DC_HOOK_EXIT(grind_star) { g_boost.draw(c, m, g_boost.star); }

// A skips each start-up screen (owner, 2026-12-23): SEGA, ADX, the graffiti notice. Both tasks keep
// their state at +0x6C; a new press starts the game's own fade-out from the brightness of the moment,
// and the rest of the start runs as always. The game itself lets A or Start end the notice, but only
// after its first 5 seconds. docs/GAME-INTERNALS.md "Start-up screens".
constexpr std::uint32_t kPadNew = kPads + 4u, kPadA = 0x4u;  // port A: buttons newly pressed
constexpr std::uint32_t kScreenState = 0x6Cu, kNoticeFade = 0x8C2C4530u;
constexpr float kFadeStep = 0.04f;  // the game's own fade-out of the ADX screen: 25 steps

DC_HOOK_ENTRY(sega_screen) {
    const std::uint32_t t = c.r[4], state = m.read32(t + kScreenState);
    if (state >= 1 && state <= 4 && (m.read32(kPadNew) & kPadA) != 0) {
        dreamcomp::write_f32(m, t + 0x80u, kFadeStep);  // white-to-black level at +0x7C, kept
        m.write32(t + 0x84u, 0);
        m.write32(t + 0x88u, 1);
        m.write32(t + kScreenState, 4);  // fading out
        std::printf("start-up: SEGA screen skipped\n");
    }
    return false;
}
DC_HOOK_ENTRY(notice_screens) {
    const std::uint32_t t = c.r[4], state = m.read32(t + kScreenState);
    const bool adx = state == 1 || state == 2, notice = state >= 6 && state <= 8;
    const std::uint32_t fade = m.read32(kNoticeFade);
    if ((adx || notice) && fade && (m.read32(kPadNew) & kPadA) != 0) {
        // What 0x8C020F5C does for a fade-out, without its jump back to full brightness.
        m.write32(fade + 0x70u, 0xFF000000u);
        m.write32(fade + 0x6Cu, 1);
        dreamcomp::write_f32(m, fade + 0x78u, kFadeStep);
        m.write8(fade + 0x7Cu, 1);
        m.write32(t + kScreenState, adx ? 4 : 10);  // wait for the fade
        std::printf("start-up: %s skipped\n", adx ? "ADX screen" : "graffiti notice");
    }
    return false;
}

// 0x8C03E4B8 looks for the nearest of a stage's spots, with a count from a table for stages 0 to 3. In
// stage 4 the console reads the word behind the table: a saved return address, 0x8C......, negative, so
// it looks at nothing and answers 0. Here return addresses are saved as 0x0C......: a loop over 200
// million entries, so Bantam Street never finished loading.
DC_HOOK_ENTRY(nearest_spot) {
    const std::uint32_t boot = m.read32(0x8C2E89B4u + 4u * 6u);  // the boot task: +0x7C is the stage
    if (!boot || m.read32(boot + 0x7Cu) != 4) return false;
    c.r[0] = 0;
    return true;
}

// The title's character (GAME-INTERNALS "Title sequence"). The game shuffles its ten characters at
// the first title and takes the next one at each later title, but its random numbers start the same
// at every power-on, so the first was always Combo. For the shuffle only they start from the
// console's clock; afterwards they go on as if nothing had happened.
// JSR_TITLE_CHAR=n picks one (tests).
constexpr std::uint32_t kRandom = 0x8C105300u;      // the generator's state (0x8C013A3C)
constexpr std::uint32_t kTitleIndex = 0x8C2C42A8u;  // place in the order; 0: shuffle now
constexpr std::uint32_t kTitleCount = 10;
static bool g_title_shuffle = false;
static std::uint32_t g_title_random = 0;

static std::uint32_t next_random(std::uint32_t state) { return state * 0x41C64E6Du + 0x3039u; }

DC_HOOK_ENTRY(title_character) {
    g_title_shuffle = m.read32(kTitleIndex) == 0;
    if (g_title_shuffle) {
        g_title_random = m.read32(kRandom);
        std::uint32_t clock = (m.read32(0xA0710000u) << 16) | (m.read32(0xA0710004u) & 0xFFFFu);
        clock = (clock ^ (clock >> 16)) * 0x45D9F3Bu;  // seconds apart, far apart
        m.write32(kRandom, clock ^ (clock >> 16));
    }
    return false;
}
DC_HOOK_EXIT(title_character) {
    if (g_title_shuffle) {
        for (std::uint32_t i = 0; i < kTitleCount; ++i) g_title_random = next_random(g_title_random);
        m.write32(kRandom, g_title_random);
    }
    const std::uint32_t boot = m.read32(kTasks + 4u * 6u);
    if (const char* n = std::getenv("JSR_TITLE_CHAR"); n && boot)
        m.write32(boot + 0x78u, static_cast<std::uint32_t>(std::atoi(n)) % kTitleCount);
    if (boot) std::printf("title: character %u\n", m.read32(boot + 0x78u));
}

DC_HOOK_ENTRY(draw_push) {
    if (dream::pvr::draw_tags().enabled) {
        const std::uint32_t from = c.pr & 0x1FFFFFFFu;
        const std::uint32_t pass =
            from == 0x0C0B36C6u ? 1u : from == 0x0C0B36FAu ? 2u : from == 0x0C0B37ACu ? 3u : 0u;
        if (pass)
            set_object(m, (c.r[11] & 0x00FFFFFCu) | pass);
    }
    return false;
}
DC_HOOK_ENTRY(draw_pop) {
    if (dream::pvr::draw_tags().enabled) {
        const std::uint32_t from = c.pr & 0x1FFFFFFFu;
        if (from == 0x0C0B36E2u || from == 0x0C0B379Cu || from == 0x0C0B3832u)
            set_object(m, 0);
    }
    return false;
}
bool draw_model(const dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t stride, std::uint32_t at) {
    g_outlines.before(m, c.r[4]);
    return tag_model(c, m, stride, at);
}
DC_HOOK_ENTRY(model_a) { return draw_model(c, m, 16, 0); }
DC_HOOK_EXIT(model_a) { close_model(m, c.r[0] == 0); g_outlines.after(m); }
DC_HOOK_ENTRY(model_b) { return draw_model(c, m, 32, 4); }
DC_HOOK_EXIT(model_b) { close_model(m, c.r[0] == 0); g_outlines.after(m); }
DC_HOOK_ENTRY(model_c) { return draw_model(c, m, 16, 0); }
DC_HOOK_EXIT(model_c) { close_model(m, c.r[0] == 0); g_outlines.after(m); }
DC_HOOK_ENTRY(model_d) { return draw_model(c, m, 32, 4); }
DC_HOOK_EXIT(model_d) { close_model(m, c.r[0] == 0); g_outlines.after(m); }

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
