// Memory map / paging tests (OSCA Hardware Manual: "Z80 Address Space").
#include "core/machine.h"
#include "core/osca_defs.h"
#include "tests/testing.h"

using osca::Machine;
namespace port = osca::port;

TEST(bus_low_page_selects_32k_page) {
    Machine m;
    m.mem.sys[0x3000] = 0x11;            // page 0
    m.mem.sys[5 * 0x8000 + 0x3000] = 0x55;  // page 5
    CHECK_EQ(m.bus_read(0x3000), 0x11);
    m.port_write(port::kLowPage, 5);
    CHECK_EQ(m.bus_read(0x3000), 0x55);
    m.bus_write(0x3001, 0x66);
    CHECK_EQ(m.mem.sys[5 * 0x8000 + 0x3001], 0x66);
}

TEST(bus_upper_page_0_maps_to_page_1_unless_any_page_mode) {
    Machine m;
    m.mem.sys[0x0000 + 0x100] = 0xAA;  // physical page 0
    m.mem.sys[0x8000 + 0x100] = 0xBB;  // physical page 1
    m.port_write(port::kMemSelect, 0);
    CHECK_EQ(m.bus_read(0x8100), 0xBB);
    m.port_write(port::kMemSelect, 1);
    CHECK_EQ(m.bus_read(0x8100), 0xBB);
    m.port_write(port::kAltWritePage, 0x20);  // any page mode
    m.port_write(port::kMemSelect, 0);
    CHECK_EQ(m.bus_read(0x8100), 0xAA);
    m.port_write(port::kMemSelect, 3);
    m.bus_write(0x8000, 0x33);
    CHECK_EQ(m.mem.sys[3 * 0x8000], 0x33);
}

TEST(bus_alt_write_page_redirects_upper_writes) {
    Machine m;
    m.port_write(port::kMemSelect, 0x10 | 2);  // read page 2, writes to alt page
    m.port_write(port::kAltWritePage, 7);
    m.bus_write(0x9000, 0x77);
    CHECK_EQ(m.mem.sys[7 * 0x8000 + 0x1000], 0x77);
    CHECK_EQ(m.mem.sys[2 * 0x8000 + 0x1000], 0x00);
    CHECK_EQ(m.bus_read(0x9000), 0x00);  // reads still from page 2
}

TEST(bus_rom_palette_overlay) {
    Machine m;
    std::string err;
    m.load_rom({0xF3, 0xED, 0x56}, &err);
    m.mem.sys[0x0000] = 0x99;
    // Default: read ROM, write palette.
    CHECK_EQ(m.bus_read(0x0000), 0xF3);
    m.bus_write(0x0000, 0x0F);
    m.bus_write(0x0001, 0x0F);
    CHECK_EQ(m.video().palette_entry(0, 0), 0x0F0F);
    CHECK_EQ(m.mem.sys[0x0000], 0x99);
    // Bit 4: read system RAM, write palette.
    m.port_write(port::kAltWritePage, 0x10);
    CHECK_EQ(m.bus_read(0x0000), 0x99);
    m.bus_write(0x0000, 0x12);
    CHECK_EQ(m.mem.sys[0x0000], 0x99);
    // Bit 6: read and write system RAM.
    m.port_write(port::kAltWritePage, 0x40);
    m.bus_write(0x0000, 0x12);
    CHECK_EQ(m.mem.sys[0x0000], 0x12);
    CHECK_EQ(m.bus_read(0x0000), 0x12);
}

TEST(bus_video_register_overlay) {
    Machine m;
    m.mem.sys[0x0300] = 0x44;
    m.mem.sys[0x0700] = 0x45;
    CHECK_EQ(m.bus_read(0x0300), 0x44);     // $200-$6FF always reads system RAM
    m.bus_write(0x0300, 0x01);              // goes to the registers
    CHECK_EQ(m.mem.sys[0x0300], 0x44);
    CHECK(m.bus_read(0x0700) != 0x45);      // status register
    m.port_write(port::kAltWritePage, 0x80);
    CHECK_EQ(m.bus_read(0x0700), 0x45);
    m.bus_write(0x0300, 0x01);
    CHECK_EQ(m.mem.sys[0x0300], 0x01);
}

TEST(bus_vram_window) {
    Machine m;
    m.bus_write(0x0206, 9);                 // vreg_vidpage: VRAM page 9 ($12000)
    m.port_write(port::kMemSelect, 0x40);   // page in VRAM at default $2000
    m.bus_write(0x2005, 0xAB);
    CHECK_EQ(m.mem.vram[0x12005], 0xAB);
    CHECK_EQ(m.bus_read(0x2005), 0xAB);
    CHECK_EQ(m.mem.sys[0x2005], 0x00);
    m.port_write(port::kVramLocation, 6);   // window at $C000
    m.bus_write(0xC006, 0xCD);
    CHECK_EQ(m.mem.vram[0x12006], 0xCD);
    m.bus_write(0x2007, 0xEE);              // $2000 is ordinary RAM again
    CHECK_EQ(m.mem.sys[0x2007], 0xEE);
}

TEST(bus_sprite_window_is_write_only) {
    Machine m;
    m.bus_write(0x0206, 0x80 | 3);          // sprite page 3
    m.port_write(port::kMemSelect, 0x80);
    m.mem.sys[0x1010] = 0x5A;
    m.bus_write(0x1010, 0x21);
    CHECK_EQ(m.mem.spr[3 * 0x1000 + 0x10], 0x21);
    CHECK_EQ(m.bus_read(0x1010), 0x5A);     // reads come from system RAM
}

TEST(bus_direct_video_write_mode) {
    Machine m;
    m.bus_write(0x0206, 15);                // bits 5:3 = 1 -> 64KB bank 1
    m.port_write(port::kMemSelect, 0x20);
    m.bus_write(0x8000, 0xFF);
    m.bus_write(0x0123, 0x42);
    CHECK_EQ(m.mem.vram[0x18000], 0xFF);
    CHECK_EQ(m.mem.vram[0x10123], 0x42);
    CHECK_EQ(m.video().palette_entry(0, 0x91), 0);  // palette untouched
    // Bit 6 as well: $0000-$0FFF excluded from DVW.
    m.port_write(port::kMemSelect, 0x60);
    m.bus_write(0x0800, 0x31);
    CHECK_EQ(m.mem.sys[0x0800], 0x31);
    CHECK_EQ(m.mem.vram[0x10800], 0x00);
}
