// Network frames for diagnosis (dream-recomp): a pcapng file Wireshark opens (Ethernet link type,
// microsecond timestamps from the guest clock) and a one-line description of a frame (ARP, IPv4
// UDP/TCP/ICMP, DHCP message type, DNS query name).
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

namespace dream::net {

class PcapngWriter {
public:
    PcapngWriter() = default;
    ~PcapngWriter();
    PcapngWriter(const PcapngWriter&) = delete;
    PcapngWriter& operator=(const PcapngWriter&) = delete;

    bool open(const std::string& path);
    bool is_open() const noexcept { return f_ != nullptr; }
    // `outbound`: sent by the game (comment "tx") or delivered to it ("rx").
    void write(const std::uint8_t* frame, std::uint32_t len, std::uint64_t time_us, bool outbound);
    std::uint64_t frames() const noexcept { return frames_; }

private:
    std::FILE* f_ = nullptr;
    std::uint64_t frames_ = 0;
};

std::string describe_frame(const std::uint8_t* frame, std::uint32_t len);

}  // namespace dream::net
