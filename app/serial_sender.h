// Built-in "PC side" of the FLOS serial file link (as tools/v6-send): sends a file to FLOS "RX"
// through the emulated serial port, block by block, waiting for each "OK".
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace osca {
class SerialPort;
}

class SerialSender {
public:
    // Loads the file; sending starts after start_clock, once the OSCA is polling the serial
    // status port (FLOS RX waiting for a byte): a byte sent earlier would be lost, and RX then
    // waits forever for the rest of its block.
    bool start(const std::string& path, uint64_t start_clock, std::string* error);
    void cancel();
    bool active() const { return phase_ != Phase::Idle; }
    // Drives the transfer; call often with the emulated clock. Returns true when it just ended
    // (see ok() / message()).
    bool pump(osca::SerialPort& port, uint64_t clock);
    bool ok() const { return ok_; }
    const std::string& message() const { return message_; }
    int percent() const;

private:
    enum class Phase { Idle, Waiting, Acking };
    void send_block(osca::SerialPort& port, size_t index, uint64_t clock);

    Phase phase_ = Phase::Idle;
    std::vector<uint8_t> data_;
    std::string name_;
    size_t next_block_ = 0;   // 0 = header, then file blocks 1..n
    size_t blocks_ = 0;       // file blocks
    uint64_t start_clock_ = 0, deadline_ = 0;
    uint64_t poll_base_ = 0, poll_clock_ = 0;  // status-port reads when waiting began
    bool poll_armed_ = false;
    std::vector<uint8_t> resp_;
    bool ok_ = false;
    std::string message_;
};
