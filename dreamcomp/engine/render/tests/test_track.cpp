// Vertex tracking with draw tags (dreamcomp, track.h): frames built by hand, two objects moving
// apart, a strip that goes missing, an object that jumps, and the perspective blend.
#include <cmath>
#include <vector>

#include "dream/render/interpolate.h"
#include "dream/render/track.h"

#include "doctest.h"

namespace {

using namespace dream::render;

// A textured triangle at (x, y); `id` gives it texture coordinates of its own.
void tri(Frame& f, std::uint32_t tag, float x, float y, float id, float z = 0.5f) {
    Polygon p;
    p.first = static_cast<std::uint32_t>(f.vertices.size());
    p.count = 3;
    p.pcw = 0x808C0008u;
    p.tag = tag;
    const float dx[3] = {0, 20, 0}, dy[3] = {0, 0, 20};
    for (int k = 0; k < 3; ++k) {
        Vertex v;
        v.x = x + dx[k];
        v.y = y + dy[k];
        v.z = z;
        v.u = id * 0.1f + dx[k] * 0.01f * (id + 1.0f);
        v.v = dy[k] * 0.01f;
        f.vertices.push_back(v);
    }
    f.lists[0].push_back(p);
}

}  // namespace

TEST_CASE("track: strips follow their own object, whatever the order") {
    Frame a, b;
    tri(a, 1, 100, 100, 0);
    tri(a, 2, 300, 100, 0);
    tri(b, 2, 310, 100, 0);  // submitted first this time
    tri(b, 1, 90, 100, 0);
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.strip == 6);
    CHECK(s.tagged == 6);
    CHECK(t[0].x == doctest::Approx(300));
    CHECK(t[3].x == doctest::Approx(100));
}

TEST_CASE("track: a strip without a partner moves with its object") {
    Frame a, b;
    tri(a, 1, 100, 100, 0);
    tri(b, 1, 110, 100, 0);
    tri(b, 1, 110, 100, 3);  // same corners, new strip
    tri(b, 1, 140, 100, 5);  // near, new strip
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.strip == 3);
    CHECK(s.shared == 3);
    CHECK(s.near_ == 3);
    CHECK(t[3].x == doctest::Approx(100));
    CHECK(t[6].x == doctest::Approx(130));
}

TEST_CASE("track: new and jumped objects are not moved") {
    Frame a, b;
    tri(a, 1, 50, 100, 0);
    tri(b, 1, 500, 100, 0);  // jumped
    tri(b, 7, 200, 200, 0);  // new
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.jumped == 3);
    CHECK(s.lost == 3);
    for (const auto& v : t) CHECK(v.how == Track::None);
}

TEST_CASE("track: the blend follows perspective") {
    // A point at view position x = 10, moving from distance 4 to distance 2, focal length 100.
    TrackedVertex older{320 + 100 * 10 / 4.0f, 240, 1 / 4.0f, Track::Strip};
    Vertex v;
    v.x = 320 + 100 * 10 / 2.0f;
    v.y = 240;
    v.z = 1 / 2.0f;
    blend_vertex(older, v, 0.5f);
    CHECK(1.0f / v.z == doctest::Approx(3.0f));
    CHECK(v.x == doctest::Approx(320 + 100 * 10 / 3.0f));
}

TEST_CASE("blend: tagged frames move half way, a cut is refused") {
    Frame a, b, out;
    tri(a, 1, 100, 100, 0);
    tri(b, 1, 110, 100, 0);
    std::vector<StripPair> pairs;
    BlendOptions opt;
    BlendStats st;
    REQUIRE(blend_frames(a, b, opt, pairs, out, st));
    CHECK(out.vertices[0].x == doctest::Approx(105));
    Frame c;  // nothing in it was there before
    tri(c, 9, 110, 100, 0);
    CHECK_FALSE(blend_frames(a, c, opt, pairs, out, st));
    CHECK(st.cut);
}

TEST_CASE("track: vertices known by number, whatever strips are visible") {
    Frame a, b;
    a.draws = {{}, {5, 0, 4}};
    b.draws = {{}, {5, 0, 4}};
    a.points = {{100, 100, 0.5f}, {120, 100, 0.5f}, {100, 120, 0.5f}, {120, 120, 0.5f}};
    b.points = {{130, 100, 0.5f}, {150, 105, 0.5f}, {130, 120, 0.5f}, {150, 125, 0.5f}};
    Polygon p;  // a strip that was hidden in the older frame
    p.count = 3;
    p.tag = 5;
    p.draw = 1;
    for (int k : {1, 3, 2}) b.vertices.push_back({b.points[k].x, b.points[k].y, b.points[k].z});
    b.lists[0].push_back(p);
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.point == 3);
    CHECK(t[0].x == doctest::Approx(120));
    CHECK(t[1].y == doctest::Approx(120));
    CHECK(t[2].x == doctest::Approx(100));
}

TEST_CASE("blend: strips are cut at the camera, overlays nearer than it are kept") {
    const auto strip = [](Frame& f, float z) {
        Polygon p;
        p.first = static_cast<std::uint32_t>(f.vertices.size());
        p.count = 3;
        for (int k = 0; k < 3; ++k)
            f.vertices.push_back({100.0f + 50.0f * (k & 1), 100.0f + 50.0f * (k >> 1), z});
        f.lists[0].push_back(p);
    };
    Frame f;
    strip(f, 0.5f);     // one corner comes from behind the camera
    strip(f, 1000.0f);  // a fade
    std::vector<TrackedVertex> t;
    for (const Vertex& v : f.vertices) t.push_back({v.x, v.y, v.z, Track::Strip});
    t[0].z = -0.1f;
    blend_tracked(f, t, 0.5f);
    REQUIRE(f.lists[0].size() == 2);
    CHECK(f.lists[0][0].count == 4);
    for (std::uint32_t k = 0; k < 4; ++k) CHECK(f.vertices[f.lists[0][0].first + k].z > 0.0f);
    CHECK(f.lists[0][1].first == 3);
    CHECK(f.vertices[3].z == doctest::Approx(1000.0f));
}

namespace {
// A rectangle at one depth, as a strip.
void quad(Frame& f, float x0, float y0, float x1, float y1, float z, std::uint32_t tag) {
    Polygon p;
    p.first = static_cast<std::uint32_t>(f.vertices.size());
    p.count = 4;
    p.pcw = 0x808C0088u;  // textured, takes shadow
    p.tag = tag;
    for (int k = 0; k < 4; ++k) f.vertices.push_back({(k & 1) ? x1 : x0, (k & 2) ? y1 : y0, z});
    f.lists[0].push_back(p);
}
}  // namespace

TEST_CASE("track: corners cut at the near plane are not paired with each other") {
    Frame a, b;
    tri(a, 1, 100, 100, 0, 0.5f);
    tri(b, 1, 100, 100, 0, 0.5f);
    a.vertices[1].z = b.vertices[1].z = 1.0f;  // cut in both frames, at different places
    b.vertices[1].x = 400;
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.strip == 0);
    a.vertices[1].z = b.vertices[1].z = 0.5f;  // an ordinary corner
    track_vertices(a, b, t, s);
    CHECK(s.strip == 3);
}

TEST_CASE("coverage: nearest surface, shadow, and what neither neighbour shows") {
    Frame wall, open;
    quad(wall, 0, 0, 640, 480, 0.1f, 1);
    quad(wall, 0, 0, 320, 480, 0.5f, 2);
    quad(open, 0, 0, 640, 480, 0.1f, 1);
    static Coverage w, o, dark;
    cover(wall, w);
    cover(open, o);
    CHECK(w.at[0].z == doctest::Approx(0.5f));
    CHECK(w.at[Coverage::kW - 1].z == doctest::Approx(0.1f));
    float surface = 0, shadow = 0;
    compare(w, w, w, surface, shadow);
    CHECK(surface == 0.0f);
    compare(w, o, w, surface, shadow);  // the near wall is missing for one picture
    CHECK(surface > 0.35f);
    compare(w, o, o, surface, shadow);  // and there is nothing odd about it going away
    CHECK(surface == 0.0f);

    Frame shade = open;
    shade.coverage.reset();
    ModifierTriangle m;  // one face in front: everything behind it is inside the volume
    m.isp = 1u << 29;
    m.volume_last = true;
    m.x[1] = 2000, m.y[2] = 2000;
    m.z[0] = m.z[1] = m.z[2] = 0.3f;
    shade.modifiers.push_back(m);
    cover(shade, dark);
    CHECK(dark.at[0].shadow);
    compare(o, dark, o, surface, shadow);
    CHECK(surface == 0.0f);
    CHECK(shadow > 0.9f);
}

TEST_CASE("coverage: a grating is not taken for a flash, a real stranger is") {
    // Slats 5 wide, 48 apart, over a floor: a square's middle meets one in the middle picture only.
    const auto deck = [](float shift) {
        Frame f;
        quad(f, 0, 0, 640, 480, 0.1f, 1);
        for (int n = 0; n < 13; ++n) {
            const float x = 48.0f * static_cast<float>(n) + shift;
            quad(f, x, 0, x + 5, 480, 0.5f, 2);
        }
        return f;
    };
    Frame a = deck(0), half = deck(6), b = deck(12), odd = half;
    quad(odd, 0, 0, 320, 480, 0.8f, 3);
    static Coverage ca, mid, cb;
    cover(a, ca), cover(half, mid), cover(b, cb);
    float surface = 0, shadow = 0;
    compare(ca, mid, cb, surface, shadow);
    CHECK(surface > 0.2f);
    CHECK(closer(a, mid, b, ca, cb) == 0.0f);
    cover(odd, mid);
    CHECK(closer(a, mid, b, ca, cb) > 0.45f);
}

TEST_CASE("blend: shadow volumes go with the camera") {
    Frame f;
    ModifierTriangle m;
    for (int k = 0; k < 3; ++k) m.x[k] = 320.0f + 41.7f * k, m.y[k] = 240.0f + 41.7f * (k & 1), m.z[k] = 0.1f;
    f.modifiers.push_back(m);
    TrackStats s;
    blend_modifiers(f, Frame(f), Frame{}, s, 0.5f);  // camera not known: left alone
    CHECK(f.modifiers[0].z[0] == 0.1f);
    s.camera = true;  // the older camera stood 10 units further back
    s.back[0][0] = s.back[1][1] = s.back[2][2] = 1.0;
    s.back[2][3] = 10.0;
    blend_modifiers(f, Frame(f), Frame{}, s, 0.5f);
    REQUIRE(f.modifiers.size() == 1);
    CHECK(f.modifiers[0].z[0] == doctest::Approx(1.0f / 15.0f));
    CHECK(f.modifiers[0].x[1] == doctest::Approx(320.0f + 41.7f * 10.0f / 15.0f));
}

TEST_CASE("blend: a shadow volume that reaches behind the camera stays closed") {
    // Two triangles share an edge from a corner in view to one the game pinned at the camera.
    Frame f;
    ModifierTriangle a, b;
    const float x[4] = {300, 7e8f, 200, 500}, y[4] = {100, 9e8f, 300, 200}, z[4] = {0.05f, 1e7f, 0.05f, 0.04f};
    const auto corner = [&](ModifierTriangle& m, int k, int c) { m.x[k] = x[c], m.y[k] = y[c], m.z[k] = z[c]; };
    corner(a, 0, 0), corner(a, 1, 1), corner(a, 2, 2);
    corner(b, 0, 1), corner(b, 1, 0), corner(b, 2, 3);
    f.modifiers = {a, b};
    TrackStats s;
    s.camera = true;
    s.back[0][0] = s.back[1][1] = s.back[2][2] = 1.0;
    s.back[0][3] = 2.0, s.back[2][3] = -1.0;
    blend_modifiers(f, Frame(f), Frame{}, s, 0.5f);
    REQUIRE(f.modifiers.size() == 2);
    const ModifierTriangle &p = f.modifiers[0], &q = f.modifiers[1];
    CHECK(p.x[0] != 300.0f);
    CHECK((p.x[0] == q.x[1] && p.y[0] == q.y[1] && p.z[0] == q.z[1]));
    CHECK((p.x[1] == q.x[0] && p.y[1] == q.y[0] && p.z[1] == q.z[0]));
    CHECK(p.z[1] == doctest::Approx(1e7f));
}

TEST_CASE("blend: the shadow of something that moves goes with it") {
    // Two limbs with one key; each volume is a triangle of its model's points 0, 1 and 2.
    const auto frame = [](float dx) {
        Frame f;
        f.draws = {{}};
        for (std::uint32_t n = 0; n < 2; ++n) {
            const float x = 200.0f + 100.0f * n + dx * (n + 1);
            const auto first = static_cast<std::uint32_t>(f.points.size());
            for (int k = 0; k < 4; ++k) f.points.push_back({x + 20.0f * (k & 1), 200.0f + 20.0f * (k >> 1), 0.02f});
            f.draws.push_back({7, first, 4});
            ModifierTriangle m;
            m.tag = 7, m.draw = n + 1, m.header = n;
            for (int k = 0; k < 3; ++k) {
                const ModelPoint& p = f.points[first + k];
                m.x[k] = p.x, m.y[k] = p.y, m.z[k] = p.z;
            }
            f.modifiers.push_back(m);
        }
        return f;
    };
    const Frame a = frame(0), b = frame(10);
    TrackStats s;
    s.camera = true;  // and it stands still
    s.back[0][0] = s.back[1][1] = s.back[2][2] = 1.0;
    Frame f = b;
    blend_modifiers(f, b, a, s, 0.5f);
    CHECK(f.modifiers[0].x[0] == doctest::Approx(205.0f));
    CHECK(f.modifiers[1].x[0] == doctest::Approx(310.0f));
    Frame lone = b;  // one corner that is no point of the model: all of it stays with the scenery
    lone.modifiers[0].x[1] += 0.5f;
    f = lone;
    blend_modifiers(f, lone, a, s, 0.5f);
    CHECK(f.modifiers[0].x[0] == doctest::Approx(210.0f));
    CHECK(f.modifiers[1].x[0] == doctest::Approx(310.0f));
}

TEST_CASE("track: what spins half round in one picture keeps its size") {
    const float dx[4] = {-40, 40, -40, 40}, dy[4] = {-40, -40, 40, 40};
    for (const float turn : {20.0f, 170.0f}) {
        Frame a, b;
        a.draws = b.draws = {{}, {5, 0, 4}};
        Polygon p;
        p.count = 4;
        p.tag = 5;
        p.draw = 1;
        const float r = turn * 3.14159265f / 180.0f;
        for (int k = 0; k < 4; ++k) {
            b.points.push_back({320 + dx[k], 240 + dy[k], 0.02f});
            a.points.push_back({300 + dx[k] * std::cos(r) - dy[k] * std::sin(r),
                                240 + dx[k] * std::sin(r) + dy[k] * std::cos(r), 0.02f});
            b.vertices.push_back({b.points[k].x, b.points[k].y, b.points[k].z});
        }
        b.lists[0].push_back(p);
        std::vector<TrackedVertex> t;
        TrackStats s;
        track_vertices(a, b, t, s);
        Frame half = b;
        blend_tracked(half, t, 0.5f);
        const auto& v = half.vertices;
        CHECK(std::hypot(v[3].x - v[0].x, v[3].y - v[0].y) > 110.0f);  // 113 across
        CHECK((v[0].x + v[3].x) / 2 == doctest::Approx(310));          // half way there
    }
}

TEST_CASE("track: two objects that change places have not moved") {
    Frame a, b;
    a.draws = b.draws = {{}};
    const auto model = [](Frame& f, std::uint32_t tag, float x, float y, float z, bool drawn) {
        const auto first = static_cast<std::uint32_t>(f.points.size());
        for (int k = 0; k < 4; ++k)
            f.points.push_back({x + 30.0f * (k & 1), y + 30.0f * (k >> 1), z + 0.002f * k});
        f.draws.push_back({tag, first, 4});
        if (!drawn)
            return;
        Polygon p;
        p.first = static_cast<std::uint32_t>(f.vertices.size());
        p.count = 4;
        p.tag = tag;
        p.draw = static_cast<std::uint32_t>(f.draws.size() - 1);
        for (int k = 0; k < 4; ++k) {
            const ModelPoint& q = f.points[first + k];
            f.vertices.push_back({q.x, q.y, q.z});
        }
        f.lists[0].push_back(p);
    };
    for (std::uint32_t n = 0; n < 12; ++n)  // scenery, so that the camera is known
        for (Frame* f : {&a, &b})
            model(*f, 100 + n, 40.0f + 45.0f * n, 60.0f + 25.0f * (n % 5), 0.01f + 0.003f * (n % 4), false);
    model(a, 1, 200, 200, 0.02f, false);
    model(a, 2, 230, 200, 0.02f, false);
    model(b, 1, 230, 200, 0.02f, true);
    model(b, 2, 200, 200, 0.02f, true);
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    for (std::size_t v = 0; v < t.size(); ++v) CHECK(t[v].x == doctest::Approx(b.vertices[v].x).epsilon(0.001));
}

TEST_CASE("track: points left over from another model do not hide a change of places") {
    Frame a, b;
    a.draws = b.draws = {{}};
    // Six points; only the first four belong to the model, the others stand still in the buffer.
    const auto model = [](Frame& f, std::uint32_t tag, float x, float y, bool drawn) {
        const auto first = static_cast<std::uint32_t>(f.points.size());
        for (int k = 0; k < 4; ++k)
            f.points.push_back({x + 30.0f * (k & 1), y + 30.0f * (k >> 1), 0.02f + 0.002f * k});
        f.points.push_back({drawn ? 400.0f : 90.0f, 50, 0.01f});
        f.points.push_back({drawn ? 420.0f : 60.0f, 90, 0.012f});
        f.draws.push_back({tag, first, 6});
        if (!drawn)
            return;
        Polygon p;
        p.first = static_cast<std::uint32_t>(f.vertices.size());
        p.count = 4;
        p.tag = tag;
        p.draw = static_cast<std::uint32_t>(f.draws.size() - 1);
        for (int k = 0; k < 4; ++k) {
            const ModelPoint& q = f.points[first + k];
            f.vertices.push_back({q.x, q.y, q.z});
        }
        f.lists[0].push_back(p);
    };
    for (std::uint32_t n = 0; n < 12; ++n)
        for (Frame* f : {&a, &b}) {
            const auto first = static_cast<std::uint32_t>(f->points.size());
            for (int k = 0; k < 4; ++k)
                f->points.push_back({40.0f + 45.0f * n + 30.0f * (k & 1), 60.0f + 25.0f * (n % 5) + 30.0f * (k >> 1),
                                     0.01f + 0.003f * (n % 4) + 0.002f * k});
            f->draws.push_back({100 + n, first, 4});
        }
    model(a, 1, 200, 200, false);
    model(a, 2, 230, 200, false);
    model(b, 1, 230, 200, true);
    model(b, 2, 200, 200, true);
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    for (std::size_t v = 0; v < t.size(); ++v) CHECK(t[v].x == doctest::Approx(b.vertices[v].x).epsilon(0.001));
}

TEST_CASE("track: a camera that stands still is not sent away by a far, flat scene") {
    Frame a, b;
    a.draws = b.draws = {{}};
    // A wall 300 units away, every point a fraction of a pixel off; nothing exactly where it was.
    for (std::uint32_t n = 0; n < 12; ++n)
        for (Frame* f : {&a, &b}) {
            const auto first = static_cast<std::uint32_t>(f->points.size());
            for (int k = 0; k < 4; ++k) {
                const float x = 60.0f + 40.0f * n + 30.0f * (k & 1), y = 80.0f + 25.0f * (n % 5) + 30.0f * (k >> 1);
                const float bend = f == &a ? 0.0f : 0.13f * ((x - 300.0f) / 300.0f);
                f->points.push_back({x + (f == &a ? 0.0f : 0.3f), y, 1.0f / (300.0f + 30.0f * bend + 0.001f * x)});
            }
            f->draws.push_back({100 + n, first, 4});
        }
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    CHECK(s.travel < 5.0f);
}

TEST_CASE("track: a sign that turns in front of a still picture is not the camera") {
    // The sign has most of the models that exist once; what stands still are copies of one model.
    // With the copies gone the same turn is the camera's.
    for (const bool copies : {true, false}) {
        Frame a, b;
        a.draws = b.draws = {{}};
        constexpr float kFocal = 417.0f;
        const auto add = [](Frame& f, std::uint32_t tag, float x, float y, float w, float turn) {
            const auto first = static_cast<std::uint32_t>(f.points.size());
            for (int k = 0; k < 4; ++k) {
                const float px = x + 2.0f * (k & 1), pz = 3.0f * (k >> 1) - 1.0f;
                const float c = std::cos(turn), s = std::sin(turn);
                const float vx = c * px + s * pz, vz = w + c * pz - s * px, vy = y + 1.5f * (k & 1) + k;
                f.points.push_back({320.0f + kFocal * vx / vz, 240.0f + kFocal * vy / vz, 1.0f / vz});
            }
            f.draws.push_back({tag, first, 4});
        };
        for (Frame* f : {&a, &b}) {
            for (std::uint32_t n = 0; n < 8; ++n)
                add(*f, 100 + n, -8.0f + 2.0f * n, -3.0f + 1.3f * (n % 5), 60.0f, f == &a ? 0.0f : 0.6f);
            for (std::uint32_t n = 0; copies && n < 24; ++n)
                add(*f, 500, -30.0f + 2.5f * n, -12.0f + 4.0f * (n % 6), 60.0f, 0.0f);
        }
        std::vector<TrackedVertex> t;
        TrackStats s;
        track_vertices(a, b, t, s);
        REQUIRE(s.camera);
        CHECK(s.turn == doctest::Approx(copies ? 0.0f : 0.6f * 57.29578f).epsilon(0.01));
    }
}

TEST_CASE("track: things that drift by less than a pixel do not pull the camera off") {
    Frame a, b;
    a.draws = b.draws = {{}};
    // The camera moves 0.4 units forward. A third of the things move a little by themselves as well.
    constexpr float kAhead = 0.4f, kFocal = 417.0f;
    for (std::uint32_t n = 0; n < 18; ++n)
        for (Frame* f : {&a, &b}) {
            const auto first = static_cast<std::uint32_t>(f->points.size());
            for (int k = 0; k < 4; ++k) {
                const float w = 20.0f + 7.0f * (n % 5) + 2.0f * k, now = f == &a ? w : w - kAhead;
                float x = (-0.6f + 0.07f * n + 0.05f * (k & 1)) * w;
                const float y = (-0.4f + 0.15f * (n % 6) + 0.05f * (k >> 1)) * w;
                if (n % 3 == 0 && f == &b)
                    x += 0.7f * w / kFocal;  // about 0.7 pixels
                f->points.push_back({320.0f + kFocal * x / now, 240.0f + kFocal * y / now, 1.0f / now});
            }
            f->draws.push_back({100 + n, first, 4});
        }
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    CHECK(s.travel == doctest::Approx(kAhead).epsilon(0.002));
    CHECK(s.turn < 0.002f);
}

TEST_CASE("track: distant trains that come nearer do not pull the camera off") {
    Frame a, b;
    a.draws = b.draws = {{}};
    // The camera only turns. A quarter of the things are trains far away: they come 4 units nearer, which
    // hardly shows on the screen.
    constexpr double kTurn = 0.035, kFocal = 417.0;
    for (std::uint32_t n = 0; n < 24; ++n)
        for (Frame* f : {&a, &b}) {
            const auto first = static_cast<std::uint32_t>(f->points.size());
            const bool train = n % 4 == 0;
            for (int k = 0; k < 6; ++k) {
                double w = train ? 900.0 + 60.0 * n + 9.0 * k : 60.0 + 23.0 * (n * 7 % 24) + 5.0 * k;
                double x = (train ? 0.001 * n + 0.01 * (k & 1) : -0.6 + 0.05 * n + 0.03 * (k & 1)) * w;
                const double y = (train ? 0.005 * (k >> 1) : -0.4 + 0.15 * (n % 6) + 0.05 * (k >> 1)) * w;
                if (f == &b) {
                    if (train)
                        w -= 4.0;
                    const double turned = x * std::cos(kTurn) - w * std::sin(kTurn);
                    w = x * std::sin(kTurn) + w * std::cos(kTurn);
                    x = turned;
                }
                f->points.push_back({static_cast<float>(320.0 + kFocal * x / w),
                                     static_cast<float>(240.0 + kFocal * y / w), static_cast<float>(1.0 / w)});
            }
            f->draws.push_back({100 + n, first, 6});
        }
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    CHECK(s.travel < 0.01f);
}

TEST_CASE("track: an object that has faded in is found in the list it left") {
    Frame a, b;
    tri(a, 1, 100, 100, 0);
    std::swap(a.lists[0], a.lists[2]);  // see-through before, solid now
    a.lists[2][0].pcw = 0x828C0008u;
    a.lists[2][0].tsp = 0x94000000u;
    tri(b, 1, 110, 100, 0);
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    CHECK(s.strip == 3);
    CHECK(t[0].x == doctest::Approx(100));
}

TEST_CASE("blend: what passes the camera, and what the newer frame left out") {
    const auto model = [](Frame& f, std::uint32_t tag, float x, float y, float z, bool drawn) {
        const auto first = static_cast<std::uint32_t>(f.points.size());
        for (int k = 0; k < 4; ++k) f.points.push_back({x + 30.0f * (k & 1), y + 30.0f * (k >> 1), z});
        f.draws.push_back({tag, first, 4});
        if (!drawn)
            return;
        Polygon p;
        p.first = static_cast<std::uint32_t>(f.vertices.size());
        p.count = 4;
        p.tag = tag;
        p.draw = static_cast<std::uint32_t>(f.draws.size() - 1);
        for (int k = 0; k < 4; ++k) {
            const ModelPoint& q = f.points[first + k];
            f.vertices.push_back({q.x, q.y, q.z});
        }
        f.lists[0].push_back(p);
    };
    // `numbered`: whether the thing's corners are known by number, or only as a strip.
    const auto scene = [&](float x, bool drawn, bool numbered = true) {
        Frame f;
        f.draws = {{}};
        for (std::uint32_t n = 0; n < 12; ++n)
            model(f, 100 + n, 40.0f + 45.0f * n, 60.0f + 25.0f * (n % 5), 0.01f + 0.003f * (n % 4), true);
        model(f, 1, x, 300, 0.02f, drawn);
        if (!numbered) {
            f.points.resize(f.points.size() - 4);
            f.draws.pop_back();
            f.lists[0].back().draw = 0;
        }
        return f;
    };
    std::vector<StripPair> pairs;
    Frame out;
    BlendStats st;
    // From beyond the right edge to beyond the left one: seen in neither, so not half way.
    REQUIRE(blend_frames(scene(700, true, false), scene(-100, true, false), {}, pairs, out, st));
    CHECK(out.lists[0].size() == 12);
    // Coming into view: kept.
    REQUIRE(blend_frames(scene(645, true), scene(600, true), {}, pairs, out, st));
    CHECK(out.lists[0].size() == 13);
    // Shown before, no longer drawn now: still there half way, a hair further away.
    REQUIRE(blend_frames(scene(300, true), scene(300, false), {}, pairs, out, st));
    REQUIRE(out.lists[0].size() == 13);
    CHECK(out.vertices[out.lists[0][0].first].x == doctest::Approx(300));
    CHECK(out.vertices[out.lists[0][0].first].z < 0.02f);
    // Out of view before: not brought back.
    REQUIRE(blend_frames(scene(700, true), scene(700, false), {}, pairs, out, st));
    CHECK(out.lists[0].size() == 12);
}

TEST_CASE("track: gauges that change their drawing mode stay where they are") {
    Frame a, b;
    a.draws = b.draws = {{}};
    for (std::uint32_t n = 0; n < 12; ++n)
        for (Frame* f : {&a, &b}) {  // the camera moves: the scenery shifts
            const auto first = static_cast<std::uint32_t>(f->points.size());
            const float x = 40.0f + 45.0f * n + (f == &b ? 20.0f : 0.0f), y = 60.0f + 25.0f * (n % 5);
            for (int k = 0; k < 4; ++k) f->points.push_back({x + 30.0f * (k & 1), y + 30.0f * (k >> 1), 0.02f});
            f->draws.push_back({100 + n, first, 4});
        }
    for (Frame* f : {&a, &b})
        for (const float z : {1.12f, 1.14f}) {
            Polygon p;
            p.first = static_cast<std::uint32_t>(f->vertices.size());
            p.count = 4;
            p.tag = 7;
            p.pcw = 8;
            p.tcw = f == &a ? 1u : 2u;  // nothing pairs
            f->vertices.push_back({20, 30, z}), f->vertices.push_back({20, 50, z});
            f->vertices.push_back({200, 30, z}), f->vertices.push_back({200, 50, z});
            f->lists[0].push_back(p);
        }
    std::vector<TrackedVertex> t;
    TrackStats s;
    track_vertices(a, b, t, s);
    REQUIRE(s.camera);
    for (const TrackedVertex& v : t) CHECK((v.how == Track::None || v.x == 20.0f || v.x == 200.0f));
}
