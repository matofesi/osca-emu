#include "app/serial_pty.h"

#include "core/serial.h"

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

bool SerialPty::open(const std::string& link_path, std::string* error) {
    close();
    master_ = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (master_ < 0 || grantpt(master_) != 0 || unlockpt(master_) != 0) {
        if (error) *error = std::string("pseudo-terminal: ") + std::strerror(errno);
        close();
        return false;
    }
    slave_name_ = ptsname(master_);
    slave_keep_ = ::open(slave_name_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (slave_keep_ >= 0) {  // raw bytes: no echo, no line editing, no CR/LF translation
        termios t{};
        tcgetattr(slave_keep_, &t);
        cfmakeraw(&t);
        tcsetattr(slave_keep_, TCSANOW, &t);
    }
    if (!link_path.empty()) {
        ::unlink(link_path.c_str());  // a stale link from an earlier run
        if (::symlink(slave_name_.c_str(), link_path.c_str()) == 0) {
            link_ = link_path;
        }
    }
    return true;
}

void SerialPty::close() {
    if (!link_.empty()) {
        ::unlink(link_.c_str());
        link_.clear();
    }
    if (slave_keep_ >= 0) ::close(slave_keep_);
    if (master_ >= 0) ::close(master_);
    master_ = slave_keep_ = -1;
    slave_name_.clear();
}

void SerialPty::pump(osca::SerialPort& port) {
    if (master_ < 0) return;
    // PC -> OSCA: keep only a little queued, so the tool's writes pace with the line.
    uint8_t buf[512];
    while (port.host_pending() < 64) {
        const ssize_t n = ::read(master_, buf, sizeof(buf) < 64 ? sizeof(buf) : 64);
        if (n <= 0) break;
        port.host_send(buf, static_cast<size_t>(n));
    }
    // OSCA -> PC.
    port.take_output(out_);
    while (!out_.empty()) {
        const ssize_t n = ::write(master_, out_.data(), out_.size());
        if (n <= 0) break;  // nobody reading yet: keep it (bounded below)
        out_.erase(out_.begin(), out_.begin() + n);
    }
    if (out_.size() > 65536) out_.erase(out_.begin(), out_.end() - 65536);
}

#else  // no pseudo-terminals on this platform

bool SerialPty::open(const std::string&, std::string* error) {
    if (error) *error = "pseudo-terminals are not available on this platform";
    return false;
}
void SerialPty::close() {}
void SerialPty::pump(osca::SerialPort& port) { port.take_output(out_); out_.clear(); }

#endif
