// Whether the game runs too slowly for the PC: fed with the host's time at every vblank, true once, after three
// stretches of five seconds in a row below 93 % of full speed. A pause (menu, Photo Mode, a dragged window) starts the
// stretch again.
#pragma once

namespace dreamcomp {

class SlowWatch {
public:
    void reset() { vblanks_ = slow_ = 0, last_ = -1; }
    bool vblank(double seconds) {
        if (said_) return false;
        if (last_ < 0 || seconds - last_ > 0.25) from_ = seconds, vblanks_ = 0;
        else ++vblanks_;
        last_ = seconds;
        const double took = seconds - from_;
        if (took < 5.0) return false;
        slow_ = vblanks_ < 0.93 * 59.94 * took ? slow_ + 1 : 0;
        from_ = seconds, vblanks_ = 0;
        return said_ = slow_ >= 3;
    }

private:
    double from_ = 0, last_ = -1;
    int vblanks_ = 0, slow_ = 0;
    bool said_ = false;
};

}  // namespace dreamcomp
