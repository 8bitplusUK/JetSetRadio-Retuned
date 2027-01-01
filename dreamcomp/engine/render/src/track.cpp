// Vertex tracking between two tagged display lists (dreamcomp): see track.h.
#include "dream/render/track.h"

#include "dream/render/parallel.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace dream::render {

namespace {

constexpr float kUvTolerance = 1.0f / 200.0f;  // recomputed coordinates differ in the last bits
constexpr std::size_t kMaxCells = 1u << 18;    // alignment table size above which pairing is greedy

bool textured(const Polygon& p) { return (p.pcw & 8u) != 0; }

// `other_mode`: the object is drawn another way than before (solid once it has faded in), so only
// its texture can be compared.
bool same_material(const Polygon& a, const Polygon& b, bool other_mode = false) {
    if (other_mode)
        return textured(a) == textured(b) && (!textured(b) || a.tcw == b.tcw);
    if (a.pcw != b.pcw || a.isp != b.isp)
        return false;
    // An untextured header's texture word is whatever the store queue held, and its TSP word's
    // texture fields mean nothing: Jet Set Radio leaves junk that changes every frame.
    if (!textured(b))
        return (a.tsp >> 16) == (b.tsp >> 16);
    return a.tsp == b.tsp && a.tcw == b.tcw;
}

// A vertex in view space, up to the focal length: the display list holds the position divided by its
// distance, and 1 / distance. Motion of a rigid model is affine here, whatever the focal lengths;
// lengths need them, and kFocal (a 75 degree view) is close enough for one step of motion.
constexpr float kCx = 320.0f, kCy = 240.0f, kFocal = 417.0f;
struct View {
    double x, y, w;
};
View view(float x, float y, float z) {
    const double w = 1.0 / static_cast<double>(z);
    return {(x - kCx) * w / kFocal, (y - kCy) * w / kFocal, w};
}
View view(const Vertex& v) { return view(v.x, v.y, v.z); }
double dist(const View& a, const View& b) { return std::hypot(a.x - b.x, a.y - b.y, a.w - b.w); }

// A corner the game made by cutting a strip at its near plane, distance 1. It is another point of
// the surface in every frame, so it says nothing about where the model was. Flat art lies at one
// depth altogether and has none.
bool cut_corner(const Frame& f, const Polygon& p, std::uint32_t k) {
    if (std::abs(f.vertices[p.first + k].z - 1.0f) > 0.002f)
        return false;
    for (std::uint32_t i = 0; i < p.count; ++i)
        if (f.vertices[p.first + i].z < 0.95f)
            return true;
    return false;
}
bool is_cut(const Frame& f, const Polygon& p) {
    for (std::uint32_t k = 0; k < p.count; ++k)
        if (cut_corner(f, p, k))
            return true;
    return false;
}

// Length in view space of the edge from each vertex to the one before it in its strip; negative
// where a vertex has no distance. Turning, moving and bending a model at its joints keep them.
void edge_lengths(const Frame& f, std::vector<float>& out) {
    out.assign(f.vertices.size(), -1.0f);
    for (const auto& list : f.lists)
        for (const Polygon& p : list) {
            float x0 = 0, y0 = 0, w0 = 0;
            for (std::uint32_t k = 0; k < p.count; ++k) {
                const Vertex& v = f.vertices[p.first + k];
                const float w = v.z > 0.0f ? 1.0f / v.z : -1.0f;
                const float x = (v.x - kCx) * w / kFocal, y = (v.y - kCy) * w / kFocal;
                if (k > 0 && w > 0.0f && w0 > 0.0f)
                    out[p.first + k] = std::sqrt((x - x0) * (x - x0) + (y - y0) * (y - y0) +
                                                 (w - w0) * (w - w0));
                x0 = x, y0 = y, w0 = w;
            }
        }
}

// How differently long the edges of the two strips are: 0 = the same, 1 = nothing alike.
float edge_difference(const float* ea, const float* eb, std::uint32_t count) {
    float diff = 0, sum = 0;
    for (std::uint32_t k = 1; k < count; ++k) {
        if (ea[k] < 0.0f || eb[k] < 0.0f)
            return 1.0f;
        diff += std::abs(ea[k] - eb[k]);
        sum += std::max(ea[k], eb[k]);
    }
    return sum > 0.0f && std::isfinite(sum) ? diff / sum : 1.0f;
}

// How well strip b continues strip a: 0 = not the same strip.
float score(const Frame& A, const Frame& B, const std::vector<float>& ea,
            const std::vector<float>& eb, const Polygon& a, const Polygon& b,
            bool other_mode = false) {
    if (a.count != b.count || !same_material(a, b, other_mode) || is_cut(A, a) || is_cut(B, b))
        return 0.0f;
    const Vertex* va = &A.vertices[a.first];
    const Vertex* vb = &B.vertices[b.first];
    float s = 1.0f;
    if (textured(b)) {
        const float du = vb[0].u - va[0].u, dv = vb[0].v - va[0].v;
        if (std::abs(du) > kUvTolerance || std::abs(dv) > kUvTolerance)
            s = 0.6f;  // all coordinates moved alike: a scrolling texture, perhaps
        for (std::uint32_t k = 1; k < b.count; ++k)
            if (!(std::abs(vb[k].u - va[k].u - du) <= kUvTolerance &&
                  std::abs(vb[k].v - va[k].v - dv) <= kUvTolerance))
                s = 0.0f;
    }
    const float edges = edge_difference(&ea[a.first], &eb[b.first], b.count);
    if (s == 0.0f) {
        // Coordinates computed from the light (cel shading) change with the pose: then the strip
        // has to have the same edges.
        if (edges > 0.12f)
            return 0.0f;
        s = 0.5f;
    }
    const float move =
        std::min(std::abs(vb[0].x - va[0].x) + std::abs(vb[0].y - va[0].y), 256.0f);
    if (!std::isfinite(move))
        return 0.0f;
    return static_cast<float>(b.count) * s * (1.0f - 0.6f * std::min(edges, 1.0f) - 0.1f * move / 256.0f);
}

// Where a rigid model's points were in the older frame: old = new + mean + G (new - centre), fitted
// to the vertices that did pair.
struct Rigid {
    double c[3] = {}, m[3] = {}, g[3][3] = {};
    bool ok = false;
    View old(const View& p) const {
        const double d[3] = {p.x - c[0], p.y - c[1], p.w - c[2]};
        double o[3];
        for (int r = 0; r < 3; ++r) o[r] = m[r] + g[r][0] * d[0] + g[r][1] * d[1] + g[r][2] * d[2];
        return {p.x + o[0], p.y + o[1], p.w + o[2]};
    }
};

struct Pair {
    View now, before;
};

bool solve(const std::vector<Pair>& pairs, const std::vector<char>& use, Rigid& r) {
    double n = 0, c[3] = {}, m[3] = {};
    const auto each = [&](auto&& f) {
        for (std::size_t i = 0; i < pairs.size(); ++i)
            if (use[i]) {
                const Pair& p = pairs[i];
                const double at[3] = {p.now.x, p.now.y, p.now.w};
                const double by[3] = {p.before.x - p.now.x, p.before.y - p.now.y,
                                      p.before.w - p.now.w};
                f(at, by);
            }
    };
    each([&](const double* at, const double* by) {
        ++n;
        for (int k = 0; k < 3; ++k) c[k] += at[k], m[k] += by[k];
    });
    if (n < 4)
        return false;
    for (int k = 0; k < 3; ++k) c[k] /= n, m[k] /= n;
    double q[3][3] = {}, h[3][3] = {};
    each([&](const double* at, const double* by) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                q[i][j] += (at[i] - c[i]) * (at[j] - c[j]);
                h[i][j] += (by[i] - m[i]) * (at[j] - c[j]);
            }
    });
    // A flat model says nothing about points off its plane: the ridge makes those move with it.
    const double ridge = 1e-7 * (q[0][0] + q[1][1] + q[2][2]) + 1e-30;
    for (int k = 0; k < 3; ++k) q[k][k] += ridge;
    double v[3][3];
    const auto co = [&](int i, int j) {
        const int a = (i + 1) % 3, b = (i + 2) % 3, d = (j + 1) % 3, e = (j + 2) % 3;
        return q[a][d] * q[b][e] - q[a][e] * q[b][d];
    };
    const double det = q[0][0] * co(0, 0) + q[0][1] * co(0, 1) + q[0][2] * co(0, 2);
    if (!(std::abs(det) > 0) || !std::isfinite(det))
        return false;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) v[i][j] = co(j, i) / det;
    for (int i = 0; i < 3; ++i) {
        r.c[i] = c[i];
        r.m[i] = m[i];
        for (int j = 0; j < 3; ++j)
            r.g[i][j] = h[i][0] * v[0][j] + h[i][1] * v[1][j] + h[i][2] * v[2][j];
    }
    return true;
}

// Error of the fit for one pair, in pixels of the older frame.
double miss(const Rigid& r, const Pair& p) {
    const View o = r.old(p.now);
    if (!(o.w > 0) || !(p.before.w > 0))
        return 1e9;
    return kFocal * std::hypot(o.x / o.w - p.before.x / p.before.w, o.y / o.w - p.before.y / p.before.w);
}

// Refitted without what does not follow (a strip cut at the near plane pairs with corners that slid).
Rigid fit(const std::vector<Pair>& pairs) {
    Rigid r;
    std::vector<char> use(pairs.size(), 1);
    std::vector<double> e(pairs.size()), sorted;
    for (int pass = 0; pass < 4; ++pass) {
        if (!solve(pairs, use, r))
            return r;
        for (std::size_t i = 0; i < pairs.size(); ++i) e[i] = miss(r, pairs[i]);
        sorted = e;
        const auto at = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() * 7 / 10);
        std::nth_element(sorted.begin(), at, sorted.end());
        r.ok = *at < 0.75;
        const double limit = std::max(0.25, *at);
        for (std::size_t i = 0; i < pairs.size(); ++i) use[i] = e[i] <= limit;
    }
    return r;
}

// Where a point of a model was, from the motion of the points that are known.
View follow(const Rigid& rigid, const std::vector<Pair>& pairs, const View& p) {
    if (rigid.ok)
        return rigid.old(p);
    constexpr int kNear = 4;
    std::array<std::pair<double, std::size_t>, kNear> best;
    best.fill({std::numeric_limits<double>::max(), 0});
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        const double d = dist(pairs[i].now, p);
        if (d >= best.back().first)
            continue;
        best.back() = {d, i};
        for (int k = kNear - 1; k > 0 && best[k].first < best[k - 1].first; --k)
            std::swap(best[k], best[k - 1]);
    }
    double sum = 0, d[3] = {};
    for (const auto& [far, i] : best) {
        if (far == std::numeric_limits<double>::max())
            continue;
        const double weight = 1.0 / (far * far + 1e-12);
        sum += weight;
        d[0] += weight * (pairs[i].before.x - pairs[i].now.x);
        d[1] += weight * (pairs[i].before.y - pairs[i].now.y);
        d[2] += weight * (pairs[i].before.w - pairs[i].now.w);
    }
    return {p.x + d[0] / sum, p.y + d[1] / sum, p.w + d[2] / sum};
}

// Behind the camera in the older frame is fine: blend_vertex() works in view space.
TrackedVertex tracked(View o, Track how) {
    if (std::abs(o.w) < 1e-9)
        o.w = 1e-9;
    return {static_cast<float>(kCx + kFocal * o.x / o.w),
            static_cast<float>(kCy + kFocal * o.y / o.w), static_cast<float>(1.0 / o.w), how};
}

bool usable(float x, float y, float z) {
    return z > 0.0f && std::abs(x) < 4000.0f && std::abs(y) < 4000.0f;
}

// The same in space: the distance it is off, as it would look from the side. A distant train that comes
// towards the camera hardly moves on the screen, and far points pull hardest at a fit.
double stray(const Rigid& r, const Pair& p) {
    return p.before.w > 0 ? kFocal * dist(r.old(p.now), p.before) / p.before.w : 1e9;
}

constexpr double kJump = 5.0;  // further than a camera goes in one picture without a cut
bool jumped(const Rigid& r) {
    return dist(r.old({0, 0, 0}), {0, 0, 0}) > kJump || dist(r.old({0, 0, 1}), {0, 0, 1}) > kJump;
}

// The motion that the largest part of the points share, when some move on their own: the best of
// many fits to four points at random, then refitted to all that agree with it. Points that stand
// still agree to a hundredth of a pixel, so closeness counts, not only being within a pixel: a motion
// half way between the camera's and a distant train's agreed with more points (Bantam Street).
Rigid common_motion(const std::vector<Pair>& pairs) {
    Rigid best;
    if (pairs.size() < 24)
        return best;
    // Most of the scene exactly where it was: the camera did not move, and a fit would only add
    // noise from the things that did.
    std::size_t same = 0;
    for (const Pair& p : pairs) same += dist(p.now, p.before) < 1e-3 * std::abs(p.now.w);
    if (same * 2 > pairs.size()) {
        best.ok = true;
        return best;
    }
    std::uint32_t seed = 1;  // the same picture gives the same answer
    const auto any = [&] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<std::size_t>((static_cast<std::uint64_t>(seed) * pairs.size()) >> 32);
    };
    constexpr int kTries = 250;
    const std::size_t step = std::max<std::size_t>(1, pairs.size() / 150);
    const std::vector<char> all(4, 1);
    std::array<std::size_t, 4 * kTries> chosen;
    for (std::size_t& c : chosen) c = any();
    std::array<std::pair<double, Rigid>, kTries> tried;
    parallel_for(kTries, 25, [&](std::size_t from, std::size_t to) {
        std::vector<Pair> four(4);
        for (std::size_t t = from; t < to; ++t) {
            for (std::size_t k = 0; k < 4; ++k) four[k] = pairs[chosen[4 * t + k]];
            auto& [agree, r] = tried[t];
            agree = 0;
            if (!solve(four, all, r))
                continue;
            for (std::size_t i = 0; i < pairs.size(); i += step) {
                const double off = stray(r, pairs[i]);
                agree += 1.0 / (1.0 + 100.0 * off * off);  // half at a tenth of a pixel
            }
        }
    });
    double most = 0;
    for (const auto& [agree, r] : tried)
        if (agree > most) {
            most = agree;
            best = r;
        }
    std::vector<char> use(pairs.size());
    std::vector<double> off(pairs.size()), sorted;
    std::size_t agree = 0;
    for (int pass = 0; pass < 3; ++pass) {
        sorted.clear();
        for (std::size_t i = 0; i < pairs.size(); ++i)
            if ((off[i] = stray(best, pairs[i])) < 1.0)
                sorted.push_back(off[i]);
        agree = sorted.size();
        if (agree < 12)
            return Rigid{};
        const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(agree / 2);
        std::nth_element(sorted.begin(), middle, sorted.end());
        const double limit = std::clamp(3.0 * *middle, 0.05, 1.0);
        for (std::size_t i = 0; i < pairs.size(); ++i) use[i] = off[i] < limit;
        if (!solve(pairs, use, best))
            return Rigid{};
    }
    best.ok = agree * 4 >= pairs.size();
    // Things that move a little by themselves pass for scenery within a pixel and pull the fit off
    // by a tenth of a unit: enough, near the camera, to put a floor in front of what is painted on
    // it. So it is fitted again to the half that agrees best: what really stands still agrees far
    // better than anything else.
    for (int pass = 0; pass < 6 && agree >= 48; ++pass) {
        sorted.clear();
        for (std::size_t i = 0; i < pairs.size(); ++i)
            if ((off[i] = stray(best, pairs[i])) < 1.0)
                sorted.push_back(off[i]);
        if (sorted.size() < 48)
            break;
        const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
        std::nth_element(sorted.begin(), middle, sorted.end());
        const double limit = std::max(*middle, 0.02);
        for (std::size_t i = 0; i < pairs.size(); ++i) use[i] = off[i] <= limit;
        Rigid finer = best;
        if (!solve(pairs, use, finer))
            break;
        best = finer;
    }
    // Points far away and nearly on one plane say little about the camera's own place: the fit can
    // put it anywhere. A jump, with most of the scene within a pixel of where it was, is no jump.
    if (jumped(best)) {
        const Rigid none;
        std::size_t still = 0;
        for (const Pair& p : pairs) still += miss(none, p) < 1.0;
        if (still * 2 > pairs.size()) {
            best = none;
            best.ok = true;
        }
    }
    return best;
}

// Whether these points stand still in the world, so that only the camera moved them. Then its
// motion, known from the whole scene, is better than one fitted to a few points: layers lying on
// one surface keep their order.
bool stands_still(const Rigid& camera, const std::vector<Pair>& pairs) {
    if (!camera.ok || pairs.empty())
        return false;
    std::size_t still = 0;
    for (const Pair& p : pairs)
        still += dist(camera.old(p.now), p.before) < 0.02 + 0.003 * std::abs(p.now.w);
    return still * 10 >= pairs.size() * 9;
}

// Blending moves every vertex in a straight line, and half way through a wide turn those lines
// meet: an object that spins half round in one picture (the symbols on Jet Set Radio's loading
// screen) shrinks to a dot. One that would lose this much of its size keeps the shape it has now
// and only takes its place from before.
constexpr double kSmallest = 0.8;  // reached at a turn of about 74 degrees

void keep_shapes(const Frame& B, std::vector<TrackedVertex>& out) {
    struct Shape {
        double n = 0, now[3] = {}, was[3] = {};
        double size_now = 0, size_was = 0, size_half = 0;
    };
    std::unordered_map<std::uint64_t, Shape> shapes;
    const auto each = [&](auto&& f) {
        std::uint64_t last = 0;
        Shape* s = nullptr;
        for (const auto& list : B.lists)
            for (const Polygon& p : list) {
                if (p.tag == 0)
                    continue;
                const std::uint64_t id = static_cast<std::uint64_t>(p.tag) << 32 | p.draw;
                if (!s || id != last)
                    s = &shapes[id];
                last = id;
                for (std::uint32_t v = p.first; v < p.first + p.count; ++v) {
                    const Vertex& b = B.vertices[v];
                    const TrackedVertex& a = out[v];
                    if (a.how != Track::None && usable(b.x, b.y, b.z) && usable(a.x, a.y, a.z))
                        f(*s, v, view(b), view(a.x, a.y, a.z));
                }
            }
    };
    each([](Shape& s, std::uint32_t, const View& b, const View& a) {
        s.n += 1;
        s.now[0] += b.x, s.now[1] += b.y, s.now[2] += b.w;
        s.was[0] += a.x, s.was[1] += a.y, s.was[2] += a.w;
    });
    for (auto& [id, s] : shapes)
        for (int c = 0; c < 3; ++c) s.now[c] /= std::max(s.n, 1.0), s.was[c] /= std::max(s.n, 1.0);
    each([](Shape& s, std::uint32_t, const View& b, const View& a) {
        const double n[3] = {b.x - s.now[0], b.y - s.now[1], b.w - s.now[2]};
        const double w[3] = {a.x - s.was[0], a.y - s.was[1], a.w - s.was[2]};
        for (int c = 0; c < 3; ++c) {
            s.size_now += n[c] * n[c];
            s.size_was += w[c] * w[c];
            s.size_half += (n[c] + w[c]) * (n[c] + w[c]) * 0.25;
        }
    });
    const auto shrinks = [](const Shape& s) {
        return s.n >= 3 && s.size_half < kSmallest * kSmallest * std::min(s.size_now, s.size_was);
    };
    bool any = false;
    for (const auto& [id, s] : shapes) any = any || shrinks(s);
    if (!any)
        return;
    for (const auto& list : B.lists)
        for (const Polygon& p : list) {
            if (p.tag == 0)
                continue;
            const auto it = shapes.find(static_cast<std::uint64_t>(p.tag) << 32 | p.draw);
            if (it == shapes.end() || !shrinks(it->second))
                continue;
            const Shape& s = it->second;
            for (std::uint32_t v = p.first; v < p.first + p.count; ++v) {
                if (out[v].how == Track::None || !(B.vertices[v].z > 0.0f))
                    continue;
                const View b = view(B.vertices[v]);
                out[v] = tracked({b.x + s.was[0] - s.now[0], b.y + s.was[1] - s.now[1],
                                  b.w + s.was[2] - s.now[2]},
                                 Track::Near);  // no longer where that vertex really was
            }
        }
}

// A draw further than this share of its distance from its place is another object.
constexpr double kApart = 0.3;

using Order = std::vector<std::uint32_t>;

struct Group {
    std::array<Order, kListCount> a, b;
};

struct PosKey {
    std::uint32_t x, y, z;
    bool operator==(const PosKey&) const = default;
};
struct PosHash {
    std::size_t operator()(const PosKey& k) const noexcept {
        std::uint64_t h = (static_cast<std::uint64_t>(k.x) << 32) ^ k.y;
        h = (h ^ (static_cast<std::uint64_t>(k.z) << 13)) * 0x9E3779B97F4A7C15ull;
        return static_cast<std::size_t>(h ^ (h >> 31));
    }
};
PosKey key(const Vertex& v) {
    return {std::bit_cast<std::uint32_t>(v.x), std::bit_cast<std::uint32_t>(v.y),
            std::bit_cast<std::uint32_t>(v.z)};
}

PosKey key(const ModelPoint& p) {
    return {std::bit_cast<std::uint32_t>(p.x), std::bit_cast<std::uint32_t>(p.y),
            std::bit_cast<std::uint32_t>(p.z)};
}

// From a position to the number of a model's point there, the first one. A flat table, filled anew
// for each draw: there are hundreds of draws and tens of thousands of points in a picture.
class PointTable {
public:
    static constexpr std::uint32_t kNone = ~0u;
    template <class Wanted>
    void fill(const ModelPoint* model, std::uint32_t count, Wanted&& wanted) {
        model_ = model;
        table_.assign(std::bit_ceil(count * 2u + 1u), kNone);
        for (std::uint32_t k = 0; k < count; ++k)
            if (wanted(k))
                if (std::uint32_t& at = table_[slot(key(model[k]))]; at == kNone)
                    at = k;
    }
    std::uint32_t find(const PosKey& at) const { return table_[slot(at)]; }

private:
    std::size_t slot(const PosKey& at) const {
        std::size_t h = PosHash{}(at) & (table_.size() - 1);
        while (table_[h] != kNone && !(key(model_[table_[h]]) == at)) h = (h + 1) & (table_.size() - 1);
        return h;
    }
    const ModelPoint* model_ = nullptr;
    std::vector<std::uint32_t> table_;
};

// Counts of one piece of the work.
void add(TrackStats& to, const TrackStats& s) {
    to.point += s.point, to.strip += s.strip, to.rigid += s.rigid, to.shared += s.shared;
    to.near_ += s.near_, to.jumped += s.jumped, to.lost += s.lost;
}

// The draws of B whose vertices are known by number: tracked here, all of them, and marked done.
void track_models(const Frame& A, const Frame& B, std::vector<TrackedVertex>& out, TrackStats& st,
                  std::vector<char>& done, Rigid& camera) {
    done.assign(B.draws.size(), 0);
    if (A.points.empty() || B.points.empty())
        return;
    std::unordered_map<std::uint32_t, std::pair<Order, Order>> keys;
    for (std::uint32_t i = 1; i < A.draws.size(); ++i)
        if (A.draws[i].count)
            keys[A.draws[i].tag].first.push_back(i);
    for (std::uint32_t i = 1; i < B.draws.size(); ++i)
        if (B.draws[i].count)
            keys[B.draws[i].tag].second.push_back(i);
    // The same vertices of two draws, a few of them, spread over the model.
    const auto samples = [&](std::uint32_t i, std::uint32_t j, std::vector<Pair>& into) {
        const ModelDraw &a = A.draws[i], &b = B.draws[j];
        const std::uint32_t n = std::min(a.count, b.count), step = std::max(1u, n / 6);
        for (std::uint32_t k = 0; k < n; k += step) {
            const ModelPoint &q = A.points[a.first + k], &p = B.points[b.first + k];
            if (usable(p.x, p.y, p.z) && usable(q.x, q.y, q.z))
                into.push_back({view(p.x, p.y, p.z), view(q.x, q.y, q.z)});
        }
    };
    // How far draw i of the older frame is from where the camera's motion puts draw j, or from
    // where j is now (things fixed to the camera, like the EXIT arrow), as a share of its
    // distance. In view space, so that points behind the camera count as well.
    const auto apart = [&](std::uint32_t i, std::uint32_t j) {
        const ModelDraw &a = A.draws[i], &b = B.draws[j];
        const std::uint32_t n = std::min(a.count, b.count), step = std::max(1u, n / 6);
        double off = 0, still = 0, far = 0;
        for (std::uint32_t k = 0; k < n; k += step) {
            const ModelPoint &q = A.points[a.first + k], &p = B.points[b.first + k];
            if (q.z == 0.0f || p.z == 0.0f)
                continue;
            const View from = view(q.x, q.y, q.z);
            const double d = dist(camera.old(view(p.x, p.y, p.z)), from);
            if (!std::isfinite(d))
                continue;
            off += d;
            still += dist(view(p.x, p.y, p.z), from);
            far += dist(from, View{0, 0, 0});
        }
        return far > 0 ? std::min(off, still) / far : 1e9;
    };
    // Two objects that change places: nothing moved, each stands where the other did. Animated
    // surfaces are made that way (a layer on the shop window in Jet Set Radio), and following
    // either to the other's place would lift it off the surface on the way.
    // Only the points draw j's own strips use are looked at: the rest of the buffer may be left
    // over from another model of the object.
    std::vector<Order> strips(B.draws.size());  // first vertex and count, in turn
    for (const auto& list : B.lists)
        for (const Polygon& p : list)
            if (p.draw < strips.size() && B.draws[p.draw].count) {
                strips[p.draw].push_back(p.first);
                strips[p.draw].push_back(p.count);
            }
    std::unordered_map<std::uint32_t, Order> as_long;  // the older frame's draws by number of points
    for (std::uint32_t i = 1; i < A.draws.size(); ++i) as_long[A.draws[i].count].push_back(i);
    const auto replaces_another = [&](std::uint32_t j, double moved) {
        std::unordered_map<PosKey, std::uint32_t, PosHash> number;
        for (std::uint32_t k = 0; k < B.draws[j].count; ++k) {
            const ModelPoint& p = B.points[B.draws[j].first + k];
            if (p.z != 0.0f)
                number.emplace(PosKey{std::bit_cast<std::uint32_t>(p.x), std::bit_cast<std::uint32_t>(p.y),
                                      std::bit_cast<std::uint32_t>(p.z)},
                               k);
        }
        Order own;
        for (std::size_t s = 0; s < strips[j].size(); s += 2)
            for (std::uint32_t v = strips[j][s]; v < strips[j][s] + strips[j][s + 1]; ++v)
                if (const auto it = number.find(key(B.vertices[v])); it != number.end())
                    own.push_back(it->second);
        std::sort(own.begin(), own.end());
        own.erase(std::unique(own.begin(), own.end()), own.end());
        if (own.size() < 2)  // two when the camera's near plane cut the others off
            return false;
        const auto others = as_long.find(B.draws[j].count);
        if (others == as_long.end())
            return false;
        for (const std::uint32_t i : others->second) {
            double off = 0, far = 0;  // in view space: points behind the camera count as well
            int found = 0;
            const std::size_t step = std::max<std::size_t>(1, own.size() / 6);
            for (std::size_t o = 0; o < own.size(); o += step) {
                const std::uint32_t k = own[o];
                const ModelPoint &q = A.points[A.draws[i].first + k], &p = B.points[B.draws[j].first + k];
                if (q.z == 0.0f || p.z == 0.0f)
                    continue;
                const View from = view(q.x, q.y, q.z);
                off += dist(camera.old(view(p.x, p.y, p.z)), from);
                far += dist(from, View{0, 0, 0});
                ++found;
            }
            if (found >= std::min<int>(3, static_cast<int>(own.size())) && off < 0.1 * moved * far && off < 0.01 * far)
                return true;
        }
        return false;
    };
    // What the camera did, from the models that exist once: most of them stand still.
    std::vector<std::uint32_t> partner(B.draws.size(), 0);
    std::vector<Pair> pairs;
    for (const auto& [key, d] : keys)
        if (d.first.size() == 1 && d.second.size() == 1) {
            partner[d.second[0]] = d.first[0];
            samples(d.first[0], d.second[0], pairs);
        }
    camera = common_motion(pairs);
    // Something with many points that turns in front of a still picture passes for the scenery when the
    // rest are copies, which had no say above (the GG sign on Jet Set Radio's stage map). After a real
    // jump of the camera little is exactly where it was: at most 19 % of the
    // points in six scenes of Jet Set Radio, 78 % and more on that map.
    if (camera.ok && jumped(camera)) {
        std::size_t all = 0, unmoved = 0;
        for (const auto& [key, d] : keys) {
            if (d.first.empty())
                continue;
            for (const std::uint32_t j : d.second) {
                std::size_t most = 0, n = 0;
                for (const std::uint32_t i : d.first) {
                    pairs.clear();
                    samples(i, j, pairs);
                    std::size_t here = 0;
                    for (const Pair& p : pairs) here += dist(p.now, p.before) < 1e-6 * std::abs(p.now.w);
                    most = std::max(most, here);
                    n = std::max(n, pairs.size());
                }
                all += n;
                unmoved += most;
            }
        }
        st.unmoved = all ? static_cast<float>(unmoved) / static_cast<float>(all) : 0.0f;
        if (st.unmoved > 0.5f) {
            camera = Rigid{};
            camera.ok = true;
        }
    }
    // Copies of a model in one object share the key, and their order shifts when one leaves the
    // view: each takes the one nearest to where the camera's motion puts it.
    std::vector<const std::pair<Order, Order>*> copies;
    for (const auto& [key, d] : keys)
        if (!d.first.empty() && !(d.first.size() == 1 && d.second.size() == 1))
            copies.push_back(&d);
    parallel_for(copies.size(), 4, [&](std::size_t from, std::size_t to) {
    for (std::size_t c = from; c < to; ++c) {
        const auto& [a, b] = *copies[c];
        for (std::size_t k = 0; k < b.size(); ++k) {
            if (!camera.ok) {
                if (a.size() == b.size())
                    partner[b[k]] = a[k];
                continue;
            }
            double best = kApart;
            for (const std::uint32_t i : a)
                if (const double far = apart(i, b[k]); far < best) {
                    best = far;
                    partner[b[k]] = i;
                }
        }
    }
    });

    // Each draw writes only the vertices of its own strips.
    std::mutex sums;
    TrackStats& total_st = st;
    parallel_for(B.draws.size() - 1, 8, [&](std::size_t from, std::size_t to) {
    TrackStats st;
    PointTable at;
    std::vector<std::uint32_t> open;
    std::vector<char> used;
    std::vector<double> moves;
    std::vector<Pair> pairs;
    for (auto i = static_cast<std::uint32_t>(from + 1); i <= to; ++i) {
        if (strips[i].empty())
            continue;
        // Not in the older frame, or somewhere else altogether: it moves as the scenery does.
        const auto with_camera = [&] {
            for (std::size_t s = 0; s < strips[i].size(); s += 2)
                for (std::uint32_t v = strips[i][s]; v < strips[i][s] + strips[i][s + 1]; ++v) {
                    out[v] = TrackedVertex{};
                    if (B.vertices[v].z > 0.0f)
                        out[v] = tracked(camera.old(view(B.vertices[v])), Track::Rigid), ++st.rigid;
                    else
                        ++st.lost;
                }
        };
        const double moved = partner[i] && camera.ok ? apart(partner[i], i) : 0.0;
        if (!partner[i] || moved > kApart || (moved > 0.01 && replaces_another(i, moved))) {
            if (camera.ok) {
                done[i] = 1;
                with_camera();
            }
            continue;
        }
        const ModelDraw& db = B.draws[i];
        const ModelDraw& da = A.draws[partner[i]];
        const std::uint32_t n = std::min(da.count, db.count);
        at.fill(&B.points[db.first], n, [&](std::uint32_t k) {
            return B.points[db.first + k].z != 0.0f && A.points[da.first + k].z != 0.0f;
        });
        open.clear();
        moves.clear();
        used.assign(n, 0);
        std::uint32_t total = 0, strange = 0;
        for (std::size_t s = 0; s < strips[i].size(); s += 2)
            for (std::uint32_t v = strips[i][s]; v < strips[i][s] + strips[i][s + 1]; ++v) {
                ++total;
                const Vertex& now = B.vertices[v];
                const std::uint32_t number = at.find(key(now));
                if (number == PointTable::kNone) {
                    open.push_back(v);
                    strange += std::abs(now.z - 1.0f) > 0.002f;  // not a corner cut by the game
                    continue;
                }
                used[number] = 1;
                const ModelPoint& p = A.points[da.first + number];
                out[v] = {p.x, p.y, p.z, Track::Point};
                if (usable(now.x, now.y, now.z) && usable(p.x, p.y, p.z))
                    moves.push_back(std::hypot(now.x - p.x, now.y - p.y));
            }
        const auto drop = [&] {
            for (std::size_t s = 0; s < strips[i].size(); s += 2)
                for (std::uint32_t v = strips[i][s]; v < strips[i][s] + strips[i][s + 1]; ++v)
                    out[v] = TrackedVertex{};
        };
        // Not this buffer's vertices (moved since, or built another way): left to the strips.
        if (strange * 2 > total || open.size() == total) {
            drop();
            continue;
        }
        done[i] = 1;
        if (!moves.empty()) {
            std::nth_element(moves.begin(), moves.begin() + moves.size() / 2, moves.end());
            if (moves[moves.size() / 2] > kObjectJump) {
                if (!camera.ok) {
                    drop();
                    st.jumped += total;
                    continue;
                }
            }
        }
        st.point += total - static_cast<std::uint32_t>(open.size());
        if (open.empty())
            continue;
        // Corners made by cutting a strip at the near plane.
        // They follow the vertices this draw uses, or with too few of those all the object's.
        const auto from_points = [&](bool used_only) {
            pairs.clear();
            for (std::uint32_t k = 0; k < n; ++k) {
                const ModelPoint& p = B.points[db.first + k];
                const ModelPoint& q = A.points[da.first + k];
                if (usable(p.x, p.y, p.z) && usable(q.x, q.y, q.z) && (used[k] || !used_only))
                    pairs.push_back({view(p.x, p.y, p.z), view(q.x, q.y, q.z)});
            }
        };
        from_points(true);
        if (pairs.size() < 8)
            from_points(false);
        const Rigid rigid = stands_still(camera, pairs) ? camera : fit(pairs);
        for (const std::uint32_t v : open) {
            if (!(B.vertices[v].z > 0.0f) || pairs.empty()) {
                ++st.lost;
                continue;
            }
            out[v] = tracked(follow(rigid, pairs, view(B.vertices[v])),
                             rigid.ok ? Track::Rigid : Track::Near);
            ++(rigid.ok ? st.rigid : st.near_);
        }
    }
    const std::lock_guard lock(sums);
    add(total_st, st);
    });
}

}  // namespace

bool has_tags(const Frame& f) {
    for (const auto& list : f.lists)
        for (const auto& p : list)
            if (p.tag)
                return true;
    return false;
}

void track_vertices(const Frame& A, const Frame& B, std::vector<TrackedVertex>& out,
                    TrackStats& st) {
    st = TrackStats{};
    out.assign(B.vertices.size(), TrackedVertex{});
    std::vector<char> done;
    Rigid camera;
    track_models(A, B, out, st, done, camera);
    if (camera.ok) {
        // Where the older camera sees this one, and the point one unit ahead of it.
        const View eye = camera.old({0, 0, 0}), ahead = camera.old({0, 0, 1});
        const double x = ahead.x - eye.x, y = ahead.y - eye.y, w = ahead.w - eye.w;
        st.camera = true;
        st.turn = static_cast<float>(std::atan2(std::hypot(x, y), w) * 57.29577951308232);
        st.travel = static_cast<float>(std::hypot(eye.x, eye.y, eye.w));
        const View axis[3] = {camera.old({1, 0, 0}), camera.old({0, 1, 0}), ahead};
        for (int c = 0; c < 3; ++c) {
            st.back[0][c] = axis[c].x - eye.x;
            st.back[1][c] = axis[c].y - eye.y;
            st.back[2][c] = axis[c].w - eye.w;
        }
        st.back[0][3] = eye.x, st.back[1][3] = eye.y, st.back[2][3] = eye.w;
    }
    // Something of an object that was not there before moves as the scenery does; flat art at one
    // depth (the HUD) does not.
    const auto with_camera = [&](const std::vector<std::uint32_t>& some, TrackStats& st) {
        if (!camera.ok || some.empty())
            return false;
        float lo = B.vertices[some[0]].z, hi = lo;
        for (const std::uint32_t v : some)
            lo = std::min(lo, B.vertices[v].z), hi = std::max(hi, B.vertices[v].z);
        if (!(lo > 0.0f) || hi - lo <= 1e-4f * hi)
            return false;
        // Gauges in several layers: nearer than anything the camera shows, each piece at one depth.
        if (lo > 1.0f) {
            bool flat = true;
            for (std::size_t k = 0; k < some.size() && flat; ++k) {
                const float z = B.vertices[some[k]].z;
                flat = (k > 0 && std::abs(B.vertices[some[k - 1]].z - z) <= 1e-6f * z) ||
                       (k + 1 < some.size() && std::abs(B.vertices[some[k + 1]].z - z) <= 1e-6f * z);
            }
            if (flat)
                return false;
        }
        for (const std::uint32_t v : some) out[v] = tracked(camera.old(view(B.vertices[v])), Track::Rigid);
        st.rigid += static_cast<std::uint32_t>(some.size());
        return true;
    };
    const auto is_done = [&](const Polygon& p) { return p.draw < done.size() && done[p.draw]; };
    std::unordered_map<std::uint32_t, Group> groups;
    for (unsigned l = 0; l < kListCount; ++l) {
        for (std::uint32_t j = 0; j < B.lists[l].size(); ++j) {
            if (!is_done(B.lists[l][j]))
                groups[B.lists[l][j].tag].b[l].push_back(j);
            st.vertices += B.lists[l][j].count;
            if (B.lists[l][j].tag)
                st.tagged += B.lists[l][j].count;
        }
    }

    for (unsigned l = 0; l < kListCount; ++l)
        for (std::uint32_t i = 0; i < A.lists[l].size(); ++i)
            if (const auto it = groups.find(A.lists[l][i].tag); it != groups.end())
                it->second.a[l].push_back(i);

    std::vector<float> edges_a, edges_b;
    edge_lengths(A, edges_a);
    edge_lengths(B, edges_b);
    std::vector<std::pair<const std::uint32_t, Group>*> all;
    all.reserve(groups.size());
    for (auto& g : groups) all.push_back(&g);
    std::mutex sums;
    TrackStats& total_st = st;
    parallel_for(all.size(), 4, [&](std::size_t from_group, std::size_t to_group) {
    TrackStats st;
    std::vector<float> table, scores, moves;
    std::unordered_map<PosKey, std::uint32_t, PosHash> at;
    std::vector<std::uint32_t> known, open;
    std::vector<Pair> pairs;
    for (std::size_t each = from_group; each < to_group; ++each) {
        auto& [tag, g] = *all[each];
        known.clear();
        open.clear();
        for (unsigned l = 0; l < kListCount; ++l) {
            if (g.b[l].empty())
                continue;
            // An object that has faded in moves from the translucent list to the opaque one: then
            // it is looked for in the list it left.
            unsigned from = l;
            if (tag != 0 && g.a[l].empty())
                for (unsigned o = 0; o < kListCount; ++o)
                    if (!g.a[o].empty() && g.b[o].empty())
                        from = o;
            const bool other_mode = from != l;
            const auto& LA = A.lists[from];
            const auto& LB = B.lists[l];
            const Order& ga = g.a[from];
            const std::size_t n = ga.size(), m = g.b[l].size();
            const auto pair = [&](std::size_t i, std::size_t j) {
                const Polygon& pa = LA[ga[i]];
                const Polygon& pb = LB[g.b[l][j]];
                for (std::uint32_t k = 0; k < pb.count; ++k) {
                    const Vertex& v = A.vertices[pa.first + k];
                    out[pb.first + k] = {v.x, v.y, v.z, Track::Strip};
                }
                st.strip += pb.count;
            };
            if (n != 0 && n * m <= kMaxCells) {
                // Order-preserving alignment with the highest total score: a model lists its
                // strips in a fixed order and only leaves some out as it turns.
                table.assign((n + 1) * (m + 1), 0.0f);
                scores.resize(n * m);
                const auto cell = [&](std::size_t i, std::size_t j) -> float& {
                    return table[i * (m + 1) + j];
                };
                for (std::size_t i = n; i-- > 0;)
                    for (std::size_t j = m; j-- > 0;) {
                        float best = std::max(cell(i + 1, j), cell(i, j + 1));
                        const float s = scores[i * m + j] =
                            score(A, B, edges_a, edges_b, LA[ga[i]], LB[g.b[l][j]],
                                  other_mode);
                        if (s > 0.0f)
                            best = std::max(best, s + cell(i + 1, j + 1));
                        cell(i, j) = best;
                    }
                for (std::size_t i = 0, j = 0; i < n && j < m;) {
                    const float s = scores[i * m + j];
                    if (s > 0.0f && cell(i, j) == s + cell(i + 1, j + 1))
                        pair(i++, j++);
                    else if (cell(i, j) == cell(i + 1, j))
                        ++i;
                    else
                        ++j;
                }
            } else {
                for (std::size_t i = 0, j = 0; i < n && j < m; ++j)
                    for (std::size_t d = 0; d < 16 && i + d < n; ++d)
                        if (score(A, B, edges_a, edges_b, LA[ga[i + d]], LB[g.b[l][j]],
                                  other_mode) > 0.0f) {
                            pair(i + d, j);
                            i += d + 1;
                            break;
                        }
            }
            for (const std::uint32_t j : g.b[l]) {
                const Polygon& p = LB[j];
                auto& into = out[p.first].how == Track::Strip ? known : open;
                for (std::uint32_t k = 0; k < p.count; ++k) into.push_back(p.first + k);
            }
        }
        if (tag != 0 && known.empty() && with_camera(open, st))
            continue;
        if (tag == 0 || known.empty()) {
            st.lost += static_cast<std::uint32_t>(open.size());
            continue;
        }

        // An object that jumped (respawn, or a different one behind the same tag) is not moving.
        moves.clear();
        for (const std::uint32_t v : known) {
            const Vertex& now = B.vertices[v];
            if (now.x > 0.0f && now.x < 640.0f && now.y > 0.0f && now.y < 480.0f)
                moves.push_back(std::hypot(now.x - out[v].x, now.y - out[v].y));
        }
        if (!moves.empty()) {
            std::nth_element(moves.begin(), moves.begin() + moves.size() / 2, moves.end());
            if (moves[moves.size() / 2] > kObjectJump) {
                st.strip -= static_cast<std::uint32_t>(known.size());
                for (const std::uint32_t v : known) out[v] = TrackedVertex{};
                open.insert(open.end(), known.begin(), known.end());
                if (with_camera(open, st))
                    continue;
                st.jumped += static_cast<std::uint32_t>(open.size());
                continue;
            }
        }
        if (open.empty())
            continue;

        // Strips that did not pair (culled or clipped differently). A rigid model gives the exact
        // place of any of its points. In one that bends, their corners are mostly also corners of
        // strips that did pair, at exactly the same place in this frame, and what is left moves
        // with the nearest vertices of the same object. Corners far outside the screen are no
        // guide: they come from strips cut close to the camera.
        pairs.clear();
        for (const std::uint32_t v : known) {
            const Vertex& now = B.vertices[v];
            const TrackedVertex& t = out[v];
            if (usable(now.x, now.y, now.z) && usable(t.x, t.y, t.z))
                pairs.push_back({view(now), view(t.x, t.y, t.z)});
        }
        const Rigid rigid = stands_still(camera, pairs) ? camera : fit(pairs);
        at.clear();
        for (const std::uint32_t v : known) at.emplace(key(B.vertices[v]), v);
        for (const std::uint32_t v : open) {
            const Vertex& now = B.vertices[v];
            if (!rigid.ok) {
                if (const auto it = at.find(key(now)); it != at.end()) {
                    const TrackedVertex& t = out[it->second];
                    out[v] = {t.x, t.y, t.z, Track::Shared};
                    ++st.shared;
                    continue;
                }
            }
            if (!(now.z > 0.0f) || pairs.empty()) {
                ++st.lost;
                continue;
            }
            out[v] = tracked(follow(rigid, pairs, view(now)), rigid.ok ? Track::Rigid : Track::Near);
            ++(rigid.ok ? st.rigid : st.near_);
        }
    }
    const std::lock_guard lock(sums);
    add(total_st, st);
    });
    keep_shapes(B, out);
}

void blend_vertex(const TrackedVertex& a, Vertex& b, float t) {
    // A screen position is a view position divided by its distance, and 1/z here is that distance:
    // blending before the division follows the real path, also for ground close to the camera.
    if (a.z == 0.0f || !(b.z > 0.0f)) {
        b.x = a.x + (b.x - a.x) * t;
        b.y = a.y + (b.y - a.y) * t;
        b.z = a.z + (b.z - a.z) * t;
        return;
    }
    const double wa = (1.0 - t) / a.z, wb = static_cast<double>(t) / b.z, w = wa + wb;
    b.x = static_cast<float>(kCx + ((a.x - kCx) * wa + (b.x - kCx) * wb) / w);
    b.y = static_cast<float>(kCy + ((a.y - kCy) * wa + (b.y - kCy) * wb) / w);
    b.z = static_cast<float>(1.0 / w);
}

namespace {

constexpr double kNearPlane = 0.5;  // distance at which a blended strip is cut (games: 1)

std::uint32_t mix_colour(std::uint32_t a, std::uint32_t b, double t) {
    std::uint32_t out = 0;
    for (unsigned s = 0; s < 32; s += 8) {
        const double ca = (a >> s) & 0xFFu, cb = (b >> s) & 0xFFu;
        out |= static_cast<std::uint32_t>(ca + (cb - ca) * t + 0.5) << s;
    }
    return out;
}

}  // namespace

void blend_tracked(Frame& f, const std::vector<TrackedVertex>& track, float t) {
    const std::size_t known = track.size();
    // Distance half way: it is behind the camera when the older place was far enough behind.
    const auto distance = [&](std::uint32_t i) {
        const double now = 1.0 / static_cast<double>(f.vertices[i].z);
        const TrackedVertex& a = track[i];
        return a.how == Track::None || a.z == 0.0f || !(f.vertices[i].z > 0.0f)
                   ? now
                   : (1.0 - t) / static_cast<double>(a.z) + t * now;
    };
    struct Corner {
        View at;  // x and y before the division
        Vertex v;
    };
    std::vector<Corner> corners;
    std::vector<Polygon> cut;
    std::vector<char> reaches_behind;
    for (auto& list : f.lists) {
        cut.clear();
        bool changed = false;
        reaches_behind.assign(list.size(), 0);
        parallel_for(list.size(), 512, [&](std::size_t from, std::size_t to) {
            for (std::size_t n = from; n < to; ++n) {
                const Polygon& p = list[n];
                bool behind = false;
                if (p.first + p.count <= known)
                    for (std::uint32_t k = 0; k < p.count && !behind; ++k) {
                        const Vertex& v = f.vertices[p.first + k];
                        if (track[p.first + k].how == Track::None || !(v.z > 0.0f))
                            continue;
                        // Overlays (fades, letterbox bars) are drawn nearer than any scenery and
                        // stay there: only what got nearer on the way is cut.
                        const double w = distance(p.first + k);
                        behind = w < kNearPlane && w < 0.75 / static_cast<double>(v.z);
                    }
                reaches_behind[n] = behind;
            }
        });
        for (std::size_t n = 0; n < list.size(); ++n) {
            const Polygon p = list[n];
            if (!reaches_behind[n]) {
                if (changed)
                    cut.push_back(p);
                continue;
            }
            if (!changed) {
                cut.assign(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(n));
                changed = true;
            }
            const auto corner = [&](std::uint32_t i) {
                Corner c{{}, f.vertices[i]};
                const double w = distance(i), now = 1.0 / static_cast<double>(c.v.z);
                const TrackedVertex& a = track[i];
                c.at = {(c.v.x - kCx) * now, (c.v.y - kCy) * now, w};
                if (a.how != Track::None && a.z != 0.0f) {
                    c.at.x = (a.x - kCx) * (1.0 - t) / a.z + c.at.x * t;
                    c.at.y = (a.y - kCy) * (1.0 - t) / a.z + c.at.y * t;
                }
                return c;
            };
            corners.clear();
            for (std::uint32_t k = 0; k < p.count; ++k) corners.push_back(corner(p.first + k));
            for (std::uint32_t k = 0; k + 2 < p.count; ++k) {
                // Odd triangles of a strip wind the other way.
                const std::array<Corner, 3> tri{corners[k], corners[k + 1 + (k & 1u)],
                                                corners[k + 2 - (k & 1u)]};
                std::array<Vertex, 4> poly;
                std::size_t count = 0;
                const auto emit = [&](const View& at, Vertex v) {
                    v.x = static_cast<float>(kCx + at.x / at.w);
                    v.y = static_cast<float>(kCy + at.y / at.w);
                    v.z = static_cast<float>(1.0 / at.w);
                    if (count < poly.size())
                        poly[count++] = v;
                };
                for (std::size_t e = 0; e < 3; ++e) {
                    const Corner &a = tri[e], &b = tri[(e + 1) % 3];
                    const bool in_a = a.at.w >= kNearPlane, in_b = b.at.w >= kNearPlane;
                    if (in_a)
                        emit(a.at, a.v);
                    if (in_a != in_b) {
                        const double s = (kNearPlane - a.at.w) / (b.at.w - a.at.w);
                        const float g = static_cast<float>(s);
                        Vertex v = a.v;
                        v.u += (b.v.u - a.v.u) * g;
                        v.v += (b.v.v - a.v.v) * g;
                        v.base = mix_colour(a.v.base, b.v.base, s);
                        v.offset = mix_colour(a.v.offset, b.v.offset, s);
                        emit({a.at.x + (b.at.x - a.at.x) * s, a.at.y + (b.at.y - a.at.y) * s,
                              kNearPlane},
                             v);
                    }
                }
                if (count < 3)
                    continue;
                Polygon out = p;
                out.first = static_cast<std::uint32_t>(f.vertices.size());
                out.count = static_cast<std::uint32_t>(count);
                if (count == 4)
                    std::swap(poly[2], poly[3]);  // round the quad -> strip
                f.vertices.insert(f.vertices.end(), poly.begin(),
                                  poly.begin() + static_cast<std::ptrdiff_t>(count));
                cut.push_back(out);
            }
        }
        if (changed)
            list = cut;
    }
    parallel_for(known, 2048, [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i)
            if (track[i].how != Track::None)
                blend_vertex(track[i], f.vertices[i], t);
    });
}

namespace {

// For the shadow volumes of `now` that belong to a known draw: the same draw in `before`, by draw.
std::vector<std::uint32_t> shadow_partners(const Frame& now, const Frame& before,
                                           const std::vector<std::uint32_t>& numbers,
                                           const TrackStats& st) {
    const auto by_key = [](const Frame& f) {
        std::unordered_map<std::uint32_t, Order> keys;
        std::vector<char> seen(f.draws.size(), 0);
        for (const ModifierTriangle& m : f.modifiers)
            if (m.tag && m.draw < seen.size() && !seen[m.draw] && f.draws[m.draw].count) {
                seen[m.draw] = 1;
                keys[m.tag].push_back(m.draw);
            }
        return keys;
    };
    const auto a = by_key(before), b = by_key(now);
    std::vector<Order> corners(now.draws.size());
    for (std::size_t n = 0; n < now.modifiers.size(); ++n)
        for (int k = 0; k < 3; ++k)
            if (const std::uint32_t v = numbers[n * 3 + k]; v != ~0u)
                corners[now.modifiers[n].draw].push_back(v);
    // How far the volume moved by itself, as a share of its distance.
    const auto apart = [&](std::uint32_t i, std::uint32_t j) {
        const ModelDraw &was = before.draws[i], &is = now.draws[j];
        if (was.count != is.count || corners[j].empty())
            return 1e9;
        double off = 0, far = 0;
        const std::size_t step = std::max<std::size_t>(1, corners[j].size() / 12);  // a dozen will do
        for (std::size_t c = 0; c < corners[j].size(); c += step) {
            const std::uint32_t v = corners[j][c];
            const ModelPoint &q = before.points[was.first + v], &p = now.points[is.first + v];
            if (!(q.z > 0.0f))
                return 1e9;
            const View n = view(p.x, p.y, p.z), o = view(q.x, q.y, q.z);
            double e[3] = {o.x, o.y, o.w};
            for (int r = 0; r < 3; ++r)
                e[r] -= st.back[r][0] * n.x + st.back[r][1] * n.y + st.back[r][2] * n.w + st.back[r][3];
            off += std::hypot(e[0], e[1], e[2]);
            far += std::hypot(o.x, o.y, o.w);
        }
        return std::isfinite(off) && far > 0 ? off / far : 1e9;
    };
    std::vector<std::uint32_t> partner(now.draws.size(), 0);
    for (const auto& [key, js] : b) {
        const auto it = a.find(key);
        if (it == a.end())
            continue;
        const Order& is = it->second;
        for (std::size_t n = 0; n < js.size(); ++n) {
            // Left and right limbs share a key and cross: their order says which is which. Another
            // is taken only when it fits far better (one left the view, or two changed places).
            double best = 1e9;
            if (is.size() == js.size()) {
                best = apart(is[n], js[n]);
                if (best < kApart)
                    partner[js[n]] = is[n];
            }
            if (best < 0.02)
                continue;
            best = std::min(best * 0.25, kApart);
            for (const std::uint32_t i : is)
                if (const double d = apart(i, js[n]); d < best) {
                    best = d;
                    partner[js[n]] = i;
                }
        }
    }
    return partner;
}

}  // namespace

void blend_modifiers(Frame& f, const Frame& now, const Frame& before, const TrackStats& st, float t) {
    if (!st.camera)
        return;
    // A volume must stay closed, or lines of light and shadow cross the picture where it opens: where
    // a corner goes may depend on nothing but the corner. So nothing is cut at the camera. Games do
    // not cut volumes either: a corner behind the camera gets a distance of next to nothing.
    constexpr double kPinned = 1e-3, kLeast = 1e-6;
    // Which point of its model each corner is: then its older place is known, also when what casts
    // the shadow moves. Equal corners of a draw get the same number.
    std::vector<std::uint32_t> numbers(now.modifiers.size() * 3, ~0u);
    std::vector<Order> of_draw(now.draws.size());
    for (std::uint32_t n = 0; n < now.modifiers.size(); ++n)
        if (const ModifierTriangle& m = now.modifiers[n];
            m.tag && m.draw < now.draws.size() && now.draws[m.draw].count)
            of_draw[m.draw].push_back(n);
    parallel_for(of_draw.size(), 32, [&](std::size_t from, std::size_t to) {
    PointTable table;
    for (std::size_t d = std::max<std::size_t>(from, 1); d < to; ++d) {
        if (of_draw[d].empty())
            continue;
        table.fill(&now.points[now.draws[d].first], now.draws[d].count, [](std::uint32_t) { return true; });
        for (const std::uint32_t n : of_draw[d]) {
            const ModifierTriangle& m = now.modifiers[n];
            for (int k = 0; k < 3; ++k) numbers[n * 3 + k] = table.find(key(ModelPoint{m.x[k], m.y[k], m.z[k]}));
        }
    }
    });
    // All corners of a draw, or none: a volume that half follows its model would open.
    std::vector<char> whole(now.draws.size(), 1);
    for (std::size_t n = 0; n < now.modifiers.size(); ++n)
        for (int k = 0; k < 3; ++k)
            if (numbers[n * 3 + k] == ~0u && now.modifiers[n].draw < whole.size())
                whole[now.modifiers[n].draw] = 0;
    const std::vector<std::uint32_t> partner = shadow_partners(now, before, numbers, st);
    parallel_for(f.modifiers.size(), 512, [&](std::size_t from, std::size_t to) {
    for (std::size_t i = from; i < to; ++i) {
        ModifierTriangle& m = f.modifiers[i];
        const bool follows = m.draw < partner.size() && partner[m.draw] && whole[m.draw];
        for (int k = 0; k < 3; ++k) {
            if (!(m.z[k] > 0.0f) || !std::isfinite(m.z[k]) || !std::isfinite(m.x[k]) || !std::isfinite(m.y[k]))
                continue;
            const View n = view(m.x[k], m.y[k], m.z[k]);
            const auto by_camera = [&](int r) {
                return st.back[r][0] * n.x + st.back[r][1] * n.y + st.back[r][2] * n.w + st.back[r][3];
            };
            View o{by_camera(0), by_camera(1), by_camera(2)};
            if (follows) {
                const ModelPoint& q = before.points[before.draws[partner[m.draw]].first + numbers[i * 3 + k]];
                const View was = view(q.x, q.y, q.z);
                o.x = was.x, o.y = was.y;
                if (was.w >= kPinned)
                    o.w = was.w;
            }
            const double x = n.x * t + o.x * (1.0 - t), y = n.y * t + o.y * (1.0 - t);
            const double w = n.w < kPinned ? n.w : std::max(n.w * t + o.w * (1.0 - t), kLeast);
            m.x[k] = static_cast<float>(kCx + kFocal * x / w);
            m.y[k] = static_cast<float>(kCy + kFocal * y / w);
            m.z[k] = static_cast<float>(1.0 / w);
        }
    }
    });
}

}  // namespace dream::render
