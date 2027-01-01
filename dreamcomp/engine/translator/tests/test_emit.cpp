#include <string>
#include <vector>

#include "dream/translator/emit.h"

#include "doctest.h"

using dream::translator::emit_unit;
using dream::translator::EmitOptions;
using dream::translator::FunctionSpec;
using dream::translator::Image;

// The entry interrupt poll runs before the resume switch. On a resumed entry the guest is at
// resume_pc, so that is what SPC must record: with the function entry instead, a task switch taken
// at this poll came back to the entry and re-ran the prologue on the resumed frame's stack
// (Soulcalibur, docs/emitter-design.md "Non-local returns").
TEST_CASE("emit: the entry poll records resume_pc on a resumed entry") {
    Image image;
    image.base = 0x8C010000u;
    // mov #1,r0 ; rts ; nop
    image.bytes = {0x01, 0xE0, 0x0B, 0x00, 0x09, 0x00};
    FunctionSpec f;
    f.entry = 0x8C010000u;
    f.end = 0x8C010006u;
    const auto r = emit_unit(image, {f}, EmitOptions{});
    CHECK(r.source.find("c.pc = resume_pc ? resume_pc : 0x8c010000u; deliver_irq(c, m);") !=
          std::string::npos);
    CHECK(r.source.find("c.pc = 0x8c010000u; deliver_irq(c, m);") == std::string::npos);
}

// Written in parts, every function is in exactly one of them, and a part declares what it calls in another.
TEST_CASE("emit: a unit in parts") {
    Image image;
    image.base = 0x8C010000u;
    image.bytes.assign(0x28, 0x09);
    for (std::size_t i = 1; i < image.bytes.size(); i += 2) image.bytes[i] = 0;
    // 0x00: sts.l pr,@-r15 ; bsr 0x20 ; nop ; lds.l @r15+,pr ; rts ; nop      0x20: rts ; nop
    const std::uint8_t a[] = {0x22, 0x4F, 0x0D, 0xB0, 0x09, 0x00, 0x26, 0x4F, 0x0B, 0x00, 0x09, 0x00};
    for (std::size_t i = 0; i < sizeof a; ++i) image.bytes[i] = a[i];
    image.bytes[0x20] = 0x0B;
    FunctionSpec f, g;
    f.entry = 0x8C010000u;
    f.end = 0x8C01000Cu;
    g.entry = 0x8C010020u;
    g.end = 0x8C010024u;
    EmitOptions opt;
    opt.part_bytes = 0x10;
    const auto r = emit_unit(image, {f, g}, opt);
    const auto has = [&](std::size_t p, const char* s) { return r.parts.at(p).find(s) != std::string::npos; };
    REQUIRE(r.parts.size() == 3);
    CHECK(r.source.empty());
    CHECK(has(0, "void fn_8c010000(Ctx& c, Memory& m) {"));
    CHECK(has(0, "void fn_8c010020(Ctx& c, Memory& m);"));
    CHECK(!has(0, "&fn_8c010020__resume"));
    CHECK(!has(1, "fn_8c0100"));
    CHECK(!has(1, "kTable"));
    CHECK(has(2, "void fn_8c010020(Ctx& c, Memory& m) {"));
    CHECK(has(2, "{0x8c010020u, &fn_8c010020, nullptr, 0, 0x8c010024u, &fn_8c010020__resume},"));
    CHECK(!has(2, "fn_8c010000"));
}
