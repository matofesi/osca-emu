#include "core/ps2_text.h"

#include <cstring>

namespace osca {

namespace {
constexpr uint64_t kKeyGap = 16000 * 30;  // 30 ms between keys

const uint8_t kLetterCodes[26] = {0x1C, 0x32, 0x21, 0x23, 0x24, 0x2B, 0x34, 0x33, 0x43, 0x3B, 0x42, 0x4B, 0x3A,
                                  0x31, 0x44, 0x4D, 0x15, 0x2D, 0x1B, 0x2C, 0x3C, 0x2A, 0x1D, 0x22, 0x35, 0x1A};
const uint8_t kDigitCodes[10] = {0x45, 0x16, 0x1E, 0x26, 0x25, 0x2E, 0x36, 0x3D, 0x3E, 0x46};
const char kShiftedDigits[] = ")!@#$%^&*(";

struct Punct {
    char plain, shifted;
    uint8_t code;
};
const Punct kPunct[] = {
    {'-', '_', 0x4E}, {'=', '+', 0x55}, {'[', '{', 0x54}, {']', '}', 0x5B}, {'\\', '|', 0x5D},
    {';', ':', 0x4C}, {'\'', '"', 0x52}, {'`', '~', 0x0E}, {',', '<', 0x41}, {'.', '>', 0x49},
    {'/', '?', 0x4A},
};
}  // namespace

uint8_t ascii_to_ps2(char c, bool* shift) {
    *shift = false;
    if (c >= 'a' && c <= 'z') return kLetterCodes[c - 'a'];
    if (c >= 'A' && c <= 'Z') {
        *shift = true;
        return kLetterCodes[c - 'A'];
    }
    if (c >= '0' && c <= '9') return kDigitCodes[c - '0'];
    if (const char* p = std::strchr(kShiftedDigits, c); p && c) {
        *shift = true;
        return kDigitCodes[p - kShiftedDigits];
    }
    switch (c) {
        case ' ': return 0x29;
        case '\n': return 0x5A;
        case '\b': return 0x66;
        case '\t': return 0x0D;
        case '\x1b': return 0x76;
        default: break;
    }
    for (const Punct& p : kPunct) {
        if (c == p.plain) return p.code;
        if (c == p.shifted) {
            *shift = true;
            return p.code;
        }
    }
    return 0;
}

void KeyTyper::update(Ps2Keyboard& kb, uint64_t now) {
    if (!busy() || now < next_at_ || kb.pending_bytes() != 0) {
        return;
    }
    bool shift = false;
    const uint8_t code = ascii_to_ps2(text_[pos_++], &shift);
    next_at_ = now + kKeyGap;
    if (!code) {
        return;
    }
    const uint8_t lshift = 0x12;
    const uint8_t lshift_up[2] = {0xF0, 0x12};
    const uint8_t up[2] = {0xF0, code};
    if (shift) kb.key_make(&lshift, 1);
    kb.key_make(&code, 1);
    kb.key_break(up, 2);
    if (shift) kb.key_break(lshift_up, 2);
    if (pos_ == text_.size()) {
        text_.clear();
        pos_ = 0;
    }
}

}  // namespace osca
