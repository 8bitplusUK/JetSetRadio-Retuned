// dreamcomp: DREAM_INPUT_LOG=FILE, a developer log of the way from a pad read to the pictures made with it.
//
// Every host pad read gets a number, which rides in the standard controller's two unused axes (bytes 6 and 7 of a
// condition reply), so what a game copies says which read it was. A port calls pad_copied(), step() and drawn() from
// hooks in its game; the launcher the rest. Records are kept in memory and written at the end of the run.
// Off (the usual case) nothing is changed or kept. Format: tools/input_age.py.
#pragma once

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

namespace dream {

struct InputTrace {
    static InputTrace& get() {
        static InputTrace t;
        return t;
    }
    const char* const file = std::getenv("DREAM_INPUT_LOG");
    const bool on = file && *file;
    // The same way timed for the figures on the screen (host_ext.h Stats), without records: milliseconds from the read a
    // step used to its own (not the in-between) picture, summed up. Right when the step reads its pads itself (StepPads).
    bool live = false;
    double live_ms = 0.0;
    unsigned live_n = 0;
    std::chrono::steady_clock::time_point read_at{}, step_read_at[16]{};
    std::uint64_t shown_step = 0;
    std::function<std::uint64_t()> vblank, cycles;  // the console's own time
    const void* pad = nullptr;                      // the first player's controller

    // Letters: H host read, M transfer started, C transfer done, G the game copied its pad data, S step begins,
    // D its draw pass ended, R render started, B / P / V presented: in-between, real, or from video memory.
    struct Record {
        char what;
        std::uint64_t vblank, cycles;
        std::int64_t ns;
        std::uint64_t id;
    };
    std::vector<Record> records;
    std::uint64_t read = 0, sending = 0, copied = 0, steps = 0, drawn_step = 0, rendered_step = 0;

    void add(char what, std::uint64_t id) {
        if (!on)
            return;
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        records.push_back({what, vblank ? vblank() : 0, cycles ? cycles() : 0,
                           std::chrono::duration_cast<std::chrono::nanoseconds>(now).count(), id});
    }
    // The host's pads were read into `state`.
    template <class State>
    void host_read(State& state) {
        if (live)
            read_at = std::chrono::steady_clock::now();
        if (!on)
            return;
        add('H', ++read);
        state.joy2_x = static_cast<std::uint8_t>(read);
        state.joy2_y = static_cast<std::uint8_t>(read >> 8);
    }
    std::uint64_t whole(unsigned low, unsigned high) const {  // the full number behind its 16 bits
        const std::uint64_t part = (low & 0xFFu) | (high & 0xFFu) << 8;
        return read - ((read - part) & 0xFFFFu);
    }
    void sent(const void* from, unsigned low, unsigned high) {
        if (on && from == pad)
            add('M', sending = whole(low, high));
    }
    void done() {
        if (on && sending)
            add('C', sending), sending = 0;
    }
    void pad_copied(unsigned low, unsigned high) {
        if (on)
            add('G', copied = whole(low, high));
    }
    void step() {  // the id is the step's; the read it uses is that of the G before it
        if (on || live) {
            add('S', ++steps);
            step_read_at[steps % 16] = read_at;
        }
    }
    void drawn() {
        if (on || live)
            add('D', drawn_step = steps);
    }
    void render() {
        if (on || live)
            add('R', rendered_step = drawn_step);
    }
    void presented(char what) {
        if (on)
            add(what, rendered_step);
        if (!live || what != 'P' || rendered_step == shown_step || steps - rendered_step >= 16)
            return;
        shown_step = rendered_step;
        const auto from = step_read_at[shown_step % 16];
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        if (from.time_since_epoch().count() && ms < 500.0)  // more: the game was held still
            live_ms += ms, ++live_n;
    }
    void save() {
        if (!on || records.empty())
            return;
        if (std::FILE* f = std::fopen(file, "w")) {
            for (const auto& r : records)
                std::fprintf(f, "%c %llu %llu %lld %llu\n", r.what, static_cast<unsigned long long>(r.vblank),
                             static_cast<unsigned long long>(r.cycles), static_cast<long long>(r.ns),
                             static_cast<unsigned long long>(r.id));
            std::fclose(f);
            std::printf("input log: %zu records in %s\n", records.size(), file);
        }
        records.clear();
    }
};

}  // namespace dream
