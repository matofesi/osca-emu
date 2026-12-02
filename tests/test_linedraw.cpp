// Line draw engine and DMA timing tests.
#include <vector>

#include "core/machine.h"
#include "core/osca_defs.h"
#include "tests/testing.h"

using osca::Machine;

namespace {

constexpr int kW = 320;

void w16(Machine& m, uint16_t addr, uint16_t v) {
    m.bus_write(addr, static_cast<uint8_t>(v));
    m.bus_write(static_cast<uint16_t>(addr + 1), static_cast<uint8_t>(v >> 8));
}

void setup_lut(Machine& m) {
    const uint16_t lut[8] = {static_cast<uint16_t>(65536 - kW + 1), static_cast<uint16_t>(65536 - kW - 1), kW + 1,
                             kW - 1, 1, 65535, static_cast<uint16_t>(65536 - kW), kW};
    for (int i = 0; i < 8; ++i) w16(m, static_cast<uint16_t>(0x230 + i * 2), lut[i]);
}

// Draw (x0,y0)-(x1,y1) the way software sets up the engine; waits until done.
void line(Machine& m, int x0, int y0, int x1, int y1, uint8_t colour, uint32_t base = 0) {
    int dx = x1 - x0, dy = y1 - y0;
    const bool dxn = dx < 0;
    const bool down = dy > 0;  // octant bit 13 ("dy negative") steps down on the hardware
    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;
    const bool steep = dy >= dx;
    const int r0 = steep ? 2 * (dx - dy) : 2 * (dy - dx);
    const int r1 = steep ? 2 * dx : 2 * dy;
    const int len = steep ? dy : dx;
    const uint32_t addr = base + static_cast<uint32_t>(y0 * kW + x0);
    m.bus_write(0x20B, colour);
    w16(m, 0x220, static_cast<uint16_t>(r0));
    w16(m, 0x222, static_cast<uint16_t>(r1));
    w16(m, 0x224, static_cast<uint16_t>(addr));
    const uint16_t comp = static_cast<uint16_t>((steep ? 0x4000 : 0) | (down ? 0x2000 : 0) | (dxn ? 0x1000 : 0) |
                                                ((addr >> 16) & 7) << 9 | len);
    w16(m, 0x226, comp);  // LSB, then MSB (starts), like ld (nn),de
    int guard = 0;
    while ((m.port_read(osca::port::kVregRead) & 0x10) && guard++ < 100000) m.run(4);
}

int px(const Machine& m, int x, int y, uint32_t base = 0) { return m.mem.vram[base + y * kW + x]; }

}  // namespace

TEST(linedraw_horizontal_and_vertical) {
    Machine m;
    setup_lut(m);
    line(m, 10, 5, 20, 5, 7);  // length 10: x = 10..19, the end point is not drawn
    for (int x = 10; x < 20; ++x) CHECK_EQ(px(m, x, 5), 7);
    CHECK_EQ(px(m, 20, 5), 0);
    CHECK_EQ(px(m, 11, 6), 0);
    line(m, 30, 40, 30, 30, 9);  // upwards
    for (int y = 31; y <= 40; ++y) CHECK_EQ(px(m, 30, y), 9);
    CHECK_EQ(px(m, 30, 30), 0);
}

TEST(linedraw_bresenham_matches_reference) {
    struct L { int x0, y0, x1, y1; };
    const L lines[] = {{0, 0, 10, 3}, {50, 50, 20, 61}, {100, 100, 104, 80}, {200, 10, 190, 30}, {60, 60, 70, 70}};
    for (const L& l : lines) {
        Machine m;
        setup_lut(m);
        line(m, l.x0, l.y0, l.x1, l.y1, 1);
        // Reference integer Bresenham with the same tie rule (diagonal when D >= 0, D0 = 2*minor - 2*major).
        int dx = l.x1 - l.x0, dy = l.y1 - l.y0;
        const int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
        dx = dx < 0 ? -dx : dx;
        dy = dy < 0 ? -dy : dy;
        const bool steep = dy >= dx;
        const int major = steep ? dy : dx, minor = steep ? dx : dy;
        int x = l.x0, y = l.y0, d = 2 * (minor - major);
        int expected = 0;
        bool ok = true;
        for (int i = 0; i < major; ++i) {
            ok &= px(m, x, y) == 1;
            ++expected;
            if (d >= 0) {
                x += sx;
                y += sy;
                d += 2 * (minor - major);
            } else {
                if (steep) y += sy; else x += sx;
                d += 2 * minor;
            }
        }
        int count = 0;
        for (int i = 0; i < kW * 256; ++i) count += m.mem.vram[i] == 1;
        CHECK(ok);
        CHECK_EQ(count, expected);
        CHECK_EQ(x, l.x1);  // the next pixel would be exactly the end point
        CHECK_EQ(y, l.y1);
        CHECK_EQ(px(m, l.x1, l.y1), 0);
    }
}

TEST(linedraw_single_point_like_the_lyra) {
    // Stars in The Lyra 3.1: reg0 = 0, reg1 = 1, MSB $04 (VRAM $2xxxx), length 1, written as a word:
    // a single pixel (the ball in part 02 relies on this: its erase box is exactly the ball).
    Machine m;
    setup_lut(m);
    w16(m, 0x220, 0);
    w16(m, 0x222, 1);
    m.bus_write(0x227, 0x04);
    m.bus_write(0x20B, 0x33);
    w16(m, 0x224, 0x1234);
    w16(m, 0x226, 0x0401);
    m.run(40);
    CHECK_EQ(m.mem.vram[0x21234], 0x33);
    CHECK_EQ(m.mem.vram[0x21234 - kW + 1], 0);
    CHECK_EQ(m.mem.vram[0x21235], 0);
    CHECK(!(m.port_read(osca::port::kVregRead) & 0x10));
}

TEST(linedraw_second_register_set_queues) {
    Machine m;
    setup_lut(m);
    m.bus_write(0x20B, 5);
    w16(m, 0x220, static_cast<uint16_t>(-20));  // horizontal, 10 pixels from 0 (length 10)
    w16(m, 0x222, 0);
    w16(m, 0x224, 0);
    w16(m, 0x228, static_cast<uint16_t>(-20));  // set 2: horizontal, 10 pixels from 1000
    w16(m, 0x22A, 0);
    w16(m, 0x22C, 1000);
    m.bus_write(0x226, 10);
    m.bus_write(0x22E, 10);
    m.bus_write(0x227, 0);  // start set 1
    m.run(4);
    CHECK(m.linedraw().busy());
    m.bus_write(0x22F, 0);  // start set 2 while set 1 is drawing
    m.run(200);
    CHECK(!m.linedraw().busy());
    CHECK_EQ(m.mem.vram[9], 5);
    CHECK_EQ(m.mem.vram[10], 0);
    CHECK_EQ(m.mem.vram[1009], 5);
    CHECK_EQ(m.mem.vram[1010], 0);
}

TEST(linedraw_starts_on_msb_write) {
    Machine m;
    setup_lut(m);
    m.bus_write(0x20B, 4);
    w16(m, 0x220, static_cast<uint16_t>(-6));
    w16(m, 0x222, 0);
    w16(m, 0x224, 100);
    m.bus_write(0x226, 3);  // LSB alone does not start
    m.run(40);
    CHECK_EQ(m.mem.vram[100], 0);
    m.bus_write(0x227, 0);
    m.run(40);
    CHECK_EQ(m.mem.vram[100], 4);
    CHECK_EQ(m.mem.vram[102], 4);
    CHECK_EQ(m.mem.vram[103], 0);
    m.bus_write(0x224, 200);
    m.bus_write(0x226, 0);  // length 0 draws nothing
    m.bus_write(0x227, 0);
    m.run(40);
    CHECK_EQ(m.mem.vram[200], 0);
    CHECK(!m.linedraw().busy());
}

TEST(linecop_dma_stalls_cpu) {
    Machine m;
    // 100 LineCop register writes at line 50: ~300 clocks taken from the CPU.
    std::vector<uint8_t> prog = {50, 0xC0, 0x00, 0x82};  // wait 50, select $200
    for (int i = 0; i < 100; ++i) {
        prog.push_back(0);
        prog.push_back(0x00);
    }
    prog.push_back(0xFF);
    prog.push_back(0xC1);
    for (size_t i = 0; i < prog.size(); ++i) m.mem.sys[0x10000 + i] = prog[i];
    m.bus_write(0x20F, 0x81);
    m.bus_write(0x20E, 0x00);
    m.bus_write(0x20D, 0x01);
    m.run(1024 * 312 * 2);
    CHECK(m.cpu_stall_clocks() >= 2 * (100 * 3 + 2 * 2));
}

TEST(cpu_waits_for_vram_during_display_fetch) {
    Machine m;
    // Chunky 320-pixel window on every line; VRAM window at $2000.
    m.bus_write(0x204, 0x00); m.bus_write(0x202, 0x0F);  // Y 0..280
    m.bus_write(0x204, 0x04); m.bus_write(0x202, 0x8C);
    m.bus_write(0x201, 0x80);
    m.port_write(osca::port::kMemSelect, 0x40);
    // Program in ROM: LD A,($2000) in a loop.
    const uint8_t prog[] = {0x3A, 0x00, 0x20, 0x18, 0xFB};
    for (size_t i = 0; i < sizeof(prog); ++i) m.mem.rom[i] = prog[i];
    m.reset();
    m.bus_write(0x204, 0x00); m.bus_write(0x202, 0x0F);
    m.bus_write(0x204, 0x04); m.bus_write(0x202, 0x8C);
    m.bus_write(0x201, 0x80);
    m.port_write(osca::port::kMemSelect, 0x40);
    m.run(1024 * 312);
    CHECK(m.cpu_stall_clocks() > 60000);  // ~300 clocks lost on each of 280 window lines
}
