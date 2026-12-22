// Internet settings in the flash's user partition, as Dreamcast network titles look for them before
// they use the modem or the Broadband Adapter ("no (or illegal) ISP information found" otherwise).
// Port of Flycast's add_isp_to_nvmem (core/hw/flashrom/nvmem.cpp, flyinghead, GPL-2.0 or later;
// commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b): the same blocks with the same contents. The
// BBA block leaves addresses at zero, which means DHCP.
#include "dream/runtime/net/isp_flash.h"

#include <cstring>

namespace dream::net {

namespace {

constexpr unsigned kUser = hle::Flash::User;
constexpr std::uint32_t kInet = 0x80, kIsp1 = 0xC0, kIsp2 = 0xC6, kBba = 0xE0;

// Flycast's 64-byte structures; write_block takes the 60 bytes between block id and crc.
struct Isp1 {
    std::uint16_t block_id;
    std::uint8_t unknown[4];
    char sega[4];
    char username[28];
    char password[16];
    char phone[8];
    std::uint16_t crc;
};
static_assert(sizeof(Isp1) == 64);

struct Isp2 {
    std::uint16_t block_id;
    char sega[4];
    char username[28];
    char password[16];
    char phone[12];
    std::uint16_t crc;
};
static_assert(sizeof(Isp2) == 64);

#pragma pack(push, 1)
struct BbaBlock {
    std::uint16_t block_id;
    char sega[4];
    std::uint32_t unk1;
    std::uint32_t ip;
    std::uint32_t netmask;
    std::uint32_t broadcast;
    std::uint32_t dns1;
    std::uint32_t dns2;
    std::uint32_t gateway;
    char unk2[28];
    std::uint16_t crc;
};
#pragma pack(pop)
static_assert(sizeof(BbaBlock) == 64);

template <typename T>
bool put(hle::Flash& f, std::uint32_t id, const T& block) {
    return f.write_block(kUser, id, reinterpret_cast<const std::uint8_t*>(&block) + 2);
}
bool put_raw(hle::Flash& f, std::uint32_t id, const std::uint8_t (&block)[64]) {
    return f.write_block(kUser, id, block + 2);
}
template <typename T>
bool get(const hle::Flash& f, std::uint32_t id, T& block) {
    std::memset(&block, 0, sizeof block);
    return f.read_block(kUser, id, reinterpret_cast<std::uint8_t*>(&block) + 2);
}

void copy_name(char* dst, std::size_t n, const char* name, const char* fallback) {
    std::memset(dst, 0, n);
    std::strncpy(dst, (name && *name) ? name : fallback, n - 1);
}

}  // namespace

bool add_isp_settings(hle::Flash& flash, const char* username) {
    bool ok = true;
    std::uint8_t block[64];
    std::uint8_t probe[60];
    if (!flash.read_block(kUser, kInet, probe)) {
        std::memset(block, 0, sizeof block);
        std::strcpy(reinterpret_cast<char*>(block) + 2, "PWBrowser");
        block[12] = 0x1c;
        ok &= put_raw(flash, kInet, block);

        std::memset(block, 0, sizeof block);
        ok &= put_raw(flash, kInet + 1, block);
        std::strcpy(reinterpret_cast<char*>(block) + 32, "AT&F");
        ok &= put_raw(flash, kInet + 2, block);
        std::memset(block, 0, sizeof block);
        ok &= put_raw(flash, kInet + 3, block);
        std::memset(block + 27, 0xFF, sizeof block - 27);
        block[10] = 1;
        block[14] = 1;
        block[16] = 1;
        block[19] = 6;
        block[26] = 5;
        ok &= put_raw(flash, kInet + 4, block);
        std::memset(block, 0xFF, sizeof block);
        for (std::uint32_t i = kInet + 5; i <= 0xBF; i++) ok &= put_raw(flash, i, block);

        Isp1 isp1{};
        isp1.unknown[3] = 1;
        std::memcpy(isp1.sega, "SEGA", 4);
        copy_name(isp1.username, sizeof isp1.username, username, "flycast1");
        std::strcpy(isp1.password, "password");
        std::strcpy(isp1.phone, "1234567");
        ok &= put(flash, kIsp1, isp1);

        std::memset(block, 0, sizeof block);
        ok &= put_raw(flash, kIsp1 + 1, block);
        ok &= put_raw(flash, kIsp1 + 2, block);
        std::strcpy(reinterpret_cast<char*>(block) + 2, "flycast@gmail.com");
        ok &= put_raw(flash, kIsp1 + 3, block);
        std::memset(block, 0, sizeof block);
        ok &= put_raw(flash, kIsp1 + 4, block);
        block[60] = 1;
        ok &= put_raw(flash, kIsp1 + 5, block);

        Isp2 isp2{};
        std::memcpy(isp2.sega, "SEGA", 4);
        copy_name(isp2.username, sizeof isp2.username, username, "flycast2");
        std::strcpy(isp2.password, "password");
        std::strcpy(isp2.phone, "1234567");
        ok &= put(flash, kIsp2, isp2);
        std::memset(block, 0, sizeof block);
        for (std::uint32_t i = kIsp2 + 1; i <= 0xEA; i++) {
            block[56] = (i == 0xCB) ? 1 : 0;
            ok &= put_raw(flash, i, block);
        }
    } else if (username && *username) {
        Isp1 isp1{};
        get(flash, kIsp1, isp1);
        copy_name(isp1.username, sizeof isp1.username, username, "flycast1");
        ok &= put(flash, kIsp1, isp1);
        Isp2 isp2{};
        get(flash, kIsp2, isp2);
        copy_name(isp2.username, sizeof isp2.username, username, "flycast2");
        ok &= put(flash, kIsp2, isp2);
    }
    BbaBlock bba{};
    if (!get(flash, kBba, bba) || std::memcmp(bba.sega, "SEGA", 4) != 0 || bba.netmask == 0) {
        bba = BbaBlock{};
        std::memcpy(bba.sega, "SEGA", 4);
        bba.netmask = 0xFFFFFF00u;  // everything else zero: DHCP
        ok &= put(flash, kBba, bba);
    }
    return ok;
}

}  // namespace dream::net
