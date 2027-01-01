#include "dreamcomp/picture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

#include "dream/render/png.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#else
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#include "../engine/third_party/stb/stb_image.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#endif

namespace dreamcomp {

namespace {

// Weights of one output pixel along an axis: triangle filter, as wide as the scale when shrinking.
struct Tap {
    int first = 0;
    std::vector<float> w;  // empty: outside the picture
};

std::vector<Tap> taps(unsigned src, float size, float offset, unsigned out) {
    std::vector<Tap> t(out);
    const float step = static_cast<float>(src) / size, reach = std::max(1.0f, step);
    for (unsigned i = 0; i < out; ++i) {
        const float c = (static_cast<float>(i) + 0.5f - offset) * step;
        if (c < 0.0f || c >= static_cast<float>(src))
            continue;
        const int a = std::max(0, static_cast<int>(std::floor(c - reach))),
                  b = std::min(static_cast<int>(src) - 1, static_cast<int>(std::ceil(c + reach)));
        t[i].first = a;
        float sum = 0.0f;
        for (int k = a; k <= b; ++k) {
            const float v = std::max(0.0f, 1.0f - std::fabs(static_cast<float>(k) + 0.5f - c) / reach);
            t[i].w.push_back(v);
            sum += v;
        }
        for (float& v : t[i].w) v /= sum;
    }
    return t;
}

Picture resample(const Picture& p, float pw, float ph, float ox, float oy, unsigned w, unsigned h) {
    const auto tx = taps(p.width, pw, ox, w), ty = taps(p.height, ph, oy, h);
    using Px = std::array<float, 4>;
    std::vector<Px> mid(std::size_t{p.height} * w);  // premultiplied
    std::vector<char> need(p.height, 0);
    for (const Tap& t : ty)
        for (std::size_t k = 0; k < t.w.size(); ++k) need[static_cast<std::size_t>(t.first) + k] = 1;
    for (unsigned y = 0; y < p.height; ++y) {
        if (!need[y])
            continue;
        const std::uint32_t* row = &p.px[std::size_t{y} * p.width];
        for (unsigned x = 0; x < w; ++x) {
            Px s{};
            for (std::size_t k = 0; k < tx[x].w.size(); ++k) {
                const std::uint32_t c = row[static_cast<std::size_t>(tx[x].first) + k];
                const float a = tx[x].w[k] * static_cast<float>(c >> 24);
                s[0] += a * static_cast<float>(c & 255);
                s[1] += a * static_cast<float>(c >> 8 & 255);
                s[2] += a * static_cast<float>(c >> 16 & 255);
                s[3] += a;
            }
            mid[std::size_t{y} * w + x] = s;
        }
    }
    Picture out{w, h, std::vector<std::uint32_t>(std::size_t{w} * h, 0)};
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            Px s{};
            for (std::size_t k = 0; k < ty[y].w.size(); ++k) {
                const Px& m = mid[(static_cast<std::size_t>(ty[y].first) + k) * w + x];
                for (int c = 0; c < 4; ++c) s[c] += ty[y].w[k] * m[c];
            }
            if (s[3] < 0.5f)
                continue;
            std::uint32_t v = static_cast<std::uint32_t>(std::min(255.0f, s[3] + 0.5f)) << 24;
            for (int c = 0; c < 3; ++c)
                v |= static_cast<std::uint32_t>(std::clamp(s[c] / s[3] + 0.5f, 0.0f, 255.0f)) << (8 * c);
            out.px[std::size_t{y} * w + x] = v;
        }
    return out;
}

#ifdef _WIN32
using Microsoft::WRL::ComPtr;

bool wic_frame(IWICImagingFactory* f, IWICBitmapDecoder* dec, Picture& out, std::string* error, unsigned max_side) {
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) {
        *error = "the file holds no picture";
        return false;
    }
    WICBitmapTransformOptions turn = WICBitmapTransformRotate0;
    ComPtr<IWICMetadataQueryReader> meta;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&meta))) {
        for (const wchar_t* q : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(meta->GetMetadataByName(q, &v)) && v.vt == VT_UI2) {
                constexpr int r0 = WICBitmapTransformRotate0, r90 = WICBitmapTransformRotate90,
                              r180 = WICBitmapTransformRotate180, r270 = WICBitmapTransformRotate270,
                              fh = WICBitmapTransformFlipHorizontal, fv = WICBitmapTransformFlipVertical;
                constexpr int by[9] = {r0, r0, fh, r180, fv, r270 | fh, r90, r90 | fh, r270};
                if (v.uiVal <= 8)
                    turn = static_cast<WICBitmapTransformOptions>(by[v.uiVal]);
                PropVariantClear(&v);
                break;
            }
            PropVariantClear(&v);
        }
    }
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    if (!w || !h) {
        *error = "the picture is empty";
        return false;
    }
    // Converted before anything is scaled or turned: a palette's numbers cannot be averaged.
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(f->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom))) {
        *error = "its colours cannot be read";
        return false;
    }
    ComPtr<IWICBitmapSource> src = conv;
    if (const UINT m = std::max(w, h); m > max_side) {
        const UINT sw = std::max<UINT>(1, static_cast<UINT>(std::uint64_t{w} * max_side / m)),
                   sh = std::max<UINT>(1, static_cast<UINT>(std::uint64_t{h} * max_side / m));
        ComPtr<IWICBitmapScaler> sc;
        if (SUCCEEDED(f->CreateBitmapScaler(&sc)) &&
            SUCCEEDED(sc->Initialize(src.Get(), sw, sh, WICBitmapInterpolationModeFant)))
            src = sc, w = sw, h = sh;
    }
    // Pixels first, then the turn: the flip-rotator asks its source for single columns.
    ComPtr<IWICBitmap> flat;
    ComPtr<IWICBitmapFlipRotator> rot;
    if (turn != WICBitmapTransformRotate0 &&
        SUCCEEDED(f->CreateBitmapFromSource(src.Get(), WICBitmapCacheOnLoad, &flat)) &&
        SUCCEEDED(f->CreateBitmapFlipRotator(&rot)) && SUCCEEDED(rot->Initialize(flat.Get(), turn))) {
        src = rot;
        src->GetSize(&w, &h);
    }
    // The scaler answers in a channel order of its own (seen: BGRA for RGBA), so once more at the end.
    ComPtr<IWICFormatConverter> last;
    if (FAILED(f->CreateFormatConverter(&last)) ||
        FAILED(last->Initialize(src.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom))) {
        *error = "its colours cannot be read";
        return false;
    }
    src = last;
    if (std::uint64_t{w} * h > (std::uint64_t{1} << 28)) {
        *error = "it is too large";
        return false;
    }
    Picture p{w, h, std::vector<std::uint32_t>(std::size_t{w} * h)};
    if (FAILED(src->CopyPixels(nullptr, w * 4, static_cast<UINT>(p.px.size() * 4), reinterpret_cast<BYTE*>(p.px.data())))) {
        *error = "the file is damaged";
        return false;
    }
    out = std::move(p);
    return true;
}

bool wic_load(const std::uint8_t* data, std::size_t size, Picture& out, std::string* error, unsigned max_side) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> f;
        ComPtr<IWICStream> s;
        ComPtr<IWICBitmapDecoder> dec;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) ||
            FAILED(f->CreateStream(&s)) ||
            FAILED(s->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size))))
            *error = "Windows' picture reader did not start";
        else if (FAILED(f->CreateDecoderFromStream(s.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec)))
            *error = "it is not a picture Windows can read";
        else
            ok = wic_frame(f.Get(), dec.Get(), out, error, max_side);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    return ok;
}
#else
// The Exif orientation (1 to 8) of a JPEG file: phones store the picture lying and say how to turn it. 1 if none.
int jpeg_turn(const std::uint8_t* d, std::size_t n) {
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8)
        return 1;
    for (std::size_t at = 2; at + 4 <= n && d[at] == 0xFF && d[at + 1] != 0xDA;) {
        const std::size_t len = std::size_t{d[at + 2]} << 8 | d[at + 3];
        if (len < 2 || at + 2 + len > n)
            return 1;
        if (d[at + 1] == 0xE1 && len >= 16 && std::memcmp(d + at + 4, "Exif\0\0", 6) == 0) {
            const std::uint8_t* t = d + at + 10;
            const std::size_t m = len - 8;
            const bool big = t[0] == 'M';
            const auto u16 = [&](std::size_t o) -> std::size_t {
                return o + 2 > m ? 0 : big ? std::size_t{t[o]} << 8 | t[o + 1] : std::size_t{t[o + 1]} << 8 | t[o];
            };
            const std::size_t ifd = big ? u16(4) << 16 | u16(6) : u16(6) << 16 | u16(4);
            if (ifd >= m)
                return 1;
            for (std::size_t i = 0, count = u16(ifd); i < count && ifd + 14 + 12 * i <= m; ++i)
                if (const std::size_t e = ifd + 2 + 12 * i; u16(e) == 274) {
                    const std::size_t v = u16(e + 8);
                    return v >= 1 && v <= 8 ? static_cast<int>(v) : 1;
                }
            return 1;
        }
        at += 2 + len;
    }
    return 1;
}

Picture turned(const Picture& p, int turn) {
    if (turn <= 1)
        return p;
    const unsigned w = p.width, h = p.height;
    Picture o{turn >= 5 ? h : w, turn >= 5 ? w : h, std::vector<std::uint32_t>(p.px.size())};
    for (unsigned y = 0; y < o.height; ++y)
        for (unsigned x = 0; x < o.width; ++x) {
            unsigned sx = turn >= 5 ? y : x, sy = turn >= 5 ? x : y;
            if (turn == 2 || turn == 3 || turn == 7 || turn == 8)
                sx = w - 1 - sx;
            if (turn == 3 || turn == 4 || turn == 6 || turn == 7)
                sy = h - 1 - sy;
            o.px[std::size_t{y} * o.width + x] = p.px[std::size_t{sy} * w + sx];
        }
    return o;
}

// Without Windows' reader: PNG by our own, JPEG, BMP and GIF (its first picture) by stb_image.
bool plain_load(const std::uint8_t* data, std::size_t size, Picture& out, std::string* error) {
    constexpr std::uint8_t kPng[4] = {0x89, 'P', 'N', 'G'};
    if (size >= 4 && std::memcmp(data, kPng, 4) == 0) {
        dream::render::png::Image img;
        if (!dream::render::png::decode(data, size, img, error))
            return false;
        out = {img.width, img.height, std::move(img.pixels)};
        return true;
    }
    int w = 0, h = 0, channels = 0;
    const int n = static_cast<int>(size);  // load_picture() stops at 256 MB
    if (!stbi_info_from_memory(data, n, &w, &h, &channels)) {
        *error = "it is not a PNG, JPEG, BMP or GIF picture";
        return false;
    }
    if (std::uint64_t{static_cast<unsigned>(w)} * static_cast<unsigned>(h) > (std::uint64_t{1} << 28)) {
        *error = "it is too large";
        return false;
    }
    stbi_uc* px = stbi_load_from_memory(data, n, &w, &h, &channels, 4);
    if (!px) {
        *error = "the file is damaged";
        return false;
    }
    Picture p{static_cast<unsigned>(w), static_cast<unsigned>(h), {}};
    p.px.resize(std::size_t{p.width} * p.height);
    std::memcpy(p.px.data(), px, p.px.size() * 4);
    stbi_image_free(px);
    out = turned(p, jpeg_turn(data, size));
    return true;
}
#endif

bool decode(const std::uint8_t* data, std::size_t size, Picture& out, std::string* error, unsigned max_side) {
#ifdef _WIN32
    return wic_load(data, size, out, error, max_side);
#else
    if (!plain_load(data, size, out, error))
        return false;
    if (const unsigned m = std::max(out.width, out.height); m > max_side) {
        const float k = static_cast<float>(max_side) / static_cast<float>(m);
        const unsigned w = std::max(1u, static_cast<unsigned>(out.width * k)),
                       h = std::max(1u, static_cast<unsigned>(out.height * k));
        out = resample(out, static_cast<float>(w), static_cast<float>(h), 0, 0, w, h);
    }
    return true;
#endif
}

}  // namespace

bool load_picture(const std::filesystem::path& path, Picture& out, std::string* error, unsigned max_side) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        *error = "it is a folder";
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (!ec && size > (std::uintmax_t{256} << 20)) {
        *error = "the file is larger than 256 MB";
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> d(ec ? 0 : static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
    if (!in || d.empty()) {
        *error = "the file cannot be read";
        return false;
    }
    return decode(d.data(), d.size(), out, error, max_side);
}

bool decode_picture(const std::uint8_t* data, std::size_t size, Picture& out, std::string* error) {
    return decode(data, size, out, error, 4096);
}

void cut_background(Picture& p, int tolerance) {
    if (p.empty())
        return;
    const unsigned w = p.width, h = p.height;
    const auto apart = [](std::uint32_t a, std::uint32_t b) {
        int d = 0;
        for (int s = 0; s < 24; s += 8) d = std::max(d, std::abs(static_cast<int>(a >> s & 255) - static_cast<int>(b >> s & 255)));
        return d;
    };
    // The corner most like the other three.
    const std::uint32_t c[4] = {p.px[0], p.px[w - 1], p.px[std::size_t{w} * (h - 1)], p.px[std::size_t{w} * h - 1]};
    int best = 1 << 30;
    std::uint32_t back = c[0];
    for (int i = 0; i < 4; ++i) {
        if (c[i] >> 24 < 128)
            continue;
        int d = 0;
        for (std::uint32_t o : c) d += std::min(apart(c[i], o), 64);
        if (d < best)
            best = d, back = c[i];
    }
    std::vector<char> seen(p.px.size(), 0);
    std::vector<std::uint32_t> todo;
    const auto visit = [&](unsigned x, unsigned y) {
        const std::size_t i = std::size_t{y} * w + x;
        if (seen[i])
            return;
        seen[i] = 1;
        if (p.px[i] >> 24 >= 128 && apart(p.px[i], back) > tolerance)
            return;
        p.px[i] &= 0xFFFFFFu;
        todo.push_back(static_cast<std::uint32_t>(i));
    };
    for (unsigned x = 0; x < w; ++x) visit(x, 0), visit(x, h - 1);
    for (unsigned y = 0; y < h; ++y) visit(0, y), visit(w - 1, y);
    while (!todo.empty()) {
        const unsigned x = todo.back() % w, y = todo.back() / w;
        todo.pop_back();
        if (x) visit(x - 1, y);
        if (y) visit(x, y - 1);
        if (x + 1 < w) visit(x + 1, y);
        if (y + 1 < h) visit(x, y + 1);
    }
}

void placed_size(const Picture& p, const Placement& at, unsigned w, unsigned h, float& pw, float& ph) {
    const float kx = static_cast<float>(w) / static_cast<float>(std::max(1u, p.width)),
                ky = static_cast<float>(h) / static_cast<float>(std::max(1u, p.height)),
                z = static_cast<float>(at.zoom) / 100.0f;
    const float k = at.fit == Placement::Fit::Fill ? std::max(kx, ky) : std::min(kx, ky);
    const bool stretch = at.fit == Placement::Fit::Stretch;
    pw = std::max(1.0f, static_cast<float>(p.width) * (stretch ? kx : k) * z);
    ph = std::max(1.0f, static_cast<float>(p.height) * (stretch ? ky : k) * z);
}

Picture place(const Picture& p, const Placement& at, unsigned w, unsigned h) {
    if (p.empty())
        return {w, h, std::vector<std::uint32_t>(std::size_t{w} * h, 0)};
    float pw = 0, ph = 0;
    placed_size(p, at, w, h, pw, ph);
    const float room_x = (static_cast<float>(w) - pw) * 0.5f, room_y = (static_cast<float>(h) - ph) * 0.5f;
    return resample(p, pw, ph, room_x + std::fabs(room_x) * at.x / 100.0f,
                    room_y + std::fabs(room_y) * at.y / 100.0f, w, h);
}

void fill_hidden(Picture& p) {
    const std::size_t n = p.px.size();
    std::vector<int> dist(n, -1);
    std::vector<std::size_t> todo;
    std::array<double, 3> mean{};
    for (std::size_t i = 0; i < n; ++i)
        if (p.px[i] >> 24 >= 128) {
            dist[i] = 0;
            todo.push_back(i);
            for (int c = 0; c < 3; ++c) mean[c] += p.px[i] >> (8 * c) & 255;
        }
    if (todo.empty()) {
        std::fill(p.px.begin(), p.px.end(), 0u);
        return;
    }
    for (double& m : mean) m /= static_cast<double>(todo.size());
    const std::size_t w = p.width;
    for (std::size_t at = 0; at < todo.size(); ++at) {
        const std::size_t i = todo[at], x = i % w;
        const auto spread = [&](std::size_t j) {
            if (dist[j] >= 0)
                return;
            dist[j] = dist[i] + 1;
            p.px[j] = p.px[i] & 0xFFFFFFu;
            todo.push_back(j);
        };
        if (x) spread(i - 1);
        if (x + 1 < w) spread(i + 1);
        if (i >= w) spread(i - w);
        if (i + w < n) spread(i + w);
    }
    // Away from the edge it runs into one even colour, which costs the JPEG next to nothing.
    for (std::size_t i = 0; i < n; ++i)
        if (dist[i] > 0) {
            const double k = std::min(1.0, dist[i] / 12.0);
            std::uint32_t v = 0;
            for (int c = 0; c < 3; ++c)
                v |= static_cast<std::uint32_t>((p.px[i] >> (8 * c) & 255) * (1.0 - k) + mean[c] * k + 0.5) << (8 * c);
            p.px[i] = v;
        }
}

// ---- JPEG (ITU T.81, the tables of its Annex K) -------------------------------------------------

namespace {

constexpr std::uint8_t kZig[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                                   12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                   35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                                   58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
constexpr std::uint8_t kLuma[64] = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
                                    14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                                    18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
                                    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
constexpr std::uint8_t kChroma[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
                                      24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                                      99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                                      99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
constexpr std::uint8_t kDcBits[2][16] = {{0, 1, 5, 1, 1, 1, 1, 1, 1}, {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1}};
constexpr std::uint8_t kDcVals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr std::uint8_t kAcBits[2][16] = {{0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D},
                                         {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77}};
constexpr std::uint8_t kAcVals[2][162] = {
    {0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71,
     0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72,
     0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37,
     0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
     0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x83,
     0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3,
     0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3,
     0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
     0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA},
    {0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22,
     0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15, 0x62, 0x72, 0xD1,
     0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x35, 0x36,
     0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
     0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
     0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A,
     0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA,
     0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA,
     0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA}};

struct Code {
    std::uint16_t code = 0;
    std::uint8_t len = 0;
};
using Codes = std::array<Code, 256>;

Codes codes(const std::uint8_t* bits, const std::uint8_t* vals) {
    Codes t{};
    unsigned c = 0, k = 0;
    for (std::uint8_t len = 1; len <= 16; ++len, c <<= 1)
        for (unsigned i = 0; i < bits[len - 1]; ++i) t[vals[k++]] = {static_cast<std::uint16_t>(c++), len};
    return t;
}

struct BitWriter {
    std::vector<std::uint8_t>& out;
    std::uint32_t acc = 0;
    int n = 0;
    void put(unsigned v, int len) {
        acc = acc << len | (v & ((1u << len) - 1));
        for (n += len; n >= 8; n -= 8) {
            const auto b = static_cast<std::uint8_t>(acc >> (n - 8));
            out.push_back(b);
            if (b == 0xFF)
                out.push_back(0);
        }
    }
    void put(Code c) { put(c.code, c.len); }
};

void block(BitWriter& bw, const float* s, const std::uint8_t* q, int& dc, const Codes& hd, const Codes& ha) {
    static const auto cosines = [] {
        std::array<std::array<float, 8>, 8> c{};
        for (int u = 0; u < 8; ++u)
            for (int x = 0; x < 8; ++x)
                c[u][x] = static_cast<float>((u ? 0.5 : 0.35355339059327373) * std::cos((2 * x + 1) * u * 3.14159265358979 / 16));
        return c;
    }();
    float t[64], f[64];
    for (int y = 0; y < 8; ++y)
        for (int u = 0; u < 8; ++u) {
            float v = 0;
            for (int x = 0; x < 8; ++x) v += s[y * 8 + x] * cosines[u][x];
            t[y * 8 + u] = v;
        }
    for (int v = 0; v < 8; ++v)
        for (int u = 0; u < 8; ++u) {
            float a = 0;
            for (int y = 0; y < 8; ++y) a += t[y * 8 + u] * cosines[v][y];
            f[v * 8 + u] = a;
        }
    int z[64];
    for (int i = 0; i < 64; ++i) z[i] = static_cast<int>(std::lround(f[kZig[i]] / static_cast<float>(q[kZig[i]])));
    for (int i = 1; i < 64; ++i) z[i] = std::clamp(z[i], -1023, 1023);
    const auto size = [](int v) {
        int n = 0;
        for (v = std::abs(v); v; v >>= 1) ++n;
        return n;
    };
    const auto value = [&](int v, int n) {
        if (n)
            bw.put(static_cast<unsigned>(v < 0 ? v - 1 : v), n);
    };
    const int d = z[0] - dc, dn = size(d);
    dc = z[0];
    bw.put(hd[static_cast<std::size_t>(dn)]);
    value(d, dn);
    int run = 0;
    for (int i = 1; i < 64; ++i) {
        if (!z[i]) {
            ++run;
            continue;
        }
        for (; run > 15; run -= 16) bw.put(ha[0xF0]);
        const int n = size(z[i]);
        bw.put(ha[static_cast<std::size_t>(run << 4 | n)]);
        value(z[i], n);
        run = 0;
    }
    if (run)
        bw.put(ha[0]);
}

}  // namespace

std::vector<std::uint8_t> encode_jpeg(const Picture& p, int quality) {
    quality = std::clamp(quality, 1, 100);
    const int k = quality < 50 ? 5000 / quality : 200 - 2 * quality;
    std::uint8_t q[2][64];
    for (int i = 0; i < 64; ++i) {
        q[0][i] = static_cast<std::uint8_t>(std::clamp((kLuma[i] * k + 50) / 100, 1, 255));
        q[1][i] = static_cast<std::uint8_t>(std::clamp((kChroma[i] * k + 50) / 100, 1, 255));
    }
    std::vector<std::uint8_t> out{0xFF, 0xD8, 0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    const auto add = [&](std::initializer_list<unsigned> v) { for (unsigned b : v) out.push_back(static_cast<std::uint8_t>(b)); };
    for (unsigned t = 0; t < 2; ++t) {
        add({0xFF, 0xDB, 0, 67, t});
        for (std::uint8_t z : kZig) out.push_back(q[t][z]);
    }
    add({0xFF, 0xC0, 0, 17, 8, p.height >> 8, p.height & 255, p.width >> 8, p.width & 255, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1});
    Codes hd[2], ha[2];
    for (unsigned t = 0; t < 2; ++t) {
        add({0xFF, 0xC4, 0, 31, t});
        out.insert(out.end(), kDcBits[t], kDcBits[t] + 16);
        out.insert(out.end(), kDcVals, kDcVals + 12);
        add({0xFF, 0xC4, 0, 181, 0x10 | t});
        out.insert(out.end(), kAcBits[t], kAcBits[t] + 16);
        out.insert(out.end(), kAcVals[t], kAcVals[t] + 162);
        hd[t] = codes(kDcBits[t], kDcVals);
        ha[t] = codes(kAcBits[t], kAcVals[t]);
    }
    add({0xFF, 0xDA, 0, 12, 3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0});
    BitWriter bw{out};
    int dc[3] = {};
    for (unsigned my = 0; my < p.height; my += 16)
        for (unsigned mx = 0; mx < p.width; mx += 16) {
            float y[4][64], cb[64] = {}, cr[64] = {};
            for (unsigned j = 0; j < 16; ++j)
                for (unsigned i = 0; i < 16; ++i) {
                    const std::uint32_t c = p.px[std::size_t{std::min(my + j, p.height - 1)} * p.width + std::min(mx + i, p.width - 1)];
                    const float r = static_cast<float>(c & 255), g = static_cast<float>(c >> 8 & 255), b = static_cast<float>(c >> 16 & 255);
                    y[(j / 8) * 2 + i / 8][(j % 8) * 8 + i % 8] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
                    cb[(j / 2) * 8 + i / 2] += (-0.168736f * r - 0.331264f * g + 0.5f * b) * 0.25f;
                    cr[(j / 2) * 8 + i / 2] += (0.5f * r - 0.418688f * g - 0.081312f * b) * 0.25f;
                }
            for (auto& s : y) block(bw, s, q[0], dc[0], hd[0], ha[0]);
            block(bw, cb, q[1], dc[1], hd[1], ha[1]);
            block(bw, cr, q[1], dc[2], hd[1], ha[1]);
        }
    if (bw.n)
        bw.put(0x7F, 8 - bw.n);
    add({0xFF, 0xD9});
    return out;
}

}  // namespace dreamcomp
