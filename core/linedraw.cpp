#include "core/linedraw.h"

#include "core/machine.h"

namespace osca {

namespace {
constexpr int kLatchDelay = 3;  // MSB write -> force_reg_d -> force_reg_c -> force_reg_a
}

void LineDraw::reset() {
    regs_.fill(0);
    colour_ = 0;
    start_delay_ = 0;
    pending_ = -1;
    running_ = false;
    addr_ = 0;
    count_ = 0;
    accum_ = 0;
    phase_ = false;
}

void LineDraw::write_reg(uint16_t addr, uint8_t value) {
    if (addr == 0x20B) {
        colour_ = value;
        return;
    }
    const int i = (addr - 0x220) >> 1;
    uint16_t& r = regs_[i & 15];
    if (!(addr & 1)) {
        r = static_cast<uint16_t>((r & 0xFF00) | value);
        return;
    }
    r = static_cast<uint16_t>((r & 0x00FF) | (value << 8));
    if (i == 3 || i == 7) {  // MSB of reg3 / reg7: start
        const int set = i == 3 ? 0 : 1;
        if (running_ || start_delay_ > 0) {
            pending_ = set;
        } else {
            start_set_ = set;
            start_delay_ = kLatchDelay;
        }
    }
}

void LineDraw::latch(int set) {
    const uint16_t* r = &regs_[set * 4];
    const uint16_t comp = r[3];
    const uint32_t hi = ((comp >> 9) & 7) | ((comp >> 15) & 1);
    addr_ = (hi << 16 | r[2]) & (kVideoRamSize - 1);
    count_ = comp & 0x1FF;  // pixels to plot (the end point is not drawn); 0 = nothing
    if (count_ == 0) {
        start_next();
        return;
    }
    add_pos_ = r[0];
    add_neg_ = r[1];
    // The accumulator starts at reg0 (2*(dy-dx)): with the sign-bit test this is exact Bresenham
    // (a horizontal line never steps diagonally, a 45 degree line always does).
    accum_ = add_pos_;
    const bool steep = comp & 0x4000;
    const bool y_down = comp & 0x2000;  // documented as "dy negative", but steps down: see linedraw.h
    const bool dx_neg = comp & 0x1000;
    diag_ = (y_down ? 2 : 0) | (dx_neg ? 1 : 0);
    axial_ = steep ? (y_down ? 7 : 6) : (dx_neg ? 5 : 4);
    running_ = true;
    phase_ = false;
}

void LineDraw::start_next() {
    if (pending_ >= 0) {
        start_set_ = pending_;
        pending_ = -1;
        start_delay_ = 1;
    }
}

void LineDraw::tick() {
    if (start_delay_ > 0) {
        if (--start_delay_ == 0) {
            latch(start_set_);
        }
        return;
    }
    if (!running_) {
        return;
    }
    phase_ = !phase_;
    if (phase_) {
        return;  // one pixel every 2 clocks
    }
    mem_.vram[addr_] = colour_;
    if (--count_ == 0) {
        running_ = false;
        start_next();
        return;
    }
    int lut;
    if (accum_ & 0x8000) {  // negative: axial step
        accum_ = static_cast<uint16_t>(accum_ + add_neg_);
        lut = axial_;
    } else {  // diagonal step
        accum_ = static_cast<uint16_t>(accum_ + add_pos_);
        lut = diag_;
    }
    const uint32_t off = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(regs_[8 + lut])));
    addr_ = (addr_ + off) & (kVideoRamSize - 1);
}

void LineDraw::state(StateIO& io) {
    io(regs_); io(colour_); io(start_delay_); io(start_set_); io(pending_); io(running_); io(addr_);
    io(count_); io(accum_); io(diag_); io(axial_); io(add_pos_); io(add_neg_); io(phase_);
}

}  // namespace osca
