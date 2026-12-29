// The extra pass (extra_pass.h): a function run once more leaves nothing behind.
#include <doctest.h>

#include <memory>

#include "dream/runtime/extra_pass.h"
#include "dream/runtime/sh4/ops.h"

using namespace dream;

namespace {
System* g_sys = nullptr;
unsigned g_calls = 0;

void touches_everything(sh4::Ctx& c, Memory& m) {
    ++g_calls;
    m.write32(0x8C010000u, 0x12345678u);
    m.write32(0x7C000010u, 0x55u);      // memory on the CPU
    m.write32(0xA5000000u, 0xDEADBEEFu);  // video memory
    m.write32(0xA0800000u, 0xDEADBEEFu);  // sound memory
    m.write32(0xA05F8124u, 0x77u);        // a register of the graphics hardware
    m.write32(0xFF000038u, 0x10u);        // a burst to the TA: an end of list
    m.write32(0xE0000000u, 0u);
    m.sq_flush(0xE0000000u);
    (void)m.read32(0xFFD8000Cu);
    c.r[4] = 99;
    c.cycles += 1000;
    sh4::write_sr(c, sh4::read_sr(c) & ~sh4::SR_IMASK);  // asks for a poll
    if (c.cycles >= c.next_event)
        g_sys->on_poll(c, m);
    sh4::write_fpscr(c, 0x00040001u);
}
void never_ends(sh4::Ctx& c, Memory& m) {
    m.write32(0x8C010000u, 1u);
    for (;;) {
        c.cycles += 1000;
        if (c.cycles >= c.next_event)
            g_sys->on_poll(c, m);
    }
}
void calls_the_system(sh4::Ctx& c, Memory& m) { g_sys->on_trapa(c, m, 0x20); }
}  // namespace

TEST_CASE("extra pass: everything is put back, and nothing reaches a device") {
    auto sys = std::make_unique<System>();
    g_sys = sys.get();
    pvr::Core pvr(sys->sched, sys->holly, sys->spg, sys->memory);
    sys->memory.map_mmio(pvr::Core::kRegBase, pvr::Core::kRegEnd, &pvr);
    sys->memory.map_mmio(pvr::Core::kFifoBase, pvr::Core::kFifoEnd, &pvr);
    ExtraPass extra;
    extra.attach(*sys);
    sh4::Ctx& c = sys->ctx;
    sh4::write_fpscr(c, 0x00040000u);
    c.pr = 0x8C012340u;
    c.r[4] = 7;
    sys->memory.write32(0x8C010000u, 42u);
    const sh4::Ctx before = c;

    unsigned seen = 0;
    CHECK(extra.run(c, touches_everything, [&] { sys->memory.write32(0x8C010004u, 5u); }, [&] { seen = sys->memory.read32(0x8C010000u); }));
    CHECK(g_calls == 1);
    CHECK(seen == 0x12345678u);
    CHECK(extra.list.stream.size() == 8);
    CHECK(pvr.ta.stream.empty());
    CHECK(sys->memory.read32(0x8C010000u) == 42u);
    CHECK(sys->memory.read32(0x8C010004u) == 0u);
    CHECK(sys->memory.read32(0x7C000010u) == 0u);
    CHECK(sys->memory.read32(0xA5000000u) == 0u);
    CHECK(sys->memory.read32(0xA0800000u) == 0u);
    CHECK(pvr.reg(0x124) == 0u);
    CHECK(sys->memory.qacr(0) == 0u);
    CHECK(sys->memory.held_vram == 1);
    CHECK(sys->memory.held_other == 1);
    CHECK(c.r[4] == 7);
    CHECK(c.sr == before.sr);
    CHECK(c.fpscr == before.fpscr);
    CHECK(c.cycles == before.cycles);
    CHECK(c.next_event == before.next_event);
    CHECK(sys->sched.now() == 0);
    CHECK(sys->memory.hold == nullptr);

    CHECK_FALSE(extra.run(c, never_ends, nullptr, nullptr));
    CHECK_FALSE(extra.run(c, calls_the_system, nullptr, nullptr));
    CHECK(sys->memory.read32(0x8C010000u) == 42u);
    CHECK(c.cycles == before.cycles);
    CHECK(sys->traps_taken == 0);
    CHECK_FALSE(extra.running());
}
