#include <cstring>

#include "core/machine.h"
#include "tests/testing.h"

using osca::Machine;

namespace {
// Programs start at $0000, which reads from the FPGA ROM after reset.
template <size_t N>
void load_rom_program(Machine& m, const uint8_t (&prog)[N]) {
    std::vector<uint8_t> rom(prog, prog + N);
    std::string err;
    m.load_rom(rom, &err);
    m.reset();
}
}  // namespace

TEST(machine_reset_starts_at_zero) {
    Machine m;
    CHECK_EQ(m.instruction_pc(), 0);
    CHECK_EQ(m.clock_count(), 0u);
}

TEST(machine_runs_requested_clocks) {
    Machine m;
    const uint64_t n = m.run(1000);
    CHECK(n >= 1000u && n < 1000u + 24);  // finishes the current instruction
    CHECK_EQ(m.clock_count(), n);
}

TEST(machine_executes_program) {
    Machine m;
    // ld a,$42 ; ld ($8000),a ; jr $
    const uint8_t prog[] = {0x3E, 0x42, 0x32, 0x00, 0x80, 0x18, 0xFE};
    load_rom_program(m, prog);
    m.run(200);
    CHECK_EQ(m.mem.sys[0x8000], 0x42);  // upper page 0 maps to system RAM $08000
    CHECK_EQ(m.cpu().a, 0x42);
}

TEST(machine_step_instruction_counts_tstates) {
    Machine m;
    // nop (4T) ; ld a,$42 (7T) ; ld ($8000),a (13T)
    const uint8_t prog[] = {0x00, 0x3E, 0x42, 0x32, 0x00, 0x80};
    load_rom_program(m, prog);
    CHECK_EQ(m.step_instruction(), 4u);
    CHECK_EQ(m.instruction_pc(), 1);
    CHECK_EQ(m.step_instruction(), 7u);
    CHECK_EQ(m.instruction_pc(), 3);
    CHECK_EQ(m.step_instruction(), 13u);
    CHECK_EQ(m.instruction_pc(), 6);
    CHECK_EQ(m.mem.sys[0x8000], 0x42);
}

TEST(machine_timer_irq_im1) {
    Machine m;
    // $0000: ld sp,$8000 ; im 1 ; ld a,$04 ; out ($01),a ; ld a,$F0 ; out ($07),a ; ei ; jr $
    // $0038: ld a,$55 ; ld ($9000),a ; jr $
    uint8_t prog[0x40] = {0x31, 0x00, 0x80, 0xED, 0x56, 0x3E, 0x04, 0xD3, 0x01,
                          0x3E, 0xF0, 0xD3, 0x07, 0xFB, 0x18, 0xFE};
    const uint8_t isr[] = {0x3E, 0x55, 0x32, 0x00, 0x90, 0x18, 0xFE};
    std::memcpy(&prog[0x38], isr, sizeof(isr));
    load_rom_program(m, prog);
    // Timer reload $F0: 16 counts x 256 clocks = 4096 clocks to overflow.
    m.run(3000);
    CHECK_EQ(m.mem.sys[0x9000], 0x00);
    m.run(2000);
    CHECK_EQ(m.mem.sys[0x9000], 0x55);
    CHECK_EQ(m.irq_status() & 0x04, 0x04);
}

TEST(machine_fast_boot_rejects_non_os_file) {
    Machine m;
    std::vector<uint8_t> junk(64, 0);
    std::string err;
    CHECK(!m.fast_boot(junk, &err));
    CHECK(!err.empty());
}

TEST(save_state_round_trip_and_bad_data) {
    osca::Machine m;
    // A program that keeps changing RAM, registers and the screen.
    const uint8_t prog[] = {0x21, 0x00, 0x60, 0x34, 0x23, 0x18, 0xFC};  // LD HL,$6000 / loop: INC (HL) / INC HL / JR loop
    for (size_t i = 0; i < sizeof(prog); ++i) m.bus_write(static_cast<uint16_t>(0x5000 + i), prog[i]);
    m.mem.rom[0] = 0xC3; m.mem.rom[1] = 0x00; m.mem.rom[2] = 0x50;
    m.reset();
    m.run(500000);
    const std::vector<uint8_t> st = m.save_state();
    m.run(300000);
    const std::vector<uint8_t> after = m.save_state();
    std::string err;
    CHECK(m.load_state(st, &err));
    m.run(300000);
    CHECK(m.save_state() == after);  // same future from the restored state

    // Damaged data: refused, machine unchanged.
    std::vector<uint8_t> bad(st.begin(), st.begin() + static_cast<std::ptrdiff_t>(st.size() / 2));
    const std::vector<uint8_t> before = m.save_state();
    CHECK(!m.load_state(bad, &err));
    CHECK(m.save_state() == before);
    CHECK(!m.load_state(std::vector<uint8_t>(100, 0), &err));
}
