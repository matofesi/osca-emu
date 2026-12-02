#include "core/audio.h"

#include <algorithm>

#include "core/machine.h"

namespace osca {

void Audio::reset() {
    ch_ = {};
    enable_ = 0;
    loop_flags_ = 0;
    panning_ = 0x5A;
    level_l_ = level_r_ = 0;
    acc_l_ = acc_r_ = 0;
    acc_n_ = 0;
    rate_acc_ = 0;
    buf_.clear();
}

uint32_t Audio::reg_address(const Channel& c) const {
    return ((static_cast<uint32_t>(c.loc_hi & 3) << 17) | (static_cast<uint32_t>(c.loc) << 1)) & (kSysRamSize - 1);
}

void Audio::write_reg(int index, uint16_t value) {
    Channel& c = ch_[(index >> 2) & 3];
    switch (index & 3) {
        case 0: c.loc = value; break;
        case 1: c.len = value; break;
        case 2: c.per = value; break;
        case 3:
            c.vol = static_cast<uint8_t>(value & 0x7F);
            update_levels();
            break;
    }
}

void Audio::write_loc_hi(int ch, uint8_t value) { ch_[ch & 3].loc_hi = value & 3; }

void Audio::write_enable(uint8_t value) {
    for (int i = 0; i < 4; ++i) {
        Channel& c = ch_[i];
        const bool on = (value >> i) & 1;
        if (on && !c.playing) {
            start(c);
        } else if (!on && c.playing) {
            c.playing = false;
            c.sample = 0;
        }
    }
    enable_ = value & 0x0F;
    update_levels();
}

void Audio::write_panning(uint8_t value) {
    panning_ = value;
    update_levels();
}

void Audio::clear_loop_flags(uint8_t mask4) { loop_flags_ &= static_cast<uint8_t>(~mask4 & 0x0F); }

uint8_t Audio::flags() const {
    uint8_t playing = 0;
    for (int i = 0; i < 4; ++i) {
        if (ch_[i].playing) playing |= static_cast<uint8_t>(1 << i);
    }
    return static_cast<uint8_t>(playing | (loop_flags_ << 4));
}

void Audio::start(Channel& c) {
    c.playing = true;
    c.pos = reg_address(c);
    c.remaining = reg_length(c);
    fetch(c);
}

void Audio::fetch(Channel& c) {
    c.sample = static_cast<int8_t>(mem_.sys[c.pos & (kSysRamSize - 1)]);
    c.count = std::max<uint32_t>(c.per, 1);
    update_levels();
}

void Audio::step(Channel& c) {
    if (--c.remaining == 0) {  // length counted down: re-read location / length, flag the loop
        c.pos = reg_address(c);
        c.remaining = reg_length(c);
        loop_flags_ |= static_cast<uint8_t>(1 << (&c - ch_.data()));
    } else {
        c.pos = (c.pos + 1) & (kSysRamSize - 1);
    }
    fetch(c);
}

void Audio::update_levels() {
    int32_t l = 0, r = 0;
    for (int i = 0; i < 4; ++i) {
        const Channel& c = ch_[i];
        if (!c.playing || (mute_ >> i) & 1) continue;
        const int32_t v = c.sample * static_cast<int32_t>(c.vol);
        if (panning_ & (0x10 << i)) l += v;
        if (panning_ & (0x01 << i)) r += v;
    }
    level_l_ = l;
    level_r_ = r;
}

void Audio::emit() {
    const int64_t n = acc_n_ ? acc_n_ : 1;
    const auto clip = [](int64_t v) { return static_cast<int16_t>(std::clamp<int64_t>(v, -32768, 32767)); };
    buf_.push_back(clip(acc_l_ / n));
    buf_.push_back(clip(acc_r_ / n));
    acc_l_ = acc_r_ = 0;
    acc_n_ = 0;
    if (buf_.size() > kMaxBuffered) {  // nobody is taking the output: keep the newest
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(buf_.size() - kMaxBuffered / 2));
    }
}

void Audio::take_samples(std::vector<int16_t>& out) {
    out.insert(out.end(), buf_.begin(), buf_.end());
    buf_.clear();
}

Audio::ChannelInfo Audio::channel(int i) const {
    const Channel& c = ch_[i & 3];
    return ChannelInfo{reg_address(c), reg_length(c), c.per, c.vol, c.playing, c.pos, c.remaining, c.sample};
}

void Audio::state(StateIO& io) {
    io(ch_); io(enable_); io(loop_flags_); io(panning_); io(level_l_); io(level_r_);
    io(acc_l_); io(acc_r_); io(acc_n_); io(rate_acc_);
    if (io.loading()) {
        buf_.clear();
        update_levels();
    }
}

}  // namespace osca
