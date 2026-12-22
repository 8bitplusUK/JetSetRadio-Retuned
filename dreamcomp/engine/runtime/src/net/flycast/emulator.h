// Stand-in for the parts of Flycast's emulator.h the gateway uses.
#pragma once
#include <stdexcept>
#include <string>

struct FlycastException : std::runtime_error {
    explicit FlycastException(const std::string& what) : std::runtime_error(what) {}
};

struct NetworkEmu {
    void setNetworkState(bool) {}
};
extern NetworkEmu emu;

struct FlycastSettings {
    struct {
        std::string gameId;  // product number, e.g. "MK-51102" (Flycast's per-game port table)
    } content;
};
extern FlycastSettings settings;
