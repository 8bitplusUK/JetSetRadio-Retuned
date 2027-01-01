// Pictures into graffiti files. The game reads three fixed names (what its own editor saves, one per
// size) and, as "DL", every file whose name starts JETSET___S / L / X: the graffiti that used to be
// downloaded from the Internet. Imports use the second kind. Layout: GAME-INTERNALS "The player's own
// graffiti", read out of files the game wrote and checked by the game reading these.
#include "graffiti.h"

#include "dream/runtime/memory.h"
#include "dreamcomp/port.h"
#include "dreamcomp/settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <utility>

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

namespace {
constexpr std::uint32_t kFile = 0x8C800000u;     // the file the game has just read, from its first length on
constexpr std::uint32_t kSaved = 0x8CFC0000u;    // the scrambled save
constexpr std::uint32_t kSaveSize = 0x3F0u;      // with the eight random bytes it was scrambled with
constexpr std::uint32_t kNumbers = 0x8C10FED4u + 0x3E5u;  // the save's three numbers: small, large, extra large
constexpr std::uint32_t kPixels[3] = {0x8CFB0000u, 0x8CFA0000u, 0x8CF80000u};    // ARGB1555
constexpr std::uint32_t kFromCard[3] = {0x8C2C74D6u, 0x8C2C74D5u, 0x8C2C74D4u};  // 1: that picture is from the card
constexpr std::uint32_t kMask[3] = {4, 2, 1};
constexpr const char* kSetting = "card_graffiti";  // "SAVE=small,large,extra large;...", newest first
constexpr std::size_t kSaves = 16;

std::uint32_t fnv(std::uint32_t h, std::uint8_t b) { return (h ^ b) * 16777619u; }
std::uint32_t print_of(const std::vector<std::uint8_t>& d) {
    std::uint32_t h = 2166136261u;
    for (std::uint8_t b : d) h = fnv(h, b);
    return h ? h : 1;
}
std::string print_of_save(dream::Memory& m, std::uint32_t at) {
    std::uint32_t a = 2166136261u, b = 0x9E3779B9u;
    for (std::uint32_t i = 0; i < kSaveSize; ++i) a = fnv(a, m.read8(at + i)), b = fnv(b, m.read8(at + i));
    char s[24];
    std::snprintf(s, sizeof s, "%08x%08x", a, b);
    return s;
}

// Every graffiti file of a size on the cards in use, until `use` returns true.
template <class F>
bool each_file(unsigned size, F use) {
    for (const auto& path : dreamcomp::card_files()) {
        CardImage card;
        std::string error;
        if (!card.open(path, &error))
            continue;
        for (const auto& f : card.files())
            if (f.name == kKinds[size].own || imported(f.name, kKinds[size]))
                if (const auto d = card.read(f.name); d.size() > kBody && use(f.name, d))
                    return true;
    }
    return false;
}

std::vector<std::uint16_t> pixels(const std::vector<std::uint8_t>& file, unsigned size) {
    std::vector<std::uint16_t> out;
    std::string name;
    Picture p;
    if (read(file, kKinds[size], name, p))
        for (std::uint32_t v : p.px)
            out.push_back(static_cast<std::uint16_t>((v >> 24 ? 0x8000u : 0u) | (v >> 3 & 31) << 10 | (v >> 11 & 31) << 5 | (v >> 19 & 31)));
    return out;
}
}  // namespace

void CardGraffiti::chosen(dream::Memory& m, std::uint32_t mask) {
    for (unsigned k = 0; k < 3; ++k) {
        if (!(mask & kMask[k]))
            continue;
        now_[k] = wanted_[k] = 0;
        const bool found = each_file(k, [&](const std::string& name, const std::vector<std::uint8_t>& d) {
            // Up to the end of the JPEG: what follows is left over in both.
            std::size_t end = kBody;
            for (int i = 0; i < 5; ++i) end += 4 + get32(d, end);
            if (end > d.size())
                return false;
            for (std::size_t i = kBody; i < end; ++i)
                if (m.read8(kFile + static_cast<std::uint32_t>(i - kBody)) != d[i])
                    return false;
            now_[k] = print_of(d);
            std::printf("graffiti: %s chosen\n", name.c_str());
            if (std::getenv("JSR_GRAFFITI_LOG")) {  // our picture against the one the game made
                const auto px = pixels(d, k);
                std::size_t other = 0, shape = 0;
                int most = 0;
                for (std::size_t i = 0; i < px.size(); ++i) {
                    const unsigned a = px[i], b = m.read16(kPixels[k] + static_cast<std::uint32_t>(2 * i));
                    other += a != b, shape += (a ^ b) >> 15;
                    for (int s = 0; s < 15; s += 5) most = std::max(most, std::abs(static_cast<int>(a >> s & 31) - static_cast<int>(b >> s & 31)));
                }
                std::printf("graffiti: %zu of %zu pixels differ from the game's, by %d of 31 at most, %zu in the shape\n", other, px.size(), most, shape);
            }
            return true;
        });
        if (!found)
            std::printf("graffiti: the chosen one (size %u) is no file we know: not remembered\n", k);
    }
}

void CardGraffiti::saving(dream::Memory& m) {
    std::string mine;
    bool any = false;
    if (std::getenv("JSR_GRAFFITI_LOG"))
        for (unsigned k = 0; k < 3; ++k)
            std::printf("graffiti: saving, size %u: number %u, from the card %u, now %08x, wanted %08x\n", k, m.read8(kNumbers + k), m.read8(kFromCard[k]), now_[k], wanted_[k]);
    for (unsigned k = 0; k < 3; ++k) {
        // One that is still to be put in place counts too.
        const std::uint32_t f = m.read8(kNumbers + k) ? 0 : m.read8(kFromCard[k]) ? now_[k] : wanted_[k];
        char s[12];
        std::snprintf(s, sizeof s, "%s%x", k ? "," : "", f);
        mine += s, any |= f != 0;
    }
    const std::string key = print_of_save(m, kSaved) + "=", before = dreamcomp::settings().get(kSetting);
    std::string all = any ? key + mine : "", one;
    std::istringstream old(before);
    for (std::size_t n = any; n < kSaves && std::getline(old, one, ';');)
        if (!one.empty() && one.rfind(key, 0) != 0)
            all += (all.empty() ? "" : ";") + one, ++n;
    if (all == before)
        return;
    dreamcomp::settings().set(kSetting, all);
    // Only this into the file: what the command line set for one session stays out of it.
    dreamcomp::Settings file;
    file.load(dreamcomp::settings().file());
    file.set(kSetting, all);
    std::printf("graffiti: choice kept with the save%s\n", file.save() ? "" : ": the settings file cannot be written");
}

void CardGraffiti::loading(dream::Memory& m, std::uint32_t save) {
    wanted_ = {};
    const std::string key = print_of_save(m, save) + "=", all = dreamcomp::settings().get(kSetting);
    if (const auto at = all.find(key); at != std::string::npos)
        std::sscanf(all.c_str() + at + key.size(), "%x,%x,%x", &wanted_[0], &wanted_[1], &wanted_[2]);
}

std::uint32_t CardGraffiti::textures(dream::Memory& m, std::uint32_t mask) {
    if (std::getenv("JSR_GRAFFITI_LOG"))
        std::printf("graffiti: textures %u, wanted %08x %08x %08x, from the card %u%u%u\n", mask, wanted_[0], wanted_[1], wanted_[2], m.read8(kFromCard[0]), m.read8(kFromCard[1]), m.read8(kFromCard[2]));
    if (mask & 8)  // from the editor's own pictures
        return 0;
    std::uint32_t put = 0;
    for (unsigned k = 0; k < 3; ++k) {
        if (!(mask & kMask[k]) || !wanted_[k])
            continue;
        const std::uint32_t want = std::exchange(wanted_[k], 0);
        if (m.read8(kNumbers + k))
            continue;  // one of the game's has been chosen since
        const bool found = each_file(k, [&](const std::string& name, const std::vector<std::uint8_t>& d) {
            if (print_of(d) != want)
                return false;
            const auto px = pixels(d, k);
            if (px.empty())
                return false;
            for (std::size_t i = 0; i < px.size(); ++i) m.write16(kPixels[k] + static_cast<std::uint32_t>(2 * i), px[i]);
            m.write8(kFromCard[k], 1);
            now_[k] = want, put |= kMask[k];
            std::printf("graffiti: %s put back\n", name.c_str());
            return true;
        });
        if (!found)
            std::printf("graffiti: the one chosen before (size %u) is no longer on a card\n", k);
    }
    return put;
}
