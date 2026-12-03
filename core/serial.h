// RS232 serial port (ports $04, $05 bits 6-7, $0C), timed at the selected baud rate.
//
// One byte takes 10 bit times (start, 8 data, stop). Receive: a one-byte buffer; when a byte
// arrives the "byte received" flag ($05 bit 6, the serial IRQ source) is set and reading $04
// clears it. A byte arriving while the flag is still set overwrites the buffer (overrun), as on
// the hardware. Transmit: writing $04 starts a byte; $05 bit 7 is set while it is being sent.
//
// Host side: bytes from the "PC" are queued with host_send() and enter at the line rate;
// bytes the OSCA sends are collected for take_output().
#pragma once

#include <cstdint>
#include <deque>
#include <vector>

#include "core/state.h"

namespace osca {

class SerialPort {
public:
    void reset();
    void state(StateIO& io);  // the host-side queues are not included

    // Ports.
    void write_data(uint8_t value);       // $04 W
    uint8_t read_data();                  // $04 R (clears the received flag)
    uint8_t peek_data() const { return rx_data_; }
    void write_baud(uint8_t value) { baud_sel_ = value & 3; }
    uint8_t flags() const {               // $05 bits 6-7
        return static_cast<uint8_t>((rx_full_ ? 0x40 : 0) | (tx_clocks_ ? 0x80 : 0));
    }
    bool irq() const { return rx_full_; }
    // Reads of the status port ($05) so far: a receiver polling for a byte shows up here (the
    // built-in sender waits for this before it starts, so no byte is sent before RX listens).
    void count_status_read() { ++status_reads_; }
    uint64_t status_reads() const { return status_reads_; }
    int baud() const;

    // One master clock.
    void tick() {
        if (tx_clocks_ && --tx_clocks_ == 0) {
            out_.push_back(tx_byte_);
        }
        if (rx_clocks_) {
            if (--rx_clocks_ == 0) {
                rx_data_ = rx_byte_;
                rx_full_ = true;
                ++rx_count_;
            }
        } else if (!in_.empty()) {
            rx_byte_ = in_.front();
            in_.pop_front();
            rx_clocks_ = byte_clocks();
        }
    }

    // Host side.
    void host_send(const uint8_t* data, size_t n) { in_.insert(in_.end(), data, data + n); }
    size_t host_pending() const { return in_.size() + (rx_clocks_ ? 1 : 0); }
    void take_output(std::vector<uint8_t>& out) {
        out.insert(out.end(), out_.begin(), out_.end());
        out_.clear();
    }
    void clear_host_queues() { in_.clear(); out_.clear(); }
    uint64_t bytes_received() const { return rx_count_; }  // by the OSCA

private:
    uint32_t byte_clocks() const;

    uint8_t baud_sel_ = 1;
    uint8_t rx_data_ = 0, rx_byte_ = 0, tx_byte_ = 0;
    bool rx_full_ = false;
    uint32_t rx_clocks_ = 0, tx_clocks_ = 0;
    uint64_t rx_count_ = 0;
    uint64_t status_reads_ = 0;
    std::deque<uint8_t> in_;     // host -> OSCA, waiting
    std::vector<uint8_t> out_;   // OSCA -> host, sent
};

}  // namespace osca
