// PS/2 keyboard / mouse tests, driven through the OSCA ports like Z80 code would.
#include "core/machine.h"
#include "core/osca_defs.h"
#include "core/ps2_text.h"
#include "tests/testing.h"

using osca::Machine;
namespace port = osca::port;
namespace irq = osca::irq;

namespace {

// Run until the keyboard "byte received" flag is set (or give up). Returns the byte or -1.
int wait_kb_byte(Machine& m, uint64_t max_clocks = 16000 * 50) {
    const uint64_t end = m.clock_count() + max_clocks;
    while (m.clock_count() < end) {
        if (m.port_read(port::kIrqPs2Flags) & irq::kKeyboard) {
            const int b = m.port_read(port::kKeyboardData);
            m.port_write(port::kKeyboardData, irq::kKeyboard);  // clear flag
            return b;
        }
        m.run(64);
    }
    return -1;
}

int wait_mouse_byte(Machine& m, uint64_t max_clocks = 16000 * 50) {
    const uint64_t end = m.clock_count() + max_clocks;
    while (m.clock_count() < end) {
        if (m.port_read(port::kIrqPs2Flags) & irq::kMouse) {
            const int b = m.port_read(port::kMouseData);
            m.port_write(port::kKeyboardData, irq::kMouse);
            return b;
        }
        m.run(64);
    }
    return -1;
}

bool wait_line(Machine& m, uint8_t mask, bool high, uint64_t max_clocks = 16000 * 20) {
    const uint64_t end = m.clock_count() + max_clocks;
    while (m.clock_count() < end) {
        if (((m.port_read(port::kIrqPs2Flags) & mask) != 0) == high) return true;
        m.run(8);
    }
    return false;
}

// Host -> device byte, bit-banged on the keyboard lines (bits 4/5 of port 3) as the
// bootcode's kb_send_byte does. Returns true if the device acknowledged.
bool host_send(Machine& m, uint8_t value, uint8_t clk = 0x10, uint8_t dat = 0x20) {
    m.port_write(port::kMouseData, clk);        // inhibit: clock low
    m.run(16 * 120);                            // > 100 us
    m.port_write(port::kMouseData, clk | dat);  // data low
    m.port_write(port::kMouseData, dat);        // release clock: request to send
    int ones = 0;
    for (int bit = 0; bit < 10; ++bit) {        // 8 data, parity, stop
        bool level;
        if (bit < 8) {
            level = (value >> bit) & 1;
            ones += level;
        } else if (bit == 8) {
            level = (ones & 1) == 0;
        } else {
            level = true;
        }
        if (!wait_line(m, clk, false)) return false;
        m.port_write(port::kMouseData, level ? 0 : dat);
        if (!wait_line(m, clk, true)) return false;
    }
    // Acknowledge: device pulls data low, then releases both lines.
    if (!wait_line(m, dat, false)) return false;
    return wait_line(m, static_cast<uint8_t>(clk | dat), true);
}

}  // namespace

TEST(ps2_key_bytes_arrive_one_at_a_time) {
    Machine m;
    const uint8_t make[] = {0xE0, 0x75};
    m.keyboard().key_make(make, 2);
    CHECK_EQ(wait_kb_byte(m), 0xE0);
    // While the flag is set the clock is held low, so the next byte is not sent.
    CHECK_EQ(wait_kb_byte(m), 0x75);
    CHECK_EQ(wait_kb_byte(m, 16000 * 5), -1);
}

TEST(ps2_flag_holds_clock_low) {
    Machine m;
    const uint8_t a = 0x1C;
    const uint8_t b = 0x32;
    m.keyboard().key_make(&a, 1);
    m.keyboard().key_make(&b, 1);
    m.run(16000 * 5);
    CHECK(m.port_read(port::kIrqPs2Flags) & irq::kKeyboard);
    CHECK_EQ(m.port_read(port::kIrqPs2Flags) & 0x10, 0);  // clock line low
    CHECK_EQ(m.port_read(port::kKeyboardData), 0x1C);
    m.run(16000 * 5);
    CHECK_EQ(m.port_read(port::kKeyboardData), 0x1C);     // still the first byte
    m.port_write(port::kKeyboardData, irq::kKeyboard);
    CHECK_EQ(wait_kb_byte(m), 0x32);
}

TEST(ps2_keyboard_irq) {
    Machine m;
    m.port_write(port::kIrqPs2Flags, irq::kKeyboard);  // enable kb IRQ
    CHECK(!m.int_line());
    const uint8_t a = 0x1C;
    m.keyboard().key_make(&a, 1);
    m.run(16000 * 2);
    CHECK(m.int_line());
    m.port_write(port::kKeyboardData, irq::kKeyboard);
    CHECK(!m.int_line());
}

TEST(ps2_keyboard_reset_command) {
    Machine m;
    CHECK(host_send(m, 0xFF));
    m.port_write(port::kMouseData, 0);  // release lines
    CHECK_EQ(wait_kb_byte(m), 0xFA);
    CHECK_EQ(wait_kb_byte(m), 0xAA);
}

TEST(ps2_keyboard_leds_command) {
    Machine m;
    CHECK(host_send(m, 0xED));
    m.port_write(port::kMouseData, 0);
    CHECK_EQ(wait_kb_byte(m), 0xFA);
    CHECK(host_send(m, 0x04));
    m.port_write(port::kMouseData, 0);
    CHECK_EQ(wait_kb_byte(m), 0xFA);
    CHECK_EQ(m.keyboard().leds(), 4);
}

TEST(ps2_clock_pulled_low_clears_flag) {
    Machine m;
    const uint8_t a = 0x1C;
    m.keyboard().key_make(&a, 1);
    m.run(16000 * 2);
    CHECK(m.port_read(port::kIrqPs2Flags) & irq::kKeyboard);
    m.port_write(port::kMouseData, 0x10);
    CHECK(!(m.port_read(port::kIrqPs2Flags) & irq::kKeyboard));
}

TEST(ps2_mouse_enable_and_packet) {
    Machine m;
    m.mouse().move(5, 5, 0);  // not streaming yet: ignored
    CHECK(host_send(m, 0xF4, 0x40, 0x80));
    m.port_write(port::kMouseData, 0);
    CHECK_EQ(wait_mouse_byte(m), 0xFA);
    m.mouse().move(3, -2, 1);
    CHECK_EQ(wait_mouse_byte(m), 0x08 | 0x20 | 0x01);
    CHECK_EQ(wait_mouse_byte(m), 3);
    CHECK_EQ(wait_mouse_byte(m), 0xFE);
}

TEST(ps2_typer) {
    Machine m;
    osca::KeyTyper t;
    t.type("A1\n");
    const int expect[] = {0x12, 0x1C, 0xF0, 0x1C, 0xF0, 0x12, 0x16, 0xF0, 0x16, 0x5A, 0xF0, 0x5A};
    for (int e : expect) {
        int got = -1;
        const uint64_t end = m.clock_count() + 16000 * 100;
        while (m.clock_count() < end && got < 0) {
            t.update(m.keyboard(), m.clock_count());
            if (m.port_read(port::kIrqPs2Flags) & irq::kKeyboard) {
                got = m.port_read(port::kKeyboardData);
                m.port_write(port::kKeyboardData, irq::kKeyboard);
            } else {
                m.run(64);
            }
        }
        CHECK_EQ(got, e);
    }
    CHECK(!t.busy());
}
