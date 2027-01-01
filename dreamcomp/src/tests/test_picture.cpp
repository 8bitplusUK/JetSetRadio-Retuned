// Memory card files and pictures. dreamcomp_picture_tests <scratch dir>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "dreamcomp/card.h"
#include "dreamcomp/picture.h"

using namespace dreamcomp;
static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++g_fail; } } while (0)

static std::uint32_t rgb(int r, int g, int b) { return 0xFF000000u | static_cast<unsigned>(r | g << 8 | b << 16); }

static void card(const std::filesystem::path& dir) {
    std::string err;
    CardImage c;
    CHECK(c.open(dir / "none.bin", &err));  // missing: an empty card
    CHECK(c.free_blocks() == 200 && c.files().empty());
    std::vector<std::uint8_t> a(1000), b(512 * 150);
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<std::uint8_t>(i * 7);
    for (std::size_t i = 0; i < b.size(); ++i) b[i] = static_cast<std::uint8_t>(i * 13 >> 3);
    CHECK(c.add("AAAAAAAAAAAA", a) && c.add("BBBBBBBBBBBB", b));
    CHECK(!c.add("AAAAAAAAAAAA", a) && !c.add("SHORT", a) && !c.add("CCCCCCCCCCCC", {}));
    CHECK(c.free_blocks() == 48 && !c.add("CCCCCCCCCCCC", b));
    auto r = c.read("AAAAAAAAAAAA");
    CHECK(r.size() == 1024);
    r.resize(1000);
    CHECK(r == a && c.read("BBBBBBBBBBBB") == b);
    // A hole reused by a longer file: its blocks are not in a row.
    CHECK(c.remove("AAAAAAAAAAAA") && !c.remove("AAAAAAAAAAAA") && c.free_blocks() == 50);
    CHECK(c.add("DDDDDDDDDDDD", std::vector<std::uint8_t>(b.begin(), b.begin() + 512 * 50)) && c.free_blocks() == 0);
    CHECK(c.read("DDDDDDDDDDDD") == std::vector<std::uint8_t>(b.begin(), b.begin() + 512 * 50) && c.read("BBBBBBBBBBBB") == b);
    CHECK(c.write(dir / "card.bin", dir / "old", &err) && !std::filesystem::exists(dir / "old"));
    CHECK(c.remove("BBBBBBBBBBBB") && c.write(dir / "card.bin", dir / "old", &err));
    CardImage before, now;
    for (const auto& e : std::filesystem::directory_iterator(dir / "old")) CHECK(before.open(e.path(), &err));
    CHECK(before.has("BBBBBBBBBBBB") && now.open(dir / "card.bin", &err) && now.files().size() == 1);
    std::ofstream(dir / "text.bin") << "not a card";
    CHECK(!now.open(dir / "text.bin", &err));
    std::ofstream(dir / "zero.bin", std::ios::binary) << std::string(CardImage::kSize, '\0');
    CHECK(!now.open(dir / "zero.bin", &err));
}

static void picture() {
    Picture p{300, 200, std::vector<std::uint32_t>(300 * 200, rgb(255, 255, 255))};
    for (unsigned y = 50; y < 150; ++y)
        for (unsigned x = 100; x < 200; ++x) p.px[y * 300 + x] = rgb(200, 30, 60);
    Placement at;
    float w = 0, h = 0;
    placed_size(p, at, 128, 128, w, h);
    CHECK(std::fabs(w - 192) < 0.01f && std::fabs(h - 128) < 0.01f);  // Fill
    Picture f = place(p, at, 128, 128);
    CHECK(f.px[64 * 128 + 64] == rgb(200, 30, 60) && f.px[0] == rgb(255, 255, 255));
    at.x = 100;  // its left edge on the frame's: the square starts at 100 * 0.64
    CHECK(place(p, at, 128, 128).px[64 * 128 + 60] == rgb(255, 255, 255) && place(p, at, 128, 128).px[64 * 128 + 70] == rgb(200, 30, 60));
    at = {Placement::Fit::Whole};
    f = place(p, at, 128, 128);
    CHECK(f.px[0] == 0 && f.px[127 * 128] == 0 && f.px[64 * 128] == rgb(255, 255, 255));
    at = {Placement::Fit::Stretch};
    f = place(p, at, 256, 128);
    bool all = true;
    for (std::uint32_t c : f.px) all = all && c >> 24 == 255;
    CHECK(all);
    cut_background(p, 12);
    CHECK(p.px[0] >> 24 == 0 && p.px[100 * 300 + 150] == rgb(200, 30, 60));
    f = place(p, {}, 128, 128);
    std::size_t shown = 0;
    for (std::uint32_t c : f.px) shown += c >> 24 >= 128;
    CHECK(shown > 3900 && shown < 4300);  // 64 x 64
    fill_hidden(f);
    CHECK((f.px[64 * 128 + 31] & 0xFFFFFF) == (rgb(200, 30, 60) & 0xFFFFFF));
#ifdef _WIN32
    Picture g{256, 128, {}};
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 256; ++x) g.px.push_back(rgb(x, y * 2, 255 - x));
    for (int q : {40, 90, 100}) {
        const auto j = encode_jpeg(g, q);
        Picture back;
        std::string err;
        CHECK(decode_picture(j.data(), j.size(), back, &err) && back.width == 256 && back.height == 128);
        double sum = 0;
        for (std::size_t i = 0; i < back.px.size(); ++i)
            for (int s = 0; s < 24; s += 8) sum += std::abs(static_cast<int>(back.px[i] >> s & 255) - static_cast<int>(g.px[i] >> s & 255));
        std::printf("jpeg quality %d: %zu bytes, mean error %.2f\n", q, j.size(), sum / 98304);
        CHECK(sum / 98304 < (q == 40 ? 6 : 2.5));
    }
    Picture none;
    std::string err;
    Picture wide{6000, 64, std::vector<std::uint32_t>(6000 * 64, rgb(220, 40, 10))};  // scaled while loading
    const auto j = encode_jpeg(wide, 90);
    CHECK(decode_picture(j.data(), j.size(), none, &err) && none.width == 4096 && (none.px[9000] & 255) > 200 && (none.px[9000] >> 16 & 255) < 40);
    CHECK(!decode_picture(reinterpret_cast<const std::uint8_t*>("hello world"), 11, none, &err) && !err.empty());
#endif
}

// Further arguments: picture files of 120 x 80 with a red, green, blue and white quarter (from the top left, by rows).
static void files(int argc, char** argv) {
    for (int i = 2; i < argc; ++i) {
        Picture p;
        std::string err;
        const bool ok = load_picture(argv[i], p, &err, 4096);
        const auto near = [&](unsigned x, unsigned y, std::uint32_t want) {
            const std::uint32_t c = p.px[y * p.width + x];
            for (int s = 0; s < 24; s += 8)
                if (std::abs(static_cast<int>(c >> s & 255) - static_cast<int>(want >> s & 255)) > 24) return false;
            return true;
        };
        const bool same = ok && p.width == 120 && p.height == 80 && near(20, 20, rgb(255, 0, 0)) && near(100, 20, rgb(0, 255, 0)) &&
                          near(20, 60, rgb(0, 0, 255)) && near(100, 60, rgb(255, 255, 255));
        std::printf("%s: %s%s\n", argv[i], same ? "right" : "WRONG ", err.c_str());
        CHECK(same);
    }
}

int main(int argc, char** argv) {
    if (argc < 2)
        return 2;
    const auto dir = std::filesystem::path(argv[1]) / "picture_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    card(dir);
    picture();
    files(argc, argv);
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail != 0;
}
