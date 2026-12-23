// Video tests: tilemap modes, sprites, priorities, LineCop.
#include "core/machine.h"
#include "tests/testing.h"

using osca::Machine;
using osca::Video;

namespace {

// 320x200 window at counter x 128, line 40; palette entry i = 12-bit colour i.
void setup(Machine& m) {
    m.bus_write(0x204, 0x00); m.bus_write(0x202, 0x5A);
    m.bus_write(0x204, 0x04); m.bus_write(0x202, 0x8C);
    for (int i = 0; i < 256; ++i) {
        m.bus_write(static_cast<uint16_t>(i * 2), static_cast<uint8_t>(i));
        m.bus_write(static_cast<uint16_t>(i * 2 + 1), 0);
    }
}

// Colour index shown at window pixel (wx, wy) after a full frame (palette is the identity).
int shown(Machine& m, int wx, int wy) {
    const uint32_t c = m.video().frame()[m.video().fb_row(40 + wy + 1) * Video::kFbWidth + (128 + wx - Video::kFbFirstX) * 2];
    for (int i = 0; i < 256; ++i) {
        if (Video::rgb12_to_argb(static_cast<uint16_t>(i)) == c) return i;
    }
    return -1;
}

void frame(Machine& m) {
    m.run(1024ull * 312 + 10);
}

}  // namespace

TEST(tiles_legacy_single_playfield) {
    Machine m;
    setup(m);
    m.mem.vram[0x000] = 9;      // PF A map 0, tile (0,0) = 9
    m.mem.vram[0x001] = 10;     // tile (1,0) = 10
    m.mem.vram[0x020] = 11;     // tile (0,1)
    m.mem.vram[9 * 256 + 0] = 0x21;
    m.mem.vram[9 * 256 + 15] = 0x22;
    m.mem.vram[9 * 256 + 16 * 3 + 2] = 0x23;  // row 3, col 2
    m.mem.vram[10 * 256] = 0x24;
    m.mem.vram[11 * 256] = 0x25;
    m.mem.vram[0x10000 + 9 * 256] = 0x26;     // same tile in set B
    m.bus_write(0x201, 0x01);  // tile mode
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x21);
    CHECK_EQ(shown(m, 15, 0), 0x22);
    CHECK_EQ(shown(m, 2, 3), 0x23);
    CHECK_EQ(shown(m, 16, 0), 0x24);
    CHECK_EQ(shown(m, 0, 16), 0x25);
    m.bus_write(0x201, 0x09);  // PF A uses tile set B
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x26);
}

TEST(tiles_scroll) {
    Machine m;
    setup(m);
    m.mem.vram[0x000] = 9;
    m.mem.vram[9 * 256 + 16 * 4 + 0] = 0x30;  // row 4, col 0
    m.bus_write(0x201, 0x01);
    m.bus_write(0x200, 0x03);  // PF A: 3 pixels right
    m.bus_write(0x203, 0x02);  // PF A: Y scroll 2
    frame(m);
    CHECK_EQ(shown(m, 3, 2), 0x30);
}

TEST(tiles_extended_16_mirror_flip) {
    Machine m;
    setup(m);
    m.bus_write(0x20C, 0x01);           // extended tile indexes
    m.mem.vram[0x70000] = 0x05;          // tile $305 at (0,0)
    m.mem.vram[0x70800] = 0x03 | 0x40;   // MSBs + x mirror
    const uint32_t def = 0x305 * 256;
    m.mem.vram[def + 15] = 0x41;         // row 0, last pixel -> shown first when mirrored
    m.mem.vram[0x70001] = 0x05;
    m.mem.vram[0x70801] = 0x03 | 0x80;   // y flip
    m.mem.vram[def + 15 * 16] = 0x42;    // row 15, col 0 -> shown on row 0
    m.bus_write(0x201, 0x01);
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x41);
    CHECK_EQ(shown(m, 16, 0), 0x42);
}

TEST(tiles_extended_8_dual_playfield) {
    Machine m;
    setup(m);
    m.bus_write(0x20C, 0x01);
    m.mem.vram[0x70000] = 1;            // PF A tile 1 at (0,0)
    m.mem.vram[0x72000] = 2;            // PF B tile 2 at (0,0)
    m.mem.vram[0x70001] = 1;            // PF A tile 1 at (1,0); PF B tile 0 there (transparent)
    m.mem.vram[64 * 1] = 0x51;          // tile 1 pixel 0
    m.mem.vram[64 * 2] = 0x52;          // tile 2 pixel 0
    m.bus_write(0x201, 0x01 | 0x08 | 0x80);  // tiles, 8x8, dual playfield
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x52);     // PF B in front by default
    CHECK_EQ(shown(m, 8, 0), 0x51);     // PF B transparent -> PF A
    m.bus_write(0x20C, 0x03);           // flip priorities
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x51);
}

TEST(sprite_position_and_mirror) {
    Machine m;
    setup(m);
    for (int i = 0; i < 16; ++i) m.mem.spr[0x200 + i] = static_cast<uint8_t>(0x60 + i);  // block 2, row 0
    m.mem.spr[0x200 + 16 * 5] = 0x77;                                                   // row 5, col 0
    // Sprite 0 at the window's top-left: x = 8*16-1, y = 5*8+1, 16 lines tall, block 2.
    m.bus_write(0x400, 127);
    m.bus_write(0x401, 0x10);
    m.bus_write(0x402, 41);
    m.bus_write(0x403, 2);
    m.bus_write(0x207, 0x01);  // sprites on
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x60);
    CHECK_EQ(shown(m, 15, 0), 0x6F);
    CHECK_EQ(shown(m, 0, 5), 0x77);
    CHECK_EQ(shown(m, 16, 0), 0);
    CHECK_EQ(shown(m, 0, 16), 0);       // 16 lines tall
    m.bus_write(0x401, 0x18);           // mirror
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x6F);
}

TEST(sprite_priority_interleave) {
    Machine m;
    setup(m);
    m.mem.vram[0] = 0x90;  // chunky bitmap: first pixel colour $90, next $10
    m.mem.vram[1] = 0x10;
    m.bus_write(0x201, 0x80);
    m.bus_write(0x243, 0x00);
    for (int i = 0; i < 16; ++i) m.mem.spr[i] = 0x05;
    m.bus_write(0x400, 127); m.bus_write(0x401, 0x10); m.bus_write(0x402, 41); m.bus_write(0x403, 0);
    m.bus_write(0x289, 0x01);  // background $90-$9F in front of level-0 sprites
    m.bus_write(0x207, 0x03);  // sprites on, interleave
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x90);
    CHECK_EQ(shown(m, 1, 0), 0x05);
    m.bus_write(0x207, 0x01);  // no interleave: sprites in front of everything
    frame(m);
    CHECK_EQ(shown(m, 0, 0), 0x05);
}

TEST(sprite_height_modes) {
    Machine m;
    m.bus_write(0x401, 0x00);
    CHECK_EQ(m.video().decode_sprite(0).height, 240);
    m.bus_write(0x401, 0x30);
    CHECK_EQ(m.video().decode_sprite(0).height, 48);
    m.bus_write(0x207, 0x10);  // modify colour MSBs
    m.bus_write(0x401, 0xA0);
    CHECK_EQ(m.video().decode_sprite(0).height, 32);
    CHECK_EQ(m.video().decode_sprite(0).msb, 1);
    m.bus_write(0x207, 0x20);  // matte
    m.bus_write(0x401, 0x40);
    CHECK_EQ(m.video().decode_sprite(0).height, 64);
    CHECK(m.video().decode_sprite(0).matte);
    m.bus_write(0x401, 0x90);
    CHECK_EQ(m.video().decode_sprite(0).height, 144);
}

TEST(linecop_palette_split) {
    Machine m;
    setup(m);  // background is colour 0 (=$000) everywhere
    // Program at system RAM $70000: wait line 1, select palette entry 0 (low byte), write $00,
    // wait line 100, write $0F, wait for a line that never comes.
    const uint8_t prog[] = {0x01, 0xC0,  0x00, 0x80,  0x00, 0x00,  0x64, 0xC0,  0x0F, 0x00,  0xFF, 0xC1};
    for (size_t i = 0; i < sizeof(prog); ++i) m.mem.sys[0x70000 + i] = prog[i];
    m.bus_write(0x20F, 0x87);
    m.bus_write(0x20E, 0x00);
    m.bus_write(0x20D, 0x01);  // enable
    frame(m);
    frame(m);
    const uint32_t* f = m.video().frame();
    auto at = [&](int line) { return f[m.video().fb_row(line) * Video::kFbWidth + 200]; };
    // The LineCop waits on the line being fetched (one ahead): "wait 100" shows from line 99.
    CHECK_EQ(at(98), Video::rgb12_to_argb(0x000));
    CHECK_EQ(at(99), Video::rgb12_to_argb(0x00F));
    CHECK_EQ(at(250), Video::rgb12_to_argb(0x00F));
}

namespace {

// LineCop list at system RAM $70000, enabled; runs until a complete frame was drawn with it.
void run_list(Machine& m, const std::vector<uint16_t>& list) {
    size_t a = 0x70000;
    for (uint16_t w : list) {
        m.mem.sys[a++] = static_cast<uint8_t>(w);
        m.mem.sys[a++] = static_cast<uint8_t>(w >> 8);
    }
    m.bus_write(0x20F, 0x87);
    m.bus_write(0x20E, 0x00);
    m.bus_write(0x20D, 0x01);
    for (int i = 0; i < 3; ++i) frame(m);
}
constexpr uint16_t wait_line(int line) { return static_cast<uint16_t>(0xC000 | line); }
constexpr uint16_t select(int reg) { return static_cast<uint16_t>(0x8000 | reg); }
constexpr uint16_t kEnd = 0xC1FF;

// Colour at low-res x of the picture row for a line of the software line counter.
uint32_t at_line(const Machine& m, int line, int x = 300) {
    return m.video().frame()[m.video().fb_row(line) * Video::kFbWidth + (x - Video::kFbFirstX) * 2];
}
uint32_t rgb(int c) { return Video::rgb12_to_argb(static_cast<uint16_t>(c)); }

}  // namespace

TEST(linecop_line_time_limit) {
    // Measured on the Tang (prbcop): 320 writes on a line fit, 340 don't, and then the list
    // stops until the next frame.
    for (int writes : {320, 340}) {
        Machine m;
        setup(m);
        std::vector<uint16_t> list = {wait_line(10), select(0), 0x000, wait_line(100), select(0)};
        for (int i = 0; i < writes; ++i) list.push_back(0x005);
        list.insert(list.end(), {wait_line(150), select(0), 0x00A, kEnd});
        run_list(m, list);
        CHECK_EQ(at_line(m, 120), rgb(0x005));
        CHECK_EQ(at_line(m, 200), rgb(writes == 320 ? 0x00A : 0x005));
        CHECK_EQ(at_line(m, 50), rgb(0x000));  // it does start again in the next frame
        CHECK_EQ(m.linecop_warnings().size(), size_t(writes == 320 ? 0 : 1));
        if (writes == 340) {
            const auto& w = m.linecop_warnings()[0];
            CHECK(w.kind == Machine::LinecopWarning::Kind::OutOfTime);
            CHECK_EQ(w.line, 100);
            CHECK(w.count >= 2);  // every frame, but one entry
        }
    }
}

TEST(linecop_second_wait_for_same_line_misses) {
    for (int second : {100, 101}) {
        Machine m;
        setup(m);
        run_list(m, {wait_line(10), select(0), 0x000, wait_line(100), select(0), 0x005,
                     wait_line(second), select(0), 0x00A, kEnd});
        CHECK_EQ(at_line(m, 99), rgb(0x005));
        CHECK_EQ(at_line(m, 200), rgb(second == 100 ? 0x005 : 0x00A));
        CHECK_EQ(m.linecop_warnings().size(), size_t(second == 100 ? 1 : 0));
        if (second == 100) {
            CHECK(m.linecop_warnings()[0].kind == Machine::LinecopWarning::Kind::WaitCurrentLine);
            CHECK_EQ(m.linecop_warnings()[0].addr, 0x7000Cu);  // the seventh instruction
        }
    }
}

TEST(linecop_palette_swap_one_line_after_colours) {
    Machine m;
    setup(m);
    m.bus_write(0x20F, 0x03);  // write to palette 1
    m.bus_write(0x000, 0x0A);
    m.bus_write(0x001, 0x00);
    m.bus_write(0x20F, 0x00);
    run_list(m, {wait_line(10), select(0x20F), 0x00, wait_line(100), select(0x20F), 0x01, kEnd});
    CHECK_EQ(at_line(m, 99), rgb(0x000));
    CHECK_EQ(at_line(m, 100), rgb(0x00A));
}

// The bits of vreg_vidctrl act at three different times after "wait 100" (copsplit, prbtile):
// the row shown for line L is built in line L - 1.
TEST(linecop_vidctrl_bits_timing) {
    Machine m;
    setup(m);
    // Chunky, one line of 320 bytes repeated (offset reset on every line isn't needed: all of
    // VRAM has the same pattern, 1 2 3 4 ... by column modulo 16).
    for (size_t i = 0; i < 0x20000; ++i) m.mem.vram[i] = static_cast<uint8_t>(1 + (i & 15));
    m.bus_write(0x203, 0x01);  // expand: 2 pixels per byte
    m.bus_write(0x201, 0x82);  // chunky, wide left border
    const int x = 128 + 1;     // second window pixel, inside the border
    // border off, expand on
    run_list(m, {wait_line(10), select(0x201), 0x82, wait_line(100), select(0x201), 0x88, kEnd});
    CHECK_EQ(at_line(m, 98, x), rgb(0));
    CHECK_EQ(at_line(m, 99, x), rgb(2));   // border: with the colours
    CHECK_EQ(at_line(m, 100, x), rgb(1));  // expand: with the bitmap addresses
    // chunky -> planar (all planes 0 here) and inhibit: one line later still
    m.bus_write(0x20D, 0x00);
    for (int off : {0x00, 0x84}) {
        Machine n;
        setup(n);
        for (size_t i = 0; i < 0x20000; ++i) n.mem.vram[i] = 5;
        for (uint16_t r = 0x240; r < 0x250; ++r) n.bus_write(r, 0);
        n.bus_write(0x203, 0x00);
        run_list(n, {wait_line(10), select(0x201), 0x80, wait_line(100), select(0x201), static_cast<uint16_t>(off), kEnd});
        CHECK_EQ(at_line(n, 100, 300), rgb(5));
        CHECK(at_line(n, 101, 300) != rgb(5));
    }
}

TEST(sprite_shows_over_wide_left_border) {
    Machine m;
    setup(m);
    for (size_t i = 0; i < 0x20000; ++i) m.mem.vram[i] = 5;
    for (size_t i = 0; i < 256; ++i) m.mem.spr[i] = 9;
    m.bus_write(0x201, 0x82);
    m.bus_write(0x400, 127); m.bus_write(0x401, 0x10); m.bus_write(0x402, 41); m.bus_write(0x403, 0);
    m.bus_write(0x207, 0x01);
    frame(m);
    frame(m);
    CHECK_EQ(shown(m, 4, 4), 9);
    CHECK_EQ(shown(m, 4, 60), 0);
    CHECK_EQ(shown(m, 16, 60), 5);
}

TEST(linecop_offset_reset_restarts_tilemap) {
    Machine m;
    setup(m);
    m.mem.vram[0x000] = 9;                                      // first tile
    m.mem.vram[0x020] = 9;                                      // and the one below
    for (int r = 0; r < 16; ++r) {
        for (int c = 0; c < 16; ++c) m.mem.vram[9 * 256 + r * 16 + c] = static_cast<uint8_t>(0x10 + r);
    }
    m.bus_write(0x201, 0x01);
    run_list(m, {wait_line(60), select(0x243), 0x00, kEnd});  // window line 20: not a tile start
    CHECK_EQ(shown(m, 3, 0), 0x10);
    CHECK_EQ(shown(m, 3, 19), 0x13);
    CHECK_EQ(shown(m, 3, 20), 0x10);
    CHECK_EQ(shown(m, 3, 21), 0x11);
    CHECK_EQ(shown(m, 3, 25), 0x15);
}

TEST(linecop_tile_buffer_and_definition_swap_timing) {
    // prbtile on the Tang: both count from the line built during "wait L", before the mode bits.
    for (int bits : {0x10, 0x40}) {
        Machine m;
        setup(m);
        m.bus_write(0x20C, 0x01);  // extended tiles, 16 x 16
        for (size_t i = 0; i < 256; ++i) {
            m.mem.vram[0x00100 + i] = 5;  // tile 1
            m.mem.vram[0x40100 + i] = 6;  // the same with the definition swap
            m.mem.vram[0x00200 + i] = 7;  // tile 2
        }
        for (size_t i = 0; i < 0x200; ++i) {
            m.mem.vram[0x70000 + i] = 1;  // playfield A
            m.mem.vram[0x70400 + i] = 1;  // playfield B, buffer 0
            m.mem.vram[0x70600 + i] = 2;  // playfield B, buffer 1
        }
        run_list(m, {wait_line(10), select(0x201), 0x81, wait_line(100), select(0x201),
                     static_cast<uint16_t>(0x81 | bits), kEnd});
        CHECK_EQ(at_line(m, 99), rgb(5));
        CHECK_EQ(at_line(m, 100), rgb(bits == 0x10 ? 6 : 7));
    }
}

TEST(linecop_warns_about_line_0) {
    Machine m;
    setup(m);
    run_list(m, {wait_line(0), select(0), 0x005, kEnd});
    CHECK_EQ(m.linecop_warnings().size(), size_t(1));
    CHECK(m.linecop_warnings()[0].kind == Machine::LinecopWarning::Kind::WaitLine0);
    m.reset();
    CHECK(m.linecop_warnings().empty());
}
