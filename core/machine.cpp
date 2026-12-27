#include "core/machine.h"

#include <cstdio>
#include <algorithm>
#include <cstring>

#include "core/osca_defs.h"

namespace osca {

namespace {
// CRC-CCITT (poly $1021, init $FFFF) as used by the bootcode for OS files.
uint16_t crc_ccitt(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i] << 8);
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}
}  // namespace

Machine::Machine() : video_(mem), blitter_(mem), linedraw_(mem), audio_(mem) {
    reset();
}

void Machine::reset() {
    ports_ = SysPorts{};
    breakpoint_hit_ = false;
    video_.reset();
    blitter_.reset();
    timer_count_ = 0;
    timer_prescaler_ = 0;
    mult_table_.fill(0);
    mult_write_ = 0;
    mult_index_ = 0;
    spi_in_ = 0xFF;
    spi_busy_clocks_ = 0;
    update_sd_lines();  // power off (card stays inserted)
    keyboard_.reset();
    nmi_hold_ = 0;
    serial_.reset();
    serial_.clear_host_queues();
    mouse_.reset();
    kb_data_ = mouse_data_ = 0;
    hw_shadow_.fill(0);
    linedraw_.reset();
    audio_.reset();
    dma_owner_ = DmaOwner::None;
    cpu_stall_ = 0;
    stall_total_ = 0;
    video_access_ = 0;
    linecop_addr_.fill(0);
    linecop_pc_ = 0;
    linecop_reg_ = 0;
    linecop_wait_line_ = 0;
    linecop_waiting_ = false;
    linecop_warnings_.clear();

    pins_ = z80_init(&cpu_);
    // The chips Z80 core needs one tick after init before it reaches its first
    // instruction boundary. Do it here so the machine is always at a boundary
    // after reset (keeps step_instruction() aligned), and don't count it.
    tick();
    clocks_ = 0;
}

bool Machine::load_rom(const std::vector<uint8_t>& data, std::string* error) {
    if (data.empty() || data.size() > kRomSize) {
        if (error) *error = "ROM image must be 1-512 bytes (got " + std::to_string(data.size()) + ")";
        return false;
    }
    mem.rom.fill(0);
    std::memcpy(mem.rom.data(), data.data(), data.size());
    return true;
}

bool Machine::fast_boot(const std::vector<uint8_t>& osf, std::string* error) {
    // Header: "Z80P*OS*", length (32-bit, excluding header), CRC word, label offset.
    if (osf.size() < 16 || std::memcmp(osf.data(), "Z80P*OS*", 8) != 0) {
        if (error) *error = "not an OS file (missing Z80P*OS* header)";
        return false;
    }
    const uint32_t len = osf[8] | (osf[9] << 8) | (osf[10] << 16) | (static_cast<uint32_t>(osf[11]) << 24);
    const uint16_t crc = static_cast<uint16_t>(osf[12] | (osf[13] << 8));
    if (len == 0 || 16 + len > osf.size() || 0x1000 + 16 + len > kSysRamSize) {
        if (error) *error = "OS file length field is invalid";
        return false;
    }
    if (crc_ccitt(osf.data() + 16, len) != crc) {
        if (error) *error = "OS file checksum mismatch";
        return false;
    }

    reset();
    std::memcpy(&mem.sys[0x1000], osf.data(), 16 + len);

    // State the bootcode leaves behind (see bootcode_618.asm, start_os).
    ports_.mem_select = 0;
    ports_.alt_write_page = 0;
    ports_.irq_flags &= static_cast<uint8_t>(~irq::kKeyboard);
    cpu_.a = 1;           // A=1: bootcode info passed in HL/BC
    cpu_.hl = 0x0618;     // bootcode version
    cpu_.b = 0;           // boot device: none (fast boot)
    cpu_.c = 0;           // devices present at boot: bit 0 = SD card
    cpu_.sp = 0x0FFF;
    jump_to(0x1010);
    return true;
}

namespace {
constexpr char kStateMagic[8] = {'O', 'S', 'C', 'A', 'S', 'T', 'A', 'T'};
constexpr uint32_t kStateVersion = 3;  // 2: serial port, 3: status reads
constexpr uint32_t kStateEnd = 0x454E4421;  // "END!"
}  // namespace

void Machine::state(StateIO& io) {
    io(cpu_); io(pins_); io(clocks_);
    video_.state(io); blitter_.state(io); linedraw_.state(io); audio_.state(io);
    io(nmi_hold_); io(dma_owner_); io(cpu_stall_); io(stall_total_); io(ports_); io(pcb_version_);
    io(timer_count_); io(timer_prescaler_); io(mult_table_); io(mult_write_); io(mult_index_);
    io(spi_in_); io(spi_busy_clocks_); sd_.state(io); serial_.state(io);
    keyboard_.state(io); mouse_.state(io); io(kb_data_); io(mouse_data_); io(ps2_divider_);
    io(hw_shadow_); io(linecop_addr_); io(linecop_pc_); io(linecop_reg_); io(linecop_wait_line_);
    io(linecop_waiting_);
    io(mem);
}

std::vector<uint8_t> Machine::save_state() {
    std::vector<uint8_t> out(kStateMagic, kStateMagic + 8);
    StateIO io = StateIO::saver(out);
    uint32_t version = kStateVersion, end = kStateEnd;
    io(version);
    state(io);
    io(end);
    return out;
}

bool Machine::load_state(const std::vector<uint8_t>& data, std::string* error) {
    auto fail = [&](const char* msg) {
        if (error) *error = msg;
        return false;
    };
    if (data.size() < 12 || std::memcmp(data.data(), kStateMagic, 8) != 0) return fail("not an OSCA save state");
    uint32_t version = 0;
    std::memcpy(&version, data.data() + 8, 4);
    if (version != kStateVersion) return fail("save state from a different emulator version");
    const std::vector<uint8_t> backup = save_state();  // a bad file must not leave a half-loaded machine
    StateIO io = StateIO::loader(data, 12);
    state(io);
    uint32_t end = 0;
    io(end);
    if (!io.ok() || end != kStateEnd || io.position() != data.size()) {
        StateIO undo = StateIO::loader(backup, 12);
        state(undo);
        return fail("save state is damaged or truncated");
    }
    pending_stop_.clear();
    nmi_prev_ = (pins_ & Z80_NMI) != 0;
    last_line_ = video_.line();
    return true;
}

void Machine::jump_to(uint16_t pc) {
    pins_ = z80_prefetch(&cpu_, pc);
    const uint64_t saved = clocks_;
    tick();  // reach the instruction boundary (see reset())
    clocks_ = saved;
}

// ---------------------------------------------------------------------------
// Clocking
// ---------------------------------------------------------------------------

bool Machine::tick() {
    if (cpu_stall_) {
        --cpu_stall_;
        tick_devices();
        ++clocks_;
        return false;
    }
    video_access_ = 0;
    if (int_line()) {
        pins_ |= Z80_INT;
    } else {
        pins_ &= ~Z80_INT;
    }
    if (nmi_hold_) {
        --nmi_hold_;
        pins_ |= Z80_NMI;
    } else {
        pins_ &= ~Z80_NMI;
    }

    pins_ = z80_tick(&cpu_, pins_);

    if (pins_ & Z80_MREQ) {
        const uint16_t addr = Z80_GET_ADDR(pins_);
        if (pins_ & Z80_RD) {
            Z80_SET_DATA(pins_, mem_read(addr));
            if (watch_active_ && !(pins_ & Z80_M1)) check_watch(WatchKind::MemRead, addr, Z80_GET_DATA(pins_));
        } else if (pins_ & Z80_WR) {
            mem_write(addr, Z80_GET_DATA(pins_));
            if (watch_active_) check_watch(WatchKind::MemWrite, addr, Z80_GET_DATA(pins_));
        }
    } else if (pins_ & Z80_IORQ) {
        const uint16_t port = Z80_GET_ADDR(pins_);
        if (pins_ & Z80_M1) {
            Z80_SET_DATA(pins_, 0xFF);  // interrupt acknowledge (IM 1: vector unused)
            if (stop_on_.irq && pending_stop_.empty()) pending_stop_ = "IRQ taken";
        } else if (pins_ & Z80_RD) {
            Z80_SET_DATA(pins_, io_read(port));
            if (watch_active_) check_watch(WatchKind::IoRead, port, Z80_GET_DATA(pins_));
        } else if (pins_ & Z80_WR) {
            io_write(port, Z80_GET_DATA(pins_));
            if (watch_active_) check_watch(WatchKind::IoWrite, port, Z80_GET_DATA(pins_));
        }
    }
    if (stop_on_.irq && (pins_ & Z80_NMI) && !nmi_prev_ && pending_stop_.empty()) {
        pending_stop_ = "NMI taken";
    }
    nmi_prev_ = (pins_ & Z80_NMI) != 0;

    if (video_access_) {
        charge_video_access();
    }
    tick_devices();
    ++clocks_;
    return true;
}

// The CPU accessed video or sprite memory: it waits while the video system is fetching
// display data from that RAM, and loses a slot to an active blit / line draw.
void Machine::charge_video_access() {
    uint32_t wait = 0;
    if (video_access_ & 1) {
        if (video_.vram_fetch_busy()) {
            wait = video_.vram_fetch_remaining();
        } else if (blitter_.busy() || linedraw_.busy()) {
            wait = 1;
        }
    }
    if ((video_access_ & 2) && video_.sprite_fetch_busy()) {
        wait = std::max(wait, video_.sprite_fetch_remaining());
    }
    cpu_stall_ += wait;
    stall_total_ += wait;
    video_access_ = 0;
}

void Machine::tick_devices() {
    audio_.tick();
    serial_.tick();
    if (video_.tick()) {
        // The LineCop compares its waits with the line being fetched (the next one). Measured on
        // the hardware (tests/hw/lctiming.asm, Tang Nano OSCA): "wait L" changes the palette from
        // line L-1 and vreg_vidctrl (bitmap set A/B) from line L+1, but a bitplane location
        // register write already reaches the line being fetched (from line L). So the LineCop
        // runs before the line is built, with only the location registers, the fast bits of
        // vreg_vidctrl (and its own address) written at once; its other writes are applied after
        // the build, before the line built last time is shown (colours, wide left border).
        linecop_deferring_ = true;
        run_linecop((video_.line() + 1) % video_.lines_per_frame());
        linecop_deferring_ = false;
        video_.start_line();
        for (const auto& [reg, value] : linecop_deferred_) {
            linecop_write(reg, value);
        }
        linecop_deferred_.clear();
        // Audio DMA takes the bus for ~20 clocks at the start of every line (manual: timing detail).
        cpu_stall_ += kAudioDmaClocks;
        stall_total_ += kAudioDmaClocks;
        video_.finish_line_start();
    }
    // The blitter and line draw wait while the video system fetches the next line, and
    // never run at the same time: whichever started first finishes before the other runs
    // (3dwire starts text blits while its erase lines are still drawing).
    if (!video_.vram_fetch_busy()) {
        if (dma_owner_ == DmaOwner::None) {
            if (blitter_.busy()) {
                dma_owner_ = DmaOwner::Blitter;
            } else if (linedraw_.busy()) {
                dma_owner_ = DmaOwner::LineDraw;
            }
        }
        if (dma_owner_ == DmaOwner::Blitter) {
            blitter_.tick();
            if (!blitter_.busy()) dma_owner_ = DmaOwner::None;
        } else if (dma_owner_ == DmaOwner::LineDraw) {
            linedraw_.tick();
            if (!linedraw_.busy()) dma_owner_ = DmaOwner::None;
        }
    }

    if (++timer_prescaler_ == 256) {
        timer_prescaler_ = 0;
        if (++timer_count_ == 0) {
            ports_.irq_flags |= irq::kTimer;
            timer_count_ = ports_.timer_reload;
        }
    }

    if (spi_busy_clocks_) {
        --spi_busy_clocks_;
    }

    if ((++ps2_divider_ & 15) == 0) {
        tick_ps2();  // 1 MHz
    }
}

void Machine::tick_ps2() {
    const uint8_t ctl = ports_.ps2_joy_control;
    // Keyboard: the FPGA pulls clock low when told to (bit 4) or while its flag is set.
    const bool kb_host_clk = (ctl & 0x10) || (ports_.irq_flags & irq::kKeyboard);
    keyboard_.tick(kb_host_clk, ctl & 0x20);
    if (keyboard_.has_byte()) {
        const uint8_t b = keyboard_.take_byte();
        if (!(ctl & 0x10)) {  // clock pulled low by the CPU: byte does not set the flag
            kb_data_ = b;
            ports_.irq_flags |= irq::kKeyboard;
        }
    }
    const bool ms_host_clk = (ctl & 0x40) || (ports_.irq_flags & irq::kMouse);
    mouse_.tick(ms_host_clk, ctl & 0x80);
    if (mouse_.has_byte()) {
        const uint8_t b = mouse_.take_byte();
        if (!(ctl & 0x40)) {
            mouse_data_ = b;
            ports_.irq_flags |= irq::kMouse;
        }
    }
}

void Machine::update_sd_lines() {
    sd_.set_power(!(ports_.sd_ctrl2 & 0x08));     // bit 3: /power
    sd_.set_cs(!(ports_.sd_ctrl2 & 0x04));        // bit 2: /CS
}

// ---------------------------------------------------------------------------
// LineCop: a list of 16-bit instructions in system RAM, run at the start of each line.
//   11xxxxxL LLLLLLLL  wait for line L
//   10xxxRRR RRRRRRRR  select register R ($000-$7FF, palette included)
//   0abcxxxx DDDDDDDD  write D to the register; a: register+1, b: wait line+1 and wait,
//                      c: restart from the start address
// The program restarts at the top of each frame. (Its 2-3 clocks per instruction of DMA
// are taken from the CPU.)
// ---------------------------------------------------------------------------

uint32_t Machine::linecop_start() const {
    return (static_cast<uint32_t>(linecop_addr_[2] & 7) << 16 | linecop_addr_[1] << 8 | linecop_addr_[0]) & 0x7FFFE;
}

void Machine::linecop_write(uint16_t reg, uint8_t value) {
    if (reg < 0x200) {
        video_.write_palette(reg, value);
    } else {
        hw_write(reg, value);
    }
}

namespace {
constexpr int kLinecopNever = 0x1FF;  // a line that is never reached
constexpr size_t kMaxLinecopWarnings = 32;
}  // namespace

std::string Machine::LinecopWarning::text() const {
    char s[200];
    switch (kind) {
        case Kind::OutOfTime:
            std::snprintf(s, sizeof(s), "LineCop $%05X: too much work on line %d, stops until the next frame", addr, line);
            break;
        case Kind::WaitCurrentLine:
            std::snprintf(s, sizeof(s), "LineCop $%05X: waits for line %d while on it, stops until the next frame", addr, line);
            break;
        case Kind::WaitLine0:
            std::snprintf(s, sizeof(s), "LineCop $%05X: waits for line 0, which matches on several lines", addr);
            break;
    }
    return s;
}

void Machine::linecop_warn(LinecopWarning::Kind kind, uint32_t addr, int line) {
    addr &= kSysRamSize - 1;
    for (auto& w : linecop_warnings_) {
        if (w.kind == kind && w.addr == addr) {
            ++w.count;
            return;
        }
    }
    if (linecop_warnings_.size() < kMaxLinecopWarnings) {
        linecop_warnings_.push_back({kind, addr, line, video_.frame_count(), 1});
    }
}

void Machine::run_linecop(int line) {
    if (!(linecop_addr_[0] & 1)) {
        return;
    }
    if (line == 0) {
        linecop_pc_ = linecop_start();
        linecop_waiting_ = false;
    }
    if (linecop_waiting_) {
        if (line != linecop_wait_line_) {
            return;
        }
        linecop_waiting_ = false;
    }
    // Out of time at the end of the line: it stops until the next frame. Measured on the Tang:
    // 972 clocks on a line still fit, 1032 don't.
    const uint32_t budget = static_cast<uint32_t>(video_.clocks_per_line()) - kAudioDmaClocks;
    uint32_t used = 0;
    for (;;) {
        const uint16_t w = static_cast<uint16_t>(mem.sys[linecop_pc_ & (kSysRamSize - 1)] |
                                                 mem.sys[(linecop_pc_ + 1) & (kSysRamSize - 1)] << 8);
        linecop_pc_ = (linecop_pc_ + 2) & (kSysRamSize - 1);
        // DMA: wait / select take 2 clocks, writes 3, all taken from the CPU.
        const uint32_t cost = (w & 0x8000) ? 2 : 3;
        used += cost;
        if (used > budget) {
            linecop_warn(LinecopWarning::Kind::OutOfTime, linecop_pc_ - 2, line);
            linecop_wait_line_ = kLinecopNever;
            linecop_waiting_ = true;
            return;
        }
        cpu_stall_ += cost;
        stall_total_ += cost;
        if ((w & 0xC000) == 0xC000) {  // wait
            // A wait for the line it is already on has missed it, and lasts until the next frame
            // (measured on the Tang). Line 0 is different: the hardware's counter stays at 0
            // for many lines, so there is always another one.
            linecop_wait_line_ = w & 0x1FF;
            if (linecop_wait_line_ == 0) {
                linecop_warn(LinecopWarning::Kind::WaitLine0, linecop_pc_ - 2, line);
            } else if (linecop_wait_line_ == line) {
                linecop_warn(LinecopWarning::Kind::WaitCurrentLine, linecop_pc_ - 2, line);
            }
            if (line != 0 || linecop_wait_line_ != 0) {
                linecop_waiting_ = true;
                return;
            }
        } else if (w & 0x8000) {  // select register
            linecop_reg_ = w & 0x7FF;
        } else {  // write
            const uint8_t d = static_cast<uint8_t>(w);
            // Location bytes (0-2 of each bitplane register) act from this line, as measured on
            // the Tang; byte 3 (offset reset / modulo) keeps the "after the line" timing of
            // other registers, so a reset at "wait L" restarts the fetch at line L+1.
            const bool now = (linecop_reg_ >= reg::kBitplaneFirst && linecop_reg_ <= reg::kBitplaneLast &&
                              (linecop_reg_ & 3) != 3) ||
                             (linecop_reg_ >= reg::kLinecopAddr0 && linecop_reg_ <= reg::kLinecopAddr2);
            if (linecop_deferring_ && linecop_reg_ == reg::kVidCtrl) {
                video_.write_vidctrl_fetch_bits(d);  // from this line; the others later
            }
            if (linecop_deferring_ && !now) {
                linecop_deferred_.emplace_back(linecop_reg_, d);
            } else {
                linecop_write(linecop_reg_, d);
            }
            if (w & 0x4000) {
                linecop_reg_ = (linecop_reg_ + 1) & 0x7FF;
            }
            if (w & 0x1000) {
                linecop_pc_ = linecop_start();
            }
            if (w & 0x2000) {
                linecop_wait_line_ = (linecop_wait_line_ + 1) & 0x1FF;
                linecop_waiting_ = true;
                return;
            }
        }
    }
}

bool Machine::debug_active() const {
    return breakpoint_count_ || watch_active_ || on_instruction || stop_on_.irq || stop_on_.raster_line >= 0 ||
           stop_on_.temp_pc >= 0 || stop_on_.sp_above >= 0 || stop_on_.frame;
}

void Machine::update_debug_hooks() {
    watch_active_ = false;
    for (const auto& w : watchpoints_) watch_active_ |= w.enabled;
}

void Machine::check_watch(WatchKind kind, uint16_t addr, uint8_t value) {
    const bool io = kind == WatchKind::IoRead || kind == WatchKind::IoWrite;
    const uint16_t a = io ? static_cast<uint16_t>(addr & 0xFF) : addr;
    for (const auto& w : watchpoints_) {
        if (w.enabled && w.kind == kind && a >= w.lo && a <= w.hi) {
            if (pending_stop_.empty()) {
                static const char* kNames[] = {"read", "write", "IN", "OUT"};
                char buf[64];
                std::snprintf(buf, sizeof(buf), io ? "%s port $%04X = $%02X" : "%s $%04X = $%02X",
                              kNames[static_cast<int>(kind)], addr, value);
                pending_stop_ = buf;
            }
            return;
        }
    }
}

// At an instruction boundary: should run() stop here?
bool Machine::check_stop() {
    if (!pending_stop_.empty()) {
        stop_reason_ = pending_stop_;
        pending_stop_.clear();
        return true;
    }
    const uint16_t pc = instruction_pc();
    if (breakpoints_[pc]) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "breakpoint $%04X", pc);
        stop_reason_ = buf;
        return true;
    }
    if (stop_on_.temp_pc == pc) {
        stop_on_.temp_pc = -1;
        stop_reason_ = "run to cursor";
        return true;
    }
    if (stop_on_.sp_above >= 0 && cpu_.sp > stop_on_.sp_above) {
        stop_on_.sp_above = -1;
        stop_reason_ = "step out";
        return true;
    }
    if (stop_on_.frame && video_.frame_count() >= stop_on_.frame) {
        stop_on_.frame = 0;
        stop_reason_ = "frame end";
        return true;
    }
    const int line = video_.line();
    if (line != last_line_) {
        last_line_ = line;
        if (line == stop_on_.raster_line) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "raster line %d", line);
            stop_reason_ = buf;
            return true;
        }
    }
    return false;
}

uint64_t Machine::run(uint64_t clocks) {
    const uint64_t end = clocks_ + clocks;
    const uint64_t start = clocks_;
    breakpoint_hit_ = false;
    pending_stop_.clear();  // a hit inside a single step was already shown
    if (!debug_active()) {
        while (clocks_ < end) {
            tick();
        }
    } else {
        last_line_ = video_.line();
        while (clocks_ < end) {
            tick();
            if (z80_opdone(&cpu_)) {
                if (check_stop()) {
                    breakpoint_hit_ = true;
                    return clocks_ - start;
                }
                if (on_instruction) on_instruction(*this);
            }
        }
    }
    // Always stop at an instruction boundary so the CPU state is consistent.
    while (!z80_opdone(&cpu_)) {
        tick();
    }
    return clocks_ - start;
}

void Machine::set_breakpoint(uint16_t addr, bool enabled) {
    if (breakpoints_[addr] != enabled) {
        breakpoints_[addr] = enabled;
        breakpoint_count_ += enabled ? 1 : -1;
    }
}

void Machine::clear_breakpoints() {
    std::fill(breakpoints_.begin(), breakpoints_.end(), false);
    breakpoint_count_ = 0;
}

std::vector<uint16_t> Machine::breakpoint_list() const {
    std::vector<uint16_t> list;
    for (uint32_t a = 0; a < 0x10000; ++a) {
        if (breakpoints_[a]) {
            list.push_back(static_cast<uint16_t>(a));
        }
    }
    return list;
}

uint64_t Machine::step_instruction() {
    const uint64_t start = clocks_;
    bool ran = false;
    do {
        ran |= tick();
    } while (!ran || !z80_opdone(&cpu_));
    return clocks_ - start;
}

// ---------------------------------------------------------------------------
// Memory map
// ---------------------------------------------------------------------------

uint32_t Machine::high_page_base() const {
    uint32_t page = ports_.mem_select & 0xF;
    if (page == 0 && !(ports_.alt_write_page & 0x20)) {
        page = 1;  // page 0 cannot appear at $8000 unless "any page mode" is set
    }
    return page << 15;
}

uint16_t Machine::vram_window_start() const {
    const uint8_t loc = ports_.vram_location & 7;
    return static_cast<uint16_t>((loc < 2 ? 1 : loc) * 0x2000);
}

uint8_t Machine::mem_read(uint16_t addr) const {
    const uint8_t alt = ports_.alt_write_page;

    if (addr < 0x0800) {
        if (addr < 0x0200) {
            if (!(alt & 0x50)) {
                return mem.rom[addr];  // default: ROM (bit 4 or 6 selects system RAM)
            }
        } else if (addr >= 0x0700 && !(alt & 0x80)) {
            return hw_read(addr);
        }
        return mem.sys[low_page_base() | addr];
    }

    const uint8_t ms = ports_.mem_select;
    if ((ms & 0x40) && !(ms & 0x20)) {  // VRAM window paged in (not in direct video write mode)
        const uint16_t start = vram_window_start();
        if (addr >= start && addr < start + 0x2000) {
            const uint32_t v = (static_cast<uint32_t>(ports_.video_page & 0x3F) << 13) | (addr & 0x1FFF);
            video_access_ |= 1;
            return mem.vram[v];
        }
    }

    if (addr < 0x8000) {
        return mem.sys[low_page_base() | addr];
    }
    return mem.sys[high_page_base() | (addr & 0x7FFF)];
}

uint8_t Machine::peek(uint16_t addr) const {
    return mem_read(addr);  // memory reads have no side effects in OSCA
}

bool Machine::poke(uint16_t addr, uint8_t value) {
    const uint8_t alt = ports_.alt_write_page;
    if (addr < 0x0800) {
        if (addr < 0x0200 && !(alt & 0x50)) {
            mem.rom[addr] = value;
            return true;
        }
        if (addr >= 0x0700 && !(alt & 0x80)) {
            return false;
        }
        mem.sys[low_page_base() | addr] = value;
        return true;
    }
    const uint8_t ms = ports_.mem_select;
    if ((ms & 0x40) && !(ms & 0x20)) {
        const uint16_t start = vram_window_start();
        if (addr >= start && addr < start + 0x2000) {
            mem.vram[(static_cast<uint32_t>(ports_.video_page & 0x3F) << 13) | (addr & 0x1FFF)] = value;
            return true;
        }
    }
    if (addr < 0x8000) {
        mem.sys[low_page_base() | addr] = value;
    } else {
        mem.sys[high_page_base() | (addr & 0x7FFF)] = value;
    }
    return true;
}

void Machine::mem_write(uint16_t addr, uint8_t value) {
    const uint8_t alt = ports_.alt_write_page;
    const uint8_t ms = ports_.mem_select;

    if (ms & 0x20) {  // direct video write mode
        if (!((ms & 0x40) && addr < 0x1000)) {
            const uint32_t bank = (ports_.video_page >> 3) & 7;
            mem.vram[(bank << 16) | addr] = value;
            video_access_ |= 1;
            return;
        }
    }

    if (addr < 0x0800) {
        if (addr < 0x0200) {
            if ((alt & 0x10) || !(alt & 0x40)) {
                video_.write_palette(addr, value);
                return;
            }
        } else if (!(alt & 0x80)) {
            hw_write(addr, value);
            return;
        }
        mem.sys[low_page_base() | addr] = value;
        return;
    }

    if (!(ms & 0x20)) {
        if ((ms & 0x80) && addr >= 0x1000 && addr < 0x2000) {  // sprite RAM window (write only)
            mem.spr[(static_cast<uint32_t>(ports_.sprite_page & 0x1F) << 12) | (addr & 0x0FFF)] = value;
            video_access_ |= 2;
            return;
        }
        if (ms & 0x40) {
            const uint16_t start = vram_window_start();
            if (addr >= start && addr < start + 0x2000) {
                mem.vram[(static_cast<uint32_t>(ports_.video_page & 0x3F) << 13) | (addr & 0x1FFF)] = value;
                video_access_ |= 1;
                return;
            }
        }
    }

    if (addr < 0x8000) {
        mem.sys[low_page_base() | addr] = value;
    } else {
        const uint32_t base = (ms & 0x10) ? alt_write_page_base() : high_page_base();
        mem.sys[base | (addr & 0x7FFF)] = value;
    }
}

uint16_t Machine::mult_result() const {
    const int32_t a = static_cast<int16_t>(mult_table_[mult_index_]);
    const int32_t b = static_cast<int16_t>(mult_write_);
    return static_cast<uint16_t>((a * b) >> 14);
}

uint8_t Machine::hw_read(uint16_t addr) const {
    switch (addr & 0xFF) {
        case 0x04: return static_cast<uint8_t>(mult_result());
        case 0x05: return static_cast<uint8_t>(mult_result() >> 8);
        default:   return static_cast<uint8_t>(video_.status() | ((blitter_.busy() || linedraw_.busy()) ? 0x10 : 0));
    }
}

void Machine::hw_write(uint16_t addr, uint8_t value) {
    hw_shadow_[addr - 0x200] = value;

    if (addr >= reg::kMultTable) {  // $600-$7FF maths table
        uint16_t& e = mult_table_[(addr - reg::kMultTable) >> 1];
        e = (addr & 1) ? static_cast<uint16_t>((e & 0x00FF) | (value << 8))
                       : static_cast<uint16_t>((e & 0xFF00) | value);
        return;
    }
    if (addr >= reg::kSpriteRegs) {  // $400-$5FF sprite registers (engine in P3)
        video_.write_sprite_reg(addr, value);
        return;
    }
    if (addr >= reg::kBlitFirst && addr <= reg::kBlitLast) {
        blitter_.write_reg(addr, value);
        return;
    }
    if (addr >= reg::kLinedrawFirst && addr <= reg::kLinedrawLast) {
        linedraw_.write_reg(addr, value);
        return;
    }
    switch (addr) {
        case reg::kVidPage:
            if (value & 0x80) {
                ports_.sprite_page = value & 0x1F;
            } else {
                ports_.video_page = value & 0x3F;
            }
            return;
        case reg::kMultWrite:
            mult_write_ = static_cast<uint16_t>((mult_write_ & 0xFF00) | value);
            return;
        case reg::kMultWrite + 1:
            mult_write_ = static_cast<uint16_t>((mult_write_ & 0x00FF) | (value << 8));
            return;
        case reg::kMultIndex:
            mult_index_ = value;
            return;
        case reg::kLinedrawColour:
            linedraw_.write_reg(addr, value);
            return;
        case reg::kLinecopAddr0:
            linecop_addr_[0] = value;
            // (Re)start: the program runs from its start address from the next line on.
            linecop_pc_ = linecop_start();
            linecop_waiting_ = false;
            return;
        case reg::kLinecopAddr1:
            linecop_addr_[1] = value;
            return;
        case reg::kLinecopAddr2:  // == kPaletteCtrl; bit 7 selects the register
            if (value & 0x80) {
                linecop_addr_[2] = value;
            } else {
                video_.write_reg(addr, value);
            }
            return;
        default:
            video_.write_reg(addr, value);
            return;
    }
}

// ---------------------------------------------------------------------------
// I/O ports
// ---------------------------------------------------------------------------

bool Machine::int_line() const {
    if (irq_status() & ports_.irq_enable & 0x7F) {
        return true;
    }
    // Legacy video IRQ (osca_pal: legacy_master_irq_en & legacy_video_irq_en & raster match):
    // sys_irq_enable bit 7 together with vreg_rasthi bit 1.
    return (ports_.irq_enable & 0x80) && video_.legacy_raster_irq_enabled() && video_.raster_irq();
}

uint8_t Machine::irq_status() const {
    uint8_t s = ports_.irq_flags & (irq::kKeyboard | irq::kMouse | irq::kTimer);
    if (serial_.irq()) s |= irq::kSerial;
    if (video_.raster_irq()) {
        s |= irq::kVideo;
    }
    if (audio_.irq()) {
        s |= irq::kAudio;
    }
    return s;
}

uint8_t Machine::io_read(uint16_t port16) {
    const uint8_t port = static_cast<uint8_t>(port16);
    switch (port) {
        case port::kMemSelect:
            return ports_.mem_select;
        case port::kIrqPs2Flags: {
            // Bits 4-7: PS/2 keyboard/mouse clock & data line states. Lines are pulled up;
            // the FPGA pulls a line low when its control bit in port $03 is set.
            const uint8_t ctl = ports_.ps2_joy_control;
            uint8_t lines = 0;
            if (!((ctl & 0x10) || (ports_.irq_flags & irq::kKeyboard) || keyboard_.clk_low())) lines |= 0x10;
            if (!((ctl & 0x20) || keyboard_.data_low())) lines |= 0x20;
            if (!((ctl & 0x40) || (ports_.irq_flags & irq::kMouse) || mouse_.clk_low())) lines |= 0x40;
            if (!((ctl & 0x80) || mouse_.data_low())) lines |= 0x80;
            return static_cast<uint8_t>((irq_status() & 0x0F) | lines);
        }
        case port::kKeyboardData:
            return kb_data_;
        case port::kMouseData:
            return mouse_data_;
        case port::kSerial:
            return serial_.read_data();  // clears the received flag (the serial IRQ)
        case port::kJoyComFlags:
            serial_.count_status_read();
            return static_cast<uint8_t>(joy_[ports_.ps2_joy_control & 1] | serial_.flags());
        case port::kSdCtrl2:
            return ports_.sd_ctrl2 & 0x0C;
        case port::kVregRead:
            return static_cast<uint8_t>(video_.status() | ((blitter_.busy() || linedraw_.busy()) ? 0x10 : 0));
        case port::kAudio:
            return audio_.flags();
        case port::kHwFlags: {
            const uint16_t version = static_cast<uint16_t>((pcb_version_ << 12) | kOscaVersion);
            const int bit = (port16 >> 8) & 0xF;  // B register selects the version bit
            uint8_t v = 0;
            if ((version >> bit) & 1) v |= 0x80;
            if (spi_busy_clocks_) v |= 0x40;
            if (video_.vga_jumper()) v |= 0x20;
            return v;
        }
        case port::kSpi:
            return spi_in_;
        case port::kAltWritePage:
            return ports_.alt_write_page;
        case port::kEeprom:
            return 0;
        case port::kIoPins:
            return 0xC2;  // reset & NMI switches released (pulled up), pin B pulled up
        case port::kLowPage:
            return ports_.low_page;
        case port::kMultLo:
            return static_cast<uint8_t>(mult_result());
        case port::kMultHi:
            return static_cast<uint8_t>(mult_result() >> 8);
        default:
            return 0xFF;
    }
}

void Machine::io_write(uint16_t port16, uint8_t value) {
    const uint8_t port = static_cast<uint8_t>(port16);
    const uint8_t high = static_cast<uint8_t>(port16 >> 8);

    if (port >= port::kAudioFirst && port <= port::kAudioLast) {
        audio_.write_reg(port - port::kAudioFirst, static_cast<uint16_t>((high << 8) | value));
        return;
    }
    if (port >= port::kAudioLocHi0 && port <= port::kAudioLocHi3) {
        audio_.write_loc_hi(port - port::kAudioLocHi0, value);
        return;
    }

    switch (port) {
        case port::kMemSelect:
            ports_.mem_select = value;
            break;
        case port::kIrqPs2Flags:
            ports_.irq_enable = value;
            break;
        case port::kKeyboardData:  // sys_clear_irq_flags
            ports_.irq_flags &= static_cast<uint8_t>(~(value & (irq::kKeyboard | irq::kMouse | irq::kTimer)));
            audio_.clear_loop_flags(static_cast<uint8_t>(value >> 4));
            break;
        case port::kMouseData:
            ports_.ps2_joy_control = value;
            // Pulling a clock line low clears that port's "byte received" flag.
            if (value & 0x10) ports_.irq_flags &= static_cast<uint8_t>(~irq::kKeyboard);
            if (value & 0x40) ports_.irq_flags &= static_cast<uint8_t>(~irq::kMouse);
            break;
        case port::kSerial:
            serial_.write_data(value);
            break;
        case port::kJoyComFlags:
            ports_.sd_ctrl1 = value;
            break;
        case port::kSdCtrl2:
            ports_.sd_ctrl2 = value & 0x0C;
            update_sd_lines();
            break;
        case port::kVregRead:  // sys_timer
            ports_.timer_reload = value;
            timer_count_ = value;
            timer_prescaler_ = 0;
            break;
        case port::kAudio:
            audio_.write_enable(value);
            break;
        case port::kHwFlags:
            ports_.hw_settings = value;
            video_.set_force_50hz(value & 0x08);
            break;
        case port::kSpi:
            // Full-duplex byte exchange; the reply is in the shift register once busy clears.
            spi_in_ = sd_.exchange(value);
            spi_busy_clocks_ = (ports_.sd_ctrl1 & 0x80) ? 8 * 2 : 8 * 64;  // 8 MHz or 250 kHz
            break;
        case port::kAltWritePage:
            ports_.alt_write_page = value;
            break;
        case port::kBaudRate:
            ports_.baud_rate = value;
            serial_.write_baud(value);
            break;
        case port::kEeprom:
            ports_.pic_comms = value;
            break;
        case port::kIoPins:
            ports_.io_pins = value;
            break;
        case port::kIoDir:
            ports_.io_dir = value;
            break;
        case port::kLowPage:
            ports_.low_page = value;
            break;
        case port::kVramLocation:
            ports_.vram_location = value;
            break;
        case port::kAudioPanning:
            audio_.write_panning(value);
            break;
        case port::kMultLo:
            mult_write_ = static_cast<uint16_t>((mult_write_ & 0xFF00) | value);
            break;
        case port::kMultHi:
            mult_write_ = static_cast<uint16_t>((mult_write_ & 0x00FF) | (value << 8));
            break;
        case port::kMultIndex:
            mult_index_ = value;
            break;
        default:
            break;
    }
}

}  // namespace osca
