// Sound system tests.
#include <cstdlib>
#include <vector>

#include "core/machine.h"
#include "core/osca_defs.h"
#include "tests/testing.h"

using osca::Machine;

namespace {

// OUT (C),r with B = high byte: 16-bit register write.
void out16(Machine& m, uint8_t port, uint16_t v) {
    m.port_write(static_cast<uint16_t>((v & 0xFF00) | port), static_cast<uint8_t>(v));
}

void setup_channel(Machine& m, int ch, uint32_t addr, uint16_t words, uint16_t per, uint8_t vol) {
    const uint8_t base = static_cast<uint8_t>(0x10 + ch * 4);
    out16(m, base, static_cast<uint16_t>(addr >> 1));
    out16(m, static_cast<uint8_t>(base + 1), words);
    out16(m, static_cast<uint8_t>(base + 2), per);
    m.port_write(static_cast<uint8_t>(base + 3), vol);
    m.port_write(static_cast<uint8_t>(0x24 + ch), static_cast<uint8_t>(addr >> 17));
}

}  // namespace

TEST(audio_plays_loops_and_flags) {
    Machine m;
    // 4 bytes at $40000: +100, -100, +50, -50. 2 words, 1000 clocks per sample.
    const int8_t wave[4] = {100, -100, 50, -50};
    for (int i = 0; i < 4; ++i) m.mem.sys[0x40000 + i] = static_cast<uint8_t>(wave[i]);
    setup_channel(m, 0, 0x40000, 2, 1000, 0x40);
    m.port_write(osca::port::kAudio, 0x01);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x01, 0x01);
    auto ch = m.audio().channel(0);
    CHECK_EQ(ch.sample, 100);
    m.run(1000);
    CHECK_EQ(m.audio().channel(0).sample, -100);
    // Move the registers while it plays: picked up at the end of the 4 bytes, with a loop flag.
    for (int i = 0; i < 2; ++i) m.mem.sys[0x50000 + i] = 7;
    setup_channel(m, 0, 0x50000, 1, 1000, 0x40);
    m.run(2000);
    CHECK_EQ(m.audio().channel(0).sample, -50);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x10, 0);
    m.run(1000);
    CHECK_EQ(m.audio().channel(0).sample, 7);
    CHECK_EQ(m.audio().channel(0).pos, 0x50000u);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x10, 0x10);
    // The loop flag is the audio IRQ source; port $02 bit 4 clears it.
    m.port_write(osca::port::kIrqPs2Flags, osca::irq::kAudio);
    CHECK(m.int_line());
    m.port_write(osca::port::kKeyboardData, 0x10);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x10, 0);
    CHECK(!m.int_line());
    m.port_write(osca::port::kAudio, 0x00);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x01, 0);
}

TEST(audio_mix_and_panning) {
    Machine m;
    m.mem.sys[0x20000] = 64;  // constant level, 1 word
    m.mem.sys[0x20001] = 64;
    setup_channel(m, 0, 0x20000, 1, 500, 0x40);  // ch0: left by default
    setup_channel(m, 1, 0x20000, 1, 500, 0x20);  // ch1: right, half volume
    m.port_write(osca::port::kAudio, 0x03);
    m.run(16000);
    std::vector<int16_t> s;
    m.audio().take_samples(s);
    CHECK(s.size() >= 80);  // ~1 ms at 48 kHz, stereo
    CHECK_EQ(s[s.size() - 2], 64 * 64);
    CHECK_EQ(s[s.size() - 1], 64 * 32);
    m.port_write(osca::port::kAudioPanning, 0x30);  // both channels left only
    m.run(16000);
    s.clear();
    m.audio().take_samples(s);
    CHECK_EQ(s[s.size() - 2], 64 * 64 + 64 * 32);
    CHECK_EQ(s[s.size() - 1], 0);
}

TEST(audio_period_sets_the_rate) {
    Machine m;
    for (int i = 0; i < 0x2000; ++i) m.mem.sys[0x30000 + i] = static_cast<uint8_t>(i);
    setup_channel(m, 2, 0x30000, 0x1000, 725, 0x40);  // ~22069 Hz
    m.port_write(osca::port::kAudio, 0x04);
    m.run(16000000 / 10);  // 0.1 s
    const uint32_t played = m.audio().channel(2).pos - 0x30000;
    CHECK(std::abs(static_cast<int>(played) - 2206) <= 2);
}

TEST(audio_debug_mute_leaves_state_alone) {
    Machine m;
    m.mem.sys[0x20000] = 64;
    m.mem.sys[0x20001] = 64;
    setup_channel(m, 0, 0x20000, 1, 500, 0x40);  // left
    m.port_write(osca::port::kAudio, 0x01);
    m.audio().set_mute_mask(0x01);
    m.run(16000);
    std::vector<int16_t> s;
    m.audio().take_samples(s);
    CHECK_EQ(s[s.size() - 2], 0);
    CHECK_EQ(m.port_read(osca::port::kAudio) & 0x01, 0x01);  // still playing
    m.audio().set_mute_mask(0);
    m.run(16000);
    s.clear();
    m.audio().take_samples(s);
    CHECK_EQ(s[s.size() - 2], 64 * 64);
}
