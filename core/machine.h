// OSCA machine: Z80 + OSCA core + attached memories and peripherals.
//
// Time is counted in 16 MHz master clocks. The Z80 on the V6Z80P is clocked
// directly from the 16 MHz master clock, so one Z80 T-state == one master clock.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "chips/z80.h"
#include "core/blitter.h"
#include "core/audio.h"
#include "core/linedraw.h"
#include "core/ps2.h"
#include "core/sd_card.h"
#include "core/serial.h"
#include "core/video.h"

namespace osca {

constexpr uint32_t kMasterClockHz = 16'000'000;

constexpr uint32_t kSysRamSize    = 512 * 1024;  // System RAM (on the Z80 bus)
constexpr uint32_t kVideoRamSize  = 512 * 1024;  // Video RAM (FPGA-only bus)
constexpr uint32_t kSpriteRamSize = 128 * 1024;  // Sprite RAM (FPGA-only bus)
constexpr uint32_t kRomSize       = 512;         // Boot ROM inside the FPGA
constexpr uint32_t kAudioDmaClocks = 20;         // CPU bus time taken by audio DMA each line

struct Memory {
    std::array<uint8_t, kSysRamSize>    sys{};
    std::array<uint8_t, kVideoRamSize>  vram{};
    std::array<uint8_t, kSpriteRamSize> spr{};
    std::array<uint8_t, kRomSize>       rom{};
};

// System port registers (as last written, plus internal state), for the debugger.
struct SysPorts {
    uint8_t mem_select = 0;      // $00
    uint8_t irq_enable = 0;      // $01 W
    uint8_t irq_flags = 0;       // keyboard/mouse/timer/serial latches (video & audio are live)
    uint8_t ps2_joy_control = 0; // $03 W
    uint8_t sd_ctrl1 = 0;        // $05 W
    uint8_t sd_ctrl2 = 0x0C;     // $06 (CS and power inactive = high)
    uint8_t timer_reload = 0;    // $07 W
    uint8_t hw_settings = 0;     // $09 W
    uint8_t alt_write_page = 0;  // $0B
    uint8_t baud_rate = 1;       // $0C W (115200 at power-up)
    uint8_t pic_comms = 0;       // $0D W
    uint8_t io_pins = 0;         // $0E W
    uint8_t io_dir = 0xFF;       // $0F W
    uint8_t low_page = 0;        // $20
    uint8_t vram_location = 0;   // $21
    uint8_t video_page = 0;      // vreg_vidpage with bit 7 clear (8KB VRAM page)
    uint8_t sprite_page = 0;     // vreg_vidpage with bit 7 set (4KB sprite page)
};

class Machine {
public:
    Machine();

    // Power-on / reset-button reset.
    void reset();

    // Board configuration.
    void set_pcb_version(int pcb) { pcb_version_ = pcb & 0xF; }
    void set_vga_jumper(bool vga) { video_.set_vga_jumper(vga); }

    // Save states: the whole machine (CPU, memories, devices; not the debugger settings, the
    // host inputs or the SD card's image contents). load_state() leaves the machine unchanged
    // if the data is not a valid state.
    std::vector<uint8_t> save_state();
    bool load_state(const std::vector<uint8_t>& data, std::string* error);

    // Load the 512-byte FPGA boot ROM image.
    bool load_rom(const std::vector<uint8_t>& data, std::string* error);

    // Load a FLOS *.OSF file at $1000 and start it the way the bootcode does
    // (skipping the ROM / PIC / bootcode boot path).
    bool fast_boot(const std::vector<uint8_t>& osf, std::string* error);

    // Run for (at least) the given number of master clocks, then finish the current
    // instruction (so run() always returns at an instruction boundary). Returns clocks
    // executed. Stops early if a PC breakpoint is reached; see breakpoint_hit().
    uint64_t run(uint64_t clocks);
    // Run until the current Z80 instruction has completed. Returns clocks executed.
    uint64_t step_instruction();

    // Address of the instruction about to execute. Valid at an instruction
    // boundary (after reset / step_instruction()). The chips Z80 overlaps the
    // next opcode fetch with the end of the previous instruction, so at a
    // boundary cpu().pc already points one byte past it; the address bus holds
    // the real fetch address.
    uint16_t instruction_pc() const { return Z80_GET_ADDR(pins_); }

    // PC breakpoints (Z80 logical addresses), checked at instruction boundaries.
    void set_breakpoint(uint16_t addr, bool enabled);
    bool has_breakpoint(uint16_t addr) const { return breakpoints_[addr]; }
    void clear_breakpoints();
    std::vector<uint16_t> breakpoint_list() const;
    // True if the last run() stopped because a breakpoint, watchpoint or stop condition was hit;
    // stop_reason() says which.
    bool breakpoint_hit() const { return breakpoint_hit_; }
    void clear_breakpoint_hit() { breakpoint_hit_ = false; }  // seen; run() goes on from there
    const std::string& stop_reason() const { return stop_reason_; }

    // Watchpoints: a CPU access in [lo, hi] stops run() at the end of that instruction.
    // Memory addresses are Z80 logical addresses (opcode fetches don't count as reads, operand
    // bytes do);
    // I/O matches the low byte of the port.
    enum class WatchKind { MemRead, MemWrite, IoRead, IoWrite };
    struct Watchpoint {
        WatchKind kind;
        uint16_t lo, hi;
        bool enabled = true;
    };
    std::vector<Watchpoint>& watchpoints() { return watchpoints_; }
    void update_debug_hooks();  // call after changing watchpoints() or the stop conditions below

    // Other stop conditions (checked at instruction boundaries).
    struct StopOn {
        bool irq = false;          // the CPU takes an interrupt (IRQ acknowledge or NMI)
        int raster_line = -1;      // a new line starts with this counter value
        int temp_pc = -1;          // run to here (cleared when reached)
        int sp_above = -1;         // step out: SP rises above this (cleared when reached)
        uint64_t frame = 0;        // a frame ends (frame_count() reaches this; 0 = off)
    };
    StopOn& stop_on() { return stop_on_; }
    // Called by run() at every instruction boundary while set (trace logging; slows run() down).
    std::function<void(const Machine&)> on_instruction;

    // Read a byte as the Z80 would see it now, without side effects (debugger).
    uint8_t peek(uint16_t addr) const;
    // Debugger edit: change the byte peek() shows at addr (ROM, RAM or VRAM window), not what a
    // Z80 write would reach (palette / registers / sprite window). $700-$7FF status registers
    // can't be changed: returns false.
    bool poke(uint16_t addr, uint8_t value);

    // Direct bus access, exactly as a Z80 memory/IO cycle would perform it
    // (used by tests and the debugger). port is the full 16-bit port address.
    uint8_t bus_read(uint16_t addr) const { return mem_read(addr); }
    void    bus_write(uint16_t addr, uint8_t value) { mem_write(addr, value); }
    uint8_t port_read(uint16_t port) { return io_read(port); }
    void    port_write(uint16_t port, uint8_t value) { io_write(port, value); }

    const z80_t& cpu() const { return cpu_; }
    z80_t&       cpu()       { return cpu_; }
    uint64_t     clock_count() const { return clocks_; }

    Video&         video()         { return video_; }
    const Video&   video()   const { return video_; }
    const Blitter& blitter() const { return blitter_; }
    const LineDraw& linedraw() const { return linedraw_; }
    Audio& audio() { return audio_; }
    const Audio& audio() const { return audio_; }
    uint64_t cpu_stall_clocks() const { return stall_total_; }  // clocks the CPU lost to DMA / video waits
    const SysPorts& ports()  const { return ports_; }
    uint8_t timer_count() const { return timer_count_; }
    uint8_t irq_status() const;  // combined IRQ flags in sys_irq_enable bit order
    bool int_line() const;
    // The board's NMI button (ignored while port $09 bit 0 "NMI switch inhibit" is set).
    // Joystick ports A (0) and B (1): bits 0 up, 1 down, 2 left, 3 right, 4 fire 1, 5 fire 2
    // (1 = pressed). Port $05 shows the one selected by port $03 bit 0.
    void set_joystick(int port, uint8_t bits) { joy_[port & 1] = bits & 0x3F; }
    uint8_t joystick(int port) const { return joy_[port & 1]; }
    void press_nmi() { if (!(ports_.hw_settings & 1)) nmi_hold_ = 64; }
    uint16_t mult_result() const;
    const std::array<uint8_t, 0x600>& hw_shadow() const { return hw_shadow_; }  // last writes to $200-$7FF

    // Peripherals.
    Ps2Keyboard&       keyboard()       { return keyboard_; }
    const Ps2Keyboard& keyboard() const { return keyboard_; }
    Ps2Mouse&          mouse()          { return mouse_; }
    const Ps2Mouse&    mouse()    const { return mouse_; }
    SdCard&            sd()             { return sd_; }
    SerialPort&        serial()         { return serial_; }
    const SerialPort&  serial()   const { return serial_; }
    const SdCard&      sd()       const { return sd_; }
    uint8_t keyboard_data() const { return kb_data_; }

    // LineCop state (debugger).
    bool     linecop_enabled() const { return linecop_addr_[0] & 1; }
    uint32_t linecop_start() const;
    uint32_t linecop_pc() const { return linecop_pc_; }
    bool     linecop_waiting() const { return linecop_waiting_; }
    int      linecop_wait_line() const { return linecop_wait_line_; }
    uint16_t linecop_register() const { return linecop_reg_; }
    // Things a LineCop list does that go wrong on real hardware, where they are easily missed
    // here. One entry per kind and address, in the order found; cleared by reset().
    struct LinecopWarning {
        enum class Kind { OutOfTime, WaitCurrentLine, WaitLine0 };
        Kind kind;
        uint32_t addr;   // of the instruction
        int line;        // line the LineCop was on, the first time
        uint64_t frame;  // the first time
        uint64_t count;
        std::string text() const;
    };
    const std::vector<LinecopWarning>& linecop_warnings() const { return linecop_warnings_; }
    void clear_linecop_warnings() { linecop_warnings_.clear(); }
    uint8_t mouse_data() const { return mouse_data_; }

    Memory mem;

private:
    bool tick();  // returns false if the CPU was held (stall clock)
    void tick_devices();

    uint8_t mem_read(uint16_t addr) const;
    void    mem_write(uint16_t addr, uint8_t value);
    uint8_t io_read(uint16_t port);
    void    io_write(uint16_t port, uint8_t value);

    uint8_t hw_read(uint16_t addr) const;  // $700-$7FF
    void    hw_write(uint16_t addr, uint8_t value);  // $200-$7FF

    uint32_t low_page_base() const { return static_cast<uint32_t>(ports_.low_page & 0xF) << 15; }
    uint32_t high_page_base() const;
    uint32_t alt_write_page_base() const { return static_cast<uint32_t>(ports_.alt_write_page & 0xF) << 15; }
    uint16_t vram_window_start() const;
    void jump_to(uint16_t pc);

    z80_t    cpu_{};
    uint64_t pins_ = 0;
    uint64_t clocks_ = 0;

    std::vector<bool> breakpoints_ = std::vector<bool>(0x10000, false);
    int breakpoint_count_ = 0;
    bool breakpoint_hit_ = false;
    std::vector<Watchpoint> watchpoints_;
    bool watch_active_ = false;  // any enabled watchpoint (checked per bus cycle)
    StopOn stop_on_;
    std::string stop_reason_;
    std::string pending_stop_;   // set by a bus cycle, acted on at the next instruction boundary
    int last_line_ = -1;
    bool nmi_prev_ = false;
    bool debug_active() const;
    void check_watch(WatchKind kind, uint16_t addr, uint8_t value);
    bool check_stop();
    void state(StateIO& io);  // every member that is machine state, in file order

    Video   video_;
    Blitter blitter_;
    LineDraw linedraw_;
    Audio audio_;
    uint32_t nmi_hold_ = 0;
    std::array<uint8_t, 2> joy_{};  // clocks the NMI line stays asserted (the CPU takes the rising edge)
    enum class DmaOwner { None, Blitter, LineDraw };
    DmaOwner dma_owner_ = DmaOwner::None;  // which of blitter / line draw has video memory

    // CPU stalls: clocks still to wait (LineCop DMA, waiting for video / sprite memory).
    uint32_t cpu_stall_ = 0;
    uint64_t stall_total_ = 0;
    mutable uint8_t video_access_ = 0;  // set by the bus decoder: 1 = VRAM, 2 = sprite RAM
    void charge_video_access();
    SysPorts ports_;
    int pcb_version_ = 3;  // V6Z80P+ v1.1

    // Timer: 8-bit up-counter clocked at 16 MHz / 256.
    uint8_t  timer_count_ = 0;
    uint16_t timer_prescaler_ = 0;

    // Maths assist unit.
    std::array<uint16_t, 256> mult_table_{};
    uint16_t mult_write_ = 0;
    uint8_t  mult_index_ = 0;

    // SPI (SD card) serializer.
    uint8_t  spi_in_ = 0xFF;
    uint32_t spi_busy_clocks_ = 0;
    SdCard   sd_;
    SerialPort serial_;
    void update_sd_lines();

    // PS/2 ports. The receiver's "byte received" flag holds the clock line low.
    Ps2Keyboard keyboard_;
    Ps2Mouse    mouse_;
    uint8_t     kb_data_ = 0;
    uint8_t     mouse_data_ = 0;
    uint8_t     ps2_divider_ = 0;
    void tick_ps2();

    std::array<uint8_t, 0x600> hw_shadow_{};
    std::array<uint8_t, 3>     linecop_addr_{};   // $20D-$20F
    uint32_t linecop_pc_ = 0;
    uint16_t linecop_reg_ = 0;
    int      linecop_wait_line_ = 0;
    bool     linecop_waiting_ = false;
    void run_linecop(int line);
    std::vector<LinecopWarning> linecop_warnings_;  // not machine state: not in the save states
    void linecop_warn(LinecopWarning::Kind kind, uint32_t addr, int line);
    void linecop_write(uint16_t reg, uint8_t value);
    // While the LineCop runs ahead of the line build: writes that must wait for the build.
    bool linecop_deferring_ = false;
    std::vector<std::pair<uint16_t, uint8_t>> linecop_deferred_;
};

}  // namespace osca
