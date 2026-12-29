// The draws behind one display list, taken out of the runtime's rings (dreamcomp).
#include <algorithm>
#include <cstring>
#include <fstream>
#include <unordered_map>

#include "dream/render/display_list.h"
#include "dream/runtime/pvr/draw_tags.h"

namespace dream::render {

void FrameTags::resolve(const std::vector<std::uint32_t>& labels) {
    const auto& tags = pvr::draw_tags();
    chunks.assign(labels.size(), 0);
    draws.assign(1, ModelDraw{});
    points.clear();
    points.reserve(1u << 16);
    std::unordered_map<std::uint32_t, std::uint32_t> seen;
    std::uint32_t last = 0, last_index = 0;
    for (std::size_t i = 0; i < labels.size(); ++i) {
        if (labels[i] != last) {
            last = labels[i];
            const auto [it, fresh] = seen.try_emplace(last, 0u);
            if (fresh)
                if (const auto* d = tags.find(last)) {
                    // Without the points nothing is blended by label: no key, so plain
                    // interpolation pairs strips as it does without labels.
                    ModelDraw out{tags.keep_points ? d->key : 0u,
                                  static_cast<std::uint32_t>(points.size()), 0, d->projected ? 1u : 0u};
                    if (tags.has_points(*d)) {
                        out.count = d->count;
                        // At most twice round the ring's end, each part in one go.
                        static_assert(sizeof(ModelPoint) == sizeof(tags.points[0]));
                        const std::size_t at = points.size();
                        points.resize(at + d->count);
                        for (std::uint32_t k = 0; k < d->count;) {
                            const auto from = static_cast<std::uint32_t>((d->first + k) % tags.kPoints);
                            const std::uint32_t n = std::min(d->count - k, tags.kPoints - from);
                            std::memcpy(&points[at + k], &tags.points[from], n * sizeof(ModelPoint));
                            k += n;
                        }
                    }
                    it->second = static_cast<std::uint32_t>(draws.size());
                    draws.push_back(out);
                }
            last_index = it->second;
        }
        chunks[i] = last_index;
    }
}

namespace {
template <class T>
void put(std::ofstream& f, const std::vector<T>& v) {
    const std::uint32_t n = static_cast<std::uint32_t>(v.size());
    f.write(reinterpret_cast<const char*>(&n), 4);
    f.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(n * sizeof(T)));
}
template <class T>
bool get(std::ifstream& f, std::vector<T>& v) {
    std::uint32_t n = 0;
    if (!f.read(reinterpret_cast<char*>(&n), 4) || n > (1u << 24))
        return false;
    v.resize(n);
    return static_cast<bool>(
        f.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(n * sizeof(T))));
}
}  // namespace

bool FrameTags::save(const std::string& path) const {
    std::ofstream f(path, std::ios::binary);
    put(f, chunks);
    put(f, draws);
    put(f, points);
    return static_cast<bool>(f);
}

bool FrameTags::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return f && get(f, chunks) && get(f, draws) && get(f, points);
}

}  // namespace dream::render
