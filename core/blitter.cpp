#include "core/blitter.h"

#include "core/machine.h"

namespace osca {

namespace {
int signed_modulo(uint8_t low, uint8_t misc_bits) {
    // misc_bits: bit 0 = modulo bit 8, bit 1 = modulo bit 9 (sign)
    int m = low | ((misc_bits & 3) << 8);
    if (m & 0x200) {
        m -= 0x400;
    }
    return m;
}
}  // namespace

void Blitter::reset() {
    src_loc_ = dst_loc_ = 0;
    src_mod_ = dst_mod_ = height_ = width_ = misc_ = src_msb_ = dst_msb_ = 0;
    busy_ = false;
    phase_ = false;
}

void Blitter::write_reg(uint16_t addr, uint8_t value) {
    switch (addr) {
        case 0x210: src_loc_ = static_cast<uint16_t>((src_loc_ & 0xFF00) | value); break;
        case 0x211: src_loc_ = static_cast<uint16_t>((src_loc_ & 0x00FF) | (value << 8)); break;
        case 0x212: dst_loc_ = static_cast<uint16_t>((dst_loc_ & 0xFF00) | value); break;
        case 0x213: dst_loc_ = static_cast<uint16_t>((dst_loc_ & 0x00FF) | (value << 8)); break;
        case 0x214: src_mod_ = value; break;
        case 0x215: dst_mod_ = value; break;
        case 0x216: height_ = value; break;
        case 0x217: width_ = value; start(); break;
        case 0x218: misc_ = value; break;
        case 0x219: src_msb_ = value; break;
        case 0x21A: dst_msb_ = value; break;
        default: break;
    }
}

void Blitter::start() {
    src_ = (static_cast<uint32_t>(src_msb_ & 7) << 16) | src_loc_ | ((misc_ & 0x10) ? 0x10000u : 0u);
    dst_ = (static_cast<uint32_t>(dst_msb_ & 7) << 16) | dst_loc_ | ((misc_ & 0x20) ? 0x10000u : 0u);
    dir_ = (misc_ & 0x40) ? 1 : -1;
    src_step_ = dir_ * signed_modulo(src_mod_, misc_ & 3);
    dst_step_ = dir_ * signed_modulo(dst_mod_, (misc_ >> 2) & 3);
    transparent_ = misc_ & 0x80;
    x_left_ = width_ + 1;
    y_left_ = height_ + 1;
    phase_ = false;
    busy_ = true;
}

void Blitter::tick() {
    if (!busy_) {
        return;
    }
    phase_ = !phase_;
    if (!phase_) {
        return;  // one byte every 2 clocks
    }
    constexpr uint32_t kMask = kVideoRamSize - 1;
    const uint8_t b = mem_.vram[src_ & kMask];
    if (!(transparent_ && b == 0)) {
        mem_.vram[dst_ & kMask] = b;
    }
    src_ += dir_;
    dst_ += dir_;
    if (--x_left_ == 0) {
        src_ += src_step_;
        dst_ += dst_step_;
        if (--y_left_ == 0) {
            busy_ = false;
            return;
        }
        x_left_ = width_ + 1;
    }
}

void Blitter::state(StateIO& io) {
    io(src_loc_); io(dst_loc_); io(src_mod_); io(dst_mod_); io(height_); io(width_); io(misc_);
    io(src_msb_); io(dst_msb_); io(busy_); io(phase_); io(src_); io(dst_); io(dir_); io(src_step_);
    io(dst_step_); io(x_left_); io(y_left_); io(transparent_);
}

}  // namespace osca
