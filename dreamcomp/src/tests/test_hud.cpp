// Unit checks for the HUD correction and its overrides (src/hud.cpp), on synthetic frames: no
// game, no window. Build: target dreamcomp_hud_tests.  Run: dreamcomp_hud_tests <scratch dir>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "dream/render/display_list.h"
#include "dreamcomp/hud.h"
#include "dreamcomp/settings.h"
#include "dreamcomp/slow_watch.h"
#include "dreamcomp/sharp2d.h"

using namespace dreamcomp;

static int g_fail = 0;
#define CHECK(x)                                                               \
    do {                                                                       \
        if (!(x)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            ++g_fail;                                                          \
        }                                                                      \
    } while (0)

namespace {

// A sprite (PCW type 5) at depth z covering x0..x1, y0..y1, with texture word tcw.
void sprite(dream::render::Frame& f, float x0, float y0, float x1, float y1, float z, std::uint32_t tcw,
            std::uint32_t type = 5) {
    dream::render::Polygon p;
    p.first = static_cast<std::uint32_t>(f.vertices.size());
    p.count = 4;
    p.pcw = (type << 29) | 0x8u;  // textured: the texture word counts for overrides
    p.tcw = tcw;
    for (auto [x, y] : {std::pair{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}}) {
        dream::render::Vertex v;
        v.x = x;
        v.y = y;
        v.z = z;
        f.vertices.push_back(v);
    }
    f.lists[4].push_back(p);  // the translucent list, where HUDs usually are
}

float left_x(const dream::render::Frame& f, std::size_t prim) {
    const auto& p = f.lists[4][prim];
    float x = 1e30f;
    for (std::uint32_t i = 0; i < p.count; ++i) x = std::min(x, f.vertices[p.first + i].x);
    return x;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <scratch dir>\n", argv[0]);
        return 2;
    }
    const auto dir = std::filesystem::path(argv[1]) / "hud_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    PortInfo::HudRule rule;
    rule.enabled = true;
    const float aspect = 16.0f / 9.0f, k = (4.0f / 3.0f) / aspect;

    // Anchoring by thirds: left piece about x=0, centre about 320, right about 640. Two sprites
    // share each depth so the rule takes them (min_shared 2).
    {
        dream::render::Frame f;
        sprite(f, 20, 20, 120, 40, 0.15f, 1);   // left third
        sprite(f, 300, 20, 340, 40, 0.15f, 2);  // middle
        sprite(f, 520, 20, 620, 40, 0.15f, 3);  // right third
        hud::Overrides none;
        hud::Snapshot snap;
        hud::Stats st;
        hud::correct(f, rule, aspect, true, true, none, &snap, st);
        CHECK(st.corrected == 3);
        CHECK(near(left_x(f, 0), 20 * k));
        CHECK(near(left_x(f, 1), 320 + (300 - 320) * k));
        CHECK(near(left_x(f, 2), 640 + (520 - 640) * k));
        CHECK(snap.boxes.size() == 3);
        CHECK(snap.boxes[0].anchor == hud::Anchor::Left);
        CHECK(snap.boxes[1].anchor == hud::Anchor::Center);
        CHECK(snap.boxes[2].anchor == hud::Anchor::Right);
        CHECK(snap.boxes[0].hud && snap.boxes[0].override_index == -1);
    }
    // apply = false (a 4:3 picture): the frame is not touched, the snapshot still classifies.
    {
        dream::render::Frame f;
        sprite(f, 20, 20, 120, 40, 0.15f, 1);
        sprite(f, 520, 20, 620, 40, 0.15f, 3);
        hud::Overrides none;
        hud::Snapshot snap;
        hud::Stats st;
        hud::correct(f, rule, 4.0f / 3.0f, true, false, none, &snap, st);
        CHECK(st.corrected == 0);
        CHECK(left_x(f, 0) == 20.0f && left_x(f, 1) == 520.0f);
        CHECK(snap.boxes.size() == 2 && snap.boxes[1].anchor == hud::Anchor::Right);
    }
    // Overrides: force the left piece to the right edge, stretch the right one, add a lone
    // polygon the rule ignores (type 4 without rule.polygons).
    {
        dream::render::Frame f;
        sprite(f, 20, 20, 120, 40, 0.15f, 1);
        sprite(f, 520, 20, 620, 40, 0.15f, 3);
        sprite(f, 300, 400, 340, 420, 0.5f, 9, 4);
        hud::Overrides ov;
        hud::Override a;
        a.x0 = 18; a.y0 = 18; a.x1 = 122; a.y1 = 42; a.tcws = {1}; a.anchor = hud::Anchor::Right;
        hud::Override b;
        b.x0 = 500; b.y0 = 0; b.x1 = 640; b.y1 = 60; b.anchor = hud::Anchor::Stretch;  // any texture
        hud::Override c;
        c.x0 = 290; c.y0 = 390; c.x1 = 350; c.y1 = 430; c.tcws = {9}; c.anchor = hud::Anchor::Auto;
        ov.items = {a, b, c};
        hud::Snapshot snap;
        hud::Stats st;
        hud::correct(f, rule, aspect, true, true, ov, &snap, st);
        CHECK(near(left_x(f, 0), 640 + (20 - 640) * k));  // forced right
        CHECK(left_x(f, 1) == 520.0f);                     // stretched: untouched
        CHECK(near(left_x(f, 2), 320 + (300 - 320) * k));  // added, centre third
        CHECK(st.corrected == 2);
        int stretched = 0, forced = 0;
        for (const auto& bx : snap.boxes) {
            stretched += bx.anchor == hud::Anchor::Stretch && bx.hud && bx.override_index == 1;
            forced += bx.anchor == hud::Anchor::Right && bx.override_index == 0;
        }
        CHECK(stretched == 1 && forced == 1);
        // A texture that is not listed does not match.
        CHECK(ov.match(70, 30, 2) == -1);
        CHECK(ov.match(70, 30, 1) == 0);
        CHECK(ov.match(600, 30, 12345) == 1);  // empty tcw list: any
    }
    // Pieces the rule ignores show up for adding; a backdrop does not.
    {
        dream::render::Frame f;
        sprite(f, 100, 100, 140, 120, 0.3f, 5, 4);  // lone polygon: not HUD
        sprite(f, 0, 0, 640, 480, 0.9f, 6, 4);      // full screen: too big to offer
        hud::Overrides none;
        hud::Snapshot snap;
        hud::Stats st;
        hud::correct(f, rule, aspect, true, true, none, &snap, st);
        CHECK(st.corrected == 0);
        CHECK(snap.boxes.size() == 1 && !snap.boxes[0].hud && snap.boxes[0].tcws.size() == 1);
    }
    // Save and load round trip; a malformed line is an error, comments are fine.
    {
        hud::Overrides ov;
        hud::Override a;
        a.x0 = 1; a.y0 = 2; a.x1 = 3; a.y1 = 4; a.tcws = {0xABCDEF01u, 7}; a.anchor = hud::Anchor::Center;
        ov.items = {a};
        const auto file = dir / "hud_overrides.ini";
        std::string err;
        CHECK(ov.save(file, &err));
        hud::Overrides back;
        CHECK(back.load(file, &err));
        CHECK(back.items.size() == 1 && back.items[0].anchor == hud::Anchor::Center &&
              back.items[0].tcws.size() == 2 && back.items[0].tcws[0] == 0xABCDEF01u &&
              back.items[0].x1 == 3.0f);
        hud::Overrides missing;
        CHECK(missing.load(dir / "none.ini") && missing.items.empty());
        {
            FILE* fp = std::fopen((dir / "bad.ini").string().c_str(), "w");
            std::fputs("# comment\nrect=1,2,3,4 anchor=sideways\n", fp);
            std::fclose(fp);
        }
        hud::Overrides bad;
        CHECK(!bad.load(dir / "bad.ini", &err));
    }

    // `if=`: an override that applies only while a given texture is drawn somewhere in the frame.
    {
        hud::Overrides ov;
        hud::Override o;
        o.x0 = 0; o.y0 = 0; o.x1 = 640; o.y1 = 480; o.anchor = hud::Anchor::Center;
        o.tcws = {1};
        o.when = {9};
        ov.items = {o};
        const float k = (4.0f / 3.0f) / aspect;
        {
            dream::render::Frame f;  // texture 9 absent: the piece keeps its automatic anchor
            sprite(f, 20, 20, 60, 40, 0.5f, 1);
            sprite(f, 300, 300, 340, 320, 0.5f, 2);
            hud::Stats st;
            hud::correct(f, rule, aspect, true, true, ov, nullptr, st);
            CHECK(near(left_x(f, 0), 20 * k));  // left third: about the left edge
        }
        {
            dream::render::Frame f;  // texture 9 drawn (anywhere, any size): centred
            sprite(f, 20, 20, 60, 40, 0.5f, 1);
            sprite(f, 300, 300, 340, 320, 0.5f, 9);
            hud::Stats st;
            hud::correct(f, rule, aspect, true, true, ov, nullptr, st);
            CHECK(near(left_x(f, 0), 320 + (20 - 320) * k));
        }
        CHECK(ov.match(40, 30, 1) == 0);  // no condition list given: every item active
        std::vector<char> off{0};
        CHECK(ov.match(40, 30, 1, false, &off) == -1);
        const auto file = dir / "if.ini";
        std::string err;
        CHECK(ov.save(file, &err));
        hud::Overrides back;
        CHECK(back.load(file, &err) && back.items.size() == 1 && back.items[0].when.size() == 1 &&
              back.items[0].when[0] == 9u && back.items[0].tcws.size() == 1);
    }

    // Overrides and full-width pieces: a fade (640 wide) under a large override stays out of
    // the HUD unless the override says full=1.
    {
        hud::Overrides ov;
        hud::Override big;
        big.x0 = 0; big.y0 = 0; big.x1 = 640; big.y1 = 480; big.anchor = hud::Anchor::Center;
        ov.items = {big};
        CHECK(ov.match(320, 240, 0, /*wide=*/true) == -1);
        CHECK(ov.match(320, 240, 0, /*wide=*/false) == 0);
        ov.items[0].full = true;
        CHECK(ov.match(320, 240, 0, /*wide=*/true) == 0);
        const auto file = dir / "full.ini";
        std::string err;
        CHECK(ov.save(file, &err));
        hud::Overrides back;
        CHECK(back.load(file, &err) && back.items.size() == 1 && back.items[0].full);
    }

    // An untextured piece matches an override saved with 0, whatever its TCW slot holds (it
    // changes every frame in Jet Grind Radio).
    {
        hud::Overrides ov;
        hud::Override o;
        o.x0 = 430; o.y0 = 320; o.x1 = 460; o.y1 = 360; o.tcws = {0}; o.anchor = hud::Anchor::Center;
        ov.items = {o};
        for (std::uint32_t junk : {0x3cbaef63u, 0x3cbae343u}) {
            dream::render::Frame f;
            sprite(f, 440, 334, 452, 354, 0.5f, junk, 4);
            f.lists[4][0].pcw &= ~0x8u;  // untextured
            hud::Snapshot snap;
            hud::Stats st;
            hud::correct(f, rule, aspect, true, true, ov, &snap, st);
            CHECK(snap.pieces.size() == 1 && snap.pieces[0].override_index == 0);
        }
    }

    // A word saved from an untextured piece (float data, pixel format 7) loads as 0.
    {
        const auto file = dir / "floatword.ini";
        FILE* fp = std::fopen(file.string().c_str(), "w");
        std::fputs("rect=1,2,3,4 anchor=center tcw=0x3f800000,0x3cbaef63,0x500e79a4\n", fp);
        std::fclose(fp);
        hud::Overrides ov;
        std::string err;
        CHECK(ov.load(file, &err) && ov.items.size() == 1);
        CHECK(ov.items[0].tcws.size() == 2 && ov.items[0].tcws[0] == 0u && ov.items[0].tcws[1] == 0x500e79a4u);
    }

    // Sharp 2D: a 12x24 glyph quad mapping 12x24 texels of a 512x512 texture, bilinear.
    {
        auto quad = [](dream::render::Frame& f, float x0, float y0, float x1, float y1, float u0,
                       float v0, float u1, float v1, float z1) {
            dream::render::Polygon p;
            p.first = static_cast<std::uint32_t>(f.vertices.size());
            p.count = 4;
            p.pcw = 0x8u;                          // textured
            p.tsp = (1u << 13) | (6u << 3) | 6u;   // bilinear, 512x512
            p.tcw = 0x500E79A4u;
            const float xs[4] = {x0, x0, x1, x1}, ys[4] = {y0, y1, y0, y1};
            const float us[4] = {u0, u0, u1, u1}, vs[4] = {v0, v1, v0, v1};
            for (int i = 0; i < 4; ++i) {
                dream::render::Vertex v;
                v.x = xs[i];
                v.y = ys[i];
                v.z = i == 3 ? z1 : 5.0f;
                v.u = us[i];
                v.v = vs[i];
                f.vertices.push_back(v);
            }
            f.lists[2].push_back(p);
        };
        dream::render::Frame f;
        quad(f, 170, 394, 182, 418, 324 / 512.f, 48 / 512.f, 336 / 512.f, 72 / 512.f, 5.0f);  // 1:1
        quad(f, 170, 394, 194, 418, 324 / 512.f, 48 / 512.f, 336 / 512.f, 72 / 512.f, 5.0f);  // 2:1
        quad(f, 170.5f, 394, 182.5f, 418, 324 / 512.f, 48 / 512.f, 336 / 512.f, 72 / 512.f, 5.0f);
        quad(f, 170, 394, 182, 418, 324.5f / 512, 48 / 512.f, 336.5f / 512, 72 / 512.f, 5.0f);
        quad(f, 170, 394, 182, 418, 324 / 512.f, 48 / 512.f, 336 / 512.f, 72 / 512.f, 4.0f);  // not flat
        quad(f, 170, 394, 182, 418, 336 / 512.f, 48 / 512.f, 324 / 512.f, 72 / 512.f, 5.0f);  // u flipped
        CHECK(sharpen_2d(f) == 2);
        CHECK(((f.lists[2][0].tsp >> 13) & 3u) == 0);
        CHECK(((f.lists[2][1].tsp >> 13) & 3u) == 1);
        CHECK(((f.lists[2][2].tsp >> 13) & 3u) == 1);
        CHECK(((f.lists[2][3].tsp >> 13) & 3u) == 1);
        CHECK(((f.lists[2][4].tsp >> 13) & 3u) == 1);
        CHECK(((f.lists[2][5].tsp >> 13) & 3u) == 0);
    }

    // hud=1: a position band re-anchors HUD pieces but leaves flat 3D art inside it alone.
    {
        PortInfo::HudRule deep = rule;
        deep.polygons = true;
        deep.min_shared = 0xFFFFFFFFu;
        deep.overlay_z = 1.0f;
        const auto file = dir / "band.ini";
        std::ofstream(file) << "rect=0,200,640,480 anchor=center hud=1\n";
        hud::Overrides ov;
        CHECK(ov.load(file) && ov.items.size() == 1 && ov.items[0].hud_only);
        CHECK(ov.save(file));
        hud::Overrides again;
        CHECK(again.load(file) && again.items.size() == 1 && again.items[0].hud_only);
        dream::render::Frame f;
        sprite(f, 20, 300, 60, 320, 5.0f, 1, 4);    // text: HUD depth
        sprite(f, 20, 340, 60, 360, 0.002f, 0, 4);  // a flat piece of a 3D icon
        hud::Stats st;
        hud::correct(f, deep, aspect, true, true, ov, nullptr, st);
        CHECK(near(left_x(f, 0), 320.0f - 300.0f * k));
        CHECK(near(left_x(f, 1), 20.0f));
        CHECK(st.corrected == 1);
    }

    // A 4:3 screen on a wider picture: everything is squeezed about the centre; an untextured layer
    // reaching both sides is carried to the picture's edges, one touching a single side is not, and
    // neither is a textured one.
    {
        dream::render::Frame f;
        sprite(f, -2, 0, 100, 60, 0.02f, 0, 4);    // band, left end
        sprite(f, 100, 0, 642, 60, 0.02f, 0, 4);   // band, right end: same layer
        sprite(f, -2, 100, 100, 200, 0.03f, 0, 4); // reaches the left side only
        sprite(f, 0, 0, 640, 480, 0.04f, 0x1234, 4);
        for (std::size_t i = 0; i < 3; ++i) f.lists[4][i].pcw &= ~0x8u;  // untextured
        hud::fit_4x3(f, aspect);
        CHECK(near(left_x(f, 0), -2.0f));
        CHECK(near(f.vertices[1].x, 320.0f - 220.0f * k));
        CHECK(near(left_x(f, 1), 320.0f - 220.0f * k));
        CHECK(near(f.vertices[5].x, 642.0f));
        CHECK(near(left_x(f, 2), 320.0f - 322.0f * k));
        CHECK(near(left_x(f, 3), 320.0f - 320.0f * k));
    }

    // The same with black sides: two covers in front of everything, outside the 4:3 screen only.
    {
        dream::render::Frame f;
        sprite(f, 700, 0, 730, 60, 5.0f, 0x1234, 4);  // parked beside the screen
        hud::fit_4x3(f, aspect, true);
        const auto& l = f.lists[2];
        CHECK(l.size() == 2);
        if (l.size() == 2) {
            const auto &a = f.vertices[l[0].first], &b = f.vertices[l[1].first];
            CHECK(a.x < 0.0f && near(f.vertices[l[0].first + 1].x, 320.0f - 320.0f * k));
            CHECK(near(b.x, 320.0f + 320.0f * k) && f.vertices[l[1].first + 1].x > 640.0f);
            CHECK(a.z > 5.0f && b.z > 5.0f);
        }
    }

    // Filled sides: the background picture's own edge, in front of what is parked there, behind the fade.
    for (const bool faded : {false, true}) {
        dream::render::Frame f;
        sprite(f, 0, 0, 640, 480, 0.1f, 0x77, 4);
        for (int i = 0; i < 4; ++i) {
            auto& v = f.vertices[f.lists[4][0].first + i];
            v.u = v.x / 640.0f, v.v = v.y / 480.0f;
        }
        sprite(f, 700, 0, 730, 60, 5.0f, 0x1234, 4);  // parked beside the screen
        if (faded) {
            sprite(f, 0, 0, 640, 480, 10.0f, 0, 4);
            f.lists[4].back().pcw &= ~0x8u;
        }
        const std::size_t before = f.lists[4].size();
        auto seen_through = f;
        seen_through.lists[2] = f.lists[4];
        seen_through.lists[4].clear();
        hud::fit_4x3(seen_through, aspect, true, true);
        const auto& t = seen_through.lists[2];
        CHECK(t.size() == before + 4);  // black behind each side, in front of what is parked there
        if (t.size() == before + 4) {
            const auto &black = seen_through.vertices[t[before].first], &side = seen_through.vertices[t[before + 2].first];
            CHECK((t[before].pcw & 0x8u) == 0 && black.base == 0xFF000000u);
            CHECK(black.z > 5.0f && black.z < side.z && side.z < 10.0f);
        }
        hud::fit_4x3(f, aspect, true, true);
        CHECK(f.lists[2].empty());
        const auto& l = f.lists[4];
        CHECK(l.size() == before + 2);
        if (l.size() == before + 2) {
            const auto *a = &f.vertices[l[before].first], *b = &f.vertices[l[before + 1].first];
            CHECK(l[before].tcw == 0x77 && l[before + 1].tcw == 0x77);
            CHECK(a[0].x < 0.0f && near(a[1].x, 320.0f - 320.0f * k) && near(b[0].x, 320.0f + 320.0f * k) && b[1].x > 640.0f);
            CHECK(near(a[0].u * 640.0f, 2.0f) && near(a[3].u * 640.0f, 2.0f) && near(b[0].u * 640.0f, 638.0f));
            CHECK(near(a[0].v, 0.0f) && near(a[3].v, 1.0f));
            CHECK(a[0].z > 5.0f && b[0].z > 5.0f && a[0].z < 10.0f);
        }
    }
    {  // no such picture: black, when asked for
        dream::render::Frame f;
        sprite(f, 700, 0, 730, 60, 5.0f, 0x1234, 4);
        hud::fit_4x3(f, aspect, true, true);
        CHECK(f.lists[2].size() == 2);
    }

    // A flat piece of a projected model is not HUD; the same piece without the label is. A dimming
    // quad that covered the 4:3 screen reaches both sides; a narrower one is left alone.
    {
        dream::render::Frame f;
        sprite(f, 100, 100, 200, 200, 1.2f, 0x1234, 4);
        sprite(f, 100, 300, 200, 400, 1.2f, 0x1234, 4);
        sprite(f, 58, -100, 610, 590, 1.08f, 0, 4);
        sprite(f, 200, -100, 400, 590, 1.08f, 0, 4);
        f.draws.resize(2);
        f.draws[1].projected = 1;
        auto& l = f.lists[4];
        l[0].draw = l[2].draw = l[3].draw = 1;
        l[2].pcw &= ~0x8u;
        l[3].pcw &= ~0x8u;
        f.lists[2] = {l[2], l[3]};
        PortInfo::HudRule rule;
        rule.enabled = rule.polygons = true;
        rule.overlay_z = 1.0f;
        rule.min_shared = 0xFFFFFFFFu;
        hud::Stats stats;
        hud::correct(f, rule, 21.0f / 9.0f, true, true, {}, nullptr, stats);
        CHECK(near(left_x(f, 0), 100.0f));
        CHECK(near(left_x(f, 1), 100.0f * (4.0f / 3.0f) / (21.0f / 9.0f)));
        CHECK(near(f.vertices[8].x, 0.0f) && near(f.vertices[9].x, 640.0f));
        CHECK(near(f.vertices[12].x, 200.0f) && near(f.vertices[13].x, 400.0f));
        CHECK(stats.corrected == 1);
    }

    {  // a photo mode's picture: the flat pieces in front go, the scene, a backdrop and the game's own models stay
        PortInfo::HudRule rule;
        rule.polygons = true;
        rule.overlay_z = 1.0f;
        dream::render::Frame f;
        f.draws.resize(2);
        f.draws[1].projected = 1;
        sprite(f, 10, 10, 60, 30, 1.05f, 1);     // HUD
        sprite(f, 0, 0, 640, 480, 0.0001f, 2);   // backdrop
        sprite(f, 100, 100, 140, 140, 1.2f, 3);  // a model that faces the camera
        f.lists[4].back().draw = 1;
        sprite(f, 10, 40, 60, 60, 2.0f, 4, 4);   // HUD drawn as a polygon
        sprite(f, 200, 200, 300, 300, 1.5f, 5, 4);  // part of the scene, near: not flat
        f.vertices[f.lists[4].back().first].z = 1.6f;
        CHECK(hud::remove(f, rule) == 2);
        CHECK(f.lists[4].size() == 3 && f.lists[4][0].tcw == 2 && f.lists[4][1].tcw == 3 && f.lists[4][2].tcw == 5);
    }
    {  // slow_watch.h: said once, after 15 s below 93 %
        const auto run = [](dreamcomp::SlowWatch& w, double& t, double speed, double seconds) {
            for (const double end = t + seconds; t < end;)
                if (t += 1 / (59.94 * speed); w.vblank(t)) return true;
            return false;
        };
        double t = 100;
        dreamcomp::SlowWatch full, slow, bursts, paused;
        CHECK(!run(full, t, 1.0, 120) && !run(full, t, 0.95, 120));
        CHECK(!run(slow, t, 0.82, 14) && run(slow, t, 0.82, 3) && !run(slow, t, 0.82, 60));
        for (int i = 0; i < 6; ++i) CHECK(!run(bursts, t, 0.57, 6) && !run(bursts, t, 1.0, 12));
        for (int i = 0; i < 6; ++i) { CHECK(!run(paused, t, 1.0, 4)); t += 10; }
    }
    {  // settings.h: what `smooth60` means
        struct S {
            std::string v;
            std::string get(const std::string&, const std::string& d) const { return v.empty() ? d : v; }
            bool get_bool(const std::string&, bool d) const { return v.empty() ? d : v == "true"; }
        };
        using dreamcomp::frame_rate;
        CHECK(frame_rate(S{""}, true) == "redraw" && frame_rate(S{"true"}, true) == "redraw" && frame_rate(S{"redraw"}, true) == "redraw");
        CHECK(frame_rate(S{"false"}, true) == "false" && frame_rate(S{"blend"}, true) == "true");
        CHECK(frame_rate(S{""}, false) == "false" && frame_rate(S{"true"}, false) == "true" && frame_rate(S{"redraw"}, false) == "true");
    }
    if (g_fail)
        std::fprintf(stderr, "%d check(s) failed\n", g_fail);
    else
        std::printf("hud tests: all passed\n");
    return g_fail ? 1 : 0;
}
