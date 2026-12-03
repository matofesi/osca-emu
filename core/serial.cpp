#include "core/serial.h"

namespace osca {

namespace {
constexpr uint32_t kClockHz = 16000000;
constexpr int kBauds[4] = {57600, 115200, 14400, 28800};  // sys_baud_rate bits 1:0
}  // namespace

void SerialPort::reset() {
    // 115200 at power-up: nothing in the ROM, bootcode or FLOS writes the register on a normal
    // boot, and FLOS documents 115200 as its default (BAUD.FLX switches to 57600).
    baud_sel_ = 1;
    rx_data_ = rx_byte_ = tx_byte_ = 0;
    rx_full_ = false;
    rx_clocks_ = tx_clocks_ = 0;
}

int SerialPort::baud() const { return kBauds[baud_sel_ & 3]; }

uint32_t SerialPort::byte_clocks() const { return kClockHz * 10 / static_cast<uint32_t>(baud()); }

void SerialPort::write_data(uint8_t value) {
    tx_byte_ = value;
    tx_clocks_ = byte_clocks();
}

uint8_t SerialPort::read_data() {
    rx_full_ = false;
    return rx_data_;
}

void SerialPort::state(StateIO& io) {
    io(baud_sel_); io(rx_data_); io(rx_byte_); io(tx_byte_); io(rx_full_); io(rx_clocks_); io(tx_clocks_);
    io(rx_count_); io(status_reads_);
}

}  // namespace osca
