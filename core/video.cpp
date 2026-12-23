#include "core/video.h"

#include <algorithm>

#include "core/machine.h"
#include "core/osca_defs.h"

namespace osca {

Video::Video(Memory& mem)
    : mem_(mem), back_(kFbWidth * kFbHeight, 0xFF000000u), front_(kFbWidth * kFbHeight, 0xFF000000u) {}

void Video::reset() {
    hclock_ = 0;
    line_ = 0;
    field_ = false;
    for (auto& p : palette_) {
        p.fill(0);
    }
    live_pal_ = write_pal_ = 0;
    xhws_ = vidctrl_ = window_x_ = window_y_ = bplcount_ = 0;
    yscroll_.fill(0);
    rasthi_ = 0;
    raster_line_ = 0;
    raster_irq_flag_ = false;
    ext_vidctrl_ = 0;
    priority_.fill(0);
    line_index_.fill(0);
    out_index_.fill(0);
    sprctrl_ = 0;
    sprite_regs_.fill(0);
    sprites_last_line_ = 0;
    bpl_loc_.fill(0);
    modulo_ = 0;
    bpl_offset_ = 0;
    bpl_offset_reset_pending_ = false;
    shown_pal_ = tile_restart_line_ = 0;
    line_left_.fill(0);
    out_left_.fill(0);
}

bool Video::tick() {
    if (++hclock_ < clocks_per_line()) {
        return false;
    }
    hclock_ = 0;
    // A new live palette counts from the next line. The LineCop runs after this, so its
    // palette swap shows one line later than its colour writes (seen on the Tang).
    shown_pal_ = live_pal_;
    if (++line_ >= lines_per_frame()) {
        line_ = 0;
        ++frame_count_;
        field_ = interlaced() ? !field_ : false;
    }
    if (fb_row(line_) == 0) {  // vertical sync starts: the picture is complete
        std::swap(front_, back_);
    }
    return true;
}

void Video::start_line() {
    if (line_ == 0) {
        bpl_offset_ = 0;  // bitmap fetch restarts at the top of each frame
        tile_restart_line_ = 0;
    }
    if (bpl_offset_reset_pending_) {
        bpl_offset_ = 0;
        tile_restart_line_ = line_;  // the tilemap starts again at its first line, too (Tang)
        bpl_offset_reset_pending_ = false;
    }
    // The hardware counter stays at 0 from the end of the frame through vertical sync, so
    // line 0 matches on all those lines ("multiple false matches" in the manual).
    const int counter = fb_row(line_) < line_offset() ? 0 : line_;
    if (counter == raster_line_) {
        raster_irq_flag_ = true;
    }
    build_line(line_);
}

void Video::finish_line_start() {
    output_line(line_);
    std::swap(line_index_, out_index_);
    std::swap(line_left_, out_left_);
}

void Video::build_line(int line) {
    const bool in_y = line >= window_y0() && line < window_y1();
    const int x0 = std::max(window_x0(), 0);
    const int x1 = std::min(window_x1(), 512);

    std::fill(line_index_.begin(), line_index_.end(), 0);
    line_left_.fill(0);
    sprites_last_line_ = 0;
    vram_fetch_clocks_ = 0;
    spr_fetch_clocks_ = 0;

    if (in_y && x1 > x0) {
        if (vidctrl_ & 0x01) {
            render_tiles(line, x0, x1);
        } else {
            render_bitmap(x0, x1);
        }
        if (vidctrl_ & 0x04) {  // video inhibit: colour 0 replaces all non-sprite video
            std::fill(line_index_.begin() + x0, line_index_.begin() + x1, 0);
        }
        if (sprctrl_ & 0x01) {
            render_sprites(line, x0, x1);
            spr_fetch_clocks_ = sprites_last_line_ * 16;
        }
    }

}

// Output stage: palette lookup of the previously built line into the framebuffer row.
void Video::output_line(int line) {
    if (line >= kFbHeight) {
        return;
    }
    const auto& pal = palette_[shown_pal_];
    if (vidctrl_ & 0x02) {  // wide left border: mask the first 16 pixels, except for sprites
        const int x0 = window_x0();
        const int x1 = std::min(x0 + 16, window_x1());
        for (int x = x0; x < x1; ++x) {
            out_index_[x] = out_left_[x - x0];
        }
    }
    const bool hires = (ext_vidctrl_ & 0x08) && !vga_jumper_;
    uint32_t* row = &back_[static_cast<size_t>(fb_row(line)) * kFbWidth];
    for (int x = kFbFirstX; x < 512; ++x) {
        const uint8_t idx = out_index_[x];
        uint32_t c0, c1;
        if (hires) {
            c0 = rgb12_to_argb(pal[idx >> 4]);
            c1 = rgb12_to_argb(pal[idx & 0xF]);
        } else {
            c0 = c1 = rgb12_to_argb(pal[idx]);
        }
        *row++ = c0;
        *row++ = c1;
    }
}

void Video::render_bitmap(int x0, int x1) {
    const int width = x1 - x0;
    const int set = (vidctrl_ & 0x20) ? 8 : 0;
    uint32_t fetched = 0;

    if (vidctrl_ & 0x80) {  // chunky
        const int pix_w = (vidctrl_ & 0x08) ? (bplcount_ & 7) + 1 : 1;  // horizontal expand
        const bool flood = vidctrl_ & 0x40;
        const uint32_t base = bpl_loc_[set];
        uint8_t last = 0;
        for (int x = 0; x < width; ++x) {
            if (x % pix_w == 0) {
                uint8_t v = mem_.vram[(base + bpl_offset_ + fetched) & (kVideoRamSize - 1)];
                ++fetched;
                if (flood) {
                    v ^= last;
                    last = v;
                }
                line_index_[x0 + x] = v;
            } else {
                line_index_[x0 + x] = line_index_[x0 + x - 1];
            }
        }
    } else {  // planar
        const int planes = (bplcount_ & 7) + 1;
        const int scroll = xhws_ & 0xF;
        for (int x = 0; x < width; ++x) {
            const int sx = x - scroll;  // hardware scroll shifts the image right
            if (sx < 0) {
                continue;
            }
            const uint32_t byte_off = bpl_offset_ + sx / 8;
            const int bit = 7 - (sx & 7);
            uint8_t idx = 0;
            for (int p = 0; p < planes; ++p) {
                const uint8_t b = mem_.vram[(bpl_loc_[set + p] + byte_off) & (kVideoRamSize - 1)];
                idx |= ((b >> bit) & 1) << p;
            }
            line_index_[x0 + x] = idx;
        }
        fetched = static_cast<uint32_t>(width / 8);
        vram_fetch_clocks_ = planes * width / 8;
    }

    if (vidctrl_ & 0x80) {
        vram_fetch_clocks_ = static_cast<int>(fetched);
    }
    // Advance the bitmap offset counter for the next line.
    if (modulo_ == 0xFF) {
        bpl_offset_ = 0;
    } else {
        bpl_offset_ += fetched + modulo_ * 2u;
    }
}

// One tilemap playfield (0 = A, 1 = B) for window pixels [x0, x1) into out[].
void Video::render_playfield(int pf, int line, int x0, int x1, uint8_t* out) {
    const bool extended = ext_vidctrl_ & 0x01;
    const bool small = extended && (vidctrl_ & 0x08);  // 8x8 tiles
    const int buf = pf == 0 ? (vidctrl_ >> 5) & 1 : (vidctrl_ >> 6) & 1;
    const int xs = pf == 0 ? (xhws_ & 0xF) : (xhws_ >> 4);
    const int first = std::max(window_y0(), tile_restart_line_);
    const int my = (line - first + yscroll_[pf]) & 0xFF;  // map is 256 lines tall
    const auto& vram = mem_.vram;
    constexpr uint32_t kMask = kVideoRamSize - 1;

    if (!extended) {
        // Legacy: 16x16 tiles, 8-bit indices, maps at $000 + pf*$400 + buffer*$200.
        const bool set_b = pf == 0 ? (vidctrl_ & 0x08) : (vidctrl_ & 0x10);
        const uint32_t defs = set_b ? 0x10000 : 0;
        const uint32_t map = static_cast<uint32_t>(pf * 0x400 + buf * 0x200 + (my >> 4) * 32);
        const int ty = my & 15;
        for (int x = x0; x < x1; ++x) {
            const int mx = (x - x0 - xs) & 0x1FF;  // map is 512 pixels wide
            const uint8_t tile = vram[map + (mx >> 4)];
            out[x] = vram[(defs + tile * 256u + ty * 16u + (mx & 15)) & kMask];
        }
        return;
    }

    const uint32_t swap = (vidctrl_ & 0x10) ? 0x40000 : 0;  // definition swap
    if (!small) {
        // Extended 16x16: LSBs at $70000 + pf*$400 + buffer*$200, MSBs $800 above.
        const uint32_t map = 0x70000u + static_cast<uint32_t>(pf * 0x400 + buf * 0x200 + (my >> 4) * 32);
        for (int x = x0; x < x1; ++x) {
            const int mx = (x - x0 - xs) & 0x1FF;
            const uint32_t off = map + (mx >> 4);
            const uint8_t msb = vram[off + 0x800];
            const uint32_t tile = vram[off] | ((msb & 0x07u) << 8);
            const int tx = (msb & 0x40) ? 15 - (mx & 15) : (mx & 15);
            const int ty = (msb & 0x80) ? 15 - (my & 15) : (my & 15);
            out[x] = vram[((tile * 256u + ty * 16u + tx) ^ swap) & kMask];
        }
    } else {
        // Extended 8x8: 64x32 maps, LSBs at $70000 + pf*$2000 + buffer*$1000, MSBs $800 above.
        const uint32_t map = 0x70000u + static_cast<uint32_t>(pf * 0x2000 + buf * 0x1000 + (my >> 3) * 64);
        for (int x = x0; x < x1; ++x) {
            const int mx = (x - x0 - xs) & 0x1FF;
            const uint32_t off = map + (mx >> 3);
            const uint8_t msb = vram[off + 0x800];
            const uint32_t tile = vram[off] | ((msb & 0x1Fu) << 8);
            const int tx = (msb & 0x40) ? 7 - (mx & 7) : (mx & 7);
            const int ty = (msb & 0x80) ? 7 - (my & 7) : (my & 7);
            out[x] = vram[((tile * 64u + ty * 8u + tx) ^ swap) & kMask];
        }
    }
}

void Video::render_tiles(int line, int x0, int x1) {
    // Fetch cost: one definition byte per pixel plus the map entries, per playfield.
    const bool extended = ext_vidctrl_ & 0x01;
    const int tile = (extended && (vidctrl_ & 0x08)) ? 8 : 16;
    const int per_pf = (x1 - x0) + ((x1 - x0) / tile + 1) * (extended ? 2 : 1);
    vram_fetch_clocks_ = per_pf * ((vidctrl_ & 0x80) ? 2 : 1);
    render_playfield(0, line, x0, x1, line_index_.data());
    if (!(vidctrl_ & 0x80)) {
        return;  // single playfield
    }
    render_playfield(1, line, x0, x1, pf_b_.data());
    // Playfield B is in front unless ext_vidctrl bit 1 flips the priority. Colour 0 is transparent.
    const bool b_front = !(ext_vidctrl_ & 0x02);
    for (int x = x0; x < x1; ++x) {
        const uint8_t a = line_index_[x];
        const uint8_t b = pf_b_[x];
        line_index_[x] = b_front ? (b ? b : a) : (a ? a : b);
    }
}

Video::Sprite Video::decode_sprite(int index) const {
    const int bank = ((sprctrl_ & 0x0C) == 0x0C) ? 0x100 : 0;  // double-buffered registers, bank 1
    const uint8_t* r = &sprite_regs_[(bank + index * 4) & 0x1FF];
    const uint8_t ctl = r[1];
    Sprite s{};
    s.x = r[0] | ((ctl & 1) << 8);
    s.y = r[2] | ((ctl & 2) << 7);
    s.def = r[3] | ((ctl & 4) << 6);
    s.mirror = ctl & 0x08;
    s.msb = -1;
    s.matte = false;

    const bool mod_msb = sprctrl_ & 0x10;
    const bool matte = sprctrl_ & 0x20;
    const int h = ctl >> 4;
    int blocks;
    if (mod_msb && matte) {
        s.msb = (h >> 3) & 1;
        s.matte = (h >> 2) & 1;
        blocks = h & 3;
        if (blocks == 0) blocks = 4;
    } else if (matte) {
        s.matte = (h >> 2) & 1;
        blocks = (h & 8) | (h & 3);
        if ((h & 3) == 0 && !(h & 8)) blocks = 4;
    } else if (mod_msb) {
        s.msb = (h >> 3) & 1;
        blocks = h & 7;
        if (blocks == 0) blocks = 15;
    } else {
        blocks = h ? h : 15;
    }
    s.height = blocks * 16;
    return s;
}

void Video::render_sprites(int line, int x0, int x1) {
    std::fill(spr_line_.begin() + x0, spr_line_.begin() + x1, 0);
    const int count = sprite_count();
    const auto& spr = mem_.spr;
    int shown = 0;
    bool any = false;
    for (int i = 0; i < count && shown < 55; ++i) {
        const Sprite s = decode_sprite(i);
        const int row = line - (s.y - 1);
        if (row < 0 || row >= s.height) {
            continue;
        }
        ++shown;  // the per-line limit counts every sprite on the line
        const uint32_t addr = static_cast<uint32_t>(s.def) * 256u + static_cast<uint32_t>(row) * 16u;
        for (int i2 = 0; i2 < 16; ++i2) {
            const int px = s.x + 1 + i2;
            if (px < x0 || px >= x1) {
                continue;
            }
            uint8_t c = spr[(addr + (s.mirror ? 15 - i2 : i2)) & (kSpriteRamSize - 1)];
            if (c == 0) {
                continue;
            }
            if (s.msb >= 0) c = static_cast<uint8_t>((c & 0x7F) | (s.msb << 7));
            if (s.matte) c |= 0x7F;
            spr_line_[px] = c;
            any = true;
        }
    }
    sprites_last_line_ = shown;
    if (!any) {
        return;
    }

    const bool interleave = sprctrl_ & 0x02;
    const bool fix_low = sprctrl_ & 0x40;
    auto put = [&](uint8_t c, uint8_t& pixel) {
        if (interleave && ((priority_[pixel >> 4] >> (c >> 7)) & 1)) {
            return;  // this background colour group is in front of the sprite
        }
        pixel = fix_low ? (c & 0x7F) : c;
    };
    for (int x = x0; x < x1; ++x) {
        const uint8_t c = spr_line_[x];
        if (!c) {
            continue;
        }
        put(c, line_index_[x]);
        if (x < x0 + 16) {
            put(c, line_left_[x - x0]);
        }
    }
}

void Video::write_palette(uint16_t addr, uint8_t value) {
    uint16_t& e = palette_[write_pal_][(addr >> 1) & 0xFF];
    if (addr & 1) {
        e = static_cast<uint16_t>((e & 0x00FF) | (value << 8));
    } else {
        e = static_cast<uint16_t>((e & 0xFF00) | value);
    }
}

void Video::write_reg(uint16_t addr, uint8_t value) {
    switch (addr) {
        case reg::kXhws:
            xhws_ = value;
            return;
        case reg::kVidCtrl:
            vidctrl_ = value;
            return;
        case reg::kWindowSize:
            if (rasthi_ & 0x04) {
                window_x_ = value;
            } else {
                window_y_ = value;
            }
            return;
        case reg::kYhwsBplCount:
            // Tilemap: bit 7 selects the playfield Y scroll register. Bitmap: plane count / pixel width.
            yscroll_[(value >> 7) & 1] = value & 0x0F;
            if (!(value & 0x80)) {
                bplcount_ = value & 0x07;
            }
            return;
        case reg::kRastHi:
            if (value & 0x80) {
                raster_irq_flag_ = false;  // special case: clears the IRQ, register unchanged
                return;
            }
            rasthi_ = value;
            raster_line_ = static_cast<uint16_t>((raster_line_ & 0xFF) | ((value & 1) << 8));
            return;
        case reg::kRastLo:
            raster_line_ = static_cast<uint16_t>((raster_line_ & 0x100) | value);
            return;
        case reg::kSprCtrl:
            sprctrl_ = value;
            return;
        case reg::kExtVidCtrl:
            ext_vidctrl_ = value;
            return;
        case reg::kPaletteCtrl:  // only called with bit 7 clear
            if (value & 0x02) {
                write_pal_ = value & 1;
            } else {
                live_pal_ = value & 1;
            }
            return;
        default:
            break;
    }

    if (addr >= reg::kBitplaneFirst && addr <= reg::kBitplaneLast) {
        const int index = (addr - reg::kBitplaneFirst) >> 2;  // 0-15 (8-15 = set B)
        const int byte = addr & 3;
        uint32_t& loc = bpl_loc_[index];
        switch (byte) {
            case 0: loc = (loc & 0x7FF00) | value; break;
            case 1: loc = (loc & 0x700FF) | (static_cast<uint32_t>(value) << 8); break;
            case 2: loc = (loc & 0x0FFFF) | (static_cast<uint32_t>(value & 7) << 16); break;
            case 3:
                if (index & 1) {
                    modulo_ = value;  // odd-numbered registers: modulo
                } else {
                    bpl_offset_reset_pending_ = true;  // even-numbered: reset offset at next line
                }
                break;
        }
        return;
    }
    if (addr >= reg::kPriorityFirst && addr <= reg::kPriorityLast) {
        priority_[addr & 0xF] = value & 3;
    }
}

uint8_t Video::status() const {
    const int px = hclock_ / 2;
    uint8_t s = 0;
    if (field_) s |= 0x80;
    if (line_ & 1) s |= 0x40;
    if (sixty_hz()) s |= 0x20;
    if (raster_irq_flag_) s |= 0x08;
    if (line_ >= window_y0() && line_ < window_y1()) s |= 0x04;
    if (px >= window_x0() && px < window_x1()) s |= 0x02;
    if (fb_row(line_) == lines_per_frame() - 1) s |= 0x01;  // VRT: last hardware line
    return s;
}

void Video::state(StateIO& io) {
    io(vga_jumper_); io(force_50hz_); io(hclock_); io(line_); io(field_); io(frame_count_);
    io(palette_); io(live_pal_); io(write_pal_); io(xhws_); io(vidctrl_); io(window_x_); io(window_y_);
    io(bplcount_); io(yscroll_); io(raster_line_); io(raster_irq_flag_); io(ext_vidctrl_); io(priority_);
    io(sprctrl_); io(sprite_regs_); io(sprites_last_line_); io(vram_fetch_clocks_); io(spr_fetch_clocks_);
    io(modulo_); io(bpl_offset_); io(bpl_offset_reset_pending_); io.vec(back_); io.vec(front_); io(out_index_);
    io(rasthi_); io(bpl_loc_); io(line_index_); io(pf_b_); io(spr_line_);
}

}  // namespace osca
