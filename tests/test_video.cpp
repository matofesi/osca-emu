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
