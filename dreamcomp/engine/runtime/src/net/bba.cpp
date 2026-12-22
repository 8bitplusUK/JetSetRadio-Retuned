// Broadband Adapter bridge (GAPS PCI) for dream-recomp. The register map, packet RAM, G2 DMA window
// and interrupt rule follow Flycast's core/hw/bba/bba.cpp (Copyright 2021 flyinghead, GPL-2.0 or
// later; commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b), rewritten for dream::mem / dream::sched /
// dream::holly. The PCI helpers at the end are QEMU's (MIT licence, notice kept below).
//
//   0x001400-0x0015FF  GAPS bridge registers ("GAPSPCI_BRIDGE_2", "SEGA" at 0x1C)
//   0x001600-0x0016FF  PCI configuration space of the RTL8139
//   0x001700-0x0017FF  RTL8139 I/O ports
//   0x840000-0x847FFF  packet RAM (0x848000-0x84FFFF: the same RAM through the G2 DMA offset)
#include "dream/runtime/net/bba.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "flycast_glue.h"
#include "rtl8139c.h"

namespace dream::net {

namespace {

Bba* g_bba = nullptr;

constexpr std::uint32_t kRegs = 0x001400, kRegsSize = 0x200;
constexpr std::uint32_t kPciConfig = 0x001600, kPciConfigSize = 0x100;
constexpr std::uint32_t kRtlRegs = 0x001700, kRtlRegsSize = 0x100;
constexpr std::uint32_t kRamBase = 0x840000, kRamBaseMask = 0xFF0000;
constexpr std::uint32_t kIntEnable = 0x14, kReset = 0x18, kDmaOffset = 0x2C;
constexpr std::uint32_t kMaxFrame = 1514;
constexpr std::size_t kRxQueueMax = 64;
constexpr std::uint64_t kRxPollCycles = sched::kSh4Clock / 1000;  // 1 ms, as Flycast

// Flycast scheduler shim: one dream::sched event per registered callback.
struct ShimEvent {
    SchedCallback cb = nullptr;
    void* arg = nullptr;
    int id = -1;
};
std::vector<ShimEvent>& shim_events() {
    static std::vector<ShimEvent> v;
    return v;
}

}  // namespace

void log_line(bool debug, const char* fmt, ...) {
    static const bool verbose = std::getenv("DREAM_BBA_VERBOSE") != nullptr;
    if (debug && !verbose)
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::printf("bba: %s\n", buf);
}

Bba::Bba(sched::Scheduler& sched, holly::Intc& holly) : sched_(sched), holly_(holly) {
    g_bba = this;
    // Flycast's adapter address; the game reads it from the chip's ID registers.
    NICConf conf = {{{0x0c, 0x0a, 0x0f, 0x0e, 0x00, 0x00}}};
    rtl_ = rtl8139_init(&conf);
    pci_rtl8139_realize(PCI_DEVICE(rtl_));
    std::memcpy(&regs_[0], "GAPSPCI_BRIDGE_2", 0x10);
    std::memcpy(&regs_[0x1c], "SEGA", 4);
    rx_event_ = sched_.add("bba-rx", [this](std::uint64_t, std::uint64_t) {
        deliver_rx();
        sched_.request(rx_event_, kRxPollCycles);
    });
    sched_.request(rx_event_, kRxPollCycles);
    // No chip reset here, as Flycast: the game resets the bridge (GAPS register 0x18) itself.
}

Bba::~Bba() {
    if (rx_event_ >= 0)
        sched_.cancel(rx_event_);
    if (rtl_)
        rtl8139_destroy(rtl_);
    if (g_bba == this)
        g_bba = nullptr;
}

void Bba::update_irq() {
    if (irq_pending_ && regs_[kIntEnable] != 0) {
        if (!holly_.raised(holly::Irq::ExtDevIrq))
            ++irqs_raised;
        holly_.raise(holly::Irq::ExtDevIrq);
    } else {
        holly_.clear(holly::Irq::ExtDevIrq);
    }
}

void Bba::set_irq_level(bool level) {
    irq_pending_ = level;
    update_irq();
}

void Bba::dma_read(std::uint64_t addr, void* buf, std::uint64_t len) {
    // The chip's DMA addresses are packet-RAM offsets; Flycast masks without wrapping and so do we,
    // but never past the end of the RAM.
    const std::uint32_t a = static_cast<std::uint32_t>(addr) & (kRamSize - 1);
    const std::uint64_t n = (a + len > kRamSize) ? kRamSize - a : len;
    std::memcpy(buf, &ram_[a], n);
    if (n < len)
        std::memcpy(static_cast<std::uint8_t*>(buf) + n, &ram_[0], len - n);
}

void Bba::dma_write(std::uint64_t addr, const void* buf, std::uint64_t len) {
    const std::uint32_t a = static_cast<std::uint32_t>(addr) & (kRamSize - 1);
    const std::uint64_t n = (a + len > kRamSize) ? kRamSize - a : len;
    std::memcpy(&ram_[a], buf, n);
    if (n < len)
        std::memcpy(&ram_[0], static_cast<const std::uint8_t*>(buf) + n, len - n);
}

void Bba::sent(const std::uint8_t* frame, int len) {
    ++tx_frames;
    if (on_send && len > 0)
        on_send(frame, static_cast<std::uint32_t>(len));
}

bool Bba::receive(const std::uint8_t* frame, std::uint32_t len) {
    if (len < 6 || len > kMaxFrame)
        return false;
    std::lock_guard<std::mutex> lock(rx_mutex_);
    if (rx_queue_.size() >= kRxQueueMax) {
        ++rx_dropped;
        return false;
    }
    rx_queue_.emplace_back(frame, frame + len);
    return true;
}

void Bba::deliver_rx() {
    std::lock_guard<std::mutex> lock(rx_mutex_);
    while (!rx_queue_.empty() && rtl8139_can_receive(rtl_)) {
        auto& f = rx_queue_.front();
        if (on_receive)
            on_receive(f.data(), static_cast<std::uint32_t>(f.size()));
        rtl8139_receive(rtl_, f.data(), f.size());
        rx_queue_.pop_front();
        ++rx_frames;
    }
}

static void copy_wrapped(std::uint8_t* ram, std::uint32_t ram_size, std::uint32_t a, void* out,
                         unsigned sz, bool to_ram) {
    std::uint8_t* p = static_cast<std::uint8_t*>(out);
    for (unsigned i = 0; i < sz; ++i) {
        std::uint8_t& r = ram[(a + i) & (ram_size - 1)];
        if (to_ram)
            r = p[i];
        else
            p[i] = r;
    }
}

std::uint32_t Bba::read(std::uint32_t addr, unsigned size) {
    std::uint32_t off = addr & 0x00FFFFFFu;
    std::uint32_t data = 0;
    if ((off & kRamBaseMask) == kRamBase) {
        if (off & 0x8000)
            off += dma_offset_;  // G2 DMA window
        copy_wrapped(ram_, kRamSize, off & (kRamSize - 1), &data, size, false);
        ram_bytes_read += size;
        return data;
    }
    ++reg_reads;
    switch (off & 0xFFFF00u) {
        case kRegs:
        case kRegs + 0x100: {
            const std::uint32_t r = off & (kRegsSize - 1);
            std::memcpy(&data, &regs_[r], size);
            if (r == 0)
                ++id_reads;
            if (r == kReset)
                data &= 0xFF;
            break;
        }
        case kPciConfig:
            std::memcpy(&data, &PCI_DEVICE(rtl_)->config[off & (kPciConfigSize - 1)], size);
            break;
        case kRtlRegs:
            return static_cast<std::uint32_t>(
                rtl8139_ioport_read(rtl_, off & (kRtlRegsSize - 1), size));
        default:
            ++unknown_accesses;
            DEBUG_LOG(NETWORK, "read%u at unknown offset 0x%06x", size, off);
            data = ~0u;  // as Flycast
            break;
    }
    return data;
}

void Bba::write(std::uint32_t addr, std::uint32_t value, unsigned size) {
    std::uint32_t off = addr & 0x00FFFFFFu;
    if ((off & kRamBaseMask) == kRamBase) {
        if (off & 0x8000)
            off += dma_offset_;
        copy_wrapped(ram_, kRamSize, off & (kRamSize - 1), &value, size, true);
        ram_bytes_written += size;
        return;
    }
    ++reg_writes;
    switch (off & 0xFFFF00u) {
        case kRegs:
        case kRegs + 0x100: {
            const std::uint32_t r = off & (kRegsSize - 1);
            std::memcpy(&regs_[r], &value, size);
            if (r == kIntEnable) {
                update_irq();
            } else if (r == kReset) {
                if (value & 1) {
                    ++resets;
                    INFO_LOG(NETWORK, "GAPS reset");
                    rtl8139_reset(rtl_);
                    if (on_reset)
                        on_reset();
                }
            } else if (r == kDmaOffset) {
                dma_offset_ = value & (kRamSize - 1);
            }
            break;
        }
        case kPciConfig:
            DEBUG_LOG(NETWORK, "PCI config write%u 0x%02x = 0x%x (ignored, as Flycast)", size,
                      off & (kPciConfigSize - 1), value);
            break;
        case kRtlRegs:
            rtl8139_ioport_write(rtl_, off & (kRtlRegsSize - 1), value, size);
            break;
        default:
            ++unknown_accesses;
            DEBUG_LOG(NETWORK, "write%u at unknown offset 0x%06x = 0x%x", size, off, value);
            break;
    }
}

}  // namespace dream::net

// ---- functions the copied chip model calls ------------------------------------------------------

using dream::net::g_bba;

void pci_set_irq(PCIDevice*, int level) {
    if (g_bba)
        g_bba->set_irq_level(level != 0);
}

void pci_dma_read(PCIDevice*, dma_addr_t addr, void* buf, dma_addr_t len) {
    if (g_bba)
        g_bba->dma_read(addr, buf, len);
}

void pci_dma_write(PCIDevice*, dma_addr_t addr, const void* buf, dma_addr_t len) {
    if (g_bba)
        g_bba->dma_write(addr, buf, len);
}

// The gateway's frames for the game (Flycast's bba_recv_frame; any thread).
int bba_recv_frame(const u8* data, u32 len) { return g_bba && g_bba->receive(data, len) ? 1 : 0; }

ssize_t qemu_send_packet(RTL8139State*, const uint8_t* buf, int size) {
    if (g_bba)
        g_bba->sent(buf, size);
    return size;
}

int sh4_sched_register(int, SchedCallback cb, void* arg) {
    auto& v = dream::net::shim_events();
    const std::size_t idx = v.size();
    v.push_back({cb, arg, -1});
    if (!g_bba)
        return static_cast<int>(idx);
    v[idx].id = g_bba->scheduler().add("bba-chip", [idx](std::uint64_t, std::uint64_t) {
        auto& e = dream::net::shim_events()[idx];
        if (!e.cb || !g_bba)
            return;
        const int next = e.cb(0, 0, 0, e.arg);
        if (next > 0)
            g_bba->scheduler().request(e.id, static_cast<std::uint64_t>(next));
    });
    return static_cast<int>(idx);
}

void sh4_sched_request(int id, int cycles) {
    auto& v = dream::net::shim_events();
    if (!g_bba || id < 0 || static_cast<std::size_t>(id) >= v.size() || v[id].id < 0)
        return;
    g_bba->scheduler().request(v[id].id, cycles < 0 ? dream::sched::kNever
                                                     : static_cast<std::uint64_t>(cycles));
}

void sh4_sched_unregister(int id) {
    auto& v = dream::net::shim_events();
    if (id < 0 || static_cast<std::size_t>(id) >= v.size())
        return;
    if (g_bba && v[id].id >= 0)
        g_bba->scheduler().cancel(v[id].id);
    v[id].cb = nullptr;
}

std::uint32_t dream_net_crc32(std::uint32_t crc, const std::uint8_t* buf, std::size_t len) {
    crc = ~crc;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// Flycast's multicast-hash CRC (bba.cpp), used by the chip's receive filter.
#define POLYNOMIAL_BE 0x04c11db6

uint32_t net_crc32(const uint8_t* p, int len) {
    uint32_t crc;
    int carry, i, j;
    uint8_t b;

    crc = 0xffffffff;
    for (i = 0; i < len; i++) {
        b = *p++;
        for (j = 0; j < 8; j++) {
            carry = ((crc & 0x80000000L) ? 1 : 0) ^ (b & 0x01);
            crc <<= 1;
            b >>= 1;
            if (carry) {
                crc = ((crc ^ POLYNOMIAL_BE) | carry);
            }
        }
    }

    return crc;
}

/*
 * QEMU PCI bus manager
 *
 * Copyright (c) 2004 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */
static inline bool is_power_of_2(uint64_t value) {
    if (!value) {
        return false;
    }

    return !(value & (value - 1));
}

int pci_bar(PCIDevice* d, int reg) {
    uint8_t type;

    if (reg != PCI_ROM_SLOT)
        return PCI_BASE_ADDRESS_0 + reg * 4;

    type = d->config[PCI_HEADER_TYPE] & ~PCI_HEADER_TYPE_MULTI_FUNCTION;
    return type == PCI_HEADER_TYPE_BRIDGE ? PCI_ROM_ADDRESS1 : PCI_ROM_ADDRESS;
}

void pci_register_bar(PCIDevice* pci_dev, int region_num, uint8_t type, MemoryRegion* memory) {
    PCIIORegion* r;
    uint32_t addr; /* offset in pci config space */
    uint64_t wmask;
    pcibus_t size = memory->size;

    verify(region_num >= 0);
    verify(region_num < PCI_NUM_REGIONS);
    verify(is_power_of_2(size));

    r = &pci_dev->io_regions[region_num];
    r->addr = PCI_BAR_UNMAPPED;
    r->size = size;
    r->type = type;

    wmask = ~(size - 1);
    if (region_num == PCI_ROM_SLOT) {
        /* ROM enable bit is writable */
        wmask |= PCI_ROM_ADDRESS_ENABLE;
    }

    addr = pci_bar(pci_dev, region_num);
    pci_set_long(pci_dev->config + addr, type);

    pci_set_long(pci_dev->wmask + addr, wmask & 0xffffffff);
    pci_set_long(pci_dev->cmask + addr, 0xffffffff);
}
