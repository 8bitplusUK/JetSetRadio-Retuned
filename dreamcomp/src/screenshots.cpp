#include "dreamcomp/screenshots.h"

#include <mutex>
#include <set>
#include <cstdio>
#include <fstream>
#include <string_view>

#include <SDL3/SDL_filesystem.h>

namespace dreamcomp::screenshots {

std::filesystem::path default_folder(const std::string& title, const std::filesystem::path& settings_dir) {
    std::string name;
    for (const char c : title)
        if (static_cast<unsigned char>(c) >= 32 && std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos)
            name += c;
    while (!name.empty() && (name.back() == '.' || name.back() == ' '))
        name.pop_back();
    if (const char* pictures = SDL_GetUserFolder(SDL_FOLDER_PICTURES); pictures && *pictures)
        return std::filesystem::u8path(pictures) / std::filesystem::u8path(name.empty() ? "Dreamcast" : name);
    return settings_dir / "screenshots";
}

bool usable(const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (!std::filesystem::is_directory(folder, ec))
        return false;
    const auto probe = folder / ".dreamcomp-write-test";
    const bool ok = static_cast<bool>(std::ofstream(probe, std::ios::binary) << 'x');
    std::filesystem::remove(probe, ec);
    return ok;
}

std::filesystem::path new_file(const std::filesystem::path& folder, const std::string& kind, const std::tm& now) {
    char stem[96];
    std::snprintf(stem, sizeof stem, "%s %04d-%02d-%02d %02d.%02d.%02d", kind.c_str(), now.tm_year + 1900, now.tm_mon + 1,
                  now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);
    // Names given out before count as taken: such a picture may still be on its way to the disk.
    static std::mutex mutex;
    static std::set<std::filesystem::path> given;
    const std::lock_guard<std::mutex> lock(mutex);
    std::error_code ec;
    auto file = folder / (std::string(stem) + ".png");
    for (int n = 2; (given.contains(file) || std::filesystem::exists(file, ec)) && n < 1000; ++n)
        file = folder / (std::string(stem) + " (" + std::to_string(n) + ").png");
    given.insert(file);
    return file;
}

}  // namespace dreamcomp::screenshots
