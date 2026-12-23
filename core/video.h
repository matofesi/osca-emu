// OSCA video: raster timing, display window, palettes, bitmap modes, status register.
//
// Timing (from the manual):
//   PAL      : 1024 master clocks per line, 312 lines per frame
//   NTSC/VGA : 1016 master clocks per line, 262 lines per frame
// The low-res pixel counter runs at 8 MHz (one pixel every 2 master clocks): 0-511 per line.
// The display window is set in steps of 16 pixels (X) and 8 lines (Y):
//   X: [X_START*16, 256 + X_STOP*16)   Y: [Y_START*8, 160 + Y_STOP*8)
//
// Layers: background (bitmap chunky/planar, or tilemap with one or two playfields), then
// sprites, combined through the sprite/background priority masks; the palette lookup
// (and the hi-res 4+4 bit split) is the final output stage.
//
// Coordinates: the line counter is the one used by the raster IRQ and the sprites. A
// sprite with y = Y_START*8+1 starts on the first window line and one with x =
// X_START*16-1 on the first window pixel, so sprite pixel 0 is at counter x+1, line y-1.
//
// Simplifications:
//   - Line pipeline: as in the hardware, the line built while the counter is N is shown
//     on line N+1. At the start of each line the machine calls start_line() (builds the
//     next line from the current registers: its fetch starts before the LineCop gets the
//     bus), runs the LineCop, then finish_line_start() (outputs the previously built line
//     through the live palette). So a LineCop palette write at line N shows on line N, and
//     a bitmap pointer / scroll / mode change on line N+2. The LineCop waits for line N+1
//     at line N (see Machine::tick_devices). Checked against The Lyra 3.1 intro (its LineCop
//     list waits two lines more for the palette than for vidctrl) and its real-board video.
//   - Overlapping sprites: the higher-numbered register is drawn on top.
//   - Tilemap Y scroll moves the map up (adds to the map line).
#pragma once

#include "core/state.h"
#include <array>
#include <cstdint>
#include <vector>

namespace osca {

struct Memory;

class Video {
public:
    // Framebuffer: hi-res pixels (2 per low-res pixel) for low-res x in [kFbFirstX, 512),
    // all lines of the frame (PAL: 312, NTSC/VGA: 262 used).
    static constexpr int kFbFirstX = 64;                     // low-res pixel counter
    static constexpr int kFbWidth  = (512 - kFbFirstX) * 2;  // 896 hi-res pixels
    static constexpr int kFbHeight = 313;                    // PAL interlaced odd field

    explicit Video(Memory& mem);

    void reset();
    void state(StateIO& io);  // save / load

    // Configuration (board jumpers / FPGA build).
    void set_vga_jumper(bool vga) { vga_jumper_ = vga; }
    bool vga_jumper() const { return vga_jumper_; }
    void set_force_50hz(bool force) { force_50hz_ = force; }
    bool sixty_hz() const { return vga_jumper_ && !force_50hz_; }

    // TV interlace (ext_vidctrl bit 2, not in VGA) adds one line to every other field.
    int lines_per_frame() const {
        const int base = sixty_hz() ? 262 : 312;
        return (interlaced() && field_) ? base + 1 : base;
    }
    bool interlaced() const { return (ext_vidctrl_ & 0x04) && !vga_jumper_; }
    int clocks_per_line() const { return sixty_hz() ? 1016 : 1024; }

    // Advance one master clock. Returns true when a new line has started: the caller
    // then runs the LineCop for line() and calls start_line().
    bool tick();
    void start_line();         // builds the next line from the current registers
    void finish_line_start();  // outputs the line built during the previous line (after the LineCop)

    // CPU / LineCop writes to $000-$1FF (palette) and video registers.
    void write_palette(uint16_t addr, uint8_t value);
    void write_reg(uint16_t addr, uint8_t value);  // $200-$207, $20C, $20F (palette ctrl), $240-$28F
    // LineCop write to vreg_vidctrl, the bits that already count for the line being fetched: pixel
    // expand / tile size (3), definition swap / tile set (4), playfield B buffer / flood (6).
    // The manual lists only bits 0, 5 and 7 as synchronized to the next line; seen on the Tang.
    void write_vidctrl_fetch_bits(uint8_t value) { vidctrl_ = static_cast<uint8_t>((vidctrl_ & ~0x58) | (value & 0x58)); }
    void write_sprite_reg(uint16_t addr, uint8_t value) { sprite_regs_[addr & 0x1FF] = value; }

    // Status register ($700 / port $07), without the blitter busy bit.
    uint8_t status() const;

    bool raster_irq() const { return raster_irq_flag_; }
    // vreg_rasthi bit 1: legacy video IRQ enable (with sys_irq_enable bit 7; video_registers_659).
    bool legacy_raster_irq_enabled() const { return (rasthi_ & 0x02) != 0; }

    // Completed frame (ARGB8888), kFbWidth x lines_per_frame(), one row per hardware line
    // (row 0 = start of vertical sync). See fb_row() and the view areas below.
    const uint32_t* frame() const { return front_.data(); }

    // The line counter software sees (raster IRQ, LineCop, sprites, window) starts counting at
    // hardware line 21 in PAL (video_sync_gen7: adjusted_linecount; VGA: 1 at 50 Hz, 14 at
    // 60 Hz). The hardware then holds it at 0 through vertical sync; here it keeps counting
    // through those lines, which only shows in the invisible ones.
    int line_offset() const { return !vga_jumper_ ? 21 : (sixty_hz() ? 14 : 1); }
    int fb_row(int line) const { return (line + line_offset()) % lines_per_frame(); }

    // Frame areas: low-res x [x0, x1), framebuffer rows [y0, y1).
    struct Area { int x0, x1, y0, y1; };
    // Everything the chip outputs (PAL: RGB enabled from hardware line 16, horizontal counter
    // 192-1007 = low-res 96-503).
    Area display_area() const { return vga_jumper_ ? Area{96, 504, 0, lines_per_frame()} : Area{96, 504, 16, lines_per_frame()}; }
    // What a standard PAL TV shows (measured on a real-board capture of The Lyra 3.1: low-res
    // 105-485, counter lines 7-278). VGA monitors show the whole display area.
    Area tv_area() const { return vga_jumper_ ? display_area() : Area{105, 486, 28, 300}; }
    // The whole raster including blanking.
    Area raw_area() const { return Area{kFbFirstX, 512, 0, lines_per_frame()}; }
    uint64_t frame_count() const { return frame_count_; }

    // --- Debug access ---
    int line() const { return line_; }
    int hclock() const { return hclock_; }
    uint16_t palette_entry(int pal, int index) const { return palette_[pal & 1][index & 0xFF]; }
    int live_palette() const { return live_pal_; }
    int write_palette_select() const { return write_pal_; }
    uint8_t vidctrl() const { return vidctrl_; }
    uint8_t ext_vidctrl() const { return ext_vidctrl_; }
    uint8_t window_x() const { return window_x_; }
    uint8_t window_y() const { return window_y_; }
    uint8_t bplcount() const { return bplcount_; }
    uint8_t xhws() const { return xhws_; }
    uint16_t raster_line() const { return raster_line_; }
    uint32_t bitplane_loc(int index) const { return bpl_loc_[index & 15]; }
    uint8_t modulo() const { return modulo_; }
    uint32_t bitmap_offset() const { return bpl_offset_; }
    uint8_t sprctrl() const { return sprctrl_; }
    uint8_t yscroll(int pf) const { return yscroll_[pf & 1]; }
    uint8_t priority_mask(int group) const { return priority_[group & 15]; }
    const std::array<uint8_t, 0x200>& sprite_regs() const { return sprite_regs_; }
    int sprites_on_last_line() const { return sprites_last_line_; }

    // Memory bus use by the display fetch for the line being built (from the start of the
    // line): the CPU waits on VRAM / sprite RAM access and the blitter / line draw pause
    // while it runs. Approximation: one clock per byte fetched.
    bool vram_fetch_busy() const { return hclock_ < vram_fetch_clocks_; }
    uint32_t vram_fetch_remaining() const { return static_cast<uint32_t>(vram_fetch_clocks_ - hclock_); }
    bool sprite_fetch_busy() const { return hclock_ < spr_fetch_clocks_; }
    uint32_t sprite_fetch_remaining() const { return static_cast<uint32_t>(spr_fetch_clocks_ - hclock_); }
    int vram_fetch_clocks() const { return vram_fetch_clocks_; }

    // Decoded sprite control register (for the debugger and the renderer).
    struct Sprite {
        int x, y;           // 9-bit coordinates as written
        int height;         // lines
        int def;            // definition block (256 bytes each)
        bool mirror;
        bool matte;         // force non-zero pixels to colour 127/255
        int msb;            // -1 = keep pixel bit 7, else forced value (modify colour MSBs mode)
    };
    Sprite decode_sprite(int index) const;  // index into the active register bank
    int sprite_count() const { return (sprctrl_ & 0x08) ? 63 : 127; }

    static uint32_t rgb12_to_argb(uint16_t c) {
        const uint32_t r = (c >> 8) & 0xF, g = (c >> 4) & 0xF, b = c & 0xF;
        return 0xFF000000u | (r * 0x11) << 16 | (g * 0x11) << 8 | (b * 0x11);
    }

private:
    void output_line(int line);
    void build_line(int line);
    void render_bitmap(int x0, int x1);
    void render_tiles(int line, int x0, int x1);
    void render_playfield(int pf, int line, int x0, int x1, uint8_t* out);
    void render_sprites(int line, int x0, int x1);

    int window_x0() const { return (window_x_ >> 4) * 16; }
    int window_x1() const { return 256 + (window_x_ & 0xF) * 16; }
    int window_y0() const { return (window_y_ >> 4) * 8; }
    int window_y1() const { return 160 + (window_y_ & 0xF) * 8; }

    Memory& mem_;

    // Configuration
    bool vga_jumper_ = false;
    bool force_50hz_ = false;

    // Timing
    int hclock_ = 0;
    int line_ = 0;
    bool field_ = false;
    uint64_t frame_count_ = 0;

    // Registers
    std::array<std::array<uint16_t, 256>, 2> palette_{};
    int live_pal_ = 0;
    int write_pal_ = 0;
    uint8_t xhws_ = 0;
    uint8_t vidctrl_ = 0;
    uint8_t window_x_ = 0;
    uint8_t window_y_ = 0;
    uint8_t bplcount_ = 0;
    std::array<uint8_t, 2> yscroll_{};
    uint8_t rasthi_ = 0;            // bit 2: window X/Y select (bit 0 kept in raster_line_)
    uint16_t raster_line_ = 0;      // 9-bit raster IRQ line
    bool raster_irq_flag_ = false;
    uint8_t ext_vidctrl_ = 0;
    std::array<uint8_t, 16> priority_{};
    uint8_t sprctrl_ = 0;
    std::array<uint8_t, 0x200> sprite_regs_{};
    int sprites_last_line_ = 0;
    int vram_fetch_clocks_ = 0;
    int spr_fetch_clocks_ = 0;
    std::array<uint32_t, 16> bpl_loc_{};  // [0..7] set A, [8..15] set B (19-bit VRAM addresses)
    uint8_t modulo_ = 0;
    uint32_t bpl_offset_ = 0;
    bool bpl_offset_reset_pending_ = false;
    // Not in the save states: they are set again within a line / a frame.
    int shown_pal_ = 0;             // live_pal_ at the start of the line
    int tile_restart_line_ = 0;     // tilemap: line of the last offset reset in this frame, or 0

    // Output
    std::vector<uint32_t> back_;
    std::vector<uint32_t> front_;
    std::array<uint8_t, 512> line_index_{};  // line being built (low-res colour indices)
    std::array<uint8_t, 512> out_index_{};   // line built during the previous line, output now
    // The first 16 window pixels of both lines as they are with the wide left border: the
    // border is applied when a line is output, not when it is built.
    std::array<uint8_t, 16> line_left_{};
    std::array<uint8_t, 16> out_left_{};
    std::array<uint8_t, 512> pf_b_{};        // playfield B (dual playfield)
    std::array<uint8_t, 512> spr_line_{};    // sprite colour indices (0 = none)
};

}  // namespace osca
