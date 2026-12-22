// Dreamcast Broadband Adapter (HIT-0400): Sega's GAPS PCI bridge with 32 KB of packet RAM in front
// of a Realtek RTL8139C, on the G2 expansion bus (area 0, 0x01000000-0x01FFFFFF). Ported from
// Flycast (core/hw/bba/bba.cpp, GPL-2.0-or-later, flyinghead; commit 3ca60892); the chip itself is
// Flycast's QEMU-derived model in src/net/rtl8139c.cpp. Off unless the launcher attaches it (--bba).
//
// The bridge sees frames the game sends (on_send) and takes frames for the game (receive), which a
// backend supplies: a logger for now (frame_log.h), a TCP/IP gateway later.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

#include "dream/runtime/holly/intc.h"
#include "dream/runtime/mem/dc_memory.h"
#include "dream/runtime/sched/scheduler.h"

struct RTL8139State;

namespace dream::net {

class Bba final : public mem::MmioHandler {
public:
    static constexpr std::uint32_t kBase = 0x01000000u;  // physical; the game uses 0xA1000000
    static constexpr std::uint32_t kEnd = 0x02000000u;

    Bba(sched::Scheduler& sched, holly::Intc& holly);
    ~Bba() override;
    Bba(const Bba&) = delete;
    Bba& operator=(const Bba&) = delete;

    std::uint32_t read(std::uint32_t addr, unsigned size) override;
    void write(std::uint32_t addr, std::uint32_t value, unsigned size) override;

    // A frame the game transmits (called on the emulation thread).
    std::function<void(const std::uint8_t* frame, std::uint32_t len)> on_send;
    // Queues a frame for the game; any thread. Delivered from the scheduler once a millisecond.
    // Returns false when the frame is refused (size, or queue full).
    bool receive(const std::uint8_t* frame, std::uint32_t len);
    // A frame handed to the game (emulation thread), for logging.
    std::function<void(const std::uint8_t* frame, std::uint32_t len)> on_receive;
    // The game reset the bridge (GAPS register 0x18): Flycast stops its network service here.
    std::function<void()> on_reset;

    // Diagnostics for the run report.
    std::uint64_t id_reads = 0;      // reads of the bridge's "GAPSPCI_BRIDGE_2" identity
    std::uint64_t reg_reads = 0, reg_writes = 0, ram_bytes_read = 0, ram_bytes_written = 0;
    std::uint64_t tx_frames = 0, rx_frames = 0, rx_dropped = 0, resets = 0, irqs_raised = 0;
    std::uint64_t unknown_accesses = 0;

    // Glue for the copied chip model (one adapter per process).
    void set_irq_level(bool level);
    void dma_read(std::uint64_t addr, void* buf, std::uint64_t len);
    void dma_write(std::uint64_t addr, const void* buf, std::uint64_t len);
    void sent(const std::uint8_t* frame, int len);
    sched::Scheduler& scheduler() { return sched_; }

private:
    void update_irq();
    void deliver_rx();

    static constexpr std::uint32_t kRamSize = 0x8000;
    sched::Scheduler& sched_;
    holly::Intc& holly_;
    RTL8139State* rtl_ = nullptr;
    std::uint8_t ram_[kRamSize]{};
    std::uint8_t regs_[0x200]{};
    std::uint32_t dma_offset_ = 0;
    bool irq_pending_ = false;
    int rx_event_ = -1;
    std::mutex rx_mutex_;
    std::deque<std::vector<std::uint8_t>> rx_queue_;
};

}  // namespace dream::net
