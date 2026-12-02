// OSCA sound: four Amiga-style DMA channels playing signed 8-bit samples from system RAM.
//
// Per channel (ports $10-$1F, $24-$27):
//   loc     16-bit, sample address bits 16:1 (word address); loc_hi ($24+n) bits 1:0 = bits 18:17
//   len     16-bit, length in words (0 = 65536 words)
//   per     16-bit, master (16 MHz) clocks between sample bytes
//   vol     $00-$40, linear
// sys_audio_enable ($08 W) starts / stops channels. A starting channel latches loc/len; when its
// length counts down to zero it re-reads loc/len (so new values written while it plays take
// effect then) and sets its loop flag ($08 R bits 7:4, cleared by $02 W bits 7:4; any loop flag
// is the audio IRQ source). Panning ($22): bits 7:4 left, 3:0 right, one bit per channel.
//
// Simplifications: samples are read from RAM when the channel steps to them (the hardware
// prefetches two per scanline at the start of the line); the period has no lower limit
// (the hardware's is about 512).
//
// Output: the stereo mix is box-filtered down to the host sample rate (signed 16-bit,
// interleaved L/R); full scale is four channels at $40 on one side.
#pragma once

#include "core/state.h"
#include <array>
#include <cstdint>
#include <vector>

namespace osca {

struct Memory;

class Audio {
public:
    explicit Audio(Memory& mem) : mem_(mem) {}

    void reset();
    void state(StateIO& io);  // output buffer and mute setting not included

    // Ports.
    void write_reg(int index, uint16_t value);  // index 0-15 = ports $10-$1F
    void write_loc_hi(int ch, uint8_t value);   // $24-$27
    void write_enable(uint8_t value);           // $08
    void write_panning(uint8_t value);          // $22
    void clear_loop_flags(uint8_t mask4);       // bits 3:0 = channels (from port $02 bits 7:4)
    uint8_t flags() const;                      // $08 read: 3:0 playing, 7:4 looped
    bool irq() const { return loop_flags_ != 0; }
    uint8_t panning() const { return panning_; }
    // Debugger: channels left out of the output (bit per channel); the hardware state is unaffected.
    void set_mute_mask(uint8_t mask) { mute_ = mask & 0x0F; update_levels(); }
    uint8_t mute_mask() const { return mute_; }

    // One master clock.
    void tick() {
        for (Channel& c : ch_) {
            if (c.playing && --c.count == 0) {
                step(c);
            }
        }
        acc_l_ += level_l_;
        acc_r_ += level_r_;
        ++acc_n_;
        rate_acc_ += static_cast<uint32_t>(out_rate_);
        if (rate_acc_ >= kClockHz) {
            rate_acc_ -= kClockHz;
            emit();
        }
    }

    // Host output.
    void set_output_rate(int hz) { out_rate_ = hz; }
    int output_rate() const { return out_rate_; }
    // Moves the samples produced so far (interleaved L/R int16) to `out` (appended).
    void take_samples(std::vector<int16_t>& out);
    size_t pending_frames() const { return buf_.size() / 2; }

    // Debug.
    struct ChannelInfo {
        uint32_t loc;       // registers: byte address
        uint32_t len;       // bytes
        uint16_t per;
        uint8_t vol;
        bool playing;
        uint32_t pos;       // byte address of the current sample
        uint32_t remaining; // bytes left before the reload
        int8_t sample;
    };
    ChannelInfo channel(int i) const;

private:
    static constexpr uint32_t kClockHz = 16000000;
    static constexpr size_t kMaxBuffered = 48000 * 2 * 2;  // 2 s of stereo: drop older samples beyond

    struct Channel {
        uint16_t loc = 0, len = 0, per = 0;
        uint8_t loc_hi = 0, vol = 0;
        bool playing = false;
        uint32_t pos = 0;        // byte address of the current sample
        uint32_t remaining = 0;  // bytes left, including the current one
        uint32_t count = 0;      // clocks until the next sample
        int8_t sample = 0;
    };

    uint32_t reg_address(const Channel& c) const;
    uint32_t reg_length(const Channel& c) const { return (c.len ? c.len : 0x10000u) * 2; }
    void start(Channel& c);
    void step(Channel& c);
    void fetch(Channel& c);
    void update_levels();
    void emit();

    Memory& mem_;
    std::array<Channel, 4> ch_{};
    uint8_t enable_ = 0;
    uint8_t loop_flags_ = 0;
    uint8_t panning_ = 0x5A;  // channels 0, 2 left; 1, 3 right
    uint8_t mute_ = 0;

    int32_t level_l_ = 0, level_r_ = 0;
    int64_t acc_l_ = 0, acc_r_ = 0;
    uint32_t acc_n_ = 0;
    int out_rate_ = 48000;
    uint32_t rate_acc_ = 0;
    std::vector<int16_t> buf_;
};

}  // namespace osca
