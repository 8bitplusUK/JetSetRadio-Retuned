// Pictures into graffiti files. The game reads three fixed names (what its own editor saves, one per
// size) and, as "DL", every file whose name starts JETSET___S / L / X: the graffiti that used to be
// downloaded from the Internet. Imports use the second kind. Layout: GAME-INTERNALS "The player's own
// graffiti", read out of files the game wrote and checked by the game reading these.
#include "graffiti.h"

#include <algorithm>
#include <cstring>

using dreamcomp::CardImage;
using dreamcomp::Picture;
using dreamcomp::PictureImport;

namespace {

struct Kind {
    const char* prefix;    // JETSET___S01 ...
    const char* own;       // the editor's file
    const char *title, *text;  // the header's, padded with spaces
    unsigned width, height, most;  // most: the largest file, in blocks
};
constexpr Kind kKinds[3] = {
    {"JETSET___S", "JETSET___SMA", "JET_GRAFFITI_S", "JETSETRADIO SMALL", 128, 128, 18},
    {"JETSET___L", "JETSET___LAR", "JET_GRAFFITI_L", "JETSETRADIO LARGE", 256, 128, 28},
    {"JETSET___X", "JETSET___XLA", "JET_GRAFFITI_X", "JETSETRADIO XLARGE", 512, 128, 48},
};
constexpr const char* kSystem = "JETSET___SYS";  // progress, 4 blocks
constexpr const char* kVmu = "JETSET____VM";     // the VMU's animation, 30 blocks
constexpr unsigned kMost = 25;                   // the game shows 26 squares per size after its own, one for the editor's
constexpr std::size_t kBody = 0x280;             // header, then one icon

void put16(std::uint8_t* p, unsigned v) { p[0] = static_cast<std::uint8_t>(v), p[1] = static_cast<std::uint8_t>(v >> 8); }
void put32(std::vector<std::uint8_t>& d, std::size_t v) {
    for (int s = 0; s < 32; s += 8) d.push_back(static_cast<std::uint8_t>(v >> s));
}
std::size_t get32(const std::vector<std::uint8_t>& d, std::size_t at) {
    return at + 4 > d.size() ? 0 : d[at] | d[at + 1] << 8 | d[at + 2] << 16 | static_cast<std::size_t>(d[at + 3]) << 24;
}

// The card and the game know ASCII only.
std::string plain(const std::string& s) {
    std::string out;
    for (unsigned char c : s)
        if (c >= 0x20 && c < 0x7F && out.size() < 24)
            out += static_cast<char>(c);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "Picture" : out;
}

// The icon: the picture itself, 32 x 32 in sixteen colours (a fixed set of greys and brights).
void icon(std::vector<std::uint8_t>& d, const Picture& p) {
    static constexpr std::uint16_t pal[16] = {0x0000, 0xF000, 0xF555, 0xFAAA, 0xFFFF, 0xFF00, 0xF0C0, 0xF04F,
                                              0xFFF0, 0xFF0F, 0xF0FF, 0xFF80, 0xF80F, 0xF842, 0xFFB9, 0xF064};
    for (int i = 0; i < 16; ++i) put16(&d[0x60 + 2 * static_cast<std::size_t>(i)], pal[i]);
    const Picture s = dreamcomp::place(p, {dreamcomp::Placement::Fit::Whole}, 32, 32);
    for (std::size_t i = 0; i < 1024; ++i) {
        unsigned best = 0;
        if (s.px[i] >> 24 >= 128) {
            int least = 1 << 30;
            for (unsigned k = 1; k < 16; ++k) {
                int sum = 0;
                for (int c = 0; c < 3; ++c) {  // the palette is ARGB, the picture ABGR
                    const int a = static_cast<int>(pal[k] >> (8 - 4 * c) & 15) * 17, b = static_cast<int>(s.px[i] >> (8 * c) & 255);
                    sum += (a - b) * (a - b);
                }
                if (sum < least)
                    least = sum, best = k;
            }
        }
        d[0x80 + i / 2] |= static_cast<std::uint8_t>(i % 2 ? best : best << 4);
    }
}

std::vector<std::uint8_t> make(unsigned size, const Picture& picture, const std::string& name) {
    const Kind& k = kKinds[size];
    std::vector<std::uint8_t> d(kBody, 0);
    std::memset(&d[0], ' ', 48);
    std::memcpy(&d[0], k.title, std::strlen(k.title));
    std::memcpy(&d[0x10], k.text, std::strlen(k.text));
    put16(&d[0x40], 1);  // icons
    put16(&d[0x42], 1);  // animation speed
    icon(d, picture);
    for (const std::string& s : {std::string("YOURS"), plain(name), std::string()}) {
        put32(d, s.size());
        d.insert(d.end(), s.begin(), s.end());
    }
    put32(d, picture.px.size() / 8);
    const std::size_t mask = d.size();
    d.resize(mask + picture.px.size() / 8, 0);
    for (std::size_t i = 0; i < picture.px.size(); ++i)
        if (picture.px[i] >> 24 >= 128)
            d[mask + i / 8] |= static_cast<std::uint8_t>(1u << (i % 8));
    Picture solid = picture;
    dreamcomp::fill_hidden(solid);
    // As good as fits the size's largest file.
    const std::size_t room = std::size_t{k.most} * CardImage::kBlock - d.size() - 4;
    std::vector<std::uint8_t> jpeg;
    for (int q = 84; q >= 8; q -= 4)
        if (jpeg = dreamcomp::encode_jpeg(solid, q); jpeg.size() <= room)
            break;
    put32(d, jpeg.size());
    d.insert(d.end(), jpeg.begin(), jpeg.end());
    const std::size_t data = (d.size() - kBody + 511) / 512 * 512;
    d.resize(kBody + data, 0);
    for (int s = 0; s < 4; ++s) d[0x48 + static_cast<std::size_t>(s)] = static_cast<std::uint8_t>(data >> (8 * s));
    put16(&d[0x46], CardImage::checksum(d.data(), d.size()));
    return d;
}

bool read(const std::vector<std::uint8_t>& d, const Kind& k, std::string& name, Picture& p) {
    std::size_t at = kBody;
    for (int i = 0; i < 3; ++i) {
        const std::size_t n = get32(d, at);
        if (at + 4 + n > d.size())
            return false;
        if (i == 1)
            name.assign(d.begin() + static_cast<std::ptrdiff_t>(at) + 4, d.begin() + static_cast<std::ptrdiff_t>(at + 4 + n));
        at += 4 + n;
    }
    const std::size_t mask = at + 4, n = std::size_t{k.width} * k.height / 8;
    if (get32(d, at) != n || mask + n + 4 > d.size())
        return false;
    const std::size_t len = get32(d, mask + n), j = mask + n + 4;
    if (len < 6 || len > d.size() - j)
        return false;
    std::vector<std::uint8_t> jpeg(d.begin() + static_cast<std::ptrdiff_t>(j), d.begin() + static_cast<std::ptrdiff_t>(j + len));
    // The game's own JPEGs give their comment two bytes too short a length.
    if (jpeg[2] == 0xFF && jpeg[3] == 0xFE && jpeg[4] == 0 && len > 42 && jpeg[4 + jpeg[5]] != 0xFF && jpeg[6 + jpeg[5]] == 0xFF)
        jpeg[5] = static_cast<std::uint8_t>(jpeg[5] + 2);
    std::string err;
    if (!dreamcomp::decode_picture(jpeg.data(), jpeg.size(), p, &err) || p.width != k.width || p.height != k.height)
        return false;
    for (std::size_t i = 0; i < p.px.size(); ++i)
        if (!(d[mask + i / 8] >> (i % 8) & 1))
            p.px[i] &= 0xFFFFFFu;
    return true;
}

bool imported(const std::string& file, const Kind& k) {
    return file.rfind(k.prefix, 0) == 0 && file != k.own && file != kSystem;
}

std::vector<PictureImport::Item> list(const CardImage& card) {
    std::vector<PictureImport::Item> out;
    for (unsigned s = 0; s < 3; ++s)
        for (const auto& f : card.files()) {
            const Kind& k = kKinds[s];
            const bool own = f.name == k.own;
            if (!own && !imported(f.name, k))
                continue;
            PictureImport::Item it{f.name, s, {}, f.blocks, {}, own};
            if (!read(card.read(f.name), k, it.name, it.picture)) {
                it.name = "Unreadable file";
                it.picture = {k.width, k.height, std::vector<std::uint32_t>(std::size_t{k.width} * k.height, 0)};
            }
            if (own)
                it.name = "Painted in the game";
            out.push_back(std::move(it));
        }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.own < b.own; });
    return out;
}

bool add(CardImage& card, unsigned size, const std::vector<std::uint8_t>& file, std::string* error) {
    const Kind& k = kKinds[size];
    const auto files = card.files();
    if (std::count_if(files.begin(), files.end(), [&](const auto& f) { return imported(f.name, k); }) >= kMost) {
        *error = "The game shows at most 25 of each size. Remove one first.";
        return false;
    }
    // Room for the game's own save comes first.
    const unsigned need = static_cast<unsigned>((file.size() + CardImage::kBlock - 1) / CardImage::kBlock),
                   keep = (card.has(kSystem) ? 0u : 4u) + (card.has(kVmu) ? 0u : 30u), room = card.free_blocks();
    if (need + keep > room) {
        *error = "The memory card is full: this graffiti needs " + std::to_string(need) + " blocks and " +
                 std::to_string(room > keep ? room - keep : 0) + " can be used. Remove a graffiti first, or choose a smaller size.";
        return false;
    }
    for (unsigned i = 1; i <= 99; ++i) {
        const std::string name = std::string(k.prefix) + static_cast<char>('0' + i / 10) + static_cast<char>('0' + i % 10);
        if (!card.has(name)) {
            if (card.add(name, file))
                return true;
            break;
        }
    }
    *error = "The memory card has no room for another file.";
    return false;
}

}  // namespace

const PictureImport& graffiti_import() {
    static const PictureImport p = [] {
        PictureImport i;
        i.label = "Graffiti";
        i.one = "graffiti";
        i.sizes = {{"Small", 128, 128}, {"Large", 256, 128}, {"Extra large", 512, 128}};
        i.saved = "In the garage, open Graffiti and choose the size: your picture is a yellow DL square after the "
                  "numbered ones.";
        i.list = &list;
        i.make = &make;
        i.add = &add;
        return i;
    }();
    return p;
}
