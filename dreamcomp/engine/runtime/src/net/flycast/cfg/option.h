// Stand-in for Flycast's cfg/option.h: the three options the gateway reads, set by the launcher.
#pragma once
#include <string>

namespace config {
extern std::string DNS;    // DNS server given to the game by DHCP (name or address)
extern bool EmulateBBA;    // true: Ethernet (Broadband Adapter); false would be the modem's PPP
extern bool EnableUPnP;    // false: no router port mapping (not built)
}  // namespace config
