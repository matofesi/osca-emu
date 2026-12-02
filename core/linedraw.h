// OSCA line draw engine: hardware Bresenham into chunky video memory.
//
// Registers ($220-$23F, 16-bit little endian):
//   $220/$228  reg0/4: decision add when the accumulator is >= 0: 2*(dy-dx) (or 2*(dx-dy) if dy >= dx)
//   $222/$22A  reg1/5: decision add when the accumulator is < 0:  2*dy      (or 2*dx)
//   $224/$22C  reg2/6: start address bits 15:0
//   $226/$22E  reg3/7: 15 = address bit 16 (legacy, OR'd into bit 9), 14 = dy >= dx, 13 = "dy negative",
//                      12 = dx negative, 11:9 = address bits 18:16, 8:0 = length: the number
//                      of pixels plotted (the major-axis delta: the end point is not drawn,
//                      so chained segments do not overlap; 0 plots nothing).
//                      Writing the MSB starts the line with that register set.
//   $230-$23F  LUT of eight address offsets: 0 up-right, 1 up-left, 2 down-right, 3 down-left,
//              4 right, 5 left, 6 up, 7 down (for the display width in use).
// Colour: $20B. One pixel every 2 clocks.
//
// Vertical direction: the manual calls bit 13 "dy negative", but with bit 13 set the hardware
// steps DOWN (towards higher addresses). Evidence: 3dwire (Phil Ruston) centres its wireframe on
// screen only this way - all of its 5568 lines in a test run stay inside the 288x216 buffer,
// against 60% the other way, whose lines run over the font at VRAM $00000 and wreck the scroller.
// So software's "dy" is y0 - y1 in screen terms (y up).
//
// From the schematic (line_draw_600): a 16-bit decision accumulator tested on
// its sign bit (loaded from reg0 at the start), a pixel counter loaded with the length, and a 19-bit address adder fed by the LUT.
// The MSB write of reg3/reg7 sets a flag that runs force_reg_d (load the pixel counter,
// clear accumulator and address), force_reg_c (load the address), force_reg_a (accumulator
// = reg0, pending) on the next main clocks. The counter counts down once per pixel and the
// line ends when it reaches 0, so `length` pixels are written.
// LUT index (phase B): sign clear -> bit13*2 + bit12; sign set -> 4 + bit12 (shallow) or
// 6 + bit13 (steep). Matches the code below.
#pragma once

#include "core/state.h"
#include <array>
#include <cstdint>

namespace osca {

struct Memory;

class LineDraw {
public:
    explicit LineDraw(Memory& mem) : mem_(mem) {}

    void reset();
    void state(StateIO& io);
    void write_reg(uint16_t addr, uint8_t value);  // $20B (colour), $220-$23F
    void tick();  // one master clock (call only when the engine may use video memory)

    bool busy() const { return running_ || start_delay_ > 0 || pending_ >= 0; }

    // Debug
    uint16_t reg(int i) const { return regs_[i & 15]; }
    uint8_t colour() const { return colour_; }
    uint32_t address() const { return addr_; }
    int remaining() const { return count_; }

private:
    void latch(int set);
    void start_next();

    Memory& mem_;
    std::array<uint16_t, 16> regs_{};  // [0..7] = $220-$22F, [8..15] = LUT $230-$23F
    uint8_t colour_ = 0;

    int start_delay_ = 0;  // clocks until the parameters of start_set_ are latched
    int start_set_ = 0;
    int pending_ = -1;     // register set waiting for the running line to finish
    bool running_ = false;
    uint32_t addr_ = 0;
    int count_ = 0;
    uint16_t accum_ = 0;
    int diag_ = 0, axial_ = 0;  // LUT indices
    uint16_t add_pos_ = 0, add_neg_ = 0;
    bool phase_ = false;
};

}  // namespace osca
