#include "core/ps2.h"

#include <algorithm>

namespace osca {

namespace {
constexpr uint64_t kMs = 1000;  // device ticks per millisecond

bool odd_parity_bit(uint8_t b) {
    int ones = 0;
    for (int i = 0; i < 8; ++i) {
        ones += (b >> i) & 1;
    }
    return (ones & 1) == 0;  // parity bit makes the total number of ones odd
}
}  // namespace

// ---------------------------------------------------------------------------
// Line protocol
// ---------------------------------------------------------------------------

void Ps2Device::reset() {
    state_ = State::Idle;
    tx_.clear();
    shift_ = 0;
    bit_ = 0;
    timer_ = 0;
    phase_low_ = false;
    dev_clk_low_ = dev_data_low_ = false;
    byte_ready_ = false;
    byte_out_ = 0;
    host_clk_was_low_ = false;
    now_ = 0;
}

void Ps2Device::start_sending() {
    const uint8_t b = tx_.front();
    // Frame: start (0), 8 data bits LSB first, odd parity, stop (1).
    shift_ = static_cast<uint16_t>((b << 1) | (odd_parity_bit(b) ? 0x200 : 0) | 0x400);
    bit_ = 0;
    state_ = State::Sending;
    phase_low_ = false;
    timer_ = 1;  // first edge on the next tick
}

void Ps2Device::finish_receive() {
    const uint8_t b = static_cast<uint8_t>(shift_ & 0xFF);
    const bool parity = (shift_ >> 8) & 1;
    if (parity != odd_parity_bit(b)) {
        tx_.push_front(0xFE);  // ask the host to resend
        return;
    }
    on_command(b);
}

void Ps2Device::tick(bool host_clk_low, bool host_data_low) {
    ++now_;
    switch (state_) {
        case State::Idle:
            dev_clk_low_ = dev_data_low_ = false;
            if (host_clk_low) {
                host_clk_was_low_ = true;  // inhibited
                return;
            }
            if (host_clk_was_low_) {
                host_clk_was_low_ = false;
                if (host_data_low) {  // request to send
                    state_ = State::RtsWait;
                    timer_ = kHalfBit;
                    return;
                }
            }
            if (host_data_low) {
                return;
            }
            on_idle_tick();
            if (!tx_.empty()) {
                start_sending();
            }
            return;

        case State::Sending:
            // The host may abort a transmission by pulling the clock low (while we release it).
            if (host_clk_low && !dev_clk_low_ && bit_ < 10) {
                dev_clk_low_ = dev_data_low_ = false;
                state_ = State::Idle;
                host_clk_was_low_ = true;
                return;  // byte stays queued and is sent again later
            }
            if (--timer_ != 0) {
                return;
            }
            if (!phase_low_) {
                if (bit_ == 11) {
                    // Frame complete.
                    dev_clk_low_ = dev_data_low_ = false;
                    last_sent_ = tx_.front();
                    tx_.pop_front();
                    byte_out_ = last_sent_;
                    byte_ready_ = true;
                    state_ = State::Idle;
                    return;
                }
                dev_data_low_ = !((shift_ >> bit_) & 1);
                dev_clk_low_ = true;  // falling edge: host samples the bit
                phase_low_ = true;
            } else {
                dev_clk_low_ = false;
                phase_low_ = false;
                ++bit_;
            }
            timer_ = kHalfBit;
            return;

        case State::RtsWait:
            if (--timer_ != 0) {
                return;
            }
            state_ = State::Receiving;
            shift_ = 0;
            bit_ = 0;
            phase_low_ = false;
            timer_ = 1;
            return;

        case State::Receiving:
            if (--timer_ != 0) {
                return;
            }
            if (!phase_low_) {
                dev_clk_low_ = true;  // host changes data while the clock is low
                phase_low_ = true;
            } else {
                dev_clk_low_ = false;  // rising edge: sample
                phase_low_ = false;
                if (!host_data_low) {
                    shift_ |= static_cast<uint16_t>(1u << bit_);
                }
                if (++bit_ == 10) {  // 8 data + parity + stop received
                    state_ = State::Ack;
                    bit_ = 0;
                }
            }
            timer_ = kHalfBit;
            return;

        case State::Ack:
            if (--timer_ != 0) {
                return;
            }
            if (bit_ == 0) {
                dev_data_low_ = true;  // acknowledge
                dev_clk_low_ = true;
                bit_ = 1;
                timer_ = kHalfBit;
            } else {
                dev_clk_low_ = dev_data_low_ = false;
                state_ = State::Idle;
                finish_receive();
            }
            return;
    }
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

void Ps2Keyboard::reset() {
    Ps2Device::reset();
    enabled_ = true;
    expect_arg_ = 0;
    leds_ = 0;
    typematic_ = 0x2B;
    repeat_len_ = 0;
    pending_bat_at_ = 0;
}

uint64_t Ps2Keyboard::repeat_delay_clocks() const {
    return static_cast<uint64_t>(((typematic_ >> 5) & 3) + 1) * 250 * kMs;
}

uint64_t Ps2Keyboard::repeat_period_clocks() const {
    const int a = typematic_ & 7;
    const int b = (typematic_ >> 3) & 3;
    // period = (8 + A) * 2^B * 4.17 ms
    return static_cast<uint64_t>((8 + a) * (1 << b) * 4.17 * kMs);
}

void Ps2Keyboard::key_make(const uint8_t* bytes, int n) {
    if (!enabled_ || n <= 0) {
        return;
    }
    for (int i = 0; i < n; ++i) {
        send(bytes[i]);
    }
    // Typematic repeat of the most recently pressed key (not for Pause, which starts with $E1).
    if (bytes[0] != 0xE1 && n <= 4) {
        std::copy(bytes, bytes + n, repeat_bytes_);
        repeat_len_ = n;
        repeat_at_ = now_ + repeat_delay_clocks();
    }
}

void Ps2Keyboard::key_break(const uint8_t* bytes, int n) {
    if (!enabled_ || n <= 0) {
        return;
    }
    for (int i = 0; i < n; ++i) {
        send(bytes[i]);
    }
    if (repeat_len_ && repeat_bytes_[repeat_len_ - 1] == bytes[n - 1]) {
        repeat_len_ = 0;
    }
}

void Ps2Keyboard::on_idle_tick() {
    if (pending_bat_at_ && now_ >= pending_bat_at_) {
        pending_bat_at_ = 0;
        send(0xAA);  // self-test passed
    }
    if (repeat_len_ && now_ >= repeat_at_ && pending_bytes() == 0) {
        for (int i = 0; i < repeat_len_; ++i) {
            send(repeat_bytes_[i]);
        }
        repeat_at_ = now_ + repeat_period_clocks();
    }
}

void Ps2Keyboard::on_command(uint8_t b) {
    if (expect_arg_) {
        const int cmd = expect_arg_;
        expect_arg_ = 0;
        switch (cmd) {
            case 0xED: leds_ = b & 7; send(0xFA); return;
            case 0xF3: typematic_ = b & 0x7F; send(0xFA); return;
            case 0xF0:
                send(0xFA);
                if (b == 0) send(0x02);  // query: scancode set 2
                return;
            default: break;
        }
    }
    switch (b) {
        case 0xFF:  // reset
            clear_output();
            repeat_len_ = 0;
            leds_ = 0;
            typematic_ = 0x2B;
            enabled_ = true;
            send(0xFA);
            pending_bat_at_ = now_ + 20 * kMs;
            return;
        case 0xEE: send(0xEE); return;  // echo
        case 0xF2: send(0xFA); send(0xAB); send(0x83); return;  // identify
        case 0xF4: enabled_ = true; send(0xFA); return;
        case 0xF5: enabled_ = false; typematic_ = 0x2B; repeat_len_ = 0; send(0xFA); return;
        case 0xF6: typematic_ = 0x2B; send(0xFA); return;
        case 0xED:
        case 0xF3:
        case 0xF0:
            expect_arg_ = b;
            send(0xFA);
            return;
        default:
            send(0xFA);
            return;
    }
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

void Ps2Mouse::reset() {
    Ps2Device::reset();
    streaming_ = false;
    expect_arg_ = 0;
    buttons_ = 0;
    sample_rate_ = 100;
    resolution_ = 2;
    pending_bat_at_ = 0;
}

void Ps2Mouse::on_idle_tick() {
    if (pending_bat_at_ && now_ >= pending_bat_at_) {
        pending_bat_at_ = 0;
        send(0xAA);
        send(0x00);  // device ID
    }
}

void Ps2Mouse::send_packet(int dx, int dy, uint8_t buttons) {
    uint8_t b0 = static_cast<uint8_t>(0x08 | (buttons & 7));
    if (dx < -255 || dx > 255) b0 |= 0x40;
    if (dy < -255 || dy > 255) b0 |= 0x80;
    dx = std::clamp(dx, -255, 255);
    dy = std::clamp(dy, -255, 255);
    if (dx < 0) b0 |= 0x10;
    if (dy < 0) b0 |= 0x20;
    send(b0);
    send(static_cast<uint8_t>(dx & 0xFF));
    send(static_cast<uint8_t>(dy & 0xFF));
}

bool Ps2Mouse::try_move(int dx, int dy, uint8_t buttons) {
    if (!streaming_ || pending_bytes() > 3) {
        return false;  // not enabled, or the host is not keeping up
    }
    if (dx == 0 && dy == 0 && buttons == buttons_) {
        return true;
    }
    buttons_ = buttons;
    send_packet(dx, dy, buttons);
    return true;
}

void Ps2Mouse::on_command(uint8_t b) {
    if (expect_arg_) {
        const int cmd = expect_arg_;
        expect_arg_ = 0;
        if (cmd == 0xF3) sample_rate_ = b;
        if (cmd == 0xE8) resolution_ = b & 3;
        send(0xFA);
        return;
    }
    switch (b) {
        case 0xFF:  // reset
            clear_output();
            streaming_ = false;
            sample_rate_ = 100;
            resolution_ = 2;
            send(0xFA);
            pending_bat_at_ = now_ + 20 * kMs;
            return;
        case 0xF2: send(0xFA); send(0x00); return;  // get device ID
        case 0xF4: streaming_ = true; send(0xFA); return;
        case 0xF5: streaming_ = false; send(0xFA); return;
        case 0xF6: sample_rate_ = 100; resolution_ = 2; send(0xFA); return;
        case 0xE9:  // status request
            send(0xFA);
            send(static_cast<uint8_t>((streaming_ ? 0x20 : 0) | (buttons_ & 7)));
            send(resolution_);
            send(sample_rate_);
            return;
        case 0xEB: send(0xFA); send_packet(0, 0, buttons_); return;  // read data
        case 0xF3:
        case 0xE8:
            expect_arg_ = b;
            send(0xFA);
            return;
        default:
            send(0xFA);
            return;
    }
}

void Ps2Device::state(StateIO& io) {
    io(now_); io(state_); io.deq(tx_); io(shift_); io(bit_); io(timer_); io(phase_low_); io(dev_clk_low_);
    io(dev_data_low_); io(byte_ready_); io(byte_out_); io(last_sent_); io(host_clk_was_low_);
}

void Ps2Keyboard::state(StateIO& io) {
    Ps2Device::state(io);
    io(enabled_); io(expect_arg_); io(leds_); io(typematic_); io(repeat_bytes_); io(repeat_len_);
    io(repeat_at_); io(pending_bat_at_);
}

void Ps2Mouse::state(StateIO& io) {
    Ps2Device::state(io);
    io(streaming_); io(expect_arg_); io(buttons_); io(sample_rate_); io(resolution_); io(pending_bat_at_);
}

}  // namespace osca
