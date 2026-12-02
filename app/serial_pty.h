// Host end of the emulated serial port: a pseudo-terminal (Linux / Unix). PC tools open the
// slave side (/dev/pts/N, also linked at a fixed path) as if it were a USB serial adapter.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace osca {
class SerialPort;
}

class SerialPty {
public:
    ~SerialPty() { close(); }

    // Opens a pty and links `link_path` (if not empty) to its slave device. Returns false
    // with a message on failure.
    bool open(const std::string& link_path, std::string* error);
    void close();
    bool is_open() const { return master_ >= 0; }
    const std::string& device() const { return slave_name_; }
    const std::string& link() const { return link_; }

    // Moves bytes both ways: from the PC tool into the OSCA's receive queue (only as much as the
    // OSCA has taken, so the tool sees flow at roughly the line rate), and what the OSCA sent
    // out to the tool.
    void pump(osca::SerialPort& port);

private:
    int master_ = -1;
    int slave_keep_ = -1;  // kept open so the pty survives the tool closing its end
    std::string slave_name_, link_;
    std::vector<uint8_t> out_;
};
