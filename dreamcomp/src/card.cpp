#include "dreamcomp/card.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>

#include "dream/runtime/maple/maple.h"

namespace dreamcomp {

namespace {
constexpr std::size_t kFat = 254 * CardImage::kBlock, kRoot = 255 * CardImage::kBlock;
constexpr unsigned kDirTop = 253, kDirBottom = 241;  // thirteen blocks, first entry in 253
constexpr unsigned kFree = 0xFFFC, kEnd = 0xFFFA;
constexpr std::size_t kEntry = 32;

std::tm local_time() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return tm;
}
}  // namespace

bool CardImage::open(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec) {
        dream::maple::MemoryCard blank;
        blank.format();
        d_ = blank.image();
        return true;
    }
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> d(kSize + 1);
    in.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
    if (in.gcount() != static_cast<std::streamsize>(kSize)) {
        *error = "it is not a readable 128 KB memory card file";
        return false;
    }
    d.resize(kSize);
    if (std::any_of(d.begin() + kRoot, d.begin() + kRoot + 16, [](std::uint8_t b) { return b != 0x55; })) {
        *error = "it is not formatted";
        return false;
    }
    d_ = std::move(d);
    return true;
}

unsigned CardImage::fat(unsigned b) const { return d_[kFat + b * 2] | (d_[kFat + b * 2 + 1] << 8); }
void CardImage::set_fat(unsigned b, unsigned v) {
    d_[kFat + b * 2] = static_cast<std::uint8_t>(v);
    d_[kFat + b * 2 + 1] = static_cast<std::uint8_t>(v >> 8);
}

std::vector<unsigned> CardImage::chain(unsigned b) const {
    std::vector<unsigned> out;
    while (b != kEnd) {
        if (b >= kUserBlocks + 41 || out.size() >= 256)
            return {};
        out.push_back(b);
        b = fat(b);
    }
    return out;
}

std::size_t CardImage::entry(const std::string& name) const {
    if (d_.empty() || name.size() != 12)
        return 0;
    for (unsigned b = kDirTop; b >= kDirBottom; --b)
        for (std::size_t e = 0; e < kBlock; e += kEntry)
            if (const std::size_t o = b * kBlock + e; d_[o] && !std::memcmp(&d_[o + 4], name.data(), 12))
                return o;
    return 0;
}

std::vector<CardImage::File> CardImage::files() const {
    std::vector<File> out;
    if (!d_.empty())
        for (unsigned b = kDirTop; b >= kDirBottom; --b)
            for (std::size_t e = 0; e < kBlock; e += kEntry)
                if (const std::uint8_t* p = &d_[b * kBlock + e]; p[0])
                    out.push_back({std::string(reinterpret_cast<const char*>(p + 4), 12),
                                   static_cast<unsigned>(p[24] | (p[25] << 8))});
    return out;
}

bool CardImage::has(const std::string& name) const { return entry(name) != 0; }

std::vector<std::uint8_t> CardImage::read(const std::string& name) const {
    std::vector<std::uint8_t> out;
    if (const std::size_t o = entry(name))
        for (unsigned b : chain(d_[o + 2] | (d_[o + 3] << 8)))
            out.insert(out.end(), d_.begin() + b * kBlock, d_.begin() + (b + 1) * kBlock);
    return out;
}

unsigned CardImage::free_blocks() const {
    unsigned n = 0;
    if (!d_.empty())
        for (unsigned b = 0; b < kUserBlocks; ++b) n += fat(b) == kFree;
    return n;
}

bool CardImage::add(const std::string& name, const std::vector<std::uint8_t>& data) {
    const unsigned n = static_cast<unsigned>((data.size() + kBlock - 1) / kBlock);
    if (d_.empty() || name.size() != 12 || has(name) || n == 0 || n > free_blocks())
        return false;
    std::size_t slot = 0;
    for (unsigned b = kDirTop; b >= kDirBottom && !slot; --b)
        for (std::size_t e = 0; e < kBlock && !slot; e += kEntry)
            if (!d_[b * kBlock + e])
                slot = b * kBlock + e;
    if (!slot)
        return false;
    // Data files fill the card from the top down, as the console does.
    unsigned prev = kEnd, first = 0, done = 0;
    for (unsigned b = kUserBlocks; b-- > 0 && done < n;) {
        if (fat(b) != kFree)
            continue;
        std::uint8_t* to = &d_[b * kBlock];
        std::fill(to, to + kBlock, std::uint8_t{0});
        const std::size_t at = std::size_t{done} * kBlock;
        std::copy(data.begin() + at, data.begin() + std::min(data.size(), at + kBlock), to);
        set_fat(b, kEnd);
        if (done++ == 0)
            first = b;
        else
            set_fat(prev, b);
        prev = b;
    }
    const std::tm t = local_time();
    const auto bcd = [](int v) { return static_cast<std::uint8_t>((v / 10) << 4 | v % 10); };
    const int year = t.tm_year + 1900;
    std::uint8_t* p = &d_[slot];
    std::fill(p, p + kEntry, std::uint8_t{0});
    p[0] = 0x33;  // data
    p[2] = static_cast<std::uint8_t>(first);
    p[3] = static_cast<std::uint8_t>(first >> 8);
    std::memcpy(p + 4, name.data(), 12);
    const std::uint8_t stamp[8] = {bcd(year / 100), bcd(year % 100), bcd(t.tm_mon + 1), bcd(t.tm_mday),
                                   bcd(t.tm_hour),  bcd(t.tm_min),   bcd(t.tm_sec),
                                   bcd((t.tm_wday + 6) % 7)};
    std::copy(stamp, stamp + 8, p + 16);
    p[24] = static_cast<std::uint8_t>(n);
    p[25] = static_cast<std::uint8_t>(n >> 8);
    return true;
}

bool CardImage::remove(const std::string& name) {
    const std::size_t o = entry(name);
    if (!o)
        return false;
    for (unsigned b : chain(d_[o + 2] | (d_[o + 3] << 8))) set_fat(b, kFree);
    std::fill(d_.begin() + o, d_.begin() + o + kEntry, std::uint8_t{0});
    return true;
}

bool CardImage::write(const std::filesystem::path& path, const std::filesystem::path& backups,
                      std::string* error) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (d_.size() != kSize) {
        *error = "no card is loaded";
        return false;
    }
    fs::create_directories(path.parent_path(), ec);
    if (fs::exists(path, ec)) {
        fs::create_directories(backups, ec);
        const std::tm t = local_time();
        char stamp[32];
        std::strftime(stamp, sizeof stamp, "-%Y%m%d-%H%M%S.bin", &t);
        const std::string stem = path.stem().string();
        // Two changes within a second: the first copy, the older card, stays.
        fs::copy_file(path, backups / (stem + stamp), fs::copy_options::skip_existing, ec);
        if (ec) {
            *error = "the backup copy could not be written, so nothing was changed";
            return false;
        }
        std::vector<fs::path> old;
        for (const auto& e : fs::directory_iterator(backups, ec)) {
            const std::string f = e.path().filename().string();
            if (f.size() == stem.size() + 20 && f.rfind(stem + "-", 0) == 0)
                old.push_back(e.path());
        }
        std::sort(old.begin(), old.end());
        for (std::size_t i = 0; i + 10 < old.size(); ++i) fs::remove(old[i], ec);
    }
    fs::path tmp = path;
    tmp += ".new";
    {
        std::ofstream out(tmp, std::ios::binary);
        out.write(reinterpret_cast<const char*>(d_.data()), static_cast<std::streamsize>(kSize));
        out.close();
        if (!out) {
            fs::remove(tmp, ec);
            *error = "the card file could not be written";
            return false;
        }
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        *error = "the card file could not be replaced (is the game running?)";
        return false;
    }
    return true;
}

std::uint16_t CardImage::checksum(const std::uint8_t* data, std::size_t size) {
    unsigned n = 0;
    for (std::size_t i = 0; i < size; ++i) {
        n ^= static_cast<unsigned>(i == 0x46 || i == 0x47 ? 0 : data[i]) << 8;
        for (int k = 0; k < 8; ++k) n = (n & 0x8000 ? (n << 1) ^ 0x1021 : n << 1) & 0xFFFF;
    }
    return static_cast<std::uint16_t>(n);
}

}  // namespace dreamcomp
