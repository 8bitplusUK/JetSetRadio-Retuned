// Definitions behind net/flycast/ (the stand-ins for Flycast's core that picoppp.cpp and dns.cpp
// compile against), and the gateway API the launcher uses (dream/runtime/net/gateway.h).
#include "dream/runtime/net/gateway.h"

#include <chrono>
#include <string>

#include "flycast/cfg/option.h"
#include "flycast/emulator.h"
#include "flycast/oslib/oslib.h"
#include "flycast/picoppp.h"

namespace config {
std::string DNS = "dns.flyca.st";
bool EmulateBBA = true;
bool EnableUPnP = false;
}  // namespace config

NetworkEmu emu;
FlycastSettings settings;

std::uint64_t getTimeMs() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

ThreadName::ThreadName(const char*) {}

namespace dream::net {

namespace {
::net::modbba::PicoTcpService& service() {
    static ::net::modbba::PicoTcpService s;
    return s;
}
}  // namespace

void gateway_configure(const GatewayConfig& cfg) {
    config::DNS = cfg.dns;
    settings.content.gameId = cfg.game_id;
}

void gateway_frame_from_game(const std::uint8_t* frame, std::uint32_t len) {
    service().receiveEthFrame(frame, len);
}

void gateway_stop() { service().stop(); }

}  // namespace dream::net
