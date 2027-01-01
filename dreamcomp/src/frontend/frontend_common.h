// Pieces both frontend hosts share: UTF-8 file access for RmlUi and the fonts.
#pragma once

#include <RmlUi/Core.h>
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace dreamcomp::frontend {

inline std::string u8_path(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

// What a file dialog answered. SDL may call back on another thread; the main loop picks it up with take().
struct DialogResult {
    std::mutex m;
    bool ready = false;
    std::string path;  // empty: cancelled
    bool take(std::string& out) {
        std::lock_guard<std::mutex> lock(m);
        if (!ready)
            return false;
        ready = false;
        out = path;
        return true;
    }
};
inline void SDLCALL dialog_done(void* user, const char* const* files, int /*filter*/) {
    auto* r = static_cast<DialogResult*>(user);
    std::lock_guard<std::mutex> lock(r->m);
    r->ready = true;
    r->path = files && files[0] ? files[0] : "";
}

// Files that exist only in memory, by name ("mem-..."): pictures the launcher draws itself. Change
// one, then Rml::ReleaseTexture() its source so it is read again.
inline std::map<std::string, std::vector<std::uint8_t>>& memory_files() {
    static std::map<std::string, std::vector<std::uint8_t>> files;
    return files;
}

// Paths are UTF-8; on Windows fopen would read them as the ANSI code page.
class Utf8FileInterface final : public Rml::FileInterface {
    struct File {
        std::FILE* f = nullptr;
        std::vector<std::uint8_t> bytes;  // f == nullptr
        std::size_t at = 0;
    };
    static File* of(Rml::FileHandle h) { return reinterpret_cast<File*>(h); }

public:
    Rml::FileHandle Open(const Rml::String& path) override {
        const std::string name = path.substr(path.find_last_of("/\\") + 1);
        if (name.rfind("mem-", 0) == 0) {
            const auto it = memory_files().find(name);
            return it == memory_files().end() ? 0 : reinterpret_cast<Rml::FileHandle>(new File{nullptr, it->second, 0});
        }
#ifdef _WIN32
        std::FILE* f = _wfopen(std::filesystem::u8path(path).c_str(), L"rb");
#else
        std::FILE* f = std::fopen(path.c_str(), "rb");
#endif
        return f ? reinterpret_cast<Rml::FileHandle>(new File{f, {}, 0}) : 0;
    }
    void Close(Rml::FileHandle h) override {
        if (of(h)->f)
            std::fclose(of(h)->f);
        delete of(h);
    }
    size_t Read(void* buf, size_t size, Rml::FileHandle h) override {
        File& f = *of(h);
        if (f.f)
            return std::fread(buf, 1, size, f.f);
        const std::size_t n = size < f.bytes.size() - f.at ? size : f.bytes.size() - f.at;
        if (n)
            std::memcpy(buf, f.bytes.data() + f.at, n);
        f.at += n;
        return n;
    }
    bool Seek(Rml::FileHandle h, long offset, int origin) override {
        File& f = *of(h);
        if (f.f)
            return std::fseek(f.f, offset, origin) == 0;
        const long to = offset + (origin == SEEK_SET ? 0L : origin == SEEK_CUR ? static_cast<long>(f.at) : static_cast<long>(f.bytes.size()));
        if (to < 0 || to > static_cast<long>(f.bytes.size()))
            return false;
        f.at = static_cast<std::size_t>(to);
        return true;
    }
    size_t Tell(Rml::FileHandle h) override {
        return of(h)->f ? static_cast<size_t>(std::ftell(of(h)->f)) : of(h)->at;
    }
};

// Inter (regular / semibold / bold, registered under one family so font-weight works) and
// PromptFont, from <exe dir>/frontend/fonts. Call after Rml::Initialise().
inline bool load_fonts(const std::filesystem::path& exe_dir, std::string* error) {
    const auto fonts = exe_dir / "frontend" / "fonts";
    struct Face {
        const char* file;
        const char* family;
        Rml::Style::FontWeight weight;
    } faces[] = {{"Inter-Regular.ttf", "Inter", Rml::Style::FontWeight::Normal},
                 {"Inter-SemiBold.ttf", "Inter", Rml::Style::FontWeight(600)},
                 {"Inter-Bold.ttf", "Inter", Rml::Style::FontWeight::Bold},
                 {"promptfont.ttf", "promptfont", Rml::Style::FontWeight::Normal}};
    for (const auto& f : faces) {
        const auto g = (fonts / f.file).generic_u8string();
        const std::string path(reinterpret_cast<const char*>(g.data()), g.size());
        if (!Rml::LoadFontFace(path, f.family, Rml::Style::FontStyle::Normal, f.weight, false)) {
            *error = "cannot load font " + path;
            return false;
        }
    }
    // Any other .ttf / .otf a port puts in frontend/fonts (LAUNCHER_DIR/fonts), registered under
    // the family and weight the file itself names. A file that does not load is skipped.
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(fonts, ec)) {
        const auto name = entry.path().filename().string();
        const auto ext = entry.path().extension().string();
        if ((ext != ".ttf" && ext != ".otf") || name.rfind("Inter-", 0) == 0 ||
            name == "promptfont.ttf")
            continue;
        const auto g = entry.path().generic_u8string();
        Rml::LoadFontFace(std::string(reinterpret_cast<const char*>(g.data()), g.size()), false);
    }
    return true;
}

}  // namespace dreamcomp::frontend
