// Stand-in for Flycast's oslib/oslib.h: a millisecond clock and a thread-name helper.
#pragma once
#include <cstdint>

std::uint64_t getTimeMs();

struct ThreadName {
    explicit ThreadName(const char* name);
};
