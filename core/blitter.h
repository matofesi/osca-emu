// OSCA blitter: rectangular copies within video RAM ($210-$21A).
//
// - One byte every 2 master clocks.
// - 19-bit source/destination addresses (bit 16 is also OR'd from blit_misc bits 4/5).
// - Ascending or descending; 10-bit signed modulos (sign flipped by the direction).
// - Optional transparency: zero source bytes are not written.
// - Writing blit_width starts the blit. The user registers are not modified by a blit.
//
// Simplification (P1): the blitter is not paused during the video data fetch.
#pragma once

#include "core/state.h"
#include <cstdint>

namespace osca {

struct Memory;

class Blitter {
public:
    explicit Blitter(Memory& mem) : mem_(mem) {}

    void reset();
    void state(StateIO& io);
    void write_reg(uint16_t addr, uint8_t value);  // $210-$21A
    void tick();
    bool busy() const { return busy_; }

    // --- Debug access ---
    uint16_t src_loc() const { return src_loc_; }
    uint16_t dst_loc() const { return dst_loc_; }
    uint8_t src_mod() const { return src_mod_; }
    uint8_t dst_mod() const { return dst_mod_; }
    uint8_t height() const { return height_; }
    uint8_t width() const { return width_; }
    uint8_t misc() const { return misc_; }
    uint8_t src_msb() const { return src_msb_; }
    uint8_t dst_msb() const { return dst_msb_; }

private:
    void start();

    Memory& mem_;

    // Registers
    uint16_t src_loc_ = 0;
    uint16_t dst_loc_ = 0;
    uint8_t src_mod_ = 0;
    uint8_t dst_mod_ = 0;
    uint8_t height_ = 0;
    uint8_t width_ = 0;
    uint8_t misc_ = 0;
    uint8_t src_msb_ = 0;
    uint8_t dst_msb_ = 0;

    // Operation in progress
    bool busy_ = false;
    bool phase_ = false;
    uint32_t src_ = 0;
    uint32_t dst_ = 0;
    int dir_ = 1;
    int src_step_ = 0;  // added at the end of each line
    int dst_step_ = 0;
    int x_left_ = 0;
    int y_left_ = 0;
    bool transparent_ = false;
};

}  // namespace osca
