// dreamcomp: runs a guest function once more than the game does, and leaves no trace of it.
//
// For drawing a scene a second time (docs/INTERPOLATION.md "Drawing a scene again"): a port calls run() from a
// hook at the entry of its game's draw function. While that function runs, the console stands still: no
// interrupts, no events, no clock. What it sends to the graphics hardware goes to `list` instead;
// every other device write is dropped and counted, as are stores to video and sound memory. Afterwards RAM, the CPU and
// its on-chip memory are put back. What a port keeps in C++ it must put back itself.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "dream/runtime/pvr/core.h"
#include "dream/runtime/pvr/draw_tags.h"
#include "dream/runtime/system.h"

namespace dream {

class ExtraPass final : public mem::MmioHandler {
public:
    static ExtraPass& get();
    ~ExtraPass() override;
    void attach(System& s) { sys_ = &s; }

    // Runs `fn` with the CPU as it is now. `prepare` is called before it and may change the guest's memory
    // too. `collect` is called after it, before memory is put back: the place to copy lists the game built in
    // RAM. False when it had to be stopped; all is put back then too.
    bool run(sh4::Ctx& c, sh4::GuestFn fn, const std::function<void()>& prepare,
             const std::function<void()>& collect);
    bool running() const noexcept { return running_; }

    pvr::Ta list;           // sent to the TA by the last run
    pvr::DrawTags tags;     // the labels of the last run (draw_tags() while it runs)

    // A picture to show before the next real one, in place of a blended one (--inbetween): the port sets
    // `wanted` while it makes them, fills `picture_words` and `picture_labels` (one per 32 bytes, of `tags`) and sets
    // `ready`. Without one the two real pictures are blended: that needs draw_tags().keep_points from the real
    // draw before on.
    bool wanted = false, ready = false;
    std::vector<std::uint32_t> picture_words, picture_labels;
    // Adds one list, with the end mark the hardware wants after it.
    void add_list(const std::vector<std::uint32_t>& words, const std::vector<std::uint32_t>& labels);

    // Tests. `keep_ram`: does not put RAM back, to show that a comparison would notice.
    // `expect`: the pieces the next picture should consist of; picture() compares and counts.
    bool keep_ram = false;
    std::vector<std::vector<std::uint32_t>> expect;
    void picture(const std::vector<std::uint32_t>& stream);
    void report() const;

    std::uint32_t read(std::uint32_t addr, unsigned size) override;
    void write(std::uint32_t addr, std::uint32_t value, unsigned size) override;
    void write_burst(std::uint32_t addr, const std::uint32_t* words) override;

private:
    System* sys_ = nullptr;
    bool running_ = false;
    mem::DcMemory::Saved saved_;
    std::uint32_t fifo_[8]{};
    // Counters
    std::uint64_t runs_ = 0, stopped_ = 0, timer_reads_ = 0;
    std::map<std::uint32_t, std::uint64_t> reads_, writes_;  // of other devices
    std::vector<float> ms_[4];                               // save, run, collect, put back
    std::uint64_t pictures_ = 0, same_ = 0, chunks_ = 0, chunks_other_ = 0;
};

}  // namespace dream
