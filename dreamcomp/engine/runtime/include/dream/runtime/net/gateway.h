// The Broadband Adapter's network: Flycast's picoTCP gateway (src/net/picoppp.cpp) on its own
// thread. It answers the game's DHCP (the game gets 192.168.169.2, the gateway is 192.168.169.1),
// gives it `dns` as its DNS server, and carries its UDP and TCP to ordinary host sockets. Frames
// cross threads through queues: the game's to the gateway here, the gateway's to the adapter
// through Bba::receive.
#pragma once

#include <cstdint>
#include <string>

namespace dream::net {

struct GatewayConfig {
    std::string dns = "dns.flyca.st";  // Flycast's default; resolves to the Dreamcast Live DNS
    std::string game_id;               // product number (Flycast's per-game port table)
};

void gateway_configure(const GatewayConfig& cfg);
// A frame the game sent. The first one starts the gateway thread (and is dropped, as in Flycast).
void gateway_frame_from_game(const std::uint8_t* frame, std::uint32_t len);
// Stops the thread (adapter reset, exit). Safe to call when it is not running.
void gateway_stop();

}  // namespace dream::net
