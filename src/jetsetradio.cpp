// Jet Set Radio (PAL): what this port tells dreamcomp. Game facts with sources: docs/GAME-INTERNALS.md.
#include "dream/runtime/maple/maple.h"
#include "graffiti.h"
#include "halfway.h"
#include "photo.h"
#include "explore_sign.h"
#include "radio_colours.h"
#include "dreamcomp/hook.h"
#include "dreamcomp/idle.h"
#include "dreamcomp/list_page.h"
#include "dreamcomp/port.h"
#include "dreamcomp/settings.h"

#include <array>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef far
#undef near
#endif
#include "dream/runtime/extra_pass.h"
#include "dream/runtime/input_trace.h"
#include "dream/runtime/host_ext.h"
#include "dream/runtime/hle/bios.h"
#include "dream/runtime/pvr/core.h"
#include "dream/runtime/pvr/draw_tags.h"
#include "dream/runtime/system.h"

namespace dream::gen {
// Generated: matrix pop, push and multiply (r4 0, r5 a matrix); draw a skate's star (r4 its task).
void fn_0c27a400(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c27a558(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c27a08c(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c044874(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c095718(dream::sh4::Ctx& c, dream::Memory& m);  // releases the graffiti textures in r4
void fn_0c05b2ec(dream::sh4::Ctx& c, dream::Memory& m);  // points for a "Turn"
void fn_0c08e818(dream::sh4::Ctx& c, dream::Memory& m);  // a mission that asks for a switch: done
void fn_0c0b34d0(dream::sh4::Ctx& c, dream::Memory& m);  // the draw pass
void fn_0c0ef47c(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c0b3d9c(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c05e004(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c05e0cc(dream::sh4::Ctx& c, dream::Memory& m);
void fn_0c0f0108(dream::sh4::Ctx& c, dream::Memory& m);
}

static void explore_vblank(dream::System& sys);  // City Explore, below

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
            std::printf("task %llu: 0x%x %s %08x\n", static_cast<unsigned long long>(vblank), i,
                        now ? "made" : "gone", now ? sys.memory.read32(sys.memory.read32(kTasks + 4u * i) + 8u) : 0u);
    }
}

constexpr std::uint32_t kPlayerInput = 0x18u, kPlayerAnim = 0x78u, kPlayerStats = 0x88u;
constexpr std::uint32_t kAnimRows = 0x8C10C0C8u, kPlayerPosed = 0x600u, kPlayerFade = 0x5B8u;
// JSR_PATH_LOG=1: the player's place at every vblank, to the bit, as work/tools-path/flycast.lua logs
// it in Flycast: the title sequence replays recorded input, so the two must be the same.
void log_path(dream::Memory& m, std::uint64_t vblank) {
    static const bool on = std::getenv("JSR_PATH_LOG") != nullptr;
    const std::uint32_t p = on ? m.read32(kTasks + 4u * 0x6Au) : 0u;
    if (p)
        std::printf("v %llu p %08x %08x %08x %08x state %x stick %08x %08x rnd %08x\n",
                    static_cast<unsigned long long>(vblank), p, m.read32(p + 0xB8), m.read32(p + 0xBC),
                    m.read32(p + 0xC0), m.read32(p + 0x80), m.read32(0x8C2E612C), m.read32(0x8C2E6130),
                    m.read32(0x8C105300));
    // JSR_PLAYER_LOG=1: what the player does, for work on the moves (docs/GAME-INTERNALS.md "Skating backwards").
    static const bool moves = std::getenv("JSR_PLAYER_LOG") != nullptr;
    if (const std::uint32_t q = moves ? m.read32(kTasks + 4u * 0x6Au) : 0u)
        std::printf("m %llu %08x step %08x state %x anim %u posed %u back %u chain %u speed %.3f rail %.3f head %x frame %.2f mix %.2f in %08x\n",
                    static_cast<unsigned long long>(vblank), q, m.read32(q + 0x6C), m.read32(q + 0x80), m.read32(q + kPlayerAnim),
                    m.read32(q + kPlayerPosed), m.read32(q + 0x1DC), m.read32(q + 0x3D0), dreamcomp::read_f32(m, q + 0xE4), dreamcomp::read_f32(m, q + 0xDC),
                    m.read32(q + 0x168) & 0xFFFFu, dreamcomp::read_f32(m, q + 0x5AC), dreamcomp::read_f32(m, q + kPlayerFade),
                    m.read32(m.read32(q + kPlayerInput) + 0x6C));
    // JSR_PLAYER_WAY=file (tests): the player is put where the file says, by vblanks since rivals appeared.
    static const auto way = [] {
        std::map<std::uint64_t, std::array<std::uint32_t, 3>> w;
        const char* name = std::getenv("JSR_PLAYER_WAY");
        if (FILE* f = name ? std::fopen(name, "r") : nullptr) {
            unsigned long long k;
            std::array<std::uint32_t, 3> at;
            while (std::fscanf(f, "%llu %x %x %x", &k, &at[0], &at[1], &at[2]) == 4) w[k] = at;
            std::fclose(f);
        }
        return w;
    }();
    static std::uint64_t rivals_at = 0;
    if (!rivals_at && m.read32(kTasks + 4u * 0x6Bu))
        rivals_at = vblank;
    if (const auto at = way.find(vblank - rivals_at); p && rivals_at && at != way.end())
        for (std::uint32_t i = 0; i < 3; ++i) m.write32(p + 0xB8u + 4u * i, at->second[i]);
    // Everyone else on the player's step (rivals), every second vblank: number, character, place, state.
    if (!p || (vblank & 1))
        return;
    const std::uint32_t step = m.read32(p + 8u);
    for (std::uint32_t i = 0; i < 0xA06; ++i) {
        const std::uint32_t t = i == 0x6Au ? 0u : m.read32(kTasks + 4u * i);
        if (t && m.read32(t + 8u) == step)
            std::printf("r %llu %x char %u at %.2f %.2f %.2f state %x\n", static_cast<unsigned long long>(vblank), i,
                        m.read32(t + 0x7C), dreamcomp::read_f32(m, t + 0xB8), dreamcomp::read_f32(m, t + 0xBC),
                        dreamcomp::read_f32(m, t + 0xC0), m.read32(t + 0x80));
    }
}

bool screen_4x3(dream::System& sys) {
    return sys.memory.read32(kTasks + 4u * kStageMapTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kSystemMenuTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kCardScreenTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kGraffitiTask) != 0 ||
           sys.memory.read32(kTasks + 4u * kMusicPlayerTask) != 0;
}

// The graffiti pages and the music player have a background picture, whose edge colours go on to the
// sides (owner, 2027-01-01). The stage map keeps black sides, as its map is a picture of its own.
bool screen_fill_sides(dream::System& sys) {
    return (sys.memory.read32(kTasks + 4u * kGraffitiTask) != 0 ||
            sys.memory.read32(kTasks + 4u * kMusicPlayerTask) != 0) &&
           sys.memory.read32(kTasks + 4u * kCardScreenTask) == 0;
}

// The graffiti pages park unused keys beside the screen: black there while they have no background
// picture. Saving one is the card screen, whose background goes on to the sides.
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

void (*g_on_label)(dream::Memory&) = nullptr;  // tests: a label was given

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
    if (g_on_label) g_on_label(m);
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
        if (g_on_label) g_on_label(m);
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
        // A model has hundreds of vertices and a city hundreds of models: copied straight from RAM.
        const std::uint32_t from = (buffer + at) & 0x00FFFFFFu;
        if (m.fast_ram && from + kSlots * stride <= 0x01000000u) {
            if (auto* to = tags.add_points(g_model_draw, g_slot_end)) {
                const std::uint8_t* p = m.fast_ram + from;
                for (std::uint32_t i = 0; i < g_slot_end; ++i, p += stride)
                    if (g_slots.test(i))
                        std::memcpy(&to[i], p, 12);
                    else
                        to[i] = {0.0f, 0.0f, 0.0f};
                g_model_draw = 0;
                tags.end(g_object_draw);
                return;
            }
        }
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

    bool learn = true;       // off in an extra draw pass: that one leaves nothing behind
    void forget() { moved_.clear(); }  // memory has been put back by other means

    void before(dream::Memory& m, std::uint32_t model) {
        after(m);
        if (thickness <= 1.0f || !in_ram(model))
            return;
        const std::uint32_t vertices = m.read32(model), strips = m.read32(model + 4);
        if (!in_ram(vertices) || !in_ram(strips))
            return;
        if (!learn) {
            const auto it = models_.find(model);
            if (it != models_.end() && it->second.check == check(m, vertices, strips, it->second))
                move(m, it->second);
            return;
        }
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
        move(m, e);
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
    void move(dream::Memory& m, const Entry& e) {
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
constexpr std::uint32_t kPlayerVelocity = 0xD0u, kPlayerSpeed = 0xDCu, kPlayerStance = 0x1E4u;
constexpr std::uint32_t kPlayerSkates = 0x768u;  // left, right: x y z
constexpr std::uint32_t kStanceAnims = 0x8C10E260u;
// The pose step mixes a new animation in: weight at +0x5B8, raised each step by the rate in the
// animation's row (64 bytes, the second half when the player's +0x1DC is set).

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
    bool plays(dream::Memory& m, std::uint32_t p) const {  // the pad feeds this player now
        return fed && vblank - fed <= 4 && m.read32(p + kPlayerInput) == input;
    }
    // Another of the six stances on a rail, faded in.
    void restance(dream::Memory& m, std::uint32_t p) {
        const std::uint32_t stance =
            (m.read32(p + kPlayerStance) + 1u + std::min(4u, static_cast<std::uint32_t>(random() * 5.0f))) % 6u;
        m.write32(p + kPlayerStance, stance);
        m.write32(p + kPlayerAnim, m.read32(kStanceAnims + 4u * stance));
        fade_of = p;
        fade_anim = m.read32(p + kPlayerAnim);
        fade = 0;
    }
    void after_speed(dream::Memory& m) {
        using dreamcomp::read_f32;
        const std::uint32_t p = std::exchange(player, 0u);
        if (!on || !p)
            return;
        const bool live = plays(m, p);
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
        restance(m, p);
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

bool exploring();

// Y turns the character round, to skate or grind backwards or forwards again (owner, 2026-12-30). On the ground it is
// the game's own switch, which otherwise takes the stick back and forward at the right moment; on a rail the game has
// none. docs/GAME-INTERNALS.md "Skating backwards".
struct QuickSwitch {
    static constexpr std::uint32_t kPadY = 0x200u, kGroundStep = 0x8C06BD94u, kRailStep = 0x8C020AF4u;
    static constexpr std::uint32_t kStep = 0x6Cu, kState = 0x80u, kBack = 0x1DCu;
    static constexpr std::uint32_t kBraking = 0x210u, kPushed = 0x214u, kBrakeNew = 0x218u, kLocked = 0x228u;
    bool on = true, held = false;
    std::uint64_t pressed = 0;  // when; 0: no press waiting
    std::uint64_t railed = 0;   // the last switch on a rail
    std::uint64_t paid = 0;     // and the last one there that gave points

    void pad(dream::Memory& m, std::uint32_t object) {
        if (m.read32(object + 0x88u) != 0)
            return;
        const bool now = (m.read32(kPads) & kPadY) != 0;
        if (now && !std::exchange(held, now))
            pressed = g_boost.vblank;
        held = now;
    }
    // One of the game's own functions of the player (r4), from inside a hook at a function's entry. Called plainly, an
    // interrupt or a task it makes can drop the host's frames, and with them the rest of the hook.
    static void call(dream::sh4::Ctx& c, dream::Memory& m, dream::sh4::GuestFn fn) {
        const auto r = std::to_array(c.r);
        const auto pr = c.pr;
        const auto next = std::exchange(c.next_event, ~decltype(c.next_event){0});
        dream::sh4::run_guest(c, m, fn);
        c.next_event = next, c.pr = pr;
        std::copy(std::begin(r), std::end(r), std::begin(c.r));
    }
    // The step has chosen the animation, the pose comes next.
    void step(dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t p) {
        // JSR_SWITCH_AT=F,F,...: presses at these vblanks, in demos too; for tests.
        static const std::vector<std::uint64_t> at = [] {
            std::vector<std::uint64_t> v;
            for (const char* e = std::getenv("JSR_SWITCH_AT"); e && *e;) {
                char* end = nullptr;
                v.push_back(std::strtoull(e, &end, 10));
                e = *end == ',' ? end + 1 : end;
            }
            return v;
        }();
        const bool test = !at.empty() && p == m.read32(kTasks + 4u * 0x6Au);
        if (test && std::any_of(at.begin(), at.end(), [](std::uint64_t t) { return t / 2 == g_boost.vblank / 2; }))
            pressed = g_boost.vblank;
        if (!pressed || !(test || g_boost.plays(m, p)))
            return;
        if (!on || exploring() || g_boost.vblank - pressed > 12) {  // six steps to become possible, as before a landing
            pressed = 0;
            return;
        }
        const std::uint32_t state = m.read32(p + kState), step = m.read32(p + kStep), anim = m.read32(p + kPlayerAnim);
        if (state == 4 && step == kRailStep) {
            if (g_boost.vblank - railed < 20)  // the turn before is still being faded in
                return;
            railed = g_boost.vblank;
            m.write32(p + kBack, m.read32(p + kBack) ? 0u : 1u);
            g_boost.restance(m, p);
            // The points of the turn on the ground, and no more often than there (it takes 34 vblanks). The call also
            // clears the way ridden towards the next points for grinding: put back.
            if (g_boost.vblank - paid >= 34) {
                paid = g_boost.vblank;
                const std::uint32_t ridden = m.read32(p + 0x3D4u);
                call(c, m, &dream::gen::fn_0c05b2ec);
                m.write32(p + 0x3D4u, ridden);
            }
        } else if (state == 0 && step == kGroundStep && m.read32(p + kLocked) == 0 &&
                   (anim == 4 || (anim >= 6 && anim <= 8) || anim == 12 || anim == 14) &&
                   dreamcomp::read_f32(m, p + kPlayerSpeed) > 0.0f) {
            // What 0x8C06C1C4 to 0x8C06C228 does.
            m.write32(p + kBraking, 0);
            m.write32(p + kBrakeNew, 0);
            m.write32(p + kPushed, 1);
            call(c, m, &dream::gen::fn_0c08e818);
            m.write32(p + kPlayerAnim, 15);
            m.write32(p + 0x3D8u, 3);  // its points, three steps on
            m.write32(p + kLocked, 1);
            m.write32(p + 0x894u, 14);
        } else {
            return;
        }
        pressed = 0;
    }
};
QuickSwitch g_switch;

// Redraw 60 (smooth60 = redraw): see DrawKeep. JSR_REDRAW_TEST, for tests, comes before the setting.
const int g_redraw_env = std::getenv("JSR_REDRAW_TEST") ? std::atoi(std::getenv("JSR_REDRAW_TEST")) : 0;
int g_redraw_test = g_redraw_env;
const float g_redraw_t = std::getenv("JSR_REDRAW_T") ? static_cast<float>(std::atof(std::getenv("JSR_REDRAW_T"))) : g_redraw_test == 4 ? 1.0f : 0.5f;
Halfway g_halfway;
std::map<std::string, unsigned> g_redraw_not;  // pictures without one between, by reason
std::uint32_t g_draw_task = 0;                 // being drawn
struct RedrawReport {
    ~RedrawReport() {
        if (g_redraw_not.empty()) return;
        const auto& n = g_halfway.counts;
        std::printf("redraw: moved half way: %llu things, %llu skaters (%llu not), %llu cars, %llu people; cut %llu\n",
                    static_cast<unsigned long long>(n.matrices), static_cast<unsigned long long>(n.poses),
                    static_cast<unsigned long long>(n.poses_not), static_cast<unsigned long long>(n.traffic),
                    static_cast<unsigned long long>(n.walkers), static_cast<unsigned long long>(n.cuts));
        for (const auto& [why, k] : g_redraw_not) std::printf("redraw: none: %s %u\n", why.c_str(), k);
    }
} g_redraw_report;
// With JSR_REDRAW_TEST=3, F9 changes between Smooth 60 and Redraw 60, with a sound: the higher one is Redraw 60.
void redraw_switch(bool smooth, bool redraw) {
    auto& extra = dream::ExtraPass::get();
    if (!g_redraw_env) g_redraw_test = redraw ? 3 : 0;
    if (g_redraw_test < 3) {
        if (std::exchange(extra.wanted, false) && smooth) dream::pvr::draw_tags().record_points();
        return;
    }
    static bool on = true, held = false;
#ifdef _WIN32
    unsigned long owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    const bool down = owner == GetCurrentProcessId() && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (g_redraw_env && down && !std::exchange(held, down)) {
        on = !on;
        std::thread([up = on] { Beep(up ? 1200 : 500, 120); }).detach();
        std::printf("redraw: now %s at vblank %llu\n", on ? "Redrawn 60" : "Smooth 60",
                    static_cast<unsigned long long>(g_cam.vblank));
    }
    held = down;
#endif
    // Not in City Explore: a whole city takes too long to draw twice. Smooth 60 has to be on: its place is used.
    static const bool city = std::getenv("JSR_REDRAW_CITY") != nullptr;  // for tests
    extra.wanted = on && smooth && (city || !exploring());
    auto& tags = dream::pvr::draw_tags();
    if (smooth && tags.enabled && !tags.points.empty() && !extra.wanted) tags.keep_points = true;
}

// How far L and R are pulled before they count: the pad library's own two limits, set once at start-up. The travel itself
// stays as it is for the graffiti editor. In bytes of 255, after the 20 % dead zone of the bindings: 32 is 30 % of the
// travel, 16 is 25 %. Original: 192 (80 %) and 160 (70 %).
void trigger_pull(dream::Memory& m, bool small) {
    constexpr std::uint32_t kPressed = 0x8C33ACA8u, kReleased = 0x8C33ACA9u;
    const std::uint32_t now = m.read8(kPressed) | m.read8(kReleased) << 8;
    constexpr std::uint32_t kOriginal = 192u | 160u << 8, kShort = 32u | 16u << 8;
    if (now != (small ? kOriginal : kShort)) return;  // already right, or not set up yet
    m.write8(kPressed, small ? 32 : 192);
    m.write8(kReleased, small ? 16 : 160);
}

// The step's pads from the moment it starts (docs/GAME-INTERNALS.md "Control delay"). The library's record is changed only
// while the game copies it, so what the library works out next is as before; what was held is remembered here.
struct FreshPads {
    bool on = false;
    std::uint32_t record = 0;  // the library took a controller's reply apart since the last step
    std::uint32_t held = 0;    // as given to the game in the last step
    std::array<std::uint32_t, 5> kept{};
    std::uint32_t changed = 0;
    static constexpr std::uint32_t kWords[5] = {8u, 16u, 20u, 24u, 28u};
    // Trigger pull "short": pulled counts from the usual limit, or this much further than it had come up; let go once it has
    // come up by kEase from its furthest, wherever that was. So a second pull counts without letting go entirely.
    static constexpr std::uint32_t kEase = 64u, kPull = 40u;
    std::array<std::uint32_t, 2> turn{};  // L, R: the furthest while held, the least while not
    bool short_pull(std::size_t which, bool was, std::uint32_t value, std::uint32_t most, std::uint32_t press, std::uint32_t release) {
        std::uint32_t& t = turn[which];
        if (was) {
            t = std::max({t, value, most});
            if (value > release && value + kEase > t) return true;
            t = value;
            return false;
        }
        const std::uint32_t high = std::max(value, most);
        t = std::min(t, value);
        if (high < press || (t > release && high < t + kPull)) return false;
        t = high;
        return true;
    }
    void begin(dream::Memory& m) {
        dream::host::StepPads::Now now;
        const auto& step = dream::host::step_pads();
        const std::uint32_t at = std::exchange(record, 0u);
        const bool fresh = on && step.begin && step.begin(now);
        if (!at) return;
        if (!fresh || m.read32(0x8C33ACA4u) != 0) {
            held = m.read32(at + 8u);
            turn = {m.read16(at + 26u), m.read16(at + 24u)};
            return;
        }
        const std::uint32_t press = m.read8(0x8C33ACA8u), release = m.read8(0x8C33ACA9u);
        const auto trigger = [&](std::uint32_t bit, std::uint32_t value, std::uint32_t most) {
            const bool was = (held & bit) != 0;
            if (press == 32u) return short_pull(bit == 0x20000u ? 0 : 1, was, value, most, press, release) ? bit : 0u;
            const bool down = value >= press || (value > release && was) || (!was && most >= press);
            return down ? bit : 0u;
        };
        // A tap that is over already counts for this step, unless the button was down in the last one.
        const std::uint32_t down = now.buttons | (now.tapped & ~held) | trigger(0x20000u, now.l, now.l_most) | trigger(0x10000u, now.r, now.r_most);
        const auto axis = [](std::uint8_t v) { return static_cast<std::uint32_t>(v - 128) & 0xFFFFu; };
        const std::array<std::uint32_t, 5> words{down, down & ~held, held & ~down, now.r | static_cast<std::uint32_t>(now.l) << 16,
                                                 axis(now.x) | axis(now.y) << 16};
        for (std::size_t i = 0; i < words.size(); ++i) {
            kept[i] = m.read32(at + kWords[i]);
            m.write32(at + kWords[i], words[i]);
        }
        changed = at;
        held = down;
        auto& trace = dream::InputTrace::get();
        trace.pad_copied(static_cast<unsigned>(trace.read), static_cast<unsigned>(trace.read >> 8));
    }
    void end(dream::Memory& m) {
        if (const std::uint32_t at = std::exchange(changed, 0u))
            for (std::size_t i = 0; i < kept.size(); ++i) m.write32(at + kWords[i], kept[i]);
    }
    // JSR_PAD_REPLAY=LOG: for tests, every step gets the pads that a run with JSR_PAD_LOG=1 wrote down.
    void replay(dream::Memory& m, std::uint64_t vblank) {
        static const auto pads = [] {
            std::map<std::uint64_t, std::array<std::uint32_t, 5>> all;
            if (const char* name = std::getenv("JSR_PAD_REPLAY")) {
                std::ifstream in(name);
                for (std::string line; std::getline(in, line);) {
                    unsigned long long v = 0;
                    unsigned h = 0, p = 0, r = 0;
                    int right = 0, left = 0, x = 0, y = 0;
                    if (std::sscanf(line.c_str(), "pad %llu held %x pressed %x released %x R %d L %d stick %d %d", &v, &h, &p, &r, &right, &left, &x, &y) == 8)
                        all[v] = {h, p, r, static_cast<std::uint32_t>(right) | static_cast<std::uint32_t>(left) << 16,
                                  (static_cast<std::uint32_t>(x) & 0xFFFFu) | static_cast<std::uint32_t>(y) << 16};
                }
                std::printf("pad replay: %zu changes\n", all.size());
            }
            return all;
        }();
        const auto next = pads.upper_bound(vblank);
        if (next == pads.begin()) return;
        end(m);
        constexpr std::uint32_t kPad = 0x8C33A764u;
        const auto& words = std::prev(next)->second;
        for (std::size_t i = 0; i < words.size(); ++i) {
            kept[i] = m.read32(kPad + kWords[i]);
            m.write32(kPad + kWords[i], words[i]);
        }
        changed = kPad;
    }
} g_fresh;

// Settings `fresh_pads` and `late_wait`, for comparing. JSR_FEEL_TEST=1: F9 turns both off and on in play, with a sound: high = on.
void fresh_settings(dreamcomp::Settings& s) {
    static bool on = true;
#ifdef _WIN32
    static const bool test = std::getenv("JSR_FEEL_TEST") != nullptr;
    static bool held = false;
    unsigned long owner = 0;
    if (test) GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    const bool down = test && owner == GetCurrentProcessId() && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (down && !held) {
        on = !on;
        std::thread([up = on] { Beep(up ? 1200 : 500, 120); }).detach();
        std::printf("fresh pads: %s at vblank %llu\n", on ? "on" : "off", static_cast<unsigned long long>(g_cam.vblank));
    }
    held = down;
#endif
    g_fresh.on = on && s.get_bool("fresh_pads", true);
    dream::host::step_pads().wait_here = g_fresh.on && s.get_bool("late_wait", true);
}

void camera_settings(dream::System& sys, dreamcomp::Settings& s) {
    fresh_settings(s);
    trigger_pull(sys.memory, s.get("trigger_pull", "original") == "short");
    ++g_cam.vblank;
    const std::string rate = dreamcomp::frame_rate(s, true);
    redraw_switch(rate != "false", rate == "redraw");
    g_boost.vblank = g_cam.vblank;
    log_tasks(sys, g_cam.vblank);
    log_path(sys.memory, g_cam.vblank);
    explore_vblank(sys);
    g_boost.on = s.get_bool("grind_boost", false);
    g_switch.on = s.get_bool("quick_switch", true);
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
    p.fill_sides = &screen_fill_sides;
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
    p.redraw60 = true;
    p.camera_stick = true;
    p.pad_feel = p.trigger_pull = true;
    p.stick_deadzone = "10";  // owner, 2026-12-30: 5 and 10 both right on their controller
    p.on_vblank = &camera_settings;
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
                {"quick_switch", "Reverse skating (Y)",
                 "Press <b>Y</b> to turn round and skate backwards, and again to face forwards. It works while "
                 "skating and while grinding. The original move, the stick back and quickly forward, always works.", true}};
    // The garage's music player in colour; the original's is grey.
    p.repaints = {{1024, 1024, 0x5DB958A2BFC884C1ull, &paint_radio, nullptr, true},
                  {128, 128, 0x721F808DFCB171E1ull, &paint_radio_dial, nullptr, true}};
    // The garage's INTERNET sign, which opens City Explore: one pair of pictures per language.
    for (const std::uint64_t hash : {0x63AC69B28A556D63ull, 0xEA78F6798BB70075ull, 0x09E4E3A2122E58C4ull, 0xEA7210C9678E409Bull})
        p.repaints.push_back({256, 256, hash, &paint_sign_white, nullptr, true, "4444"});
    for (const std::uint64_t hash : {0xB53DDD5F89009AE0ull, 0x23E94996724F186Bull, 0x6CC39277ED8B8367ull, 0x435872C0F26C8FFBull})
        p.repaints.push_back({512, 512, hash, &paint_sign_blue, nullptr, true, "4444"});
    p.languages = {{"english", "English"}, {"german", "Deutsch"}, {"french", "Fran\xC3\xA7" "ais"}, {"spanish", "Espa\xC3\xB1ol"}};
    p.pictures = &graffiti_import();
    p.photo_mode = true;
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

// The wait for the next picture (0x8C227A58): the clock jumps over its empty passes. Bit-identical;
// DREAMCOMP_NO_IDLE_SKIP=1 spins as before (GAME-INTERNALS "Idle skip").
dreamcomp::IdleWait g_wait{.return_pc = 0x0C227A60, .flag = 0x8C32F470, .pass_cycles = 22};
DC_HOOK_ENTRY(idle_wait) {
    g_wait.on_call(c, m);
    return false;
}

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
    g_switch.pad(m, c.r[4]);
    return false;
}

DC_HOOK_ENTRY(grind_speed) {
    g_boost.player = c.r[4];
    return false;
}
DC_HOOK_EXIT(grind_speed) { g_boost.after_speed(m); }
DC_HOOK_ENTRY(player_pose) {
    g_switch.step(c, m, c.r[4]);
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

// ---- City Explore (GAME-INTERNALS "Explore modes") ------------------------------------------------
// The garage's Internet slot opens a list instead of the browser message. A chosen area is started
// as the game starts a mission; then the player stands still, unseen, under a flying camera.
constexpr std::uint32_t kBootTask = 6u, kGarageTask = 0x222u, kPlayerTask = 0x6Au;
constexpr std::uint32_t kPauseMapTask = 0x1Eu, kPauseTask = 0x20u, kTimerTask = 0x21u, kPlayerModelTask = 0x127u;
constexpr std::uint32_t kRadioTask = 0x56u;  // the police radio's text
constexpr std::uint32_t kSceneTask = 0x956u, kFadeTask = 0x217u;
constexpr std::uint32_t kStick = 0x8C2E612Cu;     // angle (65536 a turn), +4 how far (float, 0-1)

// The places on offer, all open from the start (owner, 2026-12-27). Each is the stage of the game's own Jet
// Tech mode there: the whole city in one, without rivals, police or story.
struct ExploreArea {
    std::uint32_t stage, mission;  // boot task +7Ch, +80h
    const char *id, *name;
};
// Jet Tech, but Grind City's two have no cars and no people there: section 1, which opens the same way, has.
constexpr ExploreArea kAreas[] = {
    {0, 8, "shibuya", "Shibuya-cho"},
    {2, 8, "benten", "Benten-cho"},
    {1, 8, "kogane", "Kogane-cho"},
    {4, 1, "bantam", "Grind City, Bantam Street"},
    {5, 1, "square", "Grind City, Grind Square"},
    {3, 2, "final", "Final zone"},
};

struct Explore {
    bool menu = false;  // the list of cities is open
    bool active = false;   // the running stage is being explored
    bool placed = false;   // the camera has its starting place
    int settle = 0;        // steps of the player before that: the follow camera finds its place
    std::optional<ExploreArea> chosen;  // to be started when the game opens the slot again
    enum class Go { No, Record, Files, Leave } go = Go::No;
    std::uint32_t stage = 0, mission = 0;
    float pos[3]{}, yaw = 0.0f, pitch = 0.0f, speed = 0.0f;
};
static Explore g_explore;
namespace { bool exploring() { return g_explore.active; } }
static void own_zones(dream::Memory& m);
static void split_lists(dream::Memory& m, bool city);
// Where the camera starts: the good places of the story missions (after their opening scenes). Jet Tech's own
// are poorer: Kogane's is in the sewer.
struct ExploreStart {
    std::uint32_t stage, mission;
    float x, y, z, yaw;
};
constexpr ExploreStart kStarts[] = {{0, 8, 1527.2f, 54.3f, 1544.9f, -0.50f},
                                    {1, 8, 3.1f, 18.0f, -204.6f, -0.11f},
                                    {2, 8, 1134.9f, 35.3f, -988.8f, 1.57f},
                                    {4, 1, 101.3f, 140.9f, -923.5f, -0.74f},
                                    {5, 1, -72.8f, 17.9f, 245.9f, 0.98f},
                                    {3, 2, 0.0f, 26.7f, 140.5f, 3.14f}};

constexpr std::uint32_t kMissionRecord = 0x8C17F8E0u;  // points to the stage's "JMDc" record
constexpr std::uint32_t kNoCollision = 0x8C2E619Cu;  // a word per owner: nonzero = gone; cleared each step
static std::uint32_t task(dream::Memory& m, std::uint32_t id) { return m.read32(kTasks + 4u * id); }

static void explore_menu() {
    dreamcomp::frontend::ListPage page;
    page.heading = "CITY EXPLORE";
    for (const ExploreArea& a : kAreas)
        page.rows.push_back({a.id, a.name, "Fly",
                             "Left stick: fly. Right stick: look. R / L: up / down.<br/>Hold A: "
                             "faster. Start: the map, to go back to the garage.",
                             true});
    g_explore.menu = true;
    dreamcomp::frontend::show_list(std::move(page));
}

// The game's own way from the map to a stage, without the map and the briefing: the mission's record
// loads (task 8), then the stage's files (task 9); then the garage goes. The two are started in the
// game's step (explore_slot), so the garage is asked to open the slot again for each.
// The line under the garage's Internet sign, in the game's four languages (its own letters are Latin-1).
// The garage's texts are loaded each time it opens: *0x8C800348 is their record, the pointers from +0x10.
static void explore_caption(dream::Memory& m) {
    static constexpr const char* kTexts[][2] = {
        {"CONNECT TO THE INTERNET", "EXPLORE TOKYO-TO"},
        {"MIT DEM INTERNET VERBINDEN ", "TOKYO-TO ERKUNDEN"},
        {"SE CONNECTER \xC0 INTERNET", "EXPLORER TOKYO-TO"},
        {"CONECTARSE A INTERNET", "EXPLORAR TOKYO-TO"}};
    if (!task(m, kGarageTask)) return;
    const auto in_ram = [](std::uint32_t a) { return a >= 0x8C010000u && a < 0x8D000000u - 64u; };
    const std::uint32_t record = m.read32(0x8C800348u);
    if (!in_ram(record) || record % 4u) return;
    const std::uint32_t at = m.read32(record + 0x10u);
    if (!in_ram(at)) return;
    for (const auto& t : kTexts) {
        const std::uint32_t n = static_cast<std::uint32_t>(std::strlen(t[0]));
        std::uint32_t i = 0;
        while (i <= n && m.read8(at + i) == static_cast<std::uint8_t>(t[0][i])) ++i;
        if (i <= n) continue;
        for (i = 0; i <= n; ++i)  // shorter than the original, zeros after it
            m.write8(at + i, i < std::strlen(t[1]) ? static_cast<std::uint8_t>(t[1][i]) : std::uint8_t{0});
        return;
    }
}

static void open_slot(dream::Memory& m) {
    if (const std::uint32_t garage = task(m, kGarageTask)) {
        m.write32(garage + 0x6Cu, 1);
        m.write32(garage + 0x70u, 7);
    }
}

static void explore_start(dream::sh4::Ctx& c, dream::Memory& m) {
    using Go = Explore::Go;
    const std::uint32_t boot = task(m, kBootTask);
    if (!boot || !g_explore.chosen) return;
    const ExploreArea a = *g_explore.chosen;
    if (g_explore.go == Go::No) {
        m.write32(boot + 0x7Cu, a.stage);
        m.write32(boot + 0x80u, a.mission);
        m.write32(boot + 0x84u, 0);
        c.r[4] = a.mission;
        dream::gen::fn_0c0ef47c(c, m);
        g_explore.go = Go::Record;
        std::printf("explore: stage %u mission %u\n", a.stage, a.mission);
    } else if (g_explore.go == Go::Files) {
        dream::gen::fn_0c0f0108(c, m);
        g_explore = {};
        g_explore.active = std::getenv("JSR_STAGE_PLAY") == nullptr;  // tests: with JSR_EXPLORE, play it instead
        g_explore.stage = a.stage;
        g_explore.mission = a.mission;
        g_explore.go = Go::Leave;
    }
}

// Every vblank: the answer from the list, and the stage's HUD and clock while exploring.
static void explore_vblank(dream::System& sys) {
    dream::Memory& m = sys.memory;
    explore_caption(m);
    const std::uint32_t boot = task(m, kBootTask);
    static const bool log = std::getenv("JSR_TASK_LOG") != nullptr;
    static std::uint32_t last = 0;
    if (log && boot && m.read32(boot + 0xA8u) != last) {
        last = m.read32(boot + 0xA8u);
        std::printf("boot %llu: step %08x screen %x stage %u mission %u flag %u next %u\n",
                    static_cast<unsigned long long>(g_cam.vblank), last, m.read32(boot + 0x74u),
                    m.read32(boot + 0x7Cu), m.read32(boot + 0x80u), m.read32(boot + 0x84u),
                    m.read32(boot + 0xACu));
    }
    if (g_explore.go == Explore::Go::Record && !task(m, 8)) {
        g_explore.go = Explore::Go::Files;
        open_slot(m);
    } else if (g_explore.go == Explore::Go::Leave) {
        g_explore.go = Explore::Go::No;
        if (const std::uint32_t garage = task(m, kGarageTask))
            m.write32(garage + 0x70u, 12);  // the next screen: none, a stage is chosen
    }
    std::string id;
    if (g_explore.menu && dreamcomp::frontend::list_answer(id)) {
        g_explore.menu = false;
        const ExploreArea* pick = nullptr;
        for (const ExploreArea& a : kAreas)
            if (id == a.id) pick = &a;
        if (pick) {
            g_explore.chosen = *pick;
            open_slot(m);
        } else if (const std::uint32_t garage = task(m, kGarageTask))
            m.write32(garage + 0x70u, 1);  // back to the garage
    }
    split_lists(m, g_explore.active && task(m, kPlayerTask));
    static const char* disc = std::getenv("JSR_DISC_SPEED");  // tests
    dream::hle::Bios::disc_speed = g_explore.active ? (disc ? std::max(1, std::atoi(disc)) : 8) : 1;
    dream::pvr::Core::render_words_charged = g_explore.active ? 0x40000u : ~0ull;
    if (!g_explore.active) return;
    if (g_explore.placed && task(m, kGarageTask)) {
        own_zones(m);
        m.write32(kNoCollision + 4u, 0u);
        g_explore.active = false;
        std::printf("explore: back in the garage\n");
        return;
    }
    // The mission's opening scene: ended as A ends one that may be skipped (0x8C04F780).
    static const bool keep_scene = std::getenv("JSR_KEEP_SCENE") != nullptr;  // tests
    if (const std::uint32_t scene = keep_scene ? 0 : task(m, kSceneTask)) {
        const std::uint32_t state = m.read32(scene + 0x6Cu), fade = task(m, kFadeTask);
        if ((state == 17 || state == 18) && m.read32(scene + 0x9Cu) > 1 && !(fade && m.read8(fade + 0x7Cu))) {
            m.write32(scene + 0x6Cu, 19);
            m.write32(scene + 0x8Cu, m.read32(m.read32(0x8C1837E8u) + 8u));
            std::printf("explore: scene skipped at %llu\n", static_cast<unsigned long long>(g_cam.vblank));
        }
    }
    if (!task(m, kPlayerTask)) return;
    if (const std::uint32_t t = task(m, kTimerTask)) m.write32(t + 0x74u, 29970);
    // "Back to the garage" on the pause map is offered only with an episode number, +0Ch of the mission's record.
    // Grind Square and the final stage have 0; 20h is what Jet Tech has in the three cities (1 to 20 are chapters).
    if (const std::uint32_t record = m.read32(kMissionRecord); record >= 0x8C010000u && record < 0x8D000000u)
        if (m.read32(record + 0x0Cu) == 0) m.write32(record + 0x0Cu, 0x20u);
    // What a mission shows and a visit does not: no draw routine, nothing drawn.
    static const std::vector<std::uint32_t> hidden = [] {
        std::vector<std::uint32_t> v{kPlayerTask, kPlayerModelTask, kPauseTask, kTimerTask, kRadioTask,
                                     0x55u};  // a HUD piece the pause task makes
        for (const char* s = std::getenv("JSR_NODRAW"); s && *s;) {  // more task ids (tests)
            char* end = nullptr;
            v.push_back(static_cast<std::uint32_t>(std::strtoul(s, &end, 16)));
            s = end && *end == ',' ? end + 1 : nullptr;
        }
        return v;
    }();
    for (const std::uint32_t t : hidden)
        if (const std::uint32_t at = task(m, t)) m.write32(at + 0x14u, 0);
    // A rival crew, in the missions against one: on the player's own step, with an arrow above each.
    for (std::uint32_t t = kPlayerTask + 1u; t < kPlayerTask + 4u; ++t)
        if (const std::uint32_t at = task(m, t); at && m.read32(at + 8u) == m.read32(task(m, kPlayerTask) + 8u))
            m.write32(at + 0x14u, 0);
}

DC_HOOK_ENTRY(explore_slot) {
    if (g_explore.chosen) {
        explore_start(c, m);
        return true;
    }
    if (const char* s = std::getenv("JSR_EXPLORE")) {  // "stage,mission": straight there; more after a ; (tests)
        static int visit = 0;
        for (int i = visit++; i > 0 && std::strchr(s, ';'); --i) s = std::strchr(s, ';') + 1;
        ExploreArea a{};
        if (std::sscanf(s, "%u,%u", &a.stage, &a.mission) == 2) {
            g_explore.chosen = a;
            explore_start(c, m);
        }
        return true;
    }
    explore_menu();
    return true;
}


// Tasks a visit has no use for, ended as the game ends them: the police radio, the vibration, the blue
// tint of Grind City's opening scene (which the scene itself would end), the sign at an exit (0x5A), and
// everyone who hunts the player.
static void end_unwanted(dream::sh4::Ctx& c, dream::Memory& m) {
    static const std::vector<std::uint32_t> ids = [] {
        std::vector<std::uint32_t> v{kRadioTask, 0x9FBu, 0xA02u, 0x5Au};
        for (const char* s = std::getenv("JSR_END"); s && *s;) {  // more task ids (tests)
            char* end = nullptr;
            v.push_back(static_cast<std::uint32_t>(std::strtoul(s, &end, 16)));
            s = end && *end == ',' ? end + 1 : nullptr;
        }
        return v;
    }();
    // By the address of their step: what sends the police and the other hostiles, and they themselves.
    static const std::vector<std::uint32_t> steps = [] {
        std::vector<std::uint32_t> v{0x8C0703F8u, 0x8C070B48u, 0x8C071204u, 0x8C072A80u, 0x8C07330Cu, 0x8C07416Cu,
                                     0x8C0775DCu, 0x8C07FBB0u, 0x8C0834F0u, 0x8C085B98u, 0x8C0893E8u, 0x8C0921F4u,
                                     0x8C092E28u, 0x8C093250u, 0x8C09C140u, 0x8C0AD430u, 0x8C0E0340u};
        for (const char* s = std::getenv("JSR_ENDSTEP"); s && *s;) {  // more of them (tests)
            char* end = nullptr;
            v.push_back(static_cast<std::uint32_t>(std::strtoul(s, &end, 16)));
            s = end && *end == ',' ? end + 1 : nullptr;
        }
        for (const char* s = std::getenv("JSR_KEEPSTEP"); s && *s;) {  // fewer (tests)
            char* end = nullptr;
            std::erase(v, static_cast<std::uint32_t>(std::strtoul(s, &end, 16)));
            s = end && *end == ',' ? end + 1 : nullptr;
        }
        return v;
    }();
    const dream::sh4::Ctx saved = c;
    const auto end = [&](std::uint32_t t) {
        c.r[4] = t;
        dream::gen::fn_0c0b3d9c(c, m);
    };
    for (const std::uint32_t id : ids)
        if (const std::uint32_t t = task(m, id)) end(t);
    for (std::uint32_t id = 0x29Bu; id < 0x380u; ++id)  // the ids missions hand out
        if (const std::uint32_t t = task(m, id))
            if (std::find(steps.begin(), steps.end(), m.read32(t + 8u)) != steps.end()) end(t);
    for (std::uint32_t id = 0x79Eu; id < 0x870u; ++id)  // what floats to be picked up: spray cans, common and special, souls
        if (const std::uint32_t t = task(m, id))
            if (const std::uint32_t step = m.read32(t + 8u); step == 0x8C04DEFCu || step == 0x8C0DC0F4u || step == 0x8C0DBCC4u) end(t);
    const auto cycles = c.cycles;
    c = saved;
    c.cycles = cycles;
}

// The game draws the zone the player is in and the zones on that zone's list, a near and a far model of
// most things, and three rings beyond which things are left out. Exploring: every zone, the near model,
// the rings as wide as fits. JSR_PLAIN_VIEW: 1 own zones, 2 own models, 4 own rings (tests).
constexpr std::uint32_t kZone = 0x8C2E4694u, kZoneCount = 0x8C2E468Cu, kZoneLists = 0x8C2E4698u;
constexpr std::uint32_t kAllZones = 0x8C00F800u;  // the list with every zone: memory nothing uses
static struct { std::uint32_t at = 0, was = 0; } g_zone_list;  // the entry changed while drawing

// The district a zone belongs to: *(table + 4 * zone). The final area is one piece, with no table (0) and zone -1, and the
// game still asks at every step, so it reads 0xFFFFFFFC, where the console has nothing. The answer stays the 0 it has been
// here so far (nothing uses it in that area); without the read, the count of bad reads shows real faults only.
DC_HOOK_ENTRY(zone_district) {
    if (m.read32(0x8C2E46A8u) != 0u || m.read32(kZone) != ~0u) return false;
    if (c.cycles >= c.next_event) {  // as at the start of every translated routine
        c.pc = 0x0C0C32F8u;
        dream::sh4::deliver_irq(c, m);
    }
    c.r[0] = c.r[2] = 0u;
    c.cycles += 7;  // as the routine: the timing stays the same to the cycle
    return true;
}

static bool g_city_split = false;  // the drawing lists have room for it (split_lists)
static std::uint32_t g_more_zones = 0;  // beyond the zone's own list: as many as fit
static bool far_view(int part) {
    static const int plain = std::getenv("JSR_PLAIN_VIEW") ? std::atoi(std::getenv("JSR_PLAIN_VIEW")) : 0;
    return g_explore.active && g_city_split && !(plain & part);
}
static void all_zones(dream::Memory& m) {
    // Grind City (4, 5): its lists have nearly all already, and the rest does not go with them.
    if (!far_view(1) || g_explore.stage >= 4 || g_zone_list.at || !task(m, kPlayerTask)) return;
    const std::uint32_t lists = m.read32(kZoneLists), zone = m.read32(kZone), count = m.read32(kZoneCount);
    if (lists < 0x8C010000u || lists >= 0x8D000000u || zone >= count || count > 200u) return;
    std::vector<bool> on(count);
    on[zone] = true;
    std::uint32_t n = 0;
    const auto add = [&](std::uint32_t z) {
        if (z >= count || on[z]) return;
        on[z] = true;
        m.write32(kAllZones + 4u * n++, z);
    };
    std::uint32_t own = m.read32(lists + 8u * zone + 4u);
    if (own >= 0x8C010000u && own < 0x8D000000u)
        for (; n < count && m.read32(own) < count; own += 4) add(m.read32(own));
    const std::uint32_t most = n + g_more_zones;
    for (std::uint32_t z = 0; z < count && n < most; ++z) add(z);
    for (std::uint32_t i = n; i <= count; ++i) m.write32(kAllZones + 4u * i, ~0u);
    g_zone_list = {lists + 8u * zone + 4u, m.read32(lists + 8u * zone + 4u)};
    m.write32(g_zone_list.at, kAllZones);
}
// The game builds each picture in five lists of fixed size: solid, solid shadow, see-through (not kept in
// memory), see-through shadow, cut-out. One that is full means an empty picture. A whole city fits in the
// 2.2 MB, but not in the game's shares, and each city needs others: while exploring the shares follow what
// the last pictures used, and the rings come closer only when all of it runs short. Every word that holds
// a list's address was found in two memory pictures, of stages 0 and 4.
constexpr std::uint32_t kLists = 0xAC5E6B40u, kListBytes = 0x219000u;
struct ListSplit {
    std::uint32_t at[4], size[4];  // solid, shadow, see-through shadow, cut-out
};
constexpr ListSplit kGameSplit{{kLists, 0xAC6DAE00u, 0xAC76D600u, 0xAC7CF0A0u},
                               {0xF4280u, 0x927C0u, 0x61A80u, 0x30D40u}};
constexpr std::uint32_t kListNow[4] = {0x8C32F7A4u, 0x8C32F7A8u, 0x8C32F7B0u, 0x8C32F7B4u};
static ListSplit g_split = kGameSplit;  // as it is now
static std::uint32_t g_list_used[4];    // most in a picture since the last look
constexpr float kNearRing = 1200.0f, kFarRing = 20000.0f;
static float g_ring = kNearRing;
static std::uint64_t g_scenery_drawn = 0;  // vblank
static bool g_braked = false;  // a list was nearly full
constexpr std::uint32_t kModelRoom[4] = {0x10000u, 0xC000u, 0xC000u, 0x8000u};  // one model adds at most 91C0h, 6AC0h, 6AC0h, 4D00h (seen)
static unsigned g_left_out = 0;  // models, since the last look
static void set_rings(dream::Memory& m, float r) {
    for (const std::uint32_t ring : {0x8C2E45D0u, 0x8C2E45BCu, 0x8C2E45A8u}) dreamcomp::write_f32(m, ring, r * r);
}

// While a picture is built (draw_pop): how far each list has come.
static void watch_lists(dream::Memory& m) {
    if (!g_city_split) return;
    for (int l = 0; l < 4; ++l) {
        const std::uint32_t used = m.read32(kListNow[l]) - g_split.at[l];
        if (used >= 0x400000u) continue;
        g_list_used[l] = std::max(g_list_used[l], used);
        if (used < g_split.size[l] / 10u * 9u || g_braked) continue;
        g_braked = true;  // nothing far for the rest of this picture: no more zones, no rings
        if (g_zone_list.at)
            for (std::uint32_t i = 0; i < 200u; ++i) m.write32(kAllZones + 4u * i, ~0u);
        set_rings(m, 100.0f);
    }
}

// At a vblank with no picture begun (each list then stands 20h past its start).
static void set_split(dream::Memory& m, const ListSplit& to) {
    static constexpr std::uint32_t kStart[4][8] = {
        {0x8C303EDCu, 0x8C303F5Cu, 0x8C32F47Cu, 0x8C32F480u, 0x8C32F484u, 0x8C32F488u, 0x8C32F77Cu, 0x8C32F7B8u},
        {0x8C303EFCu, 0x8C303F7Cu, 0x8C32F48Cu, 0x8C32F490u, 0x8C32F494u, 0x8C32F498u, 0x8C32F780u, 0x8C32F7BCu},
        {0x8C303F1Cu, 0x8C303F9Cu, 0x8C32F4ACu, 0x8C32F4B0u, 0x8C32F4B4u, 0x8C32F4B8u, 0x8C32F788u, 0x8C32F7C4u},
        {0x8C303F3Cu, 0x8C303FBCu, 0x8C32F4BCu, 0x8C32F4C0u, 0x8C32F4C4u, 0x8C32F4C8u, 0x8C32F78Cu, 0x8C32F7C8u}};
    constexpr std::uint32_t kAlsoNow[4] = {0x8C32FA04u, 0x8C32FA08u, 0x8C32FA10u, 0x8C32FA14u};
    constexpr std::uint32_t kSizes[4] = {0x8C32F5C0u, 0x8C32F5C4u, 0x8C32F5CCu, 0x8C32F5D0u};
    // A list goes with its contents and its end: the game may send its last picture once more (paused, a
    // skipped scene), and a list without its end stops the drawing library for ten vblanks a picture.
    static constexpr std::uint32_t kEnds = 0x8C330758u;  // of the last picture, five in the order sent
    const std::uint32_t sent = m.read32(0x8C32F468u);
    if (sent != 0u && sent != 0x1Fu) return;  // under way
    static std::vector<std::uint32_t> data[4];
    std::uint32_t end_at[4] = {};
    for (int l = 0; l < 4; ++l) {
        const std::uint32_t at = g_split.at[l];
        if (m.read32(kListNow[l]) != at + 0x20u || m.read32(kAlsoNow[l]) != at + 0x20u) return;
        for (const std::uint32_t a : kStart[l])
            if (a && m.read32(a) != at) return;
        std::uint32_t bytes = 0x20u;
        for (std::uint32_t e = kEnds; e < kEnds + 20u; e += 4u)
            if (const std::uint32_t v = m.read32(e); v > at && v <= at + g_split.size[l] + 0x40u) {
                end_at[l] = e;
                bytes = std::max(bytes, v - at);
            }
        if (bytes > to.size[l]) return;
        data[l].resize(bytes / 4u);
        for (std::uint32_t w = 0; w < bytes / 4u; ++w) data[l][w] = m.read32(at + 4u * w);
    }
    for (int l = 0; l < 4; ++l) {
        for (std::uint32_t w = 0; w < data[l].size(); ++w) m.write32(to.at[l] + 4u * w, data[l][w]);
        if (end_at[l]) m.write32(end_at[l], m.read32(end_at[l]) - g_split.at[l] + to.at[l]);
        for (const std::uint32_t a : kStart[l])
            if (a) m.write32(a, to.at[l]);
        m.write32(kListNow[l], to.at[l] + 0x20u);
        m.write32(kAlsoNow[l], to.at[l] + 0x20u);
        m.write32(kSizes[l], to.size[l]);
    }
    g_split = to;
}

static void split_lists(dream::Memory& m, bool city) {
    // Paused, and for some pictures after, the game sends the last picture's lists again: they stay put until
    // the scenery has been drawn anew.
    if (task(m, kPauseMapTask)) g_scenery_drawn = 0;
    if (city ? g_cam.vblank > g_scenery_drawn + 4u : task(m, kPauseMapTask) != 0u) return;
    if (!city) {
        if (g_city_split) set_split(m, kGameSplit);
        if (g_split.at[1] == kGameSplit.at[1]) g_city_split = false;
        return;
    }
    static std::uint64_t next = 0;
    if (g_city_split && g_cam.vblank < next) return;
    next = g_cam.vblank + 4;
    if (!g_city_split) {
        g_ring = kNearRing;
        g_more_zones = 200;
        for (int l = 0; l < 4; ++l) g_list_used[l] = l == 0 ? 0x80000u : 0x8000u;  // a guess to start with
    }
    const std::uint32_t all = g_list_used[0] + g_list_used[1] + g_list_used[2] + g_list_used[3];
    if (all < 0x1000u) return;  // nothing drawn: no news
    constexpr std::uint32_t kPart = kListBytes / 100u * 3u / 2u;  // of what a picture can take in time
    // What is far comes and goes a little at a time: all at once, buildings blinked (owner, 2026-12-27).
    if (g_braked || all > kPart * 85u) g_ring = std::max(kNearRing, g_ring * 0.95f);
    else if (all < kPart * 65u) g_ring = std::min(kFarRing, g_ring * 1.05f);
    g_braked = false;
    // In memory that the console never had: nothing to share out, and a turn of the camera always fits.
    constexpr ListSplit to{{0xAD000000u, 0xAD400000u, 0xAD800000u, 0xADC00000u},
                           {0x3F0000u, 0x3F0000u, 0x3F0000u, 0x3F0000u}};
    dream::mem::DcMemory::extra_ram = dream::mem::DcMemory::kRamSize;
    for (int l = 0; l < 4; ++l)
        if (g_city_split && g_list_used[l] > g_split.size[l])
            std::printf("explore: list %d over, %x of %x\n", l, g_list_used[l], g_split.size[l]);
    if (g_left_out) std::printf("explore: %u models left out at %llu\n", std::exchange(g_left_out, 0u), static_cast<unsigned long long>(g_cam.vblank));
    static const bool log = std::getenv("JSR_CAMERA_LOG") != nullptr;
    if (log)
        std::printf("lists %llu: used %x %x %x %x, %u %%, ring %.0f, %u more zones\n", static_cast<unsigned long long>(g_cam.vblank),
                    g_list_used[0], g_list_used[1], g_list_used[2], g_list_used[3], all / kPart, g_ring, g_more_zones);
    if (g_split.at[1] != to.at[1]) set_split(m, to);
    g_city_split = true;
    std::fill(std::begin(g_list_used), std::end(g_list_used), 0u);
}
static void own_zones(dream::Memory& m) {
    if (g_zone_list.at) m.write32(g_zone_list.at, g_zone_list.was);
    g_zone_list = {};
}
// Loading and dropping what belongs to a zone goes by the game's own lists.
DC_HOOK_ENTRY(zone_tests) {
    own_zones(m);
    if (far_view(4)) set_rings(m, g_ring);
    return false;
}
// Squared distance from the camera, for choosing a model; the exceptions use it to start something nearby.
DC_HOOK_ENTRY(model_distance) {
    if (!far_view(2)) return false;
    const std::uint32_t from = c.pr & 0xFFFFFFu;
    for (const auto& [lo, hi] : {std::pair{0x02FE68u, 0x02FFDCu}, std::pair{0x03A30Cu, 0x03A4E4u},
                                 std::pair{0x08E2FCu, 0x08E388u}, std::pair{0x0E6E4Cu, 0x0E6FB4u},
                                 std::pair{0x0FCF90u, 0x0FD01Cu},
                                 std::pair{0x06B950u, 0x06B952u}  /* hides a car that is too near */})
        if (from >= lo && from < hi) return false;
    c.fr[0] = 0.0f;
    return true;
}
// The arrow above a graffiti spot, red or green: only this one of the calls to the function that draws it.
// (Making the spot think that the game stands still hides it too, but the vblank interrupt reads that word:
// a press of Start was lost now and then.)
DC_HOOK_ENTRY(arrow_draw) {
    if (g_redraw_test >= 3) g_halfway.frame(c, m, g_draw_task, dream::ExtraPass::get().running());
    return g_explore.active && (c.pr & 0xFFFFFFu) == 0x03EC34u;
}
// Ends the stage by state 11, for an exit gate or an exit in the stage's own script.
DC_HOOK_ENTRY(leave_stage) {
    if (!g_explore.active || c.r[4] != 11) return false;
    std::printf("explore: an exit, not taken\n");
    return true;
}
DC_HOOK_ENTRY(rumble) {
    if (!g_explore.active) return false;
    c.r[0] = 0;
    return true;
}
// "Is there a vibration pack in socket r4?" The game always means socket 2 (A2 = 2). With a second memory
// card there, the socket holds both, but only the card says so (dreamcomp CardWithPack).
DC_HOOK_ENTRY(pack_there) {
    if (c.r[4] != 2 || !dream::maple::CardWithPack::plugged) return false;
    c.r[0] = 1;
    return true;
}
static CardGraffiti g_graffiti;
DC_HOOK_ENTRY(graffiti_chosen) { g_graffiti.chosen(m, c.r[4]); return false; }
DC_HOOK_ENTRY(graffiti_textures) {
    if (const std::uint32_t put = g_graffiti.textures(m, c.r[4])) {
        const std::uint32_t mask = std::exchange(c.r[4], put);
        QuickSwitch::call(c, m, &dream::gen::fn_0c095718);  // the game's own release, as before every new choice
        c.r[4] = mask;
    }
    return false;
}
DC_HOOK_ENTRY(save_unscramble) { g_graffiti.loading(m, c.r[4]); return false; }
DC_HOOK_ENTRY(save_scrambled) {
    if (c.r[5] == 0x8CFC0000u && c.r[6] == 0x3F0u) g_graffiti.saving(m);
    return false;
}
DC_HOOK_ENTRY(voice_message) {
    if (!g_explore.active) return false;
    std::printf("explore: voice %d from %08x at %llu\n", static_cast<int>(c.r[4]), c.pr,
                static_cast<unsigned long long>(g_cam.vblank));
    return c.r[4] != ~0u;  // -1 stops one
}

// A city's textures come in districts, a slot each, and what belongs to one that is not loaded is not drawn.
// The game keeps those near the player. Exploring: as many as video memory holds, the nearest to the camera,
// the others dropped first. Slot states: 0 none, 1 on its way, 2 there.
static bool g_dropping = false;         // ours, not a gate's
constexpr std::uint32_t kCitySlots[3] = {0b1110, 0b0110, 0b0011};  // all of each city (Kogane's 0 and 3 repeat 1)

// All districts of Shibuya or Benten need more video memory than the console has: some textures were left
// out, black buildings. While exploring, textures go into 8 MB more behind it, which the console never had.
// The game's own heap is not touched. Place -> size, both in bytes.
static std::map<std::uint32_t, std::uint32_t> g_extra;
DC_HOOK_ENTRY(texture_room) {
    using dream::mem::DcMemory;
    if (!g_explore.active) return false;
    const std::uint32_t size = (c.r[4] + 31u) & ~31u;
    std::uint32_t at = DcMemory::kVramSize;
    for (const auto& [place, bytes] : g_extra) {
        if (place - at >= size) break;
        at = place + bytes;
    }
    if (!size || size > DcMemory::kVramRoom - at) return false;  // full: the game's own
    g_extra[at] = size;
    DcMemory::extra_vram = DcMemory::kVramSize;
    m.write32(c.r[5] + 28u, at);
    c.r[0] = 0;
    return true;
}
DC_HOOK_ENTRY(texture_free) {
    const auto it = g_extra.find(m.read32(c.r[4] + 28u));
    if (it == g_extra.end()) return false;
    g_extra.erase(it);
    c.r[0] = 0;
    return true;
}
static void load_districts(dream::sh4::Ctx& c, dream::Memory& m) {
    constexpr std::uint32_t kStates = 0x8C2C6B40u, kLoader = 0x8C1B4F18u;
    static const bool off = std::getenv("JSR_OWN_DISTRICTS") != nullptr;  // tests
    static const char* only = std::getenv("JSR_DISTRICT");                // tests: these slots, a bit each
    if (off || g_explore.stage > 2u || m.read32(0x8C2C6B20u) != 1u || task(m, m.read32(kLoader)) || task(m, 7)) return;
    const std::uint32_t want = only ? std::strtoul(only, nullptr, 0) : kCitySlots[g_explore.stage];
    if (!want) return;
    for (const bool drop : {true, false})
        for (std::uint32_t slot = 0; slot < 6u; ++slot) {
            const bool has = m.read32(kStates + 4u * slot) != 0u;
            if (has != drop || (want >> slot & 1u) != (drop ? 0u : 1u)) continue;
            const dream::sh4::Ctx saved = c;
            if (drop) {
                c.r[4] = slot;
                g_dropping = true;
                dream::gen::fn_0c05e0cc(c, m);
                g_dropping = false;
            } else {
                c.r[4] = task(m, 0x19u);
                c.r[5] = slot;
                dream::gen::fn_0c05e004(c, m);
            }
            const auto cycles = c.cycles;
            c = saved;
            c.cycles = cycles;
            std::printf("explore: district %u %s at %llu\n", slot, drop ? "dropped" : "loaded",
                        static_cast<unsigned long long>(g_cam.vblank));
            return;
        }
}

// The stage loads with the district of the mission's own starting place. In Benten ours is in the other one: on arrival
// half the city was missing under "Now Loading", and everything waited for it (0x8C05E1C4 holds the game while the district
// the player is in is not there). So the loading screen, whose step 12 waits for that load, does ours as well.
constexpr std::uint32_t kStartDistrict[3] = {~0u, ~0u, 0u};  // by stage; none: the game's own is right
DC_HOOK_ENTRY(stage_loading) {
    constexpr std::uint32_t kStates = 0x8C2C6B40u, kLoader = 0x8C1B4F18u;
    static const bool off = std::getenv("JSR_OWN_DISTRICTS") != nullptr;  // tests
    if (off || !g_explore.active || g_explore.stage > 2u || m.read32(c.r[4] + 0x6Cu) != 12u || task(m, m.read32(kLoader)))
        return false;
    const std::uint32_t slot = kStartDistrict[g_explore.stage];
    if (slot > 5u || m.read32(kStates + 4u * slot) != 0u) return false;
    c.r[5] = slot;  // r4: this task, as in the game's own call
    dream::gen::fn_0c05e004(c, m);
    std::printf("explore: district %u loads with the stage at %llu\n", slot, static_cast<unsigned long long>(g_cam.vblank));
    return true;
}

// The game drops a district's textures as the player goes through certain gates (its step functions there).
DC_HOOK_ENTRY(drop_district) {
    const std::uint32_t from = c.pr & 0xFFFFFFu;
    return g_explore.active && g_explore.placed && !g_dropping &&
           ((from >= 0x05DBD4u && from < 0x05DE70u) || (from >= 0x09630Cu && from < 0x096358u));
}
// Jet Tech begins with the map, until a button is pressed: pressed for the visitor.
static std::uint32_t g_map_pad = 0;
DC_HOOK_ENTRY(opening_map) {
    if (!g_explore.active || g_explore.placed || task(m, kPauseTask)) return false;
    g_map_pad = m.read32(kPadNew);
    m.write32(kPadNew, g_map_pad | 8u);
    m.write32(c.r[4] + 0x14u, 0);           // not drawn
    m.write32(c.r[4] + 0x88u, 60);          // its wait before it takes a button
    return false;
}
DC_HOOK_EXIT(opening_map) {
    if (g_explore.active && !g_explore.placed && !task(m, kPauseTask)) m.write32(kPadNew, g_map_pad);
}

// Traffic, people, sky and scenery go by the zone the player is in. The game looks it up in the stage's
// volumes (0x8C0DD7F8) from a place that the player's step hands over: here the camera's. Above the roofs
// there are no volumes; then the nearest one is taken, height counting half.
static void follow_zone(dream::Memory& m, const float pos[3]) {
    constexpr std::uint32_t kPlace = 0x8C2E476Cu, kVolumes = 0x8C2E477Cu, kWanted = 0x8C2E4764u;  // zone, district + 1
    static const bool off = std::getenv("JSR_OWN_GATES") != nullptr;  // tests
    if (off) return;
    m.write32(kPlace, 1u);
    for (std::uint32_t i = 0; i < 3; ++i) dreamcomp::write_f32(m, kPlace + 4u + 4u * i, pos[i]);
    const auto ram = [](std::uint32_t a) { return a >= 0x8C010000u && a < 0x8D000000u; };
    const std::uint32_t table = m.read32(kVolumes);
    if (!ram(table)) return;
    const std::uint32_t first = m.read32(table), count = m.read32(table + 4u);
    if (!ram(first) || count > 500u) return;
    const std::uint32_t zone = m.read32(kWanted), district = m.read32(kWanted + 4u);
    float best = 1e30f, now = 1e30f;
    std::uint32_t at = 0;
    for (std::uint32_t v = first; v < first + 56u * count; v += 56u) {
        float d = 0.0f;
        for (std::uint32_t i = 0; i < 3; ++i) {
            const float lo = dreamcomp::read_f32(m, v + 4u * i), hi = dreamcomp::read_f32(m, v + 12u + 4u * i);
            const float off_by = std::max({lo - pos[i], pos[i] - hi, 0.0f}) * (i == 1 ? 0.5f : 1.0f);
            d += off_by * off_by;
        }
        if (d == 0.0f) return;  // near enough for the game's own exact test
        if (m.read32(v + 40u) == district && m.read32(v + 44u) == zone) now = std::min(now, d);
        if (d < best) best = d, at = v;
    }
    if (!at || best > now * 0.8f) return;  // not back and forth between two
    m.write32(kWanted, m.read32(at + 44u));
    m.write32(kWanted + 4u, m.read32(at + 40u));
}

// The player's step. Exploring: the camera flies instead, and the player goes with it unseen, so
// that what the game does near the player happens near the camera.
static std::uint32_t g_model_stack = 0;  // of the outermost model under way (time_model)
DC_HOOK_ENTRY(player_step) {
    if (g_model_stack) {  // a model that left without the exit hook
        dream::System::cheap.end(c);
        g_model_stack = 0;
    }
    if (!g_explore.active) return false;
    if (c.r[4] != task(m, kPlayerTask)) return g_explore.placed;  // a rival, on the same step: stands still
    Explore& e = g_explore;
    if (task(m, kPauseTask)) end_unwanted(c, m);
    if (e.placed) load_districts(c, m);
    if (!e.placed) {
        if (task(m, kPauseTask)) ++e.settle;
        return false;
    }
    const std::uint32_t held = m.read32(kPadNew - 4u);
    // By the time since the last picture, two vblanks as a rule: far outside the city the game is slower.
    static std::uint64_t last_step = 0;
    const float pace = std::clamp(static_cast<float>(g_cam.vblank - last_step) / 2.0f, 0.5f, 4.0f);
    last_step = g_cam.vblank;
    const float turn = 6.2831853f / 65536.0f, step = pace * 3.0f * 3.14159265f / 180.0f;
    const auto look = dream::host::camera_stick();
    e.yaw -= look.x * step * g_cam.sign_x;
    e.pitch = std::clamp(e.pitch - look.y * step * g_cam.sign_y, -1.5f, 1.5f);
    const float angle = static_cast<float>(m.read32(kStick) & 0xFFFFu) * turn;
    const float far = std::clamp(dreamcomp::read_f32(m, kStick + 4u), 0.0f, 1.0f);
    const float side = far * std::sin(angle), ahead = far * std::cos(angle);  // 0 is up, 4000h right
    const float up = ((held & 0x10000u) ? 1.0f : 0.0f) - ((held & 0x20000u) ? 1.0f : 0.0f);
    const float want = (held & kPadA) ? 30.0f : 9.0f;
    e.speed += (want - e.speed) * 0.2f;
    const float cp = std::cos(e.pitch);
    const float f[3] = {std::sin(e.yaw) * cp, std::sin(e.pitch), std::cos(e.yaw) * cp};
    e.pos[0] += (f[0] * ahead - std::cos(e.yaw) * side) * e.speed * pace;
    e.pos[1] += (f[1] * ahead + up) * e.speed * pace;
    e.pos[2] += (f[2] * ahead + std::sin(e.yaw) * side) * e.speed * pace;
    for (std::uint32_t i = 0; i < 3; ++i) {
        dreamcomp::write_f32(m, c.r[4] + 0xB8u + 4u * i, e.pos[i]);
        dreamcomp::write_f32(m, c.r[4] + 0xC4u + 4u * i, e.pos[i]);
    }
    static const char* hops = std::getenv("JSR_HOPS");
    if (hops) {  // "x,y,z,yaw,pitch;...": there in turn, 240 vblanks each (tests)
        static std::uint64_t next = 5200;
        if (*hops && g_cam.vblank >= next) {
            std::printf("hop %llu: zone was %u\n", static_cast<unsigned long long>(g_cam.vblank), m.read32(kZone));
            std::sscanf(hops, "%f,%f,%f,%f,%f", &e.pos[0], &e.pos[1], &e.pos[2], &e.yaw, &e.pitch);
            static const char* every = std::getenv("JSR_HOP_EVERY");
            next += every ? std::atoi(every) : 240;
            hops = std::strchr(hops, ';') ? std::strchr(hops, ';') + 1 : "";
        }
    }
    // The player's own collision (owner 1) off: it tests all between the place of its last real step, the start,
    // and here, more the farther the camera is.
    m.write32(kNoCollision + 4u, 1u);
    follow_zone(m, e.pos);
    static const bool log = std::getenv("JSR_CAMERA_LOG") != nullptr;
    if (log)
        std::printf("fly %llu: %.1f %.1f %.1f yaw %.2f pitch %.2f stick %04x %.2f held %x zone %u\n",
                    static_cast<unsigned long long>(g_cam.vblank), e.pos[0], e.pos[1], e.pos[2], e.yaw,
                    e.pitch, m.read32(kStick) & 0xFFFFu, far, held, m.read32(kZone));
    return true;
}

// 0x8C03E4B8 looks for the nearest of a stage's spots, with a count from a table for stages 0 to 3. In
// stage 4 the console reads the word behind the table: a saved return address, 0x8C......, negative, so
// it looks at nothing and answers 0. Here return addresses are saved as 0x0C......: a loop over 200
// million entries, in the normal game too.
DC_HOOK_ENTRY(nearest_spot) {
    const std::uint32_t boot = task(m, kBootTask);
    if (!boot || m.read32(boot + 0x7Cu) != 4) return false;
    c.r[0] = 0;
    return true;
}

// Grind City's blue tint (task 0xA02), a glass sheet over the whole picture. An object drawn before it can
// leave the 3D library in cut-out mode (0x8C32FA00, bit 0x4000: 0x8C276F54 then swaps the see-through and
// the cut-out list), and a sheet in the cut-out list is drawn solid: a plain blue picture.
DC_HOOK_ENTRY(city_tint) {
    m.write32(0x8C32FA00u, m.read32(0x8C32FA00u) & ~0x4000u);
    return false;
}

// Every camera reaches the picture here (r4: where it is +0, direction +0Ch).
DC_HOOK_ENTRY(camera_show) {
    Explore& e = g_explore;
    if (!e.active) return false;
    float v[6];
    if (!e.placed) {
        if (e.settle < 20) return false;
        for (std::uint32_t i = 0; i < 6; ++i) v[i] = dreamcomp::read_f32(m, c.r[4] + 4u * i);
        if (!(v[3] * v[3] + v[4] * v[4] + v[5] * v[5] > 0.5f)) return false;
        for (int i = 0; i < 3; ++i) e.pos[i] = v[i];
        e.yaw = std::atan2(v[3], v[5]);
        e.pitch = std::asin(std::clamp(v[4], -1.0f, 1.0f));
        for (const ExploreStart& at : kStarts)
            if (at.stage == e.stage && at.mission == e.mission) {
                e.pos[0] = at.x;
                e.pos[1] = at.y;
                e.pos[2] = at.z;
                e.yaw = at.yaw;
            }
        if (const char* at = std::getenv("JSR_FLY_AT"))  // "x,y,z,yaw,pitch": start there (tests)
            std::sscanf(at, "%f,%f,%f,%f,%f", &e.pos[0], &e.pos[1], &e.pos[2], &e.yaw, &e.pitch);
        e.placed = true;
        g_ring = kNearRing;
        g_more_zones = 200;
    }
    const float cp = std::cos(e.pitch);
    const float w[6] = {e.pos[0], e.pos[1], e.pos[2], std::sin(e.yaw) * cp, std::sin(e.pitch),
                        std::cos(e.yaw) * cp};
    for (std::uint32_t i = 0; i < 6; ++i) dreamcomp::write_f32(m, c.r[4] + 4u * i, w[i]);
    return false;
}

DC_HOOK_ENTRY(draw_push) {
    if (const std::uint32_t at = c.pr & 0x1FFFFFFFu; at == 0x0C0B36C6u || at == 0x0C0B36FAu || at == 0x0C0B37ACu)
        g_draw_task = c.r[11];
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
    watch_lists(m);
    if (dream::pvr::draw_tags().enabled) {
        const std::uint32_t from = c.pr & 0x1FFFFFFFu;
        if (from == 0x0C0B36E2u || from == 0x0C0B379Cu || from == 0x0C0B3832u)
            set_object(m, 0);
    }
    return false;
}
// A whole city takes the emulated processor longer than the two vblanks of a picture. While exploring a
// model's drawing counts an eighth. By its stack: some models leave without the exit hook.
static void time_model(dream::sh4::Ctx& c) {
    if (g_model_stack > c.r[15]) return;  // inside another
    dream::System::cheap.end(c);
    g_model_stack = 0;
    if (!g_explore.active) return;
    g_model_stack = c.r[15];
    dream::System::cheap.begin(c, 8);
}
static void timed_model(dream::sh4::Ctx& c) {
    if (!g_model_stack || c.r[15] < g_model_stack) return;
    dream::System::cheap.end(c);
    g_model_stack = 0;
}
// No room for another model in one of the lists: it is left out of this picture. The game does not look: it would
// write on, over the next list and, behind the last, over its own data (textures, then a crash). The shares
// follow within four vblanks.
static bool g_photo_draw = false;  // Photo Mode's camera may see more than the game's own
static bool lists_full(dream::Memory& m) {
    if (!g_city_split && !g_explore.active && !g_photo_draw) return false;
    for (int l = 0; l < 4; ++l) {
        const std::uint32_t used = m.read32(kListNow[l]) - g_split.at[l];
        if (used < 0x400000u && used + kModelRoom[l] > g_split.size[l]) return true;
    }
    return false;
}
bool draw_model(dream::sh4::Ctx& c, dream::Memory& m, std::uint32_t stride, std::uint32_t at) {
    watch_lists(m);
    if (lists_full(m)) {
        ++g_left_out;
        c.r[0] = 0;
        return true;
    }
    time_model(c);
    g_outlines.before(m, c.r[4]);
    return tag_model(c, m, stride, at);
}
DC_HOOK_ENTRY(model_a) { return draw_model(c, m, 16, 0); }
DC_HOOK_EXIT(model_a) { close_model(m, c.r[0] == 0); g_outlines.after(m); timed_model(c); }
DC_HOOK_ENTRY(model_b) { return draw_model(c, m, 32, 4); }
DC_HOOK_EXIT(model_b) { close_model(m, c.r[0] == 0); g_outlines.after(m); timed_model(c); }
DC_HOOK_ENTRY(model_c) { return draw_model(c, m, 16, 0); }
DC_HOOK_EXIT(model_c) { close_model(m, c.r[0] == 0); g_outlines.after(m); timed_model(c); }
DC_HOOK_ENTRY(model_d) { return draw_model(c, m, 32, 4); }
DC_HOOK_EXIT(model_d) { close_model(m, c.r[0] == 0); g_outlines.after(m); timed_model(c); }

// Redrawn 60, phase 1 (docs/findings/redrawn-60-phase-0.md): JSR_REDRAW_TEST=1 runs the draw pass once more
// before the game does, throws the result away and compares it with the game's own. 2: leaves RAM as the extra pass
// made it, which the comparisons must notice. Phase 2: 3 shows that pass between the real pictures, with everything
// moved half way back (halfway.h); 4 the same without moving anything, which must look like the real picture.
// What these hooks keep outside the game's memory:
struct DrawKeep {
    std::uint32_t object = g_object, object_draw = g_object_draw, slot_end = g_slot_end, model = g_model,
                  model_draw = g_model_draw, slot_size = g_slot_size, slot_place = g_slot_place;
    std::bitset<kSlots> slots = g_slots;
    WideAngle scenery = g_scenery_angle, seen = g_object_angle;
    GrindBoost boost = g_boost;
    Explore explore = g_explore;
    decltype(g_zone_list) zone_list = g_zone_list;
    std::array<std::uint32_t, 4> used = std::to_array(g_list_used);
    float ring = g_ring;
    std::uint64_t scenery_drawn = g_scenery_drawn;
    bool braked = g_braked;
    unsigned left_out = g_left_out;
    std::uint32_t more_zones = g_more_zones, model_stack = g_model_stack;
    void put_back() const {
        g_object = object, g_object_draw = object_draw, g_slot_end = slot_end, g_model = model;
        g_model_draw = model_draw, g_slot_size = slot_size, g_slot_place = slot_place, g_slots = slots;
        g_scenery_angle = scenery, g_object_angle = seen, g_boost = boost, g_explore = explore;
        g_zone_list = zone_list, g_ring = ring, g_scenery_drawn = scenery_drawn, g_braked = braked;
        std::copy(used.begin(), used.end(), g_list_used);
        g_left_out = left_out, g_more_zones = more_zones, g_model_stack = model_stack;
    }
};
// The pieces of an extra pass, for showing it: the see-through list went to the graphics hardware while drawing, the
// others are in memory.
static void collect_picture(dream::Memory& m, dream::ExtraPass& extra) {
    extra.add_list(extra.list.stream, extra.list.tags);
    const auto& tags = dream::pvr::draw_tags();
    for (int l = 0; l < 4; ++l) {
        const std::uint32_t now = m.read32(kListNow[l]), at = g_split.at[l];
        std::vector<std::uint32_t> words, labels;
        if (now > at && now - at < 0x400000u) words.resize((now - at) / 4u);
        for (std::uint32_t w = 0; w < words.size(); ++w) words[w] = m.read32(at + 4u * w);
        if (tags.enabled)
            for (std::uint32_t a = at; a < at + 4u * words.size(); a += 32u) labels.push_back(tags.at(a));
        extra.add_list(words, labels);
    }
}

// JSR_REDRAW_LEFT=1 (with JSR_REDRAW_TEST=3): what does the halfway picture not move? The scene is drawn once with
// everything moved all the way back and once as it is; the first should be the second of the step before. The report
// sorts what differs by the routine that draws it.
struct LeftOver {
    struct Vertex {
        float x, y, z;
        std::uint32_t rest[5];
    };
    struct Part {
        std::vector<Vertex> vertices;
        std::uint32_t task = 0;
    };
    using Scene = std::map<std::uint64_t, Part>;  // by the task's place and list
    struct Sum {
        std::uint64_t seen = 0, moved = 0, coloured = 0, other = 0, drawn_only_once = 0;
        double by = 0, most = 0, size = 0;
        std::uint64_t at = 0;
        float x = 0, y = 0;
        std::set<std::uint32_t> tasks;
        std::uint64_t seen_colour = 0, slid = 0;  // a step of 8 of 255 or more; the texture by 1/64 or more
        double tint = 0, slide = 0;
    };
    const bool on = std::getenv("JSR_REDRAW_LEFT") != nullptr;
    std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> owner;  // label -> task, its draw routine
    std::map<std::uint32_t, std::uint32_t> draw_of;                          // task -> routine
    Scene last;
    std::uint64_t last_at = 0, steps = 0;
    std::map<std::uint32_t, Sum> sums;
    // Words of a task that change from step to step, by its draw routine and place: a number or an angle that counts on.
    struct Field {
        std::uint64_t seen = 0, floats = 0, ints = 0;
        double by = 0, least = 1e30, most = 0;
        std::string sample;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, Field> fields;
    std::map<std::uint32_t, std::array<std::uint32_t, 128>> words;
    void look(dream::Memory& m) {
        std::map<std::uint32_t, std::array<std::uint32_t, 128>> now;
        for (std::uint32_t id = 0; id < 2566u; ++id) {
            const std::uint32_t t = m.read32(0x8C2E89B4u + 4u * id);
            if ((t & 0x1F000003u) != 0x0C000000u || !m.read32(t + 0x14u)) continue;
            auto& w = now[t];
            for (std::uint32_t i = 0; i < 128u; ++i) w[i] = m.read32(t + 4u * i);
            const auto was = words.find(t);
            if (was == words.end() || was->second[5] != w[5] || was->second[1] != w[1]) continue;
            for (std::uint32_t i = 0x6Cu / 4u; i < 128u; ++i) {
                const std::uint32_t a = was->second[i], b = w[i];
                if (a == b) continue;
                Field& f = fields[{w[5], 4u * i}];
                ++f.seen;
                const float x = std::bit_cast<float>(a), y = std::bit_cast<float>(b);
                const auto fine = [](float v) { return v == 0.0f || (std::fabs(v) > 1e-4f && std::fabs(v) < 1e5f); };
                const bool is_float = fine(x) && fine(y);
                ++(is_float ? f.floats : f.ints);
                const double d = is_float ? std::fabs(y - x) : std::fabs(static_cast<double>(static_cast<std::int32_t>(b - a)));
                f.by += d, f.least = std::min(f.least, d), f.most = std::max(f.most, d);
                if (f.seen % 40u == 3u && f.sample.size() < 90u) {
                    char t2[48];
                    is_float ? std::snprintf(t2, sizeof t2, " %.2f>%.2f", x, y) : std::snprintf(t2, sizeof t2, " %x>%x", a, b);
                    f.sample += t2;
                }
            }
        }
        words = std::move(now);
    }

    void label(dream::Memory& m) {
        if (!on || !dream::ExtraPass::get().running()) return;
        const auto& tags = dream::pvr::draw_tags();
        if (tags.current) owner[tags.current] = {g_draw_task, m.read32(g_draw_task + 0x14u)};
    }
    Scene take(const dream::ExtraPass& e) {
        Scene scene;
        for (std::size_t i = 0; i < e.picture_labels.size() && 8 * i + 8 <= e.picture_words.size(); ++i) {
            const std::uint32_t* w = &e.picture_words[8 * i];
            if (w[0] >> 29 != 7u) continue;
            const auto o = owner.find(e.picture_labels[i]);
            const std::uint32_t task = o == owner.end() ? 0u : o->second.first;
            Part& p = scene[task];
            p.task = task;
            draw_of[task] = o == owner.end() ? 0u : o->second.second;
            p.vertices.push_back({std::bit_cast<float>(w[1]), std::bit_cast<float>(w[2]), std::bit_cast<float>(w[3]), {w[4], w[5], w[6], w[7], w[0]}});
        }
        return scene;
    }
    void compare(const Scene& back, std::uint64_t now) {
        if (now - last_at > 4u) return;
        ++steps;
        for (const auto& [task, p] : back) {
            Sum& s = sums[draw_of[task]];
            ++s.seen;
            s.tasks.insert(task);
            const auto was = last.find(task);
            if (was == last.end() || was->second.vertices.size() != p.vertices.size()) {
                ++s.other;
                continue;
            }
            double by = 0;
            unsigned n_moved = 0, tinted = 0;
            float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
            for (std::size_t i = 0; i < p.vertices.size(); ++i) {
                const Vertex &a = p.vertices[i], &b = was->second.vertices[i];
                if (!(a.x > -200 && a.x < 900 && a.y > -200 && a.y < 700)) continue;
                const float d = std::hypot(a.x - b.x, a.y - b.y);
                if (d > 0.3f && d < 400.0f) by += d, ++n_moved;
                if (!std::equal(a.rest, a.rest + 5, b.rest)) ++tinted;
                lo[0] = std::min(lo[0], a.x), hi[0] = std::max(hi[0], a.x), lo[1] = std::min(lo[1], a.y), hi[1] = std::max(hi[1], a.y);
            }
            if (n_moved) {
                ++s.moved;
                s.by += by / n_moved;
                s.size += std::hypot(hi[0] - lo[0], hi[1] - lo[1]);
                if (by / n_moved > s.most) s.most = by / n_moved, s.at = now, s.x = (lo[0] + hi[0]) / 2, s.y = (lo[1] + hi[1]) / 2;
            } else if (tinted)
                ++s.coloured;
            int tint = 0;
            float slide = 0;
            for (std::size_t i = 0; i < p.vertices.size(); ++i) {
                const Vertex &a = p.vertices[i], &b = was->second.vertices[i];
                if (!(a.x > -20 && a.x < 660 && a.y > -20 && a.y < 500) || !(a.z > 0)) continue;
                for (int k = 0; k < 32; k += 8) tint = std::max(tint, std::abs(static_cast<int>(a.rest[2] >> k & 255u) - static_cast<int>(b.rest[2] >> k & 255u)));
                if (const float u = std::fabs(std::bit_cast<float>(a.rest[0]) - std::bit_cast<float>(b.rest[0])) + std::fabs(std::bit_cast<float>(a.rest[1]) - std::bit_cast<float>(b.rest[1])); u < 4.0f)
                    slide = std::max(slide, u);
            }
            if (tint >= 8) ++s.seen_colour, s.tint += tint;
            if (slide >= 1.0f / 64) ++s.slid, s.slide += slide;
        }
    }
    ~LeftOver() {
        if (!on) return;
        std::printf("left: %llu steps compared; routine: things seen, moved (pixels of 640x480 a step: mean, most at vblank, place), size, colours or texture only, other count\n",
                    static_cast<unsigned long long>(steps));
        for (const auto& [draw, s] : sums)
            if (s.moved || s.coloured || s.other)
                std::printf("left: %08x seen %llu tasks %zu moved %llu by %.2f most %.1f at %llu (%.0f,%.0f) size %.0f colour %llu other %llu | clear colour %llu by %.0f, texture slides %llu by %.3f\n", draw,
                            static_cast<unsigned long long>(s.seen), s.tasks.size(), static_cast<unsigned long long>(s.moved), s.moved ? s.by / static_cast<double>(s.moved) : 0.0, s.most,
                            static_cast<unsigned long long>(s.at), s.x, s.y, s.moved ? s.size / static_cast<double>(s.moved) : 0.0,
                            static_cast<unsigned long long>(s.coloured), static_cast<unsigned long long>(s.other), static_cast<unsigned long long>(s.seen_colour),
                            s.seen_colour ? s.tint / static_cast<double>(s.seen_colour) : 0.0, static_cast<unsigned long long>(s.slid), s.slid ? s.slide / static_cast<double>(s.slid) : 0.0);
        for (const auto& [at, f] : fields)
            if (const auto s = sums.find(at.first); s != sums.end() && (s->second.moved || s->second.other > 60))
                std::printf("field: %08x +%x changed %llu float %llu int %llu mean %.3f from %.3f to %.3f:%s\n", at.first, at.second, static_cast<unsigned long long>(f.seen),
                            static_cast<unsigned long long>(f.floats), static_cast<unsigned long long>(f.ints), f.by / static_cast<double>(f.seen), f.least, f.most, f.sample.c_str());
    }
} g_left;
const bool g_left_on = [] {
    if (g_left.on) g_on_label = [](dream::Memory& m) { g_left.label(m); };
    return g_left.on;
}();

// Photo Mode (GAME-INTERNALS "Photo Mode"): the step has been made and is about to be drawn. It waits here while the
// draw pass runs again and again for a camera that goes round the player; each pass is undone.
static void photo_mode(dream::sh4::Ctx& c, dream::Memory& m) {
    auto& still = dream::host::still();
    if (!still.pressed || !still.pressed()) return;
    const std::uint32_t player = task(m, kPlayerTask);
    if (g_explore.active && player && dream::host::screenshots().take) {  // it has its own camera, and nothing to hide
        dream::host::screenshots().take("Photo");
        return;
    }
    const char* why = g_explore.active ? "City Explore" : !player ? "no player" : Halfway::no_play(m);
    if (!why && g_cam.vblank - g_cam.live > 4) why = "the pad does not feed the player";
    if (why) {
        std::printf("photo: not now (%s) at %llu\n", why, static_cast<unsigned long long>(g_cam.vblank));
        return;
    }
    auto& extra = dream::ExtraPass::get();
    PhotoCamera camera;
    camera.start(m, player);
    std::printf("photo: in at vblank %llu\n", static_cast<unsigned long long>(g_cam.vblank));
    static const bool log = std::getenv("JSR_PHOTO_LOG") != nullptr;
    const DrawKeep state;
    const bool learn = std::exchange(g_outlines.learn, false), ready = extra.ready;
    g_photo_draw = true;
    unsigned pictures = 0, left_out = 0;
    std::uint32_t most = 0;
    still.begin();
    for (bool draw = true;; ++pictures) {
        if (draw) {
            extra.expect.clear();
            extra.picture_words.clear();
            extra.picture_labels.clear();
            g_left_out = 0;
            const bool done = extra.run(c, dream::gen::fn_0c0b34d0, [&] { camera.place(m); }, [&] {
                collect_picture(m, extra);
                most = std::max(most, m.read32(kListNow[0]) - g_split.at[0]);
            });
            left_out = std::max(left_out, g_left_out);
            g_outlines.forget();
            state.put_back();
            if (!done) break;
            if (log) camera.log(pictures);
        }
        dream::host::Still::Input in;
        if (!still.show(extra.picture_words, extra.picture_labels, in) || in.leave) break;
        if (in.guides) still.guides = !still.guides;
        if (in.shoot && dream::host::screenshots().take) dream::host::screenshots().take("Photo");
        draw = camera.move(m, in, g_cam.sign_x * g_cam.speed * 20.0f, g_cam.sign_y * g_cam.speed * 13.0f);
    }
    still.end();
    g_photo_draw = false;
    g_outlines.learn = learn;
    extra.ready = ready;
    std::printf("photo: out after %u pictures; largest solid list %x of %x, models left out %u\n", pictures, most,
                g_split.size[0], left_out);
}

DC_HOOK_ENTRY(draw_pass) {
    auto& extra = dream::ExtraPass::get();
    if (extra.running()) return false;
    struct Own {  // whatever is done here, the game's own draw comes next
        ~Own() { g_halfway.begin_draw(); }
    } own_next;
    photo_mode(c, m);
    if (!g_redraw_test) return false;
    const bool shown = g_redraw_test >= 3;
    const char* why = shown ? g_halfway.hold(m) : nullptr;
    extra.ready = false;
    // Pictures that cannot be drawn half way (menus, loading, other cameras) are blended, as in Smooth 60. Only a
    // blend needs the models' points, so they are kept from the first such step on.
    if (auto& tags = dream::pvr::draw_tags(); shown && extra.wanted && tags.enabled && !tags.points.empty())
        tags.keep_points = why != nullptr;
    if (shown && (why || !extra.wanted)) {
        ++g_redraw_not[why ? why : "off"];
        return false;
    }
    extra.keep_ram = g_redraw_test == 2;
    extra.expect.clear();
    extra.picture_words.clear();
    extra.picture_labels.clear();
    if (g_left.on && shown) {
        g_left.look(m);
        LeftOver::Scene scene[2];
        for (int k = 0; k < 2; ++k) {
            const DrawKeep own;
            const bool learn = std::exchange(g_outlines.learn, false);
            g_left.owner.clear();
            extra.picture_words.clear();
            extra.picture_labels.clear();
            extra.run(c, dream::gen::fn_0c0b34d0, [&] { g_halfway.apply(m, static_cast<float>(k)); }, [&] { collect_picture(m, extra); });
            scene[k] = g_left.take(extra);
            g_outlines.learn = learn;
            g_outlines.forget();
            own.put_back();
        }
        g_left.compare(scene[0], g_cam.vblank);
        g_left.last = std::move(scene[1]);
        g_left.last_at = g_cam.vblank;
        extra.picture_words.clear();
        extra.picture_labels.clear();
    }
    const DrawKeep state;
    g_outlines.learn = false;
    const bool done = extra.run(c, dream::gen::fn_0c0b34d0,
        [&] { if (shown) g_halfway.apply(m, g_redraw_t); },
        [&] {
            if (shown) return collect_picture(m, extra);
            extra.expect.push_back(extra.list.stream);
            for (int l = 0; l < 4; ++l) {
                const std::uint32_t now = m.read32(kListNow[l]), at = g_split.at[l];
                std::vector<std::uint32_t> words;
                if (now > at && now - at < 0x400000u) words.resize((now - at) / 4u);
                for (std::uint32_t w = 0; w < words.size(); ++w) words[w] = m.read32(at + 4u * w);
                extra.expect.push_back(std::move(words));
            }
        });
    extra.ready = shown && done;
    if (shown && !done) dream::pvr::draw_tags().keep_points = !dream::pvr::draw_tags().points.empty();
    g_outlines.learn = true;
    g_outlines.forget();
    state.put_back();
    return false;
}
DC_HOOK_ENTRY(draw_over) {
    dream::InputTrace::get().drawn();
    return false;
}
// The control delay log (DREAM_INPUT_LOG): only looks. r5: what the library knows of one controller, r6: its number.
DC_HOOK_ENTRY(pad_reply) {
    if (auto& trace = dream::InputTrace::get(); trace.on && c.r[6] == 0) {
        const std::uint32_t reply = m.read32(c.r[5] + 8u) + 8u;
        trace.pad_copied(m.read8(reply + 6u), m.read8(reply + 7u));
    }
    if (c.r[6] == 0) g_fresh.record = c.r[4];
    return false;
}
DC_HOOK_ENTRY(read_pads) {
    g_fresh.begin(m);
    g_fresh.replay(m, g_cam.vblank);
    // JSR_PAD_LOG=1: the pad as the step gets it, whenever it changes: held, newly pressed, released, R, L, stick, its length.
    static const bool log = std::getenv("JSR_PAD_LOG") != nullptr;
    if (log) {
        constexpr std::uint32_t kPad = 0x8C33A764u;
        const auto at = [&](std::uint32_t o) { return static_cast<int>(static_cast<std::int16_t>(m.read16(kPad + o))); };
        static std::array<int, 7> last{};
        const std::array<int, 7> now{static_cast<int>(m.read32(kPad + 8)), static_cast<int>(m.read32(kPad + 16)), static_cast<int>(m.read32(kPad + 20)),
                                     at(24), at(26), at(28), at(30)};
        if (std::exchange(last, now) != now)
            std::printf("pad %llu held %05x pressed %05x released %05x R %d L %d stick %d %d length %.3f\n", static_cast<unsigned long long>(g_cam.vblank),
                        now[0], now[1], now[2], now[3], now[4], now[5], now[6],
                        std::min(1.0, std::hypot(now[5], now[6]) / dreamcomp::read_f32(m, 0x8C0B2ECCu)));
    }
    dream::InputTrace::get().step();
    return false;
}
DC_HOOK_ENTRY(solids_pass) {
    PhotoCamera::solids(m);
    return false;
}
DC_HOOK_ENTRY(update_pass) {
    g_fresh.end(m);
    if (g_redraw_test >= 3 && dream::ExtraPass::get().wanted) g_halfway.capture(m);
    return false;
}

DC_HOOK_ENTRY(scenery_view) {
    g_scenery_drawn = g_cam.vblank;
    all_zones(m);
    g_scenery_angle.widen(m, c.r[4]);
    return false;
}
DC_HOOK_EXIT(scenery_view) { g_scenery_angle.restore(m); }
DC_HOOK_ENTRY(object_in_view) {
    g_object_angle.widen(m, kMainCamera);
    return false;
}
DC_HOOK_EXIT(object_in_view) { g_object_angle.restore(m); }
