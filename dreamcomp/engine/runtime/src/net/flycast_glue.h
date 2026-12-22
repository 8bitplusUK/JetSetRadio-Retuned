// What Flycast's network chip model (rtl8139c.cpp, copied from Flycast) expects from Flycast's
// core, provided by dream-recomp instead: fixed-width names, logging, a CRC-32 in place of zlib's,
// and Flycast's sh4_sched calls mapped onto dream::sched::Scheduler (bba.cpp implements them).
#pragma once

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

typedef std::uint8_t u8;
typedef std::uint16_t u16;
typedef std::uint32_t u32;
typedef std::uint64_t u64;
typedef std::int8_t s8;
typedef std::int16_t s16;
typedef std::int32_t s32;
typedef std::int64_t s64;

namespace dream::net {
// Prints one line prefixed "bba: " (stdout); quiet unless DREAM_BBA_VERBOSE is set for debug lines.
void log_line(bool debug, const char* fmt, ...);
}  // namespace dream::net

#define DEBUG_LOG(cat, ...) ::dream::net::log_line(true, __VA_ARGS__)
#define INFO_LOG(cat, ...) ::dream::net::log_line(false, __VA_ARGS__)
#define NOTICE_LOG(cat, ...) ::dream::net::log_line(false, __VA_ARGS__)
#define WARN_LOG(cat, ...) ::dream::net::log_line(false, __VA_ARGS__)
#define ERROR_LOG(cat, ...) ::dream::net::log_line(false, __VA_ARGS__)

#define verify(x)                                                                          \
    do {                                                                                   \
        if (!(x)) {                                                                        \
            std::fprintf(stderr, "bba: check failed: %s (%s:%d)\n", #x, __FILE__, __LINE__); \
            std::abort();                                                                  \
        }                                                                                  \
    } while (0)

// zlib-compatible CRC-32 (polynomial 0xEDB88320), used for the frame check sequence.
std::uint32_t dream_net_crc32(std::uint32_t crc, const std::uint8_t* buf, std::size_t len);

// Flycast's scheduler interface: a callback returns the delay to its next run in SH-4 cycles
// (0 = not re-armed). Same clock (200 MHz) as dream::sched.
typedef int (*SchedCallback)(int tag, int cycles, int jitter, void* arg);
int sh4_sched_register(int tag, SchedCallback cb, void* arg = nullptr);
void sh4_sched_request(int id, int cycles);
void sh4_sched_unregister(int id);
