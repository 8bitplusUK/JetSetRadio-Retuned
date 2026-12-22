// Internet settings (dial-up ISP blocks and the Broadband Adapter block) in the flash's user
// partition, written when an adapter is attached, as Flycast does. See src/net/isp_flash.cpp.
#pragma once

#include "dream/runtime/hle/flash.h"

namespace dream::net {

// Writes Flycast's default settings when the flash has none (an existing set only gets the user
// name), and a BBA block asking for DHCP when that block is missing. False if a write failed.
bool add_isp_settings(hle::Flash& flash, const char* username = "flycast1");

}  // namespace dream::net
