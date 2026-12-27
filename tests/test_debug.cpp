// Debugger support: watchpoints, stop conditions, symbols.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "core/machine.h"
#include "core/osca_defs.h"
#include "debug/disasm.h"
#include "debug/png.h"
#include "debug/symbols.h"
#include "tests/testing.h"

using osca::Machine;

namespace {
// Puts code in RAM at $5000 and jumps there (FLOS-like state without FLOS).
void load_code(Machine& m, std::initializer_list<uint8_t> code) {
    uint16_t a = 0x5000;
    for (uint8_t b : code) m.bus_write(a++, b);
    m.mem.rom[0] = 0xC3; m.mem.rom[1] = 0x00; m.mem.rom[2] = 0x50;  // JP $5000
    m.reset();
    m.step_instruction();  // the JP
}
}  // namespace

TEST(watch_memory_write_stops_after_instruction) {
    Machine m;
    // LD A,$42 / LD ($6000),A / NOP / JR $
    load_code(m, {0x3E, 0x42, 0x32, 0x00, 0x60, 0x00, 0x18, 0xFE});
    m.watchpoints().push_back({Machine::WatchKind::MemWrite, 0x6000, 0x6000});
    m.update_debug_hooks();
    m.run(10000);
    CHECK(m.breakpoint_hit());
    CHECK_EQ(m.instruction_pc(), 0x5005);
    CHECK(m.stop_reason() == std::string("write $6000 = $42"));
}

TEST(watch_read_ignores_opcode_fetch_and_io_matches_low_byte) {
    Machine m;
    // LD A,($5000) / OUT ($22),A / JR $
    load_code(m, {0x3A, 0x00, 0x50, 0xD3, 0x22, 0x18, 0xFE});
    m.watchpoints().push_back({Machine::WatchKind::MemRead, 0x5003, 0x5003});  // an opcode: no hit
    m.watchpoints().push_back({Machine::WatchKind::IoWrite, 0x22, 0x22});
    m.update_debug_hooks();
    m.run(10000);
    CHECK(m.breakpoint_hit());
    CHECK_EQ(m.instruction_pc(), 0x5005);
    CHECK(m.stop_reason().find("OUT port") == 0);
}

TEST(stop_run_to_and_step_out) {
    Machine m;
    // $5000: LD SP,$7000 / CALL $5010 / JR $        $5010: NOP / NOP / RET
    load_code(m, {0x31, 0x00, 0x70, 0xCD, 0x10, 0x50, 0x18, 0xFE});
    m.bus_write(0x5010, 0x00); m.bus_write(0x5011, 0x00); m.bus_write(0x5012, 0xC9);
    m.stop_on().temp_pc = 0x5011;
    m.run(10000);
    CHECK(m.breakpoint_hit());
    CHECK_EQ(m.instruction_pc(), 0x5011);
    CHECK_EQ(m.stop_on().temp_pc, -1);
    m.stop_on().sp_above = m.cpu().sp;
    m.run(10000);
    CHECK(m.breakpoint_hit());
    CHECK_EQ(m.instruction_pc(), 0x5006);
    CHECK(m.stop_reason() == std::string("step out"));
    m.reset();
    CHECK(!m.breakpoint_hit());  // or a restart would stop at once
}

TEST(stop_on_irq_and_raster_line) {
    Machine m;
    // IM 1 / EI / JR $   ; IRQ vector $0038 is in RAM page 0 when the ROM is paged out
    load_code(m, {0xED, 0x56, 0xFB, 0x18, 0xFE});
    m.stop_on().raster_line = 100;
    m.run(1024ull * 400);
    CHECK(m.breakpoint_hit());
    CHECK_EQ(m.video().line(), 100);
    m.stop_on().raster_line = -1;
    m.stop_on().irq = true;
    m.port_write(osca::port::kIrqPs2Flags, 0x84);  // master + timer IRQ
    m.port_write(0x07, 0x10);
    m.run(1024ull * 400);
    CHECK(m.breakpoint_hit());
    CHECK(m.stop_reason() == std::string("IRQ taken"));
}

TEST(symbols_parse_and_annotate) {
    const char* path = "test_symbols.tmp";
    {
        std::ofstream f(path);
        f << "mouse_pos_x\tEQU 00BF0H\nstart: equ $5000\nloop = 0x5006\n; comment\njunk line here\n"
             "kjt_print_string EQU 01234h\n";
    }
    osca::debug::Symbols s;
    CHECK_EQ(s.load(path, nullptr), 4);
    std::remove(path);
    CHECK_EQ(s.find("MOUSE_POS_X"), 0x0BF0);
    CHECK_EQ(s.find("loop"), 0x5006);
    CHECK_EQ(s.find("nope"), -1);
    CHECK(s.annotate("LD HL,(0BF0h)") == std::string("LD HL,(mouse_pos_x)"));
    CHECK(s.annotate("CALL 1234h") == std::string("CALL kjt_print_string"));
    CHECK(s.annotate("LD A,12h") == std::string("LD A,12h"));
    CHECK(s.describe(0x5008) == std::string("loop+2"));
    uint32_t v;
    CHECK(osca::debug::parse_number("%101", v) && v == 5);
    CHECK(osca::debug::parse_number("0A000h", v) && v == 0xA000);
}

TEST(instruction_hook_sees_every_instruction) {
    Machine m;
    // NOP / NOP / LD A,1 / JR -5 (back to $5000)
    load_code(m, {0x00, 0x00, 0x3E, 0x01, 0x18, 0xFA});
    std::vector<uint16_t> pcs;
    m.on_instruction = [&](const Machine& mm) { pcs.push_back(mm.instruction_pc()); };
    m.run(4 + 4 + 7 + 12 + 4);  // one loop and a bit
    m.on_instruction = nullptr;
    CHECK(pcs.size() >= 4);
    CHECK_EQ(pcs[0], 0x5001);  // the hook runs before each instruction, after the one in progress
    CHECK_EQ(pcs[1], 0x5002);
    CHECK_EQ(pcs[2], 0x5004);
    CHECK_EQ(pcs[3], 0x5000);
}

TEST(symbols_port_names_by_direction) {
    const char* path = "test_ports.tmp";
    {
        std::ofstream f(path);
        f << "screen_cols equ $01\nsys_irq_ps2_flags equ $01\nsys_irq_enable equ $01\nsys_timer equ $07\n"
             "sys_vreg_read equ $07\nmy_port equ $C0\n";
    }
    osca::debug::Symbols s;
    s.load(path, nullptr);
    std::remove(path);
    CHECK(s.annotate("IN A,(01h)") == std::string("IN A,(sys_irq_ps2_flags)"));
    CHECK(s.annotate("OUT (01h),A") == std::string("OUT (sys_irq_enable),A"));
    CHECK(s.annotate("IN A,(07h)") == std::string("IN A,(sys_vreg_read)"));
    CHECK(s.annotate("OUT (07h),A") == std::string("OUT (sys_timer),A"));
    CHECK(s.annotate("OUT (0C0h),A") == std::string("OUT (my_port),A"));
    CHECK(s.annotate("IN A,(C)") == std::string("IN A,(C)"));
    CHECK(s.annotate("LD A,01h") == std::string("LD A,01h"));
}

TEST(poke_changes_what_peek_shows) {
    Machine m;
    m.mem.rom[0x10] = 0x11;
    CHECK_EQ(m.peek(0x10), 0x11);       // ROM visible at $0000-$01FF by default
    CHECK(m.poke(0x10, 0x42));
    CHECK_EQ(m.peek(0x10), 0x42);       // the ROM byte changed, not the palette
    CHECK(m.poke(0x0300, 0x55));
    CHECK_EQ(m.peek(0x0300), 0x55);     // RAM under the write-only registers
    CHECK(!m.poke(0x0700, 0x00));       // status registers
    CHECK(m.poke(0x9000, 0x77));
    CHECK_EQ(m.peek(0x9000), 0x77);
}

TEST(png_writer_output_decodes) {
    // 3x2 image; checked against the format by size and signature (decoded by Python in review).
    const uint32_t px[6] = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFFFF, 0xFF000000, 0xFF808080};
    const char* path = "test_png.tmp";
    CHECK(osca::write_png(path, px, 3, 2, 3));
    std::ifstream f(path, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::remove(path);
    CHECK(d.size() > 8 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G');
}
