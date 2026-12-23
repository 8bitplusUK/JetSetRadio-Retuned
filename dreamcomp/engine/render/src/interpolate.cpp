#include "dream/render/interpolate.h"

#include <algorithm>
#include <cmath>
#include <bit>
#include <future>
#include <unordered_set>
#include <unordered_map>
#include <utility>

namespace dream::render {

namespace {

bool same(const Polygon& a, const Polygon& b) {
    return a.count == b.count && a.pcw == b.pcw && a.isp == b.isp && a.tsp == b.tsp &&
           a.tcw == b.tcw && a.tsp1 == b.tsp1 && a.tcw1 == b.tcw1;
}

// Strips of one list in submission order, by index: those of one object when tagged.
using Order = std::vector<std::uint32_t>;

void align(const std::vector<Polygon>& A, const std::vector<Polygon>& B, const Order& ia,
           const Order& ib, unsigned window, std::uint32_t list, std::vector<StripPair>& out,
           MatchStats& st) {
    std::size_t i = 0, j = 0;
    while (i < ia.size() && j < ib.size()) {
        if (same(A[ia[i]], B[ib[j]])) {
            out.push_back({list, ia[i], ib[j]});
            ++st.matched;
            st.matched_vertices += B[ib[j]].count;
            ++i;
            ++j;
            continue;
        }
        // The nearest resynchronisation: older has extra strips, or newer has new ones.
        std::size_t skip_a = 0, skip_b = 0;
        for (unsigned d = 1; d <= window; ++d) {
            if (i + d < ia.size() && same(A[ia[i + d]], B[ib[j]])) {
                skip_a = d;
                break;
            }
            if (j + d < ib.size() && same(A[ia[i]], B[ib[j + d]])) {
                skip_b = d;
                break;
            }
        }
        if (skip_a)
            i += skip_a;
        else if (skip_b)
            j += skip_b;
        else {
            ++i;
            ++j;
        }
    }
}

}  // namespace

MatchStats match_frames(const Frame& older, const Frame& newer, unsigned window,
                        std::vector<StripPair>& out) {
    out.clear();
    MatchStats st;
    std::unordered_map<std::uint32_t, std::pair<Order, Order>> groups;
    for (std::uint32_t l = 0; l < newer.lists.size(); ++l) {
        const auto& A = older.lists[l];
        const auto& B = newer.lists[l];
        st.strips_a += static_cast<std::uint32_t>(A.size());
        st.strips_b += static_cast<std::uint32_t>(B.size());
        // Tagged strips (pvr/draw_tags.h) pair only within the same object; the untagged ones, and
        // everything in a game without tags, form one group in submission order.
        groups.clear();
        for (std::uint32_t i = 0; i < A.size(); ++i) groups[A[i].tag].first.push_back(i);
        for (std::uint32_t j = 0; j < B.size(); ++j) {
            groups[B[j].tag].second.push_back(j);
            st.vertices_b += B[j].count;
            if (B[j].tag)
                st.tagged_vertices += B[j].count;
        }
        for (const auto& [tag, g] : groups)
            align(A, B, g.first, g.second, window, l, out, st);
    }
    return st;
}

namespace {

// Calls f(square, z) for every square whose middle the triangle covers. `cull` as in the ISP word.
template <class F>
void squares(const float (&fx)[3], const float (&fy)[3], const float (&z)[3], unsigned cull, bool odd,
             F&& f) {
    // Most triangles are small and lie between the middles, or off the screen.
    const float left = std::min({fx[0], fx[1], fx[2]}), right = std::max({fx[0], fx[1], fx[2]});
    const float top = std::min({fy[0], fy[1], fy[2]}), bottom = std::max({fy[0], fy[1], fy[2]});
    if (!(right >= 8.0f && left <= 632.0f && bottom >= 8.0f && top <= 472.0f))
        return;
    const auto first = [](float v) { return v <= 8.0f ? 0 : static_cast<int>((v + 8.0f) * 0.0625f - 1e-4f); };
    const auto final = [](float v, int n) {
        return v >= 16.0f * static_cast<float>(n) ? n - 1 : static_cast<int>((v - 8.0f) * 0.0625f);
    };
    const int x0 = first(left), x1 = final(right, Coverage::kW);
    const int y0 = first(top), y1 = final(bottom, Coverage::kH);
    if (x0 > x1 || y0 > y1)
        return;
    const double x[3] = {fx[0], fx[1], fx[2]}, y[3] = {fy[0], fy[1], fy[2]};
    const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (!(std::abs(area) > 1e-3) || !std::isfinite(area))
        return;
    if (cull >= 2 && ((area < 0) != odd) == (cull == 2))
        return;
    // 1/z over the screen: z = z0 + dx * (px - x[0]) + dy * (py - y[0]).
    const double k = 1.0 / area, z1 = z[1] - z[0], z2 = z[2] - z[0];
    const double dx = ((y[2] - y[0]) * z1 - (y[1] - y[0]) * z2) * k;
    const double dy = ((x[1] - x[0]) * z2 - (x[2] - x[0]) * z1) * k;
    for (int r = y0; r <= y1; ++r) {
        // Where this row enters and leaves the triangle.
        const double py = r * 16.0 + 8.0;
        double from = 1e30, to = -1e30;
        for (int a = 0; a < 3; ++a) {
            const int b = a == 2 ? 0 : a + 1;
            if ((y[a] <= py) == (y[b] <= py))
                continue;
            const double at = x[a] + (x[b] - x[a]) * (py - y[a]) / (y[b] - y[a]);
            from = std::min(from, at);
            to = std::max(to, at);
        }
        if (!(from <= to) || to < 8.0 || from > 632.0)
            continue;
        const int c0 = std::max(x0, static_cast<int>(std::ceil((std::max(from, 0.0) - 8.0) * 0.0625)));
        const int c1 = std::min(x1, static_cast<int>((std::min(to, 640.0) - 8.0) * 0.0625));
        for (int c = c0; c <= c1; ++c)
            f(r * Coverage::kW + c,
              static_cast<float>(z[0] + dx * (c * 16.0 + 8.0 - x[0]) + dy * (py - y[0])));
    }
}

// One triangle of a strip by its exact corners, whatever their order.
std::uint64_t triangle_key(const float (&x)[3], const float (&y)[3], const float (&z)[3]) {
    std::uint64_t key = 0;
    for (int c = 0; c < 3; ++c) {
        std::uint64_t h = std::bit_cast<std::uint32_t>(x[c]);
        h = (h ^ (h >> 29)) * 0x9E3779B97F4A7C15ull + std::bit_cast<std::uint32_t>(y[c]);
        h = (h ^ (h >> 31)) * 0xBF58476D1CE4E5B9ull + std::bit_cast<std::uint32_t>(z[c]);
        key += (h ^ (h >> 30)) * 0x94D049BB133111EBull;
    }
    return key;
}

// Which way a strip faces: the sign of the area it covers on the screen.
double facing(const Frame& f, const Polygon& p) {
    double sum = 0;
    for (std::uint32_t k = 0; k + 2 < p.count; ++k) {
        const Vertex* v = &f.vertices[p.first + k];
        const double a = (double(v[1].x) - v[0].x) * (double(v[2].y) - v[0].y) -
                         (double(v[2].x) - v[0].x) * (double(v[1].y) - v[0].y);
        sum += (k & 1u) ? -a : a;
    }
    return sum;
}

// The sides of the picture a strip lies wholly beyond, one bit each; 0 when it may be in view.
template <typename Place>
unsigned beyond(const Place* v, std::uint32_t count) {
    unsigned sides = 31;
    for (std::uint32_t k = 0; k < count && sides; ++k) {
        if (!(v[k].z > 0.0f))
            sides &= 16u;  // behind the camera, where x and y say nothing
        else
            sides &= (v[k].x < 0.0f ? 1u : 0u) | (v[k].x > 640.0f ? 2u : 0u) |
                     (v[k].y < 0.0f ? 4u : 0u) | (v[k].y > 480.0f ? 8u : 0u);
    }
    return sides;
}

// A pole right beside the camera can leave on one side and be beyond the other in the next picture.
// The game shows it in neither, so it must not stand in the middle of the one between them.
void drop_passed_by(const Frame& newer, const std::vector<TrackedVertex>& track, Frame& out) {
    for (auto& list : out.lists)
        std::erase_if(list, [&](const Polygon& p) {
            const unsigned now = beyond(&newer.vertices[p.first], p.count);
            if (now == 0)
                return false;
            const unsigned before = beyond(&track[p.first], p.count);
            return before != 0 && (now & before) == 0;
        });
}

// What the older frame shows and the newer one no longer draws: the game leaves out what has turned
// away, left the view or passed the camera since, but half way it is still there, and without it the
// scenery behind it flashes up. `was` says where the older frame's vertices are in the newer one.
void add_left_behind(const Frame& older, const Frame& newer, const std::vector<TrackedVertex>& was,
                     float t, Frame& out) {
    std::unordered_set<std::uint64_t> drawn;
    drawn.reserve(newer.vertices.size());
    for (const ListType list : {ListType::Opaque, ListType::PunchThrough})
        for (const Polygon& p : newer.lists[static_cast<unsigned>(list)])
            for (std::uint32_t k = 0; k + 2 < p.count; ++k) {
                const Vertex* v = &newer.vertices[p.first + k];
                drawn.insert(triangle_key({v[0].x, v[1].x, v[2].x}, {v[0].y, v[1].y, v[2].y},
                                          {v[0].z, v[1].z, v[2].z}));
            }
    Frame extra;
    std::vector<TrackedVertex> places;
    std::vector<double> faces;
    for (const ListType list : {ListType::Opaque, ListType::PunchThrough}) {
        const auto l = static_cast<unsigned>(list);
        for (const Polygon& p : older.lists[l]) {
            if (p.tag == 0 || beyond(&older.vertices[p.first], p.count) != 0)
                continue;
            // Only what is followed surely: by number, or with the scenery or a rigid model.
            bool sure = true, missing = false;
            for (std::uint32_t v = p.first; v < p.first + p.count; ++v)
                sure = sure && (was[v].how == Track::Point || was[v].how == Track::Rigid);
            if (!sure)
                continue;
            for (std::uint32_t k = 0; k + 2 < p.count && !missing; ++k) {
                const TrackedVertex* v = &was[p.first + k];
                missing = !drawn.contains(triangle_key({v[0].x, v[1].x, v[2].x},
                                                       {v[0].y, v[1].y, v[2].y},
                                                       {v[0].z, v[1].z, v[2].z}));
            }
            if (!missing)
                continue;
            Polygon q = p;
            q.first = static_cast<std::uint32_t>(extra.vertices.size());
            q.draw = static_cast<std::uint32_t>(faces.size());
            faces.push_back(facing(older, p));
            for (std::uint32_t v = p.first; v < p.first + p.count; ++v) {
                extra.vertices.push_back(older.vertices[v]);
                places.push_back(was[v]);
            }
            extra.lists[l].push_back(q);
        }
    }
    if (faces.empty())
        return;
    blend_tracked(extra, places, 1.0f - t);
    const auto base = static_cast<std::uint32_t>(out.vertices.size());
    // A hair further away: the newer frame's own surface wins where both have it.
    for (Vertex& v : extra.vertices) v.z *= 0.9995f;
    for (const ListType list : {ListType::Opaque, ListType::PunchThrough}) {
        const auto l = static_cast<unsigned>(list);
        std::vector<Polygon> all;
        all.reserve(extra.lists[l].size() + out.lists[l].size());
        for (Polygon p : extra.lists[l]) {
            // Already seen from behind half way: the game would not have drawn it.
            if (facing(extra, p) * faces[p.draw] < 0.0)
                continue;
            p.first += base;
            p.draw = 0;
            all.push_back(p);
        }
        all.insert(all.end(), out.lists[l].begin(), out.lists[l].end());  // drawn over them
        out.lists[l] = std::move(all);
    }
    out.vertices.insert(out.vertices.end(), extra.vertices.begin(), extra.vertices.end());
}

}  // namespace

void cover(const Frame& f, Coverage& out) {
    out = Coverage{};
    for (const ListType list : {ListType::Opaque, ListType::PunchThrough})
        for (const Polygon& p : f.lists[static_cast<unsigned>(list)])
            for (std::uint32_t k = 0; k + 2 < p.count; ++k) {
                const Vertex* v = &f.vertices[p.first + k];
                squares({v[0].x, v[1].x, v[2].x}, {v[0].y, v[1].y, v[2].y}, {v[0].z, v[1].z, v[2].z},
                        (p.isp >> 27) & 3u, (k & 1u) != 0, [&](int i, float z) {
                            Coverage::Point& at = out.at[static_cast<std::size_t>(i)];
                            if (z >= at.z)
                                at = {z, 0.0f, p.tag * 31u ^ ((p.pcw & 8u) ? p.tcw : 0u), (p.pcw & 0x80u) != 0,
                                      false};
                        });
            }
    for (Coverage::Point& p : out.at) p.front = p.z;
    // Glass and signs the camera goes through between two pictures would fill the one half way.
    for (const Polygon& p : f.lists[static_cast<unsigned>(ListType::Translucent)])
        for (std::uint32_t k = 0; k + 2 < p.count; ++k) {
            const Vertex* v = &f.vertices[p.first + k];
            squares({v[0].x, v[1].x, v[2].x}, {v[0].y, v[1].y, v[2].y}, {v[0].z, v[1].z, v[2].z},
                    (p.isp >> 27) & 3u, (k & 1u) != 0, [&](int i, float z) {
                        float& front = out.at[static_cast<std::size_t>(i)].front;
                        front = std::max(front, z);
                    });
        }
    // Shadow volumes, counted as the renderer does (Renderer::draw_modifier_volumes).
    std::array<bool, Coverage::kW * Coverage::kH> inside{}, listed{};
    std::vector<std::uint16_t> touched;  // squares this volume has reached
    for (std::size_t n = 0; n < f.modifiers.size(); ++n) {
        const ModifierTriangle& m = f.modifiers[n];
        if (m.translucent)
            continue;
        const unsigned mode = m.isp >> 29;
        squares(m.x, m.y, m.z, (m.isp >> 27) & 3u, false,
                [&](int i, float z) {
                    const auto at = static_cast<std::size_t>(i);
                    if (z <= out.at[at].z || !out.at[at].takes_shadow)
                        return;
                    inside[at] = !m.volume_last && mode > 0 ? true : !inside[at];
                    if (!listed[at]) {
                        listed[at] = true;
                        touched.push_back(static_cast<std::uint16_t>(i));
                    }
                });
        const bool last = n + 1 == f.modifiers.size() || f.modifiers[n + 1].header != m.header;
        if (last && (mode == 1 || mode == 2)) {
            if (mode == 2)
                for (const std::uint16_t i : touched) out.at[i].shadow = out.at[i].shadow && !inside[i];
            else
                for (const std::uint16_t i : touched) out.at[i].shadow = out.at[i].shadow || inside[i];
            for (const std::uint16_t i : touched) inside[i] = listed[i] = false;
            touched.clear();
        }
    }
}

void compare(const Coverage& a, const Coverage& mid, const Coverage& b, float& surface, float& shadow,
             int reach) {
    const int kReach = reach;
    int other = 0, dark = 0;
    for (int r = 0; r < Coverage::kH; ++r)
        for (int c = 0; c < Coverage::kW; ++c) {
            const Coverage::Point& m = mid.at[static_cast<std::size_t>(r * Coverage::kW + c)];
            float lo = 1e30f, hi = 0.0f, lo_front = 1e30f, hi_front = 0.0f;
            bool same = false, same_shadow = false;
            for (const Coverage* n : {&a, &b})
                for (int y = std::max(0, r - kReach); y <= std::min(Coverage::kH - 1, r + kReach); ++y)
                    for (int x = std::max(0, c - kReach); x <= std::min(Coverage::kW - 1, c + kReach); ++x) {
                        const Coverage::Point& p = n->at[static_cast<std::size_t>(y * Coverage::kW + x)];
                        lo = std::min(lo, p.z);
                        hi = std::max(hi, p.z);
                        lo_front = std::min(lo_front, p.front);
                        hi_front = std::max(hi_front, p.front);
                        same = same || p.what == m.what;
                        same_shadow = same_shadow || p.shadow == m.shadow;
                    }
            other += !same || m.z < lo * 0.8f || m.z > hi * 1.25f ||
                     m.front < lo_front * 0.8f || m.front > hi_front * 1.25f;
            dark += !same_shadow;
        }
    surface = static_cast<float>(other) / (Coverage::kW * Coverage::kH);
    shadow = static_cast<float>(dark) / (Coverage::kW * Coverage::kH);
}

bool blend_frames(const Frame& older, const Frame& newer, const BlendOptions& opt,
                  std::vector<StripPair>& pairs, Frame& out, BlendStats& stats) {
    out = newer;
    stats = BlendStats{};
    if (has_tags(newer) && has_tags(older)) {
        static thread_local std::vector<TrackedVertex> track;
        static thread_local std::vector<float> moves;
        // The other way round as well, for what only the older frame shows; on another core, as
        // both take about as long.
        static thread_local std::vector<TrackedVertex> was;
        std::vector<TrackedVertex>& back = was;
        TrackStats ahead;  // the camera from the older frame to the newer
        auto other = std::async(std::launch::async, [&older, &newer, &back, &ahead] {
            track_vertices(newer, older, back, ahead);
        });
        const auto seen_in = [](const Frame& f) -> const Coverage& {
            if (!f.coverage) {
                auto c = std::make_shared<Coverage>();
                cover(f, *c);
                f.coverage = std::move(c);
            }
            return *f.coverage;
        };
        // What the newer frame shows is needed further down and depends on nothing.
        auto newer_seen = std::async(std::launch::async, [&newer, &seen_in] { seen_in(newer); });
        track_vertices(older, newer, track, stats.track);
        other.wait();
        newer_seen.wait();
        const TrackStats& t = stats.track;
        stats.match.vertices_b = t.vertices;
        stats.match.matched_vertices = t.point + t.strip + t.rigid + t.shared + t.near_;
        stats.match.tagged_vertices = t.tagged;
        moves.clear();
        for (std::size_t i = 0; i < track.size(); ++i) {
            const Vertex& v = newer.vertices[i];
            if ((track[i].how == Track::Point || track[i].how == Track::Strip) && v.x >= 0.0f && v.x <= 640.0f && v.y >= 0.0f &&
                v.y <= 480.0f)
                moves.push_back(std::hypot(v.x - track[i].x, v.y - track[i].y));
        }
        if (!moves.empty()) {
            std::nth_element(moves.begin(), moves.begin() + moves.size() / 2, moves.end());
            stats.median_motion = moves[moves.size() / 2];
        }
        // Models are followed even across a cut: then most of what is seen now was far away from
        // there on the screen, or behind the camera. Flat art (the HUD) says nothing.
        std::size_t seen = 0, elsewhere = 0;
        for (std::size_t i = 0; i < track.size(); ++i) {
            const Vertex& v = newer.vertices[i];
            const TrackedVertex& a = track[i];
            if (a.how == Track::None || !(v.x >= 0.0f && v.x <= 640.0f && v.y >= 0.0f && v.y <= 480.0f) ||
                (a.x == v.x && a.y == v.y && a.z == v.z))
                continue;
            ++seen;
            elsewhere += !(a.z > 0.0f) || std::hypot(v.x - a.x, v.y - a.y) > opt.tagged_cut_jump;
        }
        if (static_cast<float>(elsewhere) > opt.tagged_cut_share * static_cast<float>(seen) ||
            stats.median_motion > opt.tagged_cut_median ||
            (t.camera && (t.turn > opt.cut_turn || t.travel > opt.cut_travel)) ||
            static_cast<float>(stats.match.matched_vertices) <
                opt.tagged_cut_share * static_cast<float>(t.vertices)) {
            stats.cut = true;
            return false;
        }
        drop_passed_by(newer, track, out);  // first: blending cuts strips and renumbers their corners
        blend_tracked(out, track, opt.t);
        add_left_behind(older, newer, was, opt.t, out);
        blend_modifiers(out, newer, older, stats.track, opt.t);
        static thread_local Coverage mid;
        cover(out, mid);
        compare(seen_in(older), mid, seen_in(newer), stats.strange, stats.strange_shadow,
                2 + std::min(2, static_cast<int>(stats.median_motion / 24.0f)));
        // Thin things fall between the squares' centres when the view moves fast: allow more then.
        const float looser = 1.0f + static_cast<float>(stats.median_motion) / 24.0f;
        // A volume right at the camera can go wrong half way. The older frame's volumes, moved
        // forward, are cut elsewhere: they are tried before the whole picture is given up.
        if (stats.strange <= opt.strange_share * looser &&
            stats.strange_shadow > opt.strange_shadow_share * looser && ahead.camera) {
            std::vector<ModifierTriangle> first = older.modifiers;
            std::swap(first, out.modifiers);
            blend_modifiers(out, older, newer, ahead, 1.0f - opt.t);
            float strange = 0.0f, shadow = 0.0f;
            cover(out, mid);
            compare(seen_in(older), mid, seen_in(newer), strange, shadow,
                    2 + std::min(2, static_cast<int>(stats.median_motion / 24.0f)));
            if (shadow < stats.strange_shadow) {
                stats.strange_shadow = shadow;
                stats.strange = strange;
                stats.other_shadows = true;
            } else {
                std::swap(first, out.modifiers);
            }
        }
        if (stats.strange > opt.strange_share * looser ||
            stats.strange_shadow > opt.strange_shadow_share * looser) {
            stats.flash = true;
            return false;
        }
        out.min_z = std::min(older.min_z, newer.min_z);
        out.max_z = std::max(older.max_z, newer.max_z);
        return true;
    }
    stats.match = match_frames(older, newer, opt.window, pairs);
    // Camera cut test: the median movement of paired, on-screen first vertices.
    std::vector<float> motion;
    motion.reserve(pairs.size());
    for (const auto& p : pairs) {
        const Vertex& va = older.vertices[older.lists[p.list][p.a].first];
        const Vertex& vb = newer.vertices[newer.lists[p.list][p.b].first];
        if (vb.x >= 0.0f && vb.x <= 640.0f && vb.y >= 0.0f && vb.y <= 480.0f)
            motion.push_back(std::hypot(vb.x - va.x, vb.y - va.y));
    }
    if (!motion.empty()) {
        std::nth_element(motion.begin(), motion.begin() + motion.size() / 2, motion.end());
        stats.median_motion = motion[motion.size() / 2];
    }
    if (stats.median_motion > opt.cut_median) {
        stats.cut = true;
        return false;
    }
    const float t = opt.t;
    for (const auto& p : pairs) {
        const Polygon& pa = older.lists[p.list][p.a];
        const Polygon& pb = out.lists[p.list][p.b];
        bool ok = true;
        for (std::uint32_t k = 0; k < pb.count && ok; ++k) {
            const Vertex& va = older.vertices[pa.first + k];
            const Vertex& vb = out.vertices[pb.first + k];
            ok = std::isfinite(va.x) && std::isfinite(va.y) && std::isfinite(va.z) &&
                 std::isfinite(vb.x) && std::isfinite(vb.y) && std::isfinite(vb.z) &&
                 std::abs(vb.x - va.x) <= opt.max_jump && std::abs(vb.y - va.y) <= opt.max_jump;
        }
        if (!ok) {
            ++stats.jumped_strips;
            continue;
        }
        for (std::uint32_t k = 0; k < pb.count; ++k) {
            const Vertex& va = older.vertices[pa.first + k];
            Vertex& vb = out.vertices[pb.first + k];
            vb.x = va.x + (vb.x - va.x) * t;
            vb.y = va.y + (vb.y - va.y) * t;
            vb.z = va.z + (vb.z - va.z) * t;
        }
        ++stats.blended_strips;
    }
    // Blended depths lie between the two frames': keep the projection range covering both.
    out.min_z = std::min(older.min_z, newer.min_z);
    out.max_z = std::max(older.max_z, newer.max_z);
    return true;
}

}  // namespace dream::render
