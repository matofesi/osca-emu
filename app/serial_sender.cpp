#include "app/serial_sender.h"

#include <fstream>
#include <iterator>

#include "core/serial.h"

namespace {
constexpr uint64_t kClockHz = 16000000;

uint16_t crc16(const uint8_t* p, size_t n) {  // FLOS crc_checksum: CCITT, start $FFFF
    uint32_t hl = 0xFFFF;
    for (size_t i = 0; i < n; ++i) {
        hl ^= static_cast<uint32_t>(p[i]) << 8;
        for (int k = 0; k < 8; ++k) {
            hl <<= 1;
            if (hl > 0xFFFF) hl = (hl & 0xFFFF) ^ 0x1021;
        }
    }
    return static_cast<uint16_t>(hl);
}
}  // namespace

bool SerialSender::start(const std::string& path, uint64_t start_clock, std::string* error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (error) *error = "can't read " + path;
        return false;
    }
    data_.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (data_.empty()) {
        if (error) *error = path + " is empty";
        return false;
    }
    name_ = path.substr(path.find_last_of("/\\") + 1);
    if (name_.size() > 16) name_.resize(15);  // as v6-send
    blocks_ = (data_.size() + 255) / 256;
    next_block_ = 0;
    start_clock_ = start_clock;
    resp_.clear();
    poll_armed_ = false;
    ok_ = false;
    message_ = "Sending " + name_ + "...";
    phase_ = Phase::Waiting;
    return true;
}

void SerialSender::cancel() {
    phase_ = Phase::Idle;
    message_ = "Transfer cancelled";
}

int SerialSender::percent() const {
    return blocks_ ? static_cast<int>(100 * (next_block_ > 0 ? next_block_ - 1 : 0) / blocks_) : 0;
}

void SerialSender::send_block(osca::SerialPort& port, size_t index, uint64_t clock) {
    uint8_t block[258] = {};
    if (index == 0) {  // header
        for (size_t i = 0; i < 16; ++i) block[i] = i < name_.size() ? static_cast<uint8_t>(name_[i]) : ' ';
        const uint32_t len = static_cast<uint32_t>(data_.size());
        for (int i = 0; i < 4; ++i) block[16 + i] = static_cast<uint8_t>(len >> (8 * i));
        const char* tag = "Z80P.FHEADER";
        for (int i = 0; i < 12; ++i) block[20 + i] = static_cast<uint8_t>(tag[i]);
    } else {
        const size_t off = (index - 1) * 256;
        for (size_t i = 0; i < 256 && off + i < data_.size(); ++i) block[i] = data_[off + i];
    }
    const uint16_t crc = crc16(block, 256);
    block[256] = static_cast<uint8_t>(crc);
    block[257] = static_cast<uint8_t>(crc >> 8);
    port.host_send(block, sizeof(block));
    next_block_ = index + 1;
    deadline_ = clock + 3 * kClockHz + 258 * 10 * kClockHz / 14400;  // 3 s after the slowest line rate
}

bool SerialSender::pump(osca::SerialPort& port, uint64_t clock) {
    if (phase_ == Phase::Idle) return false;
    if (phase_ == Phase::Waiting) {
        if (clock < start_clock_) return false;
        if (!poll_armed_) {
            poll_armed_ = true;
            poll_base_ = port.status_reads();
            poll_clock_ = clock;
            return false;
        }
        // RX polls the status port thousands of times a second; a few reads in 10 ms are enough.
        if (port.status_reads() < poll_base_ + 50) {
            if (clock > poll_clock_ + 5 * kClockHz) {
                phase_ = Phase::Idle;
                message_ = "Transfer failed: FLOS is not waiting in RX";
                return true;
            }
            return false;
        }
        std::vector<uint8_t> junk;
        port.take_output(junk);  // anything sent before the transfer is not an answer
        send_block(port, 0, clock);
        phase_ = Phase::Acking;
        return false;
    }
    port.take_output(resp_);
    while (resp_.size() >= 2) {
        const uint8_t a = resp_[0], b = resp_[1];
        resp_.erase(resp_.begin(), resp_.begin() + 2);
        if (a == 'W' && b == 'W') {  // receiver asks for time
            deadline_ = clock + 15 * kClockHz;
            continue;
        }
        if (a != 'O' || b != 'K') {
            phase_ = Phase::Idle;
            message_ = std::string("Transfer failed: FLOS answered '") + static_cast<char>(a) + static_cast<char>(b) + "'";
            return true;
        }
        if (next_block_ > blocks_) {  // the last block's OK
            phase_ = Phase::Idle;
            ok_ = true;
            message_ = "Sent " + name_ + " (" + std::to_string(data_.size()) + " bytes)";
            return true;
        }
        send_block(port, next_block_, clock);
    }
    if (clock > deadline_) {
        phase_ = Phase::Idle;
        message_ = "Transfer failed: no answer from FLOS (is it waiting in RX?)";
        return true;
    }
    message_ = "Sending " + name_ + "... " + std::to_string(percent()) + "%";
    return false;
}
