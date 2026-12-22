#include "dream/runtime/net/frame_log.h"

#include <cstring>

namespace dream::net {

namespace {

void put32(std::FILE* f, std::uint32_t v) { std::fwrite(&v, 4, 1, f); }
void put16(std::FILE* f, std::uint16_t v) { std::fwrite(&v, 2, 1, f); }

std::uint16_t be16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] << 8 | p[1]); }

std::string ip4(const std::uint8_t* p) {
    char b[20];
    std::snprintf(b, sizeof b, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    return b;
}

const char* dhcp_type(unsigned t) {
    static const char* names[] = {"?",       "DISCOVER", "OFFER", "REQUEST", "DECLINE",
                                  "ACK",     "NAK",      "RELEASE", "INFORM"};
    return t < 9 ? names[t] : "?";
}

std::string dns_name(const std::uint8_t* p, const std::uint8_t* end) {
    std::string s;
    while (p < end && *p && *p < 64) {
        const unsigned n = *p++;
        if (p + n > end)
            break;
        if (!s.empty())
            s += '.';
        s.append(reinterpret_cast<const char*>(p), n);
        p += n;
    }
    return s;
}

}  // namespace

PcapngWriter::~PcapngWriter() {
    if (f_)
        std::fclose(f_);
}

bool PcapngWriter::open(const std::string& path) {
    f_ = std::fopen(path.c_str(), "wb");
    if (!f_)
        return false;
    // Section Header Block
    put32(f_, 0x0A0D0D0A);
    put32(f_, 28);
    put32(f_, 0x1A2B3C4D);
    put16(f_, 1);
    put16(f_, 0);
    put32(f_, 0xFFFFFFFF);  // section length unknown (64 bits)
    put32(f_, 0xFFFFFFFF);
    put32(f_, 28);
    // Interface Description Block: Ethernet, default microsecond resolution
    put32(f_, 1);
    put32(f_, 20);
    put16(f_, 1);
    put16(f_, 0);
    put32(f_, 0);  // no snap length limit
    put32(f_, 20);
    std::fflush(f_);
    return true;
}

void PcapngWriter::write(const std::uint8_t* frame, std::uint32_t len, std::uint64_t time_us,
                         bool outbound) {
    if (!f_)
        return;
    const std::uint32_t padded = (len + 3) & ~3u;
    // option: opt_comment "tx"/"rx" (4 bytes of header + 4 bytes of value) + opt_endofopt
    const std::uint32_t total = 32 + padded + 8 + 4;
    put32(f_, 6);  // Enhanced Packet Block
    put32(f_, total);
    put32(f_, 0);  // interface 0
    put32(f_, static_cast<std::uint32_t>(time_us >> 32));
    put32(f_, static_cast<std::uint32_t>(time_us));
    put32(f_, len);
    put32(f_, len);
    std::fwrite(frame, 1, len, f_);
    static const std::uint8_t zero[4] = {};
    std::fwrite(zero, 1, padded - len, f_);
    put16(f_, 1);  // opt_comment
    put16(f_, 2);
    std::fwrite(outbound ? "tx\0\0" : "rx\0\0", 1, 4, f_);
    put32(f_, 0);  // opt_endofopt
    put32(f_, total);
    std::fflush(f_);
    ++frames_;
}

std::string describe_frame(const std::uint8_t* f, std::uint32_t len) {
    char b[256];
    if (len < 14)
        return "short frame";
    const std::uint16_t type = be16(f + 12);
    const std::uint8_t* end = f + len;
    if (type == 0x0806 && len >= 42) {
        const std::uint16_t op = be16(f + 20);
        std::snprintf(b, sizeof b, "ARP %s: who has %s, tell %s", op == 1 ? "request" : "reply",
                      ip4(f + 38).c_str(), ip4(f + 28).c_str());
        return b;
    }
    if (type != 0x0800 || len < 34) {
        std::snprintf(b, sizeof b, "ethertype 0x%04x, %u bytes", type, len);
        return b;
    }
    const std::uint8_t* ip = f + 14;
    const unsigned ihl = (ip[0] & 0x0F) * 4u;
    const unsigned proto = ip[9];
    const std::string src = ip4(ip + 12), dst = ip4(ip + 16);
    const std::uint8_t* l4 = ip + ihl;
    if ((proto == 17 || proto == 6) && l4 + 4 <= end) {
        const unsigned sp = be16(l4), dp = be16(l4 + 2);
        std::string extra;
        if (proto == 17 && (dp == 67 || dp == 68) && l4 + 8 + 240 <= end) {
            // DHCP: find option 53 (message type) after the magic cookie
            const std::uint8_t* o = l4 + 8 + 240;
            while (o + 2 <= end && *o != 255) {
                if (*o == 0) {
                    ++o;
                    continue;
                }
                if (*o == 53 && o + 3 <= end) {
                    extra = std::string(", DHCP ") + dhcp_type(o[2]);
                    break;
                }
                o += 2 + o[1];
            }
        } else if (proto == 17 && (dp == 53 || sp == 53) && l4 + 8 + 12 < end) {
            const std::uint8_t* d = l4 + 8;
            extra = std::string(", DNS ") + ((d[2] & 0x80) ? "answer " : "query ") +
                    dns_name(d + 12, end);
        }
        std::snprintf(b, sizeof b, "%s %s:%u -> %s:%u%s", proto == 17 ? "UDP" : "TCP",
                      src.c_str(), sp, dst.c_str(), dp, extra.c_str());
        return b;
    }
    std::snprintf(b, sizeof b, "IPv4 proto %u %s -> %s", proto, src.c_str(), dst.c_str());
    return b;
}

}  // namespace dream::net
