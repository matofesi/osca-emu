// PS/2 keyboard and mouse device models, at the clock/data line level.
//
// Both lines are open collector: a line is low if the host (the FPGA, under CPU
// control via port $03) or the device pulls it low.
//
// Device -> host: the device clocks out 11 bits (start, 8 data LSB first, odd parity,
// stop) at ~12.5 kHz. It only starts when both lines are high, and aborts (and later
// retransmits) if the host pulls the clock low during the first 10 bits. The OSCA
// receiver keeps the clock low while its "byte received" flag is set, which stops the
// device from sending the next byte until the CPU has read this one.
//
// Host -> device: the host pulls the clock low (inhibit), pulls data low and releases
// the clock ("request to send"). The device then generates 11 clock pulses, sampling
// 8 data bits, parity and stop on each rising edge, and acknowledges by pulling data low.
#pragma once

#include "core/state.h"
#include <cstdint>
#include <deque>

namespace osca {

class Ps2Device {
public:
    virtual ~Ps2Device() = default;

    // The devices are clocked at 1 MHz (every 16th master clock); PS/2 timing is far coarser.
    static constexpr uint32_t kTickHz = 1'000'000;
    // Half of one PS/2 clock period, in device ticks (12.5 kHz clock).
    static constexpr uint32_t kHalfBit = 40;

    virtual void reset();
    virtual void state(StateIO& io);

    // Advance one device tick (1 us). host_clk_low / host_data_low: the host is pulling the line low.
    void tick(bool host_clk_low, bool host_data_low);

    // Lines as driven by the device (true = device pulls the line low).
    bool clk_low() const { return dev_clk_low_; }
    bool data_low() const { return dev_data_low_; }

    // A byte that has been fully clocked out to the host this tick.
    bool has_byte() const { return byte_ready_; }
    uint8_t take_byte() {
        byte_ready_ = false;
        return byte_out_;
    }

    size_t pending_bytes() const { return tx_.size(); }

protected:
    void send(uint8_t b) { tx_.push_back(b); }
    void clear_output() { tx_.clear(); }
    // A complete byte received from the host (parity checked).
    virtual void on_command(uint8_t b) = 0;
    // Called every tick while the device is idle (for typematic repeat etc).
    virtual void on_idle_tick() {}

    uint64_t now_ = 0;  // ticks (us) since reset

private:
    enum class State { Idle, Sending, RtsWait, Receiving, Ack };

    State state_ = State::Idle;
    std::deque<uint8_t> tx_;
    uint16_t shift_ = 0;      // bits being sent / received
    int bit_ = 0;             // bit index
    uint32_t timer_ = 0;      // clocks until the next half-bit edge
    bool phase_low_ = false;  // currently in the clock-low half
    bool dev_clk_low_ = false;
    bool dev_data_low_ = false;
    bool byte_ready_ = false;
    uint8_t byte_out_ = 0;
    uint8_t last_sent_ = 0xAA;
    bool host_clk_was_low_ = false;

    void start_sending();
    void finish_receive();
};

class Ps2Keyboard : public Ps2Device {
public:
    void reset() override;
    void state(StateIO& io) override;

    // Host key events: complete set-2 byte sequences (e.g. {0xE0, 0x75} make, {0xE0, 0xF0, 0x75} break).
    void key_make(const uint8_t* bytes, int n);
    void key_break(const uint8_t* bytes, int n);

    uint8_t leds() const { return leds_; }  // bit 0 scroll, 1 num, 2 caps

protected:
    void on_command(uint8_t b) override;
    void on_idle_tick() override;

private:
    bool enabled_ = true;
    int expect_arg_ = 0;  // command waiting for an argument byte
    uint8_t leds_ = 0;
    uint8_t typematic_ = 0x2B;  // default: 500 ms delay, 10.9 cps
    uint8_t repeat_bytes_[4] = {};
    int repeat_len_ = 0;
    uint64_t repeat_at_ = 0;
    uint64_t pending_bat_at_ = 0;  // when to send the $AA self-test result after a reset

    uint64_t repeat_delay_clocks() const;
    uint64_t repeat_period_clocks() const;
};

class Ps2Mouse : public Ps2Device {
public:
    void reset() override;
    void state(StateIO& io) override;

    // Host mouse motion (dx right-positive, dy up-positive) and buttons (bit 0 left, 1 right, 2 middle).
    // Returns false if the packet was not queued (mouse not enabled or host not keeping up):
    // the caller should keep accumulating the motion.
    void move(int dx, int dy, uint8_t buttons) { (void)try_move(dx, dy, buttons); }
    bool try_move(int dx, int dy, uint8_t buttons);
    bool streaming() const { return streaming_; }

protected:
    void on_command(uint8_t b) override;

private:
    bool streaming_ = false;
    int expect_arg_ = 0;
    uint8_t buttons_ = 0;
    uint8_t sample_rate_ = 100;
    uint8_t resolution_ = 2;
    uint64_t pending_bat_at_ = 0;
    void send_packet(int dx, int dy, uint8_t buttons);

    void on_idle_tick() override;
};

}  // namespace osca
