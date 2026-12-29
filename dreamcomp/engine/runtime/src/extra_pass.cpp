#include "dream/runtime/extra_pass.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <utility>

#include "dream/runtime/sh4/ops.h"

namespace dream {

namespace {
// More than any draw pass takes (30 M cycles are 9 vblanks): one that waits for an interrupt is stopped.
constexpr std::uint64_t kLimit = 30'000'000;
}  // namespace

ExtraPass& ExtraPass::get() {
    static ExtraPass pass;
    return pass;
}
ExtraPass::~ExtraPass() { report(); }

void ExtraPass::add_list(const std::vector<std::uint32_t>& words, const std::vector<std::uint32_t>& labels) {
    if (words.empty())
        return;
    picture_words.insert(picture_words.end(), words.begin(), words.end());
    picture_words.insert(picture_words.end(), 8, 0u);
    picture_labels.insert(picture_labels.end(), labels.begin(), labels.end());
    picture_labels.resize(picture_words.size() / 8, 0u);
}

bool ExtraPass::run(sh4::Ctx& c, sh4::GuestFn fn, const std::function<void()>& prepare,
                    const std::function<void()>& collect) {
    if (!sys_ || running_)
        return false;
    using clock = std::chrono::steady_clock;
    const auto since = [](clock::time_point t) {
        return std::chrono::duration<float, std::milli>(clock::now() - t).count();
    };
    System& s = *sys_;
    mem::DcMemory& m = s.memory;
    running_ = true;
    ++runs_;

    auto t = clock::now();
    const sh4::Ctx cpu = c;
    const Cheap cheap = System::cheap;
    const bool advancing = std::exchange(s.advancing_for_device, true);
    m.save(saved_);
    pvr::DrawTags& now = pvr::draw_tags();
    if (now.enabled && !tags.enabled)
        tags.enable(false);
    tags.enabled = now.enabled;
    tags.current = tags.feeding = 0;
    std::swap(now, tags);
    list.reset();
    list.stream.clear();
    m.hold = this;
    s.held_until = c.cycles + kLimit;
    c.next_event = s.held_until;
    ms_[0].push_back(since(t));

    t = clock::now();
    bool done = false;
    try {
        if (prepare)
            prepare();
        sh4::run_guest(c, m, fn);
        done = true;
    } catch (const std::exception& e) {
        std::printf("extra pass: stopped at %08x: %s\n", c.pc, e.what());
    } catch (const HeldTooLong& e) {
        std::printf("extra pass: stopped at %08x: %s\n", c.pc, e.why);
    }
    ms_[1].push_back(since(t));

    t = clock::now();
    if (done && collect)
        collect();
    ms_[2].push_back(since(t));

    t = clock::now();
    s.held_until = 0;
    m.hold = nullptr;
    std::swap(now, tags);
    m.restore(saved_, !keep_ram);
    System::cheap = cheap;
    s.advancing_for_device = advancing;
    c = cpu;
    sh4::write_fpscr(c, c.fpscr);  // the host's rounding too
    ms_[3].push_back(since(t));
    stopped_ += !done;
    running_ = false;
    return done;
}

std::uint32_t ExtraPass::read(std::uint32_t addr, unsigned size) {
    if (addr >= sh4::Tmu::kBase && addr < sh4::Tmu::kEnd)
        ++timer_reads_;
    else
        ++reads_[addr];
    return sys_->memory.held_device->read(addr, size);
}

void ExtraPass::write(std::uint32_t addr, std::uint32_t value, unsigned) {
    if (addr >= pvr::Core::kFifoBase && addr < pvr::Core::kYuvBase) {
        fifo_[(addr >> 2) & 7u] = value;
        if (((addr >> 2) & 7u) == 7u)
            list.feed(fifo_);
        return;
    }
    ++writes_[addr];
}

void ExtraPass::write_burst(std::uint32_t addr, const std::uint32_t* words) {
    if (addr >= pvr::Core::kFifoBase && addr < pvr::Core::kYuvBase)
        list.feed(words);
    else
        ++writes_[addr];
}

// The real picture: the same pieces in the same order, with a few chunks of the library's own between them (ends of
// lists).
void ExtraPass::picture(const std::vector<std::uint32_t>& stream) {
    if (expect.empty())
        return;
    ++pictures_;
    std::size_t at = 0, other = 0, all = 0;
    std::size_t first = ~std::size_t{0}, first_piece = 0, first_real = 0;
    for (std::size_t k = 0; k < expect.size(); ++k) {
        const auto& piece = expect[k];
        all += piece.size() / 8;
        const auto differing = [&](std::size_t from, std::size_t most) {
            std::size_t n = 0;
            for (std::size_t i = 0; i + 8 <= piece.size() && n <= most; i += 8)
                n += from + i + 8 > stream.size() ||
                     std::memcmp(&piece[i], &stream[from + i], 32) != 0;
            return n;
        };
        std::size_t best = ~std::size_t{0}, best_at = at;
        for (std::size_t skip = 0; skip <= 4 && best != 0; ++skip)
            if (const std::size_t n = differing(at + 8 * skip, best); n < best)
                best = n, best_at = at + 8 * skip;
        if (best && first == ~std::size_t{0})
            for (std::size_t i = 0; i + 8 <= piece.size(); i += 8)
                if (best_at + i + 8 > stream.size() ||
                    std::memcmp(&piece[i], &stream[best_at + i], 32) != 0) {
                    first = i / 8;
                    first_piece = k;
                    first_real = best_at + i;
                    break;
                }
        other += best;
        at = best_at + piece.size();
    }
    const std::size_t left = stream.size() > at ? (stream.size() - at) / 8 : 0;
    chunks_ += all;
    chunks_other_ += other;
    if (!other && left <= 4)
        ++same_;
    else if (sys_ && pictures_ - same_ <= 40)
        std::printf("extra pass: picture at vblank %llu: %zu of %zu chunks differ, first %zu of piece %zu; %zu left over\n",
                    static_cast<unsigned long long>(sys_->spg.frames()), other, all, first, first_piece, left);
    if (first != ~std::size_t{0} && first_real + 8 <= stream.size() && pictures_ - same_ <= 40) {
        const std::uint32_t *x = &expect[first_piece][8 * first], *y = &stream[first_real];
        std::printf("extra pass:   ours   ");
        for (int i = 0; i < 8; ++i) std::printf(" %08x", x[i]);
        std::printf("\nextra pass:   the game's");
        for (int i = 0; i < 8; ++i) std::printf(" %08x", y[i]);
        std::printf("\n");
    }
    expect.clear();
}

void ExtraPass::report() const {
    if (!runs_)
        return;
    const auto n = [](std::uint64_t v) { return static_cast<unsigned long long>(v); };
    std::printf("extra pass: %llu runs, %llu stopped; pictures the same as the game's %llu of %llu; "
                "chunks that differ %llu of %llu\n",
                n(runs_), n(stopped_), n(same_), n(pictures_), n(chunks_other_), n(chunks_));
    std::printf("extra pass: held back: video memory stores %llu, sound memory / ROM stores %llu, unmapped %llu; "
                "timer reads %llu\n",
                n(sys_->memory.held_vram), n(sys_->memory.held_other), n(sys_->memory.held_unmapped), n(timer_reads_));
    for (const auto* list : {&reads_, &writes_})
        for (const auto& [a, k] : *list)
            std::printf("extra pass: device %s %08x %llu times\n", list == &reads_ ? "read" : "write", a, n(k));
    const char* const names[] = {"save", "run", "collect", "put back"};
    for (int i = 0; i < 4; ++i) {
        auto v = ms_[i];
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (const float x : v) sum += x;
        std::printf("extra pass: %-8s mean %.3f ms, slowest 1 %% %.3f, max %.3f\n", names[i],
                    sum / static_cast<double>(v.size()), static_cast<double>(v[v.size() * 99 / 100]),
                    static_cast<double>(v.back()));
    }
}

}  // namespace dream
