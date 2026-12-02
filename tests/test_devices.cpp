// OSCA device tests: blitter, maths unit, video timing/status, version word.
#include <vector>

#include "core/machine.h"
#include "core/osca_defs.h"
#include "tests/testing.h"

using osca::Machine;
namespace port = osca::port;

TEST(blitter_flos_character_copy) {
    // FLOS plots a character by copying 8 bytes from the font (one row every 256 bytes)
    // into a 40-byte-wide bitplane: width 1, height 8, src modulo 255, dst modulo 39.
    Machine m;
    for (int row = 0; row < 8; ++row) {
        m.mem.vram[0x1E800 + row * 256 + 'A'] = static_cast<uint8_t>(0x10 + row);
    }
    m.bus_write(0x214, 255);           // src modulo
    m.bus_write(0x215, 39);            // dst modulo
    m.bus_write(0x218, 0x70);          // ascending, src/dst bit 16 set
    m.bus_write(0x219, 0);
    m.bus_write(0x21A, 0);
    m.bus_write(0x216, 7);             // height-1
    m.bus_write(0x210, 'A');           // src $1E8xx
    m.bus_write(0x211, 0xE8);
    m.bus_write(0x212, 5);             // dst $10005
    m.bus_write(0x213, 0x00);
    m.bus_write(0x217, 0);             // width-1, starts the blit
    CHECK(m.blitter().busy());
    CHECK((m.port_read(port::kVregRead) & 0x10) != 0);
    m.run(16);
    CHECK(!m.blitter().busy());
    for (int row = 0; row < 8; ++row) {
        CHECK_EQ(m.mem.vram[0x10005 + row * 40], 0x10 + row);
    }
    CHECK_EQ(m.blitter().src_loc(), 0xE800 | 'A');  // user registers unchanged
}

TEST(blitter_descending_with_transparency) {
    Machine m;
    m.mem.vram[0x100] = 1;
    m.mem.vram[0x101] = 0;
    m.mem.vram[0x102] = 3;
    m.mem.vram[0x201] = 0xEE;
    m.bus_write(0x210, 0x02); m.bus_write(0x211, 0x01);  // src $102
    m.bus_write(0x212, 0x02); m.bus_write(0x213, 0x02);  // dst $202
    m.bus_write(0x218, 0x80);                            // descending, transparent
    m.bus_write(0x216, 0);
    m.bus_write(0x217, 2);                               // 3 bytes
    m.run(10);
    CHECK_EQ(m.mem.vram[0x202], 3);
    CHECK_EQ(m.mem.vram[0x201], 0xEE);  // zero byte skipped
    CHECK_EQ(m.mem.vram[0x200], 1);
}

TEST(maths_unit_scaling) {
    Machine m;
    // table[0] = 16384 (1.0), mult_write = 1234 -> result 1234
    m.bus_write(0x600, 0x00);
    m.bus_write(0x601, 0x40);
    m.bus_write(0x20A, 0);
    m.bus_write(0x208, 1234 & 0xFF);
    m.bus_write(0x209, 1234 >> 8);
    CHECK_EQ(m.bus_read(0x704) | (m.bus_read(0x705) << 8), 1234);
    // Manual example: $87 * $25 -> write $8700, table $0940
    m.bus_write(0x602, 0x40);
    m.bus_write(0x603, 0x09);
    m.port_write(port::kMultIndex, 1);
    m.port_write(port::kMultLo, 0x00);
    m.port_write(port::kMultHi, 0x87);
    // $8700 is negative as a signed word; check against the formula instead.
    const int32_t expect = (static_cast<int16_t>(0x8700) * 0x0940) >> 14;
    CHECK_EQ(m.port_read(port::kMultLo) | (m.port_read(port::kMultHi) << 8),
             static_cast<uint16_t>(expect));
}

TEST(hw_version_word_serial_read) {
    Machine m;
    m.set_pcb_version(3);
    uint16_t word = 0;
    for (int b = 15; b >= 0; --b) {
        const uint8_t v = m.port_read(static_cast<uint16_t>((b << 8) | port::kHwFlags));
        word = static_cast<uint16_t>((word << 1) | (v >> 7));
    }
    CHECK_EQ(word, 0x3676);
}

TEST(video_pal_frame_timing_and_vrt) {
    Machine m;
    const uint64_t frame = 1024ull * 312;
    const uint64_t f0 = m.video().frame_count();
    m.run(frame);
    CHECK_EQ(m.video().frame_count(), f0 + 1);
    // VRT flag set during the last hardware line only: counter line 290 (hardware line 311,
    // the counter starts at hardware line 21).
    m.run(1024ull * 290 - (m.clock_count() % frame) + 10);
    CHECK_EQ(m.video().line(), 290);
    CHECK_EQ(m.video().fb_row(290), 311);
    CHECK((m.port_read(port::kVregRead) & 1) != 0);
    m.run(1024);
    CHECK((m.port_read(port::kVregRead) & 1) == 0);
}

TEST(video_ntsc_vga_timing) {
    Machine m;
    m.set_vga_jumper(true);
    CHECK_EQ(m.video().lines_per_frame(), 262);
    CHECK((m.port_read(port::kVregRead) & 0x20) != 0);  // 60 Hz flag
    m.port_write(port::kHwFlags, 0x08);                  // force 50 Hz
    CHECK_EQ(m.video().lines_per_frame(), 312);
    CHECK((m.port_read(port::kVregRead) & 0x20) == 0);
}

TEST(video_raster_irq_and_clear) {
    Machine m;
    m.bus_write(0x204, 0x00);
    m.bus_write(0x205, 100);
    m.port_write(port::kIrqPs2Flags, 0x08);  // enable video IRQ
    m.run(1024ull * 99 + 10);
    CHECK(!m.int_line());
    m.run(1024);
    CHECK(m.int_line());
    CHECK((m.port_read(port::kIrqPs2Flags) & 0x08) != 0);
    m.bus_write(0x204, 0x80);                // clear
    CHECK(!m.int_line());
    CHECK_EQ(m.video().raster_line(), 100);  // register unchanged
}

TEST(video_window_registers_and_y_flag) {
    Machine m;
    m.bus_write(0x204, 0x00);
    m.bus_write(0x202, 0x5A);  // Y: start 5*8=40, stop 160+80=240 (200 lines)
    m.bus_write(0x204, 0x04);
    m.bus_write(0x202, 0x8C);  // X: start 128, stop 448 (320 pixels)
    CHECK_EQ(m.video().window_y(), 0x5A);
    CHECK_EQ(m.video().window_x(), 0x8C);
    m.run(1024ull * 41);
    CHECK((m.port_read(port::kVregRead) & 0x04) != 0);
    m.run(1024ull * 200);
    CHECK((m.port_read(port::kVregRead) & 0x04) == 0);
}

TEST(video_planar_render_pixel) {
    // 1 bitplane at VRAM $10000, 320x200 window; set first pixel of line 40.
    Machine m;
    m.bus_write(0x204, 0x00); m.bus_write(0x202, 0x5A);
    m.bus_write(0x204, 0x04); m.bus_write(0x202, 0x8C);
    m.bus_write(0x203, 0);                          // 1 bitplane
    m.bus_write(0x240, 0); m.bus_write(0x241, 0); m.bus_write(0x242, 1);
    m.bus_write(0x201, 0);                          // planar bitmap
    m.bus_write(0x000, 0x00); m.bus_write(0x001, 0x00);  // colour 0 = black
    m.bus_write(0x002, 0xFF); m.bus_write(0x003, 0x0F);  // colour 1 = white
    m.mem.vram[0x10000] = 0x80;  // first pixel of first display line
    m.mem.vram[0x10028] = 0x01;  // 8th pixel of second display line
    m.run(1024ull * 312);        // one full frame
    const uint32_t* f = m.video().frame();
    auto px = [&](int lowres_x, int line) {
        return f[m.video().fb_row(line) * osca::Video::kFbWidth + (lowres_x - osca::Video::kFbFirstX) * 2];
    };
    // Window starts at counter line 40; a line built at counter N is shown on line N+1.
    CHECK_EQ(px(128, 41), 0xFFFFFFFFu);
    CHECK_EQ(px(129, 41), 0xFF000000u);
    CHECK_EQ(px(135, 42), 0xFFFFFFFFu);
    CHECK_EQ(px(127, 41), 0xFF000000u);
    CHECK_EQ(px(128, 40), 0xFF000000u);
}

TEST(nmi_button_and_inhibit) {
    Machine m;
    // ROM: JR $ at $0000, JR $ at $0066 (the NMI vector).
    m.mem.rom[0] = 0x18; m.mem.rom[1] = 0xFE;
    m.mem.rom[0x66] = 0x18; m.mem.rom[0x67] = 0xFE;
    m.reset();
    m.port_write(port::kHwFlags, 0x01);  // sys_hw_settings: NMI switch inhibited
    m.run(1000);
    m.press_nmi();
    m.run(1000);
    CHECK(m.instruction_pc() < 2);
    m.port_write(port::kHwFlags, 0x00);
    m.press_nmi();
    m.run(1000);
    CHECK_EQ(m.instruction_pc(), 0x66);
}

TEST(joystick_ports) {
    Machine m;
    m.set_joystick(0, 0x19);  // up, right, fire 1
    m.set_joystick(1, 0x22);  // down, fire 2
    m.port_write(port::kMouseData, 0x00);  // sys_ps2_joy_control bit 0 = 0: port A
    CHECK_EQ(m.port_read(port::kJoyComFlags), 0x19);
    m.port_write(port::kMouseData, 0x01);  // port B
    CHECK_EQ(m.port_read(port::kJoyComFlags), 0x22);
}

TEST(serial_receive_transmit_and_timing) {
    Machine m;
    m.port_write(port::kBaudRate, 1);           // 115200: 10 bits = 1388 clocks
    const uint8_t in[2] = {0x41, 0x42};
    m.serial().host_send(in, 2);
    m.run(1300);
    CHECK_EQ(m.port_read(port::kJoyComFlags) & 0x40, 0);
    m.run(200);
    CHECK_EQ(m.port_read(port::kJoyComFlags) & 0x40, 0x40);
    CHECK((m.irq_status() & osca::irq::kSerial) != 0);
    CHECK_EQ(m.port_read(port::kSerial), 0x41);  // reading clears the flag / IRQ
    CHECK_EQ(m.port_read(port::kJoyComFlags) & 0x40, 0);
    CHECK((m.irq_status() & osca::irq::kSerial) == 0);
    m.run(1500);
    CHECK_EQ(m.port_read(port::kSerial), 0x42);

    // Transmit: busy for one byte time, then the host sees it.
    m.port_write(port::kSerial, 0x5A);
    CHECK_EQ(m.port_read(port::kJoyComFlags) & 0x80, 0x80);
    std::vector<uint8_t> out;
    m.serial().take_output(out);
    CHECK(out.empty());
    m.run(1500);
    CHECK_EQ(m.port_read(port::kJoyComFlags) & 0x80, 0);
    m.serial().take_output(out);
    CHECK(out.size() == 1 && out[0] == 0x5A);

    // Overrun: an unread byte is overwritten by the next one.
    const uint8_t two[2] = {1, 2};
    m.serial().host_send(two, 2);
    m.run(3000);
    CHECK_EQ(m.port_read(port::kSerial), 2);
}
