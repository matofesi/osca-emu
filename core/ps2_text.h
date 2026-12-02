// Typing text into the emulated PS/2 keyboard (for automation, tests and paste).
#pragma once

#include <cstdint>
#include <string>

#include "core/ps2.h"

namespace osca {

// Set-2 code for an ASCII character on a US layout; *shift tells whether Shift is needed.
// '\n' is Enter, '\b' Backspace, '\x1b' Escape, '\t' Tab. Returns 0 for unmapped characters.
uint8_t ascii_to_ps2(char c, bool* shift);

// Feeds a string to a keyboard one key at a time, waiting until the previous key's bytes
// have been sent and a gap has passed (so the OS's key buffer can't overflow).
class KeyTyper {
public:
    void type(const std::string& text) { text_ += text; }
    bool busy() const { return pos_ < text_.size(); }
    // Call regularly with the current master clock count.
    void update(Ps2Keyboard& kb, uint64_t now);

private:
    std::string text_;
    size_t pos_ = 0;
    uint64_t next_at_ = 0;
};

}  // namespace osca
