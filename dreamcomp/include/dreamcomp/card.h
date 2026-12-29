// The files on a memory card image (128 KB, the format the engine's --vmu reads and writes), for
// tools that run while the game does not: the game keeps the whole card in memory and writes it
// back, so a card changed under a running game loses the change. Layout: engine
// maple.cpp MemoryCard::format() and docs/vmu-creation-study.md.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dreamcomp {

class CardImage {
public:
    static constexpr std::size_t kBlock = 512, kSize = 256 * kBlock;
    static constexpr unsigned kUserBlocks = 200;  // what a player can use

    struct File {
        std::string name;     // 12 characters
        unsigned blocks = 0;  // as the directory says
    };

    // Reads the image. A missing file gives an empty formatted card; anything that is not a
    // formatted card is refused.
    bool open(const std::filesystem::path& path, std::string* error);
    std::vector<File> files() const;
    bool has(const std::string& name) const;
    // The file's bytes, whole blocks. Empty: no such file, or its chain is broken.
    std::vector<std::uint8_t> read(const std::string& name) const;
    unsigned free_blocks() const;
    // Adds a data file. False (card unchanged): the name is taken or not 12 characters, no room.
    bool add(const std::string& name, const std::vector<std::uint8_t>& data);
    bool remove(const std::string& name);
    // Writes to `path` through a temporary file, so a failure leaves the old card. The card it
    // replaces is first copied into `backups` (the newest ten stay).
    bool write(const std::filesystem::path& path, const std::filesystem::path& backups,
               std::string* error) const;

    // The checksum in a file header (bytes 0x46, 0x47 count as zero): CRC-16, polynomial 0x1021.
    static std::uint16_t checksum(const std::uint8_t* data, std::size_t size);

private:
    std::vector<std::uint8_t> d_;
    std::size_t entry(const std::string& name) const;  // offset of the directory entry, 0: none
    std::vector<unsigned> chain(unsigned first) const;  // empty: broken
    unsigned fat(unsigned block) const;
    void set_fat(unsigned block, unsigned v);
};

}  // namespace dreamcomp
