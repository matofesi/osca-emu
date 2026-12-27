// OSCA emulator - SDL2 + Dear ImGui front end.
//
// Usage: osca [--rom FILE] [--os FILE] [--vga] [--pcb N] [--paused] [--sd IMAGE [--sd-ro] [--sdhc]]
#include <SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <ctime>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "app/keymap.h"
#include "app/ui_debugger.h"
#include "core/fast_run.h"
#include "core/machine.h"
#include "app/file_dialog.h"
#include "app/paths.h"
#include "app/serial_pty.h"
#include "app/sd_browser.h"
#include "app/serial_sender.h"
#include "debug/png.h"
#include "core/ps2_text.h"
#include "core/sd_host.h"
#include "debug/disasm.h"
#include "imgui.h"
#include "imgui_internal.h"  // the debugger panels' extent (main window minimum size)
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

namespace {

struct Options {
    std::string rom_path;  // empty: rom_617.bin from the data folders (paths.h)
    std::string os_path;   // empty: FLOSv614.OSF from the data folders
    bool vga = false;
    int pcb = 3;
    bool paused = false;
    std::string screenshot;   // save the rendered window to this file (PPM) and quit
    double screenshot_after = 3.0;  // seconds
    std::string sd_path;
    bool sd_ro = false;
    bool sdhc = false;
    bool sd_auto = true;
    std::string type_text;    // typed into the keyboard after boot
    int view = 0;             // screen area: 0 = TV, 1 = whole display, 2 = raw raster
    bool sound = true;
    std::vector<std::string> symbol_files;  // --symbols (repeatable)
    std::vector<std::string> breaks;        // --break ADDR|LABEL (repeatable)
    bool sd_given = false;                  // --sd (sd_path may also come from osca.ini)
    std::string run_file, run_args;         // program or list file to run from a temporary card
    std::string send_run;                   // --send-run FILE: after boot, RX ! and send FILE
    bool debugger = false;                  // --debug: start with the debugger panels (else just the screen)
};

// "tv" / "display" / "raw" -> 0 / 1 / 2, or -1.
int parse_view(const std::string& v) {
    return v == "tv" ? 0 : v == "display" ? 1 : v == "raw" ? 2 : -1;
}

struct AppState {
    osca::Machine machine;
    Options opt;
    DebuggerUi dbg;
    bool running = true;
    bool quit = false;
    int view = 0;  // 0 = TV (what a standard TV shows), 1 = whole display, 2 = raw raster
    bool reset_layout = false;
    // Debugger mode (panels, layout kept in imgui.ini) or just the screen; Debug menu switches.
    bool debug = false;
    bool want_debug = false;   // set by the menu, applied after it (needs the SDL window)
    int debug_w = 0, debug_h = 0;  // main window size in debugger mode (0 = default)
    // Switching to debugger mode: the panels appear only once the main window has its debugger
    // size (ImGui would pull them into the still-small window and the layout would be saved so).
    int switch_w = 0, switch_h = 0, switch_wait = 0;
    int min_w = 0, min_h = 0;        // minimum main window size last set (debugger mode)
    // Screen scale (View > Scale), one per mode: the picture is shown at 1x (1 hi-res pixel x 2
    // lines), 2x, ... In screen-only mode the window is exactly that size and can't be resized
    // (0 = the largest that fits, first start); in debugger mode the Screen panel is (0 = 1x).
    int scale = 0;
    int debug_scale = 0;
    int max_scale = 1;          // largest that fits the display (this frame)
    int eff_scale = 1;          // the one used: scale, at most max_scale (the choice is kept)
    int sized_view = -1;        // screen-only mode: screen area / scale the window was sized for
    int sized_scale = 0;
    FileDialog files;  // system "open file" dialog (one at a time)
    bool focus_screen = true;  // give the Screen window keyboard focus on the first frame

    // Sound.
    SDL_AudioDeviceID audio_dev = 0;
    bool sound_on = true;
    int volume = 80;  // percent
    char state_path[512] = "";  // default set at startup: <user data dir>/osca.state

    // Serial port: a pseudo-terminal for PC tools (tools/v6-send ... ./osca-serial), and the
    // built-in sender for "send and run".
    SerialPty pty;
    SerialSender sender;
    bool serial_pty_on = true;
    char serial_file[512] = "";
    int send_stage = 0;          // 1: restarted, waiting for FLOS; 2: typing "rx !"
    uint64_t send_type_frame = 0;
    std::vector<std::string> auto_symbols;
    std::string cfg_rom, cfg_os;  // rom / os from osca.ini (kept when saving it)  // loaded because they sit next to the OS image (not saved)  // save state file (F2 save, F3 load)
    int speed = 100;   // percent of real time; 0 = unlimited (turbo)
    double measured_speed = 100;  // percent, averaged (shown in the status bar)
    uint64_t speed_clock0 = 0;
    std::chrono::steady_clock::time_point speed_t0{};
    std::vector<int16_t> sound_buf;

    // Joysticks: SDL game controllers (first = port A, second = port B) and, optionally, the
    // keyboard on port A (cursor keys, Right Ctrl = fire 1, Right Alt = fire 2; those keys are
    // then not passed to the OSCA keyboard).
    std::vector<SDL_GameController*> pads;
    bool kb_joystick = false;
    uint8_t kb_joy_bits = 0;
    std::string status;  // last message shown in the menu bar
    size_t warnings_seen = 0;    // LineCop warnings already announced there
    int colour_boost = 0;        // View > Colours: 0 = as they are, 1 / 2 = stronger (display only)
    std::vector<uint32_t> boosted;  // the frame with stronger colours
    std::vector<uint8_t> rom;
    std::vector<uint8_t> osf;

    // Input.
    bool screen_focused = false;
    bool mouse_captured = false;
    std::set<SDL_Scancode> keys_down;  // host keys currently forwarded to the PS/2 keyboard
    int mouse_dx = 0, mouse_dy = 0;
    osca::KeyTyper typer;

    // SD card.
    osca::SdHost sd;
    SdBrowser browser;               // Debug > SD card files
    bool browser_was_running = false;
    std::string add_file_path;       // last file added to the card (the dialog starts there)
    char sd_path_buf[1024] = {};

    // Fast run (osca demo.flx / demo.fls, core/fast_run.h): the program runs from a temporary
    // card. The SD card menu is off, and the card and symbol settings in osca.ini stay as they were.
    bool fast = false;
    osca::FastRunPlan plan;
    osca::TempCard card;
    uint64_t fast_type_frame = 0;            // type the command at this frame (0 = done)
    osca::debug::Symbols fast_symbols;       // of the program that runs now (breakpoints follow them)
    std::string cfg_sd;                      // sd / symbols from osca.ini
    std::vector<std::string> cfg_symbols;
    std::chrono::steady_clock::time_point next_sd_poll{};
};

bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

void usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [options] [PROGRAM.flx | LIST.fls [ARGUMENTS]]\n"
                 "  PROGRAM.flx  run a FLOS program from a temporary SD card with only that program and\n"
                 "               FLOS's commands; its symbols (.sym / .symbol next to it) are loaded.\n"
                 "               F9 makes the card again and restarts the program\n"
                 "  LIST.fls     ... with the files listed in it, one per line: the program first (with\n"
                 "               its arguments), then files, wildcards (gfx/*.bin), folders (music/) or\n"
                 "               FILE = NAME ON THE CARD; paths from the list's folder, ; for comments\n"
                 "  ARGUMENTS    for the program (after -- also those that begin with --)\n"
                 "  --rom FILE   FPGA boot ROM image (default: rom_617.bin in the data folders)\n"
                 "  --os FILE    FLOS .OSF file to fast-boot (default: FLOSv614.OSF in the data folders)\n"
                 "               Data folders: ~/.local/share/osca-emu, <prefix>/share/osca-emu,\n"
                 "               /usr/local/share/osca-emu, /usr/share/osca-emu\n"
                 "  --vga        VGA jumper fitted (60 Hz timing)\n"
                 "  --pcb N      PCB version reported in the hardware ID (1-3, default 3)\n"
                 "  --version    print the version and exit\n"
                 "  --paused     start with emulation paused\n"
                 "  --debug      start in debugger mode (panels, debugger keys)\n"
                 "  --no-debug   start with just the screen, the window sized for it (largest integer\n"
                 "               scale). Default: the mode of the last run; Debug menu switches\n"
                 "  --sd IMAGE   insert an SD card image (raw FAT16 image, see tools/mksdimg.sh)\n"
                 "  --sd-ro      ... read-only\n"
                 "  --sdhc       ... present it as an SDHC card (block addressing)\n"
                 "  --no-sd-auto don't re-insert the card automatically when the image changes\n"
                 "  --type TEXT  type TEXT on the keyboard ~6 s after boot (\\n = Enter)\n"
                 "  --no-sound   no audio output\n"
                 "  --symbols F  load debugger symbols (pasmo --equ output; repeatable; re-read when\n"
                 "               the file changes). FLOS_variables.symbol and OSCA_hardware_equates.asm\n"
                 "               load from the data folders\n"
                 "  --break A    PC breakpoint at an address ($hex) or label (repeatable)\n"
                 "  --send-run F after boot, run program F through the serial link (FLOS RX !)\n"
                 "  --view AREA  screen area: tv (default, as a standard TV shows it), display (all\n"
                 "               lines OSCA outputs) or raw (whole raster incl. blanking)\n"
                 "  --screenshot FILE.ppm [--after SECONDS]\n"
                 "               save the rendered window after SECONDS (default 3) and quit\n",
                 argv0);
}

bool parse_args(int argc, char** argv, Options& o) {
    bool rest = false;  // after "--": all for the program
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (!o.run_file.empty() && (rest || a.compare(0, 2, "--") != 0)) {
            o.run_args += (o.run_args.empty() ? "" : " ") + a;
            continue;
        }
        if (!o.run_file.empty() && a == "--") {
            rest = true;
            continue;
        }
        if (a.compare(0, 2, "--") != 0 && osca::fast_run_file(a)) {
            o.run_file = a;
            continue;
        }
        auto next = [&](std::string& dst) {
            if (i + 1 >= argc) {
                return false;
            }
            dst = argv[++i];
            return true;
        };
        std::string val;
        if (a == "--rom" && next(o.rom_path)) continue;
        if (a == "--os" && next(o.os_path)) continue;
        if (a == "--vga") { o.vga = true; continue; }
        if (a == "--version") { std::printf("OSCA emulator %s\n", OSCA_VERSION); std::exit(0); }
        if (a == "--paused") { o.paused = true; continue; }
        if (a == "--debug") { o.debugger = true; continue; }
        if (a == "--no-debug" || a == "--no-debugger") { o.debugger = false; continue; }  // old name kept
        if (a == "--pcb" && next(val)) { o.pcb = std::atoi(val.c_str()); continue; }
        if (a == "--screenshot" && next(o.screenshot)) continue;
        if (a == "--sd" && next(o.sd_path)) { o.sd_given = true; continue; }
        if (a == "--sd-ro") { o.sd_ro = true; continue; }
        if (a == "--sdhc") { o.sdhc = true; continue; }
        if (a == "--no-sd-auto") { o.sd_auto = false; continue; }
        if (a == "--type" && next(val)) {
            for (size_t k = 0; k < val.size(); ++k) {
                if (val[k] == '\\' && k + 1 < val.size() && val[k + 1] == 'n') {
                    o.type_text += '\n';
                    ++k;
                } else {
                    o.type_text += val[k];
                }
            }
            continue;
        }
        if (a == "--after" && next(val)) { o.screenshot_after = std::atof(val.c_str()); continue; }
        if (a == "--view" && next(val) && (o.view = parse_view(val)) >= 0) continue;
        if (a == "--no-sound") { o.sound = false; continue; }
        if (a == "--symbols" && next(val)) { o.symbol_files.push_back(val); continue; }
        if (a == "--break" && next(val)) { o.breaks.push_back(val); continue; }
        if (a == "--send-run" && next(o.send_run)) continue;
        usage(argv[0]);
        return false;
    }
    if (!o.run_file.empty() && (o.sd_given || !o.send_run.empty())) {
        std::fprintf(stderr, "%s runs from its own card: --sd and --send-run can't be used with it\n", o.run_file.c_str());
        return false;
    }
    return true;
}

// Fast-boot FLOS (or reset into the ROM if no OS file is available).
void boot(AppState& s) {
    s.machine.set_vga_jumper(s.opt.vga);
    s.machine.set_pcb_version(s.opt.pcb);
    std::string err;
    if (!s.rom.empty()) {
        s.machine.load_rom(s.rom, &err);
    }
    if (!s.osf.empty()) {
        if (s.machine.fast_boot(s.osf, &err)) {
            s.status = "FLOS booted";
            return;
        }
        s.status = "OS load failed: " + err;
    }
    s.machine.reset();
}

void release_all_keys(AppState& s);

std::string serial_link_path() { return paths::runtime_dir() + "/osca-serial"; }

[[maybe_unused]] void set_serial_pty(AppState& s, bool on) {
    s.serial_pty_on = on;
    if (!on) {
        s.pty.close();
        return;
    }
    std::string err;
    if (!s.pty.is_open() && !s.pty.open(serial_link_path(), &err)) {
        s.status = err;
        s.serial_pty_on = false;
    }
}

// Sends the serial file now (FLOS must be waiting in RX).
void serial_send(AppState& s, uint64_t delay_clocks) {
    std::string err;
    if (!s.sender.start(s.serial_file, s.machine.clock_count() + delay_clocks, &err)) {
        s.status = err;
    }
}

// Types "rx !" and sends the serial file once FLOS waits for it.
void serial_send_and_run(AppState& s, bool restart) {
    if (!s.serial_file[0]) {
        s.status = "Set the file to send in the Serial menu first";
        return;
    }
    s.sender.cancel();
    if (restart) {
        boot(s);
        release_all_keys(s);
        s.running = true;
        s.send_stage = 1;
        s.send_type_frame = s.machine.video().frame_count() + 25;  // FLOS takes keys from ~frame 20
    } else {
        s.typer.type("rx !\n");
        s.send_stage = 2;
    }
}

// Fast run: makes the card, boots FLOS with it and has the program started. If a file is missing,
// nothing changes (at F9 the program that runs now goes on) and *err says what is wrong.
bool fast_run(AppState& s, std::string* err) {
    osca::FastRunPlan plan;
    if (!osca::plan_fast_run(s.opt.run_file, s.opt.run_args, &plan, err)) {
        return false;
    }
    const std::string commands = paths::find_data("commands");
    if (!s.card.create(plan, commands, err)) {
        return false;
    }
    osca::SdCard& sd = s.machine.sd();
    sd.eject();
    s.card.remove_old();
    if (!sd.insert(s.card.path(), s.sd.read_only, s.sd.sdhc, err)) {
        return false;
    }
    s.card.opened();
    s.plan = plan;
    // Breakpoints on the program's labels move with them.
    osca::debug::Symbols now;
    if (!plan.symbols.empty()) {
        now.load(plan.symbols, nullptr);
        s.dbg.add_symbol_file(plan.symbols);  // does nothing if it is loaded already
        s.dbg.reload_symbols_if_changed();
    }
    const std::vector<uint16_t> breaks = s.machine.breakpoint_list();
    std::vector<uint16_t> moved;
    for (const uint16_t a : breaks) {
        const std::string* name = s.fast_symbols.name_of(a);
        const int to = name ? now.find(*name) : -1;
        moved.push_back(to >= 0 ? static_cast<uint16_t>(to) : a);
    }
    for (const uint16_t a : breaks) s.machine.set_breakpoint(a, false);
    for (const uint16_t a : moved) s.machine.set_breakpoint(a, true);
    if (now.size()) s.fast_symbols = now;

    s.sender.cancel();
    s.send_stage = 0;
    s.typer = osca::KeyTyper();
    boot(s);
    release_all_keys(s);
    s.fast_type_frame = s.machine.video().frame_count() + 25;  // FLOS takes keys from ~frame 20
    s.status = "Running " + plan.command() + " (" + std::to_string(plan.items.size()) +
               (plan.items.size() == 1 ? " file" : " files") + " on the card)" +
               (commands.empty() ? " - FLOS's commands not found" : "");
    return true;
}

// Machine > Restart, F9: in a fast run the card is made again and the program starts again.
void restart(AppState& s) {
    if (!s.fast) {
        boot(s);
        return;
    }
    std::string err;
    if (fast_run(s, &err)) {
        s.running = true;
    } else {
        s.status = "Not restarted: " + err;
        std::fprintf(stderr, "%s\n", s.status.c_str());
    }
}

// After every slice of emulation: moves serial data between the OSCA and the host side.
void serial_step(AppState& s) {
    if (s.fast_type_frame && s.machine.video().frame_count() >= s.fast_type_frame) {
        s.typer.type(s.plan.command() + "\n");
        s.fast_type_frame = 0;
    }
    if (s.send_stage == 1 && s.machine.video().frame_count() >= s.send_type_frame) {
        s.typer.type("rx !\n");
        s.send_stage = 2;
    }
    if (s.send_stage == 2 && !s.typer.busy()) {
        serial_send(s, osca::kMasterClockHz / 4);  // RX empties the receive buffer as it starts
        s.send_stage = 0;
    }
    if (s.sender.active()) {
        if (s.sender.pump(s.machine.serial(), s.machine.clock_count())) {
            s.status = s.sender.message();
        }
    } else {
        s.pty.pump(s.machine.serial());
    }
}

// Execute one instruction; if it is a CALL / RST / DJNZ / block instruction, run until it returns.
void step_over(osca::Machine& m, bool& running) {
    const uint16_t pc = m.instruction_pc();
    const auto line = osca::debug::disassemble(m, pc);
    const uint8_t op = line.bytes[0];
    const uint8_t op2 = line.bytes[1];
    const bool is_call = op == 0xCD || (op & 0xC7) == 0xC4;  // CALL nn / CALL cc,nn
    const bool is_rst = (op & 0xC7) == 0xC7;
    const bool is_djnz = op == 0x10;
    const bool is_block = op == 0xED && (op2 & 0xF4) == 0xB0;  // LDIR/LDDR/CPIR/INIR/OTIR...
    if (!(is_call || is_rst || is_djnz || is_block)) {
        m.step_instruction();
        return;
    }
    // Run at full speed until the instruction after it (or another stop).
    m.stop_on().temp_pc = static_cast<uint16_t>(pc + line.length);
    running = true;
}

bool save_window_ppm(SDL_Renderer* r, const std::string& path) {
    int w = 0, h = 0;
    if (SDL_GetRendererOutputSize(r, &w, &h) != 0) {
        return false;
    }
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 3);
    if (SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_RGB24, px.data(), w * 3) != 0) {
        return false;
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    std::fwrite(px.data(), 1, px.size(), f);
    std::fclose(f);
    return true;
}

// Release every key the emulated keyboard thinks is held (on focus loss).
void release_all_keys(AppState& s) {
    for (SDL_Scancode sc : s.keys_down) {
        osca::Ps2Code code;
        if (osca::sdl_to_ps2(sc, &code) && code.break_len) {
            s.machine.keyboard().key_break(code.brk, code.break_len);
        }
    }
    s.keys_down.clear();
}

void set_mouse_capture(AppState& s, bool on) {
    s.mouse_captured = on;
    SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE);
    s.mouse_dx = s.mouse_dy = 0;
    s.status = on ? "mouse captured - Ctrl+F12 to release" : "mouse released";
}

void sd_insert(AppState& s) {
    s.sd.path = s.sd_path_buf;
    std::string msg;
    s.sd.insert(s.machine.sd(), &msg);
    s.status = msg;
}

void sd_eject(AppState& s) {
    s.sd.eject(s.machine.sd());
    s.status = "SD card ejected - the image can now be changed outside the emulator";
}

enum FileRequest { kPickSdImage = 1, kPickSerialFile = 2, kPickCardFile = 3 };

// Debug > SD card files: pauses the emulation while the browser is open.
void open_browser(AppState& s) {
    osca::SdCard& card = s.machine.sd();
    if (!card.inserted() || s.browser.is_open()) return;
    s.browser_was_running = s.running;
    s.running = false;
    if (s.mouse_captured) set_mouse_capture(s, false);
    release_all_keys(s);
    std::string why;
    bool ro = card.read_only();
    if (ro) why = "card inserted read-only";
    const auto loops = osca::loop_devices_for(card.path());
    if (!loops.empty()) {
        ro = true;
        why = "the image is attached to " + loops[0];
    }
    s.browser.open(card.path(), ro, why);
    s.status = "Paused while browsing the SD card";
}

// The browser was closed: a changed card is re-inserted (FLOS must MOUNT it), then the
// emulation goes on as before.
void close_browser(AppState& s) {
    if (s.browser.changed()) {
        sd_eject(s);
        sd_insert(s);
        if (s.machine.sd().inserted()) {
            s.status = "Type MOUNT in FLOS: SD card changed";
        }
    } else {
        s.status = "SD card unchanged";
    }
    s.running = s.browser_was_running;
    s.focus_screen = true;
}

void pick_sd_image(AppState& s) {
    s.files.open(kPickSdImage, "SD card image", {{"SD card images", "img,ima,bin,raw"}}, paths::absolute(s.sd_path_buf));
}

void pick_serial_file(AppState& s) {
    s.files.open(kPickSerialFile, "File to send over the serial link", {}, paths::absolute(s.serial_file));
}

// A file dialog has closed: use the chosen file.
void file_chosen(AppState& s, int id, const std::string& path) {
    if (path.empty()) {
        if (!s.files.error().empty()) s.status = "File dialog: " + s.files.error();
        return;
    }
    if (id == kPickSdImage) {
        if (s.machine.sd().inserted()) {
            sd_eject(s);
        }
        std::snprintf(s.sd_path_buf, sizeof(s.sd_path_buf), "%s", path.c_str());
        sd_insert(s);
    } else if (id == kPickCardFile) {
        s.add_file_path = path;
        s.browser.add_host_file(path);
    } else if (id == kPickSerialFile) {
        std::snprintf(s.serial_file, sizeof(s.serial_file), "%s", path.c_str());
        s.status = "Serial file: " + path;
    }
}

void draw_sd_menu(AppState& s) {
    if (!ImGui::BeginMenu("SD card", !s.fast)) {  // a fast run has its own card
        return;
    }
    osca::SdCard& card = s.machine.sd();
    if (ImGui::MenuItem(card.inserted() ? "Change image..." : "Choose image...", nullptr, false, !s.files.busy())) {
        pick_sd_image(s);
    }
    ImGui::Separator();
    if (card.inserted()) {
        ImGui::TextDisabled("Inserted: %s%s", card.path().c_str(), card.read_only() ? " (read-only)" : "");
        ImGui::TextDisabled("%llu sectors (%llu MB), %s; %llu read / %llu written",
                            static_cast<unsigned long long>(card.sectors()),
                            static_cast<unsigned long long>(card.sectors() / 2048), card.sdhc() ? "SDHC" : "SDSC",
                            static_cast<unsigned long long>(card.sectors_read()),
                            static_cast<unsigned long long>(card.sectors_written()));
        if (!card.last_error().empty()) {
            ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", card.last_error().c_str());
        }
        if (ImGui::MenuItem("Eject", "F10")) {
            sd_eject(s);
        }
        if (ImGui::MenuItem("Re-insert (eject + insert)")) {
            sd_eject(s);
            sd_insert(s);
        }
    } else {
        ImGui::TextDisabled("No card inserted%s", s.sd.changed_since_eject() ? " (image changed since eject)" : "");
        ImGui::SetNextItemWidth(420);
        ImGui::InputText("##img", s.sd_path_buf, sizeof(s.sd_path_buf));
        ImGui::SameLine();
        ImGui::BeginDisabled(s.files.busy());
        if (ImGui::Button("...##sdpick")) pick_sd_image(s);
        ImGui::EndDisabled();
        if (ImGui::MenuItem("Insert", "F10")) {
            sd_insert(s);
        }
    }
    ImGui::Separator();
    ImGui::MenuItem("Read-only (next insert)", nullptr, &s.sd.read_only);
    ImGui::MenuItem("SDHC (next insert)", nullptr, &s.sd.sdhc);
    ImGui::MenuItem("Re-insert automatically when the image changes", nullptr, &s.sd.auto_reinsert);
    ImGui::Separator();
    ImGui::TextDisabled("To edit the image on the host: Eject, then");
    ImGui::TextDisabled("  udisksctl loop-setup -f IMAGE      -> /dev/loopN");
    ImGui::TextDisabled("  udisksctl mount -b /dev/loopNp1    (edit the files)");
    ImGui::TextDisabled("  udisksctl unmount -b /dev/loopNp1");
    ImGui::TextDisabled("  udisksctl loop-delete -b /dev/loopN");
    ImGui::TextDisabled("(or mtools: mcopy -i IMAGE@@1M ...). The card is re-inserted");
    ImGui::TextDisabled("once the image is detached; then type MOUNT in FLOS.");
    ImGui::EndMenu();
}

std::string save_screenshot(AppState& s);

std::string save_state_file(AppState& s, const std::string& path) {
    const std::vector<uint8_t> st = s.machine.save_state();
    const size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) paths::ensure_dir(path.substr(0, slash));
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return "Could not write " + path;
    const bool ok = std::fwrite(st.data(), 1, st.size(), f) == st.size();
    return (std::fclose(f) == 0 && ok) ? "State saved to " + path : "Could not write " + path;
}

std::string load_state_file(AppState& s, const std::string& path) {
    std::vector<uint8_t> st;
    if (!read_file(path, st)) return "Could not read " + path;
    std::string err;
    if (!s.machine.load_state(st, &err)) return path + ": " + err;
    release_all_keys(s);
    return "State loaded from " + path + " (the SD card image is not part of it)";
}

void draw_menu(AppState& s) {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    if (ImGui::BeginMenu("Machine")) {
        if (ImGui::MenuItem("Run", "F5", s.running)) {
            s.running = !s.running;
        }
        if (ImGui::MenuItem(s.fast ? "Make the card and run again" : "Restart", "F9")) {
            restart(s);
        }
        if (ImGui::MenuItem("NMI", "F11")) {
            s.machine.press_nmi();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Type clipboard text")) {
            if (char* t = SDL_GetClipboardText()) {
                std::string text;
                for (const char* p = t; *p; ++p) {
                    if (*p != '\r') text += *p;
                }
                s.typer.type(text);
                SDL_free(t);
            }
        }
        if (ImGui::MenuItem("Capture mouse", "Ctrl+F12", s.mouse_captured)) {
            set_mouse_capture(s, !s.mouse_captured);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quick save state", "F2")) s.status = save_state_file(s, s.state_path);
        if (ImGui::MenuItem("Quick load state", "F3")) s.status = load_state_file(s, s.state_path);
        if (ImGui::BeginMenu("State file")) {
            ImGui::SetNextItemWidth(260);
            ImGui::InputText("##sp", s.state_path, sizeof(s.state_path));
            if (ImGui::MenuItem("Save to this file")) s.status = save_state_file(s, s.state_path);
            if (ImGui::MenuItem("Load from this file")) s.status = load_state_file(s, s.state_path);
            ImGui::TextDisabled("Not included: the SD card image, debugger settings.");
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Save screenshot", "F12")) {
            s.status = save_screenshot(s);
        }
        if (ImGui::BeginMenu("Speed")) {
            for (int pct : {25, 50, 100, 200, 400, 0}) {
                char label[32];
                std::snprintf(label, sizeof(label), pct ? "%d%%" : "Unlimited", pct);
                if (ImGui::MenuItem(label, pct == 0 ? "F4" : nullptr, s.speed == pct)) s.speed = pct;
            }
            ImGui::TextDisabled("Sound is muted at other speeds than 100%%.");
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Sound", nullptr, s.sound_on, s.audio_dev != 0)) {
            s.sound_on = !s.sound_on;
        }
        ImGui::SetNextItemWidth(160);
        ImGui::SliderInt("Volume", &s.volume, 0, 100, "%d%%");
        ImGui::Separator();
        if (ImGui::MenuItem("Keyboard joystick (port A)", nullptr, s.kb_joystick)) {
            s.kb_joystick = !s.kb_joystick;
            s.kb_joy_bits = 0;
        }
        ImGui::TextDisabled("  cursor keys, R-Ctrl fire 1, R-Alt fire 2");
        ImGui::TextDisabled("Game controllers: %d (1st = port A, 2nd = port B)", static_cast<int>(s.pads.size()));
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q")) {
            s.quit = true;
        }
        ImGui::EndMenu();
    }
    draw_sd_menu(s);
    if (ImGui::BeginMenu("Serial")) {
#if !defined(_WIN32)  // Windows: the built-in sender only
        if (ImGui::MenuItem("Pseudo-terminal for PC tools", nullptr, s.serial_pty_on)) {
            set_serial_pty(s, !s.serial_pty_on);
        }
        if (s.pty.is_open()) {
            ImGui::TextDisabled("  %s -> %s", s.pty.link().c_str(), s.pty.device().c_str());
            ImGui::TextDisabled("  e.g. v6-send prog.bin (with FLOS in RX; it finds this link itself)");
        }
        ImGui::Separator();
#endif
        ImGui::SetNextItemWidth(320);
        ImGui::InputTextWithHint("##sf", "file to send", s.serial_file, sizeof(s.serial_file));
        ImGui::SameLine();
        ImGui::BeginDisabled(s.files.busy());
        if (ImGui::Button("...##serpick")) pick_serial_file(s);
        ImGui::EndDisabled();
        const bool have = s.serial_file[0] != 0;
        if (ImGui::MenuItem("Send file (FLOS waiting in RX)", nullptr, false, have && !s.sender.active())) {
            serial_send(s, 0);
        }
        if (ImGui::MenuItem("Send and run (types RX !)", nullptr, false, have)) {
            serial_send_and_run(s, false);
        }
        if (ImGui::MenuItem("Restart, send and run", "Shift+F9", false, have)) {
            serial_send_and_run(s, true);
        }
        if (s.sender.active() && ImGui::MenuItem("Cancel transfer")) {
            s.sender.cancel();
            s.status = s.sender.message();
        }
        ImGui::Separator();
        ImGui::TextDisabled("%d baud (set by the OSCA)  %s", s.machine.serial().baud(),
                            s.sender.active() ? s.sender.message().c_str() : "");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::BeginMenu("Screen area")) {
            ImGui::RadioButton("TV (standard PAL TV)", &s.view, 0);
            ImGui::RadioButton("Whole display (all lines OSCA outputs)", &s.view, 1);
            ImGui::RadioButton("Raw raster (incl. blanking / sync)", &s.view, 2);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Scale")) {
            for (int k = 1; k <= std::max(3, s.max_scale); ++k) {
                char label[16];
                std::snprintf(label, sizeof(label), "x%d", k);
                if (ImGui::MenuItem(label, nullptr, s.eff_scale == k, k <= s.max_scale)) {
                    (s.debug ? s.debug_scale : s.scale) = s.eff_scale = k;
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Colours")) {
            ImGui::RadioButton("As they are", &s.colour_boost, 0);
            ImGui::RadioButton("Stronger", &s.colour_boost, 1);
            ImGui::RadioButton("Much stronger (like a TV's \"dynamic\" mode)", &s.colour_boost, 2);
            ImGui::TextDisabled("Only on this display, not in screenshots");
            ImGui::EndMenu();
        }
        if (s.debug && ImGui::MenuItem("Reset layout")) {
            s.reset_layout = true;
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Debug")) {
        if (ImGui::MenuItem("Debugger", nullptr, s.debug)) {
            s.want_debug = !s.debug;
        }
        if (ImGui::MenuItem("SD card files...", nullptr, false, !s.fast && s.machine.sd().inserted() && !s.browser.is_open())) {
            open_browser(s);
        }
        ImGui::BeginDisabled(!s.debug);
        ImGui::Separator();
        ImGui::MenuItem("CPU", nullptr, &s.dbg.show_cpu);
        ImGui::MenuItem("Memory", nullptr, &s.dbg.show_memory);
        ImGui::MenuItem("OSCA hardware", nullptr, &s.dbg.show_osca);
        ImGui::MenuItem("Video memory", nullptr, &s.dbg.show_viewer);
        ImGui::EndDisabled();
        ImGui::EndMenu();
    }
    ImGui::Separator();
    // Emulation speed over the last half second.
    {
        const auto now = std::chrono::steady_clock::now();
        const double el = std::chrono::duration<double>(now - s.speed_t0).count();
        if (el >= 0.5) {
            const uint64_t clk = s.machine.clock_count();
            s.measured_speed = (clk - s.speed_clock0) * 100.0 / (el * osca::kMasterClockHz);
            s.speed_clock0 = clk;
            s.speed_t0 = now;
        }
    }
    // A serial transfer in progress shows there instead of the last status message.
    const bool sending = s.sender.active();
    const char* status = sending ? s.sender.message().c_str() : s.status.c_str();
    if (s.running) {
        ImGui::TextDisabled("RUNNING %3.0f%%", s.measured_speed);
    } else {
        ImGui::TextDisabled("PAUSED");
    }
    if (sending) {
        ImGui::ProgressBar(s.sender.percent() / 100.0f, ImVec2(ImGui::GetFontSize() * 8, 0), "");
    }
    ImGui::TextDisabled("%s", status);
    ImGui::EndMainMenuBar();
}

// Sound output: 48 kHz stereo, queued. Emulation follows real time, so the queue stays short;
// beyond kMaxLatency the excess is dropped (after a stall), and it is cleared when muted.
void open_sound(AppState& s) {
    SDL_AudioSpec want{}, have{};
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    s.audio_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!s.audio_dev) {
        std::fprintf(stderr, "warning: no sound output: %s\n", SDL_GetError());
        return;
    }
    s.machine.audio().set_output_rate(have.freq);
    SDL_PauseAudioDevice(s.audio_dev, 0);
}

// Saves the emulated screen (the current screen area) as a PNG with lines doubled, so it has
// the proportions of the picture on a monitor. Returns the status message.
std::string save_screenshot(AppState& s) {
    const osca::Video& v = s.machine.video();
    const osca::Video::Area a = s.view == 0 ? v.tv_area() : s.view == 1 ? v.display_area() : v.raw_area();
    const int w = (a.x1 - a.x0) * 2, h = (a.y1 - a.y0) * 2;
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        const uint32_t* src = v.frame() + (a.y0 + y / 2) * osca::Video::kFbWidth + (a.x0 - osca::Video::kFbFirstX) * 2;
        std::copy(src, src + w, px.begin() + static_cast<std::ptrdiff_t>(y) * w);
    }
    char stamp[64];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof(stamp), "osca_%Y%m%d-%H%M%S.png", std::localtime(&t));
    const std::string name = paths::pictures_dir() + "/" + stamp;
    return osca::write_png(name, px.data(), w, h, w) ? std::string("Saved ") + name
                                                     : std::string("Could not write ") + name;
}

// The frame for the display, with View > Colours applied: the distance of each colour from its
// grey is increased. (OSCA has 4096 colours, so a table does it.)
const uint32_t* display_frame(AppState& s) {
    const osca::Video& v = s.machine.video();
    if (s.colour_boost == 0) {
        return v.frame();
    }
    static std::array<uint32_t, 4096> table;
    static int table_for = 0;
    if (table_for != s.colour_boost) {
        table_for = s.colour_boost;
        const float k = s.colour_boost == 1 ? 1.25f : 1.6f;
        for (int c = 0; c < 4096; ++c) {
            const float r = ((c >> 8) & 15) * 17.0f, g = ((c >> 4) & 15) * 17.0f, b = (c & 15) * 17.0f;
            const float grey = 0.299f * r + 0.587f * g + 0.114f * b;
            auto out = [&](float x) { return static_cast<uint32_t>(std::clamp(grey + (x - grey) * k, 0.0f, 255.0f) + 0.5f); };
            table[static_cast<size_t>(c)] = 0xFF000000u | out(r) << 16 | out(g) << 8 | out(b);
        }
    }
    const size_t n = static_cast<size_t>(osca::Video::kFbWidth) * osca::Video::kFbHeight;
    s.boosted.resize(n);
    const uint32_t* src = v.frame();
    for (size_t i = 0; i < n; ++i) {
        const uint32_t p = src[i];
        s.boosted[i] = table[(p >> 12 & 0xF00) | (p >> 8 & 0xF0) | (p >> 4 & 0xF)];
    }
    return s.boosted.data();
}

// Announces new LineCop warnings in the menu bar; the LineCop tab of the debugger lists them.
void check_linecop_warnings(AppState& s) {
    const auto& w = s.machine.linecop_warnings();
    if (w.size() > s.warnings_seen) {
        s.status = "Warning: " + w.back().text();
        for (size_t i = s.warnings_seen; i < w.size(); ++i) {
            std::fprintf(stderr, "warning: %s\n", w[i].text().c_str());
        }
    }
    s.warnings_seen = w.size();
}

void pump_sound(AppState& s) {
    s.sound_buf.clear();
    s.machine.audio().take_samples(s.sound_buf);
    if (!s.audio_dev) {
        return;
    }
    if (!s.sound_on || s.speed != 100 || s.sound_buf.empty()) {  // other speeds: muted
        if (!s.sound_on || s.speed != 100) SDL_ClearQueuedAudio(s.audio_dev);
        return;
    }
    constexpr uint32_t kMaxLatency = 48000 * 4 * 15 / 100;  // 150 ms of 16-bit stereo, in bytes
    const uint32_t queued = SDL_GetQueuedAudioSize(s.audio_dev);
    if (queued > kMaxLatency) {
        return;
    }
    for (int16_t& v : s.sound_buf) {
        v = static_cast<int16_t>(v * s.volume / 100);
    }
    SDL_QueueAudio(s.audio_dev, s.sound_buf.data(), static_cast<uint32_t>(s.sound_buf.size() * sizeof(int16_t)));
}

// Keyboard joystick: the joystick bit for a host key, or 0.
uint8_t kb_joy_bit(SDL_Scancode sc) {
    switch (sc) {
        case SDL_SCANCODE_UP: return 0x01;
        case SDL_SCANCODE_DOWN: return 0x02;
        case SDL_SCANCODE_LEFT: return 0x04;
        case SDL_SCANCODE_RIGHT: return 0x08;
        case SDL_SCANCODE_RCTRL: return 0x10;
        case SDL_SCANCODE_RALT: return 0x20;
        default: return 0;
    }
}

void open_pads(AppState& s) {
    for (SDL_GameController* p : s.pads) SDL_GameControllerClose(p);
    s.pads.clear();
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            if (SDL_GameController* p = SDL_GameControllerOpen(i)) s.pads.push_back(p);
        }
    }
}

// Joystick bits from a game controller: d-pad or left stick, A / B (or X / Y) = fire 1 / 2.
uint8_t pad_bits(SDL_GameController* p) {
    const auto btn = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(p, b) != 0; };
    const int ax = SDL_GameControllerGetAxis(p, SDL_CONTROLLER_AXIS_LEFTX);
    const int ay = SDL_GameControllerGetAxis(p, SDL_CONTROLLER_AXIS_LEFTY);
    constexpr int kDead = 12000;
    uint8_t b = 0;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_UP) || ay < -kDead) b |= 0x01;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ay > kDead) b |= 0x02;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || ax < -kDead) b |= 0x04;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > kDead) b |= 0x08;
    if (btn(SDL_CONTROLLER_BUTTON_A) || btn(SDL_CONTROLLER_BUTTON_X)) b |= 0x10;
    if (btn(SDL_CONTROLLER_BUTTON_B) || btn(SDL_CONTROLLER_BUTTON_Y)) b |= 0x20;
    return b;
}

void update_joysticks(AppState& s) {
    uint8_t a = s.kb_joystick ? s.kb_joy_bits : 0;
    uint8_t b = 0;
    if (!s.pads.empty()) a |= pad_bits(s.pads[0]);
    if (s.pads.size() > 1) b |= pad_bits(s.pads[1]);
    s.machine.set_joystick(0, a);
    s.machine.set_joystick(1, b);
}

// Screen area at 1x: 1 hi-res pixel x 2 lines. The debugger's Screen panel always has room
// for the raw raster (the selected area is drawn inside it), screen-only mode is the area.
osca::Video::Area screen_area(const osca::Video& v, int view) {
    return view == 2 ? v.raw_area() : view == 1 ? v.display_area() : v.tv_area();
}

void screen_size_1x(const AppState& s, int* w, int* h) {
    const osca::Video::Area a = screen_area(s.machine.video(), s.debug ? 2 : s.view);
    *w = (a.x1 - a.x0) * 2;
    *h = (a.y1 - a.y0) * 2;
}

int menu_bar_height() { return static_cast<int>(std::ceil(ImGui::GetFrameHeight())); }

// Largest scale whose screen-only window (picture + menu bar) fits the display, leaving room
// for the window frame and the desktop's panels.
int largest_scale(const AppState& s, SDL_Window* window) {
    int w, h;
    screen_size_1x(s, &w, &h);
    SDL_Rect usable{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(std::max(0, SDL_GetWindowDisplayIndex(window)), &usable);
    const float k = std::min(usable.w * 0.95f / w, (usable.h * 0.92f - menu_bar_height()) / h);
    return std::max(1, static_cast<int>(std::floor(k)));
}

// Debugger mode: the main window can't be made smaller than the panels' extent plus the
// layout's margin (the gap a reset layout leaves on the left), so shrinking it never pushes
// panels around (ImGui would pull them inside, and the layout would be saved so). Not while
// the mouse button is down (a panel being dragged), and never larger than the display.
void update_min_size(AppState& s, SDL_Window* window) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    float right = 0, bottom = 0;
    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) {
        const ImGuiWindowFlags skip = ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup |
                                      ImGuiWindowFlags_NoSavedSettings;  // menu bar, dialogs, the SD browser
        if (!w->Active || w->Hidden || w->ParentWindow || (w->Flags & skip) ||
            std::strncmp(w->Name, "Debug##Default", 14) == 0) {
            continue;
        }
        right = std::max(right, w->Pos.x + w->Size.x);
        bottom = std::max(bottom, w->Pos.y + w->Size.y);
    }
    const float gap = s.dbg.layout.screen.x;
    SDL_Rect usable{0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(std::max(0, SDL_GetWindowDisplayIndex(window)), &usable);
    const int w = std::min(static_cast<int>(std::ceil(right + gap)), usable.w);
    const int h = std::min(static_cast<int>(std::ceil(bottom + gap)), usable.h);
    if (w > 0 && h > 0 && (w != s.min_w || h != s.min_h)) {
        s.min_w = w;
        s.min_h = h;
        SDL_SetWindowMinimumSize(window, w, h);
    }
}

// Screen-only mode: the window is the picture at the chosen scale plus the menu bar, fixed.
void size_screen_window(AppState& s, SDL_Window* window) {
    s.sized_view = s.view;
    s.sized_scale = s.eff_scale;
    int w, h;
    screen_size_1x(s, &w, &h);
    SDL_RestoreWindow(window);  // un-maximise
    SDL_SetWindowResizable(window, SDL_FALSE);
    SDL_SetWindowMinimumSize(window, 1, 1);
    s.min_w = s.min_h = 0;
    SDL_SetWindowSize(window, w * s.eff_scale, h * s.eff_scale + menu_bar_height());
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

// Switches between debugger mode and just the screen. The debugger's window size is remembered
// (and saved); the screen-only one follows the screen area and scale.
void set_debug(AppState& s, SDL_Window* window, bool on) {
    if (on == s.debug) return;
    if (!on) {
        if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)) {
            SDL_GetWindowSize(window, &s.debug_w, &s.debug_h);
        }
        s.sized_view = -1;  // sized on the next frame
    } else {
        const float ui = ImGui_ImplSDL2_GetContentScaleForDisplay(std::max(0, SDL_GetWindowDisplayIndex(window)));
        s.switch_w = s.debug_w > 0 ? s.debug_w : static_cast<int>(UiLayout::kMainWidth * ui);
        s.switch_h = s.debug_h > 0 ? s.debug_h : static_cast<int>(UiLayout::kMainHeight * ui);
        SDL_SetWindowResizable(window, SDL_TRUE);
        SDL_RestoreWindow(window);
        SDL_SetWindowSize(window, s.switch_w, s.switch_h);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        s.switch_wait = 60;  // frames; debugger mode starts when the size has arrived (or after ~1 s)
        return;
    }
    s.debug = false;
    s.focus_screen = true;
}

// Debugger mode was asked for: start it once this frame is drawn at the debugger size.
void finish_switch(AppState& s) {
    if (!s.want_debug) {  // switched back meanwhile
        s.switch_wait = 0;
        s.sized_view = -1;
        return;
    }
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    if ((static_cast<int>(d.x) == s.switch_w && static_cast<int>(d.y) == s.switch_h) || --s.switch_wait == 0) {
        s.switch_wait = 0;
        s.debug = true;
        s.focus_screen = true;
    }
}

// The Screen window: in debugger mode a panel of the saved layout, otherwise a separate
// frameless window filling the main one (not saved, so the layout's Screen keeps its place).
const char* screen_window_name(const AppState& s) { return s.debug ? "Screen" : "Screen##only"; }

void draw_screen_window(AppState& s, SDL_Texture* tex) {
    const osca::Video& v = s.machine.video();
    // Each scanline is shown two pixels tall so that low-res pixels are roughly square (PAL 4:3).
    const osca::Video::Area a = s.view == 2 ? v.raw_area() : s.view == 1 ? v.display_area() : v.tv_area();
    const int x0 = a.x0, x1 = a.x1, y0 = a.y0, y1 = a.y1;
    const float src_w = static_cast<float>((x1 - x0) * 2);  // hi-res pixels
    const float src_h = static_cast<float>(y1 - y0);
    const float aspect_w = src_w;
    const float aspect_h = src_h * 2.0f;

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (!s.debug) {
        // The whole main window under the menu bar, no frame.
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        flags |= ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus;
    } else {
        // A panel of the layout, sized to the picture at the chosen scale.
        const UiLayout::Rect& r = s.dbg.layout.screen;
        ImGui::SetNextWindowPos(ImVec2(r.x, r.y), s.dbg.layout_cond);
        flags |= ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize;
    }
    const bool open = ImGui::Begin(screen_window_name(s), nullptr, flags);
    if (!s.debug) {
        ImGui::PopStyleVar(3);
    }
    if (open) {
        // Without the debugger the screen is the only window: keys go to the OSCA unless a menu is open.
        s.screen_focused = s.browser.is_open() ? false
                         : !s.debug
                               ? !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)
                               : ImGui::IsWindowFocused();
        // Integer scale (View > Scale); centred if the window is larger (it is sized to fit).
        const float scale = static_cast<float>(std::max(1, s.eff_scale));
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 cur = ImGui::GetCursorPos();
        if (!s.debug) {
            ImGui::SetCursorPos(ImVec2(cur.x + std::max(0.0f, std::floor((avail.x - aspect_w * scale) / 2)),
                                       cur.y + std::max(0.0f, std::floor((avail.y - aspect_h * scale) / 2))));
        }
        const float fw = static_cast<float>(osca::Video::kFbWidth);
        const float fh = static_cast<float>(osca::Video::kFbHeight);
        const ImVec2 uv0(((x0 - osca::Video::kFbFirstX) * 2) / fw, y0 / fh);
        const ImVec2 uv1(((x1 - osca::Video::kFbFirstX) * 2) / fw, y1 / fh);
        if (s.debug) {
            // Room for the raw raster; the selected area where it lies in it, the rest grey.
            const osca::Video::Area raw = v.raw_area();
            const ImVec2 size(static_cast<float>((raw.x1 - raw.x0) * 2) * scale,
                              static_cast<float>((raw.y1 - raw.y0) * 2) * scale);
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##screen", size);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(52, 52, 58, 255));
            const ImVec2 q0(p0.x + static_cast<float>((x0 - raw.x0) * 2) * scale,
                            p0.y + static_cast<float>((y0 - raw.y0) * 2) * scale);
            dl->AddImage(reinterpret_cast<ImTextureID>(tex), q0,
                         ImVec2(q0.x + aspect_w * scale, q0.y + aspect_h * scale), uv0, uv1);
        } else {
            ImGui::Image(reinterpret_cast<ImTextureID>(tex), ImVec2(aspect_w * scale, aspect_h * scale), uv0, uv1);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && s.machine.mouse().streaming() && !s.mouse_captured) {
            set_mouse_capture(s, true);
        }
    } else {
        s.screen_focused = false;
    }
    ImGui::End();
}

// Settings kept between runs: ~/.config/osca-emu/osca.ini, one "key = value" per line. Read
// before the command line, which overrides it; written on exit. An osca.ini in the current
// folder (from earlier versions) is read once if there is none there yet.
std::string config_file() { return paths::config_dir() + "/osca.ini"; }

void load_config(AppState& s) {
    std::ifstream f(config_file());
    if (!f) f.open("osca.ini");
    std::string line;
    while (std::getline(f, line)) {
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        auto trim = [](std::string t) {
            while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
            while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(t.begin());
            return t;
        };
        const std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        if (key == "sd") s.opt.sd_path = val;
        else if (key == "view" && parse_view(val) >= 0) s.opt.view = parse_view(val);
        else if (key == "sound") s.sound_on = val != "0";
        else if (key == "volume") s.volume = std::clamp(std::atoi(val.c_str()), 0, 100);
        else if (key == "keyboard_joystick") s.kb_joystick = val != "0";
        else if (key == "state_file" && !val.empty()) std::snprintf(s.state_path, sizeof(s.state_path), "%s", val.c_str());
        else if (key == "symbols" && !val.empty()) s.opt.symbol_files.push_back(val);
        else if (key == "serial_pty") s.serial_pty_on = val != "0";
        else if (key == "rom" && !val.empty()) s.opt.rom_path = val;
        else if (key == "os" && !val.empty()) s.opt.os_path = val;
        else if (key == "colour_boost") s.colour_boost = std::clamp(std::atoi(val.c_str()), 0, 2);
        else if (key == "debugger") s.opt.debugger = val != "0";
        else if (key == "scale") s.scale = std::clamp(std::atoi(val.c_str()), 0, 16);
        else if (key == "debug_scale") s.debug_scale = std::clamp(std::atoi(val.c_str()), 0, 16);
        else if (key == "debug_window") std::sscanf(val.c_str(), "%dx%d", &s.debug_w, &s.debug_h);
        else if (key == "serial_file") std::snprintf(s.serial_file, sizeof(s.serial_file), "%s", val.c_str());
    }
}

void save_config(AppState& s) {
    paths::ensure_dir(paths::config_dir());
    FILE* f = std::fopen(config_file().c_str(), "w");
    if (!f) return;
    static const char* kViews[] = {"tv", "display", "raw"};
    std::fprintf(f, "# OSCA emulator settings (written on exit; command-line options override them)\n");
    std::fprintf(f, "# rom = FILE / os = FILE use another boot ROM / FLOS than the data folders' ones\n");
    if (!s.cfg_rom.empty()) std::fprintf(f, "rom = %s\n", s.cfg_rom.c_str());
    if (!s.cfg_os.empty()) std::fprintf(f, "os = %s\n", s.cfg_os.c_str());
    if (s.fast) std::fprintf(f, "sd = %s\n", s.cfg_sd.c_str());
    else std::fprintf(f, "sd = %s\n", s.machine.sd().inserted() ? paths::absolute(s.sd_path_buf).c_str() : "");
    std::fprintf(f, "view = %s\n", kViews[std::clamp(s.view, 0, 2)]);
    std::fprintf(f, "colour_boost = %d\n", s.colour_boost);
    std::fprintf(f, "sound = %d\n", s.sound_on ? 1 : 0);
    std::fprintf(f, "volume = %d\n", s.volume);
    std::fprintf(f, "keyboard_joystick = %d\n", s.kb_joystick ? 1 : 0);
    if (paths::user_data_dir() + "/osca.state" != s.state_path) {
        std::fprintf(f, "state_file = %s\n", paths::absolute(s.state_path).c_str());
    }
    std::fprintf(f, "debugger = %d\n", s.debug ? 1 : 0);
    if (s.debug_w > 0 && s.debug_h > 0) std::fprintf(f, "debug_window = %dx%d\n", s.debug_w, s.debug_h);
    if (s.scale > 0) std::fprintf(f, "scale = %d\n", s.scale);
    if (s.debug_scale > 0) std::fprintf(f, "debug_scale = %d\n", s.debug_scale);
    std::fprintf(f, "serial_pty = %d\n", s.serial_pty_on ? 1 : 0);
    std::fprintf(f, "serial_file = %s\n", s.serial_file);
    if (s.fast) {
        for (const auto& sym : s.cfg_symbols) std::fprintf(f, "symbols = %s\n", sym.c_str());
        std::fclose(f);
        return;
    }
    for (const auto& sym : s.dbg.symbol_files) {
        if (std::find(s.auto_symbols.begin(), s.auto_symbols.end(), sym) == s.auto_symbols.end()) {
            std::fprintf(f, "symbols = %s\n", paths::absolute(sym).c_str());
        }
    }
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    AppState s;
    std::snprintf(s.state_path, sizeof(s.state_path), "%s/osca.state", paths::user_data_dir().c_str());
    load_config(s);
    s.cfg_rom = s.opt.rom_path;  // remembered as set in osca.ini, not as given on the command line
    s.cfg_os = s.opt.os_path;
    s.cfg_sd = s.opt.sd_path;
    s.cfg_symbols = s.opt.symbol_files;
    s.opt.symbol_files.clear();  // those given with --symbols follow
    if (!parse_args(argc, argv, s.opt)) {
        return 2;
    }
    s.fast = !s.opt.run_file.empty();
    if (!s.fast) {  // a fast run has its program's symbols, not those of the last session
        s.opt.symbol_files.insert(s.opt.symbol_files.begin(), s.cfg_symbols.begin(), s.cfg_symbols.end());
    }
    s.debug = s.want_debug = s.opt.debugger;
    // Boot ROM and FLOS: required. Without them there is nothing to run.
    {
        std::string problems;
        auto need = [&](std::string& path, const char* name, const char* what, std::vector<uint8_t>& out) {
            if (path.empty()) path = paths::find_data(name);
            if (path.empty()) {
                problems += std::string("No ") + what + " (" + name + ") found. Looked in:\n";
                for (const auto& d : paths::data_dirs()) problems += "  " + d + "\n";
            } else if (!read_file(path, out)) {
                problems += std::string("Cannot read the ") + what + ": " + path + "\n";
            }
        };
        need(s.opt.rom_path, "rom_617.bin", "boot ROM", s.rom);
        need(s.opt.os_path, "FLOSv614.OSF", "FLOS image", s.osf);
        if (!problems.empty()) {
            problems += "\nInstall the emulator (cmake --install) or put the files in " + paths::user_data_dir() +
                        ",\nor give them with --rom / --os.";
            std::fprintf(stderr, "%s\n", problems.c_str());
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OSCA emulator", problems.c_str(), nullptr);
            return 1;
        }
    }
    s.view = s.opt.view;
    s.sd.read_only = s.opt.sd_ro;
    s.sd.sdhc = s.opt.sdhc;
    s.sd.auto_reinsert = s.opt.sd_auto;
    std::snprintf(s.sd_path_buf, sizeof(s.sd_path_buf), "%s", s.opt.sd_path.c_str());
    if (!s.fast && !s.opt.sd_path.empty()) {
        sd_insert(s);
        std::fprintf(stderr, "%s\n", s.status.c_str());
    }
    if (!s.fast) {
        boot(s);
    }
    s.running = !s.opt.paused;
#if !defined(_WIN32)
    if (s.serial_pty_on) {
        set_serial_pty(s, true);
    }
#endif
    if (!s.opt.send_run.empty()) {
        std::snprintf(s.serial_file, sizeof(s.serial_file), "%s", s.opt.send_run.c_str());
        s.send_stage = 1;
        s.send_type_frame = s.machine.video().frame_count() + 25;
    }
    {
        // Symbols: FLOS's variables and the OSCA register names (data folders), then the user's.
        for (const char* name : {"FLOS_variables.symbol", "OSCA_hardware_equates.asm"}) {
            const std::string f = paths::find_data(name);
            if (!f.empty()) {
                s.dbg.add_symbol_file(f);
                s.auto_symbols.push_back(f);
            }
        }
        for (const auto& f : s.opt.symbol_files) {
            s.dbg.add_symbol_file(f);
            std::fprintf(stderr, "%s\n", s.dbg.sym_status.c_str());
        }
        if (s.fast) {
            std::string err;
            if (!fast_run(s, &err)) {
                std::fprintf(stderr, "%s\n", err.c_str());
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OSCA emulator", err.c_str(), nullptr);
                return 1;
            }
            std::fprintf(stderr, "%s\n", s.status.c_str());
        }
        s.dbg.reload_symbols_if_changed();
        for (const auto& b : s.opt.breaks) {
            uint32_t a;
            if (s.dbg.parse_address(b.c_str(), a)) {
                s.machine.set_breakpoint(static_cast<uint16_t>(a), true);
            } else {
                std::fprintf(stderr, "warning: --break %s: not an address or known label\n", b.c_str());
            }
        }
    }
    bool type_pending = !s.opt.type_text.empty();

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    const float ui_scale = ImGui_ImplSDL2_GetContentScaleForDisplay(0);
    const auto flags = static_cast<SDL_WindowFlags>(SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    const std::string title = (s.fast ? s.plan.program + " - " : "") + "OSCA Emulator " OSCA_VERSION;
    SDL_Window* window = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          s.debug && s.debug_w > 0 ? s.debug_w : static_cast<int>(UiLayout::kMainWidth * ui_scale),
                                          s.debug && s.debug_h > 0 ? s.debug_h : static_cast<int>(UiLayout::kMainHeight * ui_scale),
                                          flags);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Window layout next to the settings. An imgui.ini in the current folder (earlier versions)
    // is taken over once.
    static const std::string imgui_ini = paths::config_dir() + "/imgui.ini";
    paths::ensure_dir(paths::config_dir());
    if (FILE* probe = std::fopen(imgui_ini.c_str(), "r")) {
        std::fclose(probe);
    } else {
        std::vector<uint8_t> old;
        if (read_file("imgui.ini", old)) {
            if (FILE* out = std::fopen(imgui_ini.c_str(), "wb")) {
                std::fwrite(old.data(), 1, old.size(), out);
                std::fclose(out);
            }
        }
    }
    // The debugger's layout. In screen-only mode nothing in it changes: that mode's windows are
    // not saved, and the debugger panels are not drawn.
    io.IniFilename = imgui_ini.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(ui_scale);
    style.FontScaleDpi = ui_scale;
    s.dbg.layout = UiLayout::compute(ui_scale);
    if (s.opt.sound) {
        open_sound(s);
    }
    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    SDL_Texture* screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                            osca::Video::kFbWidth, osca::Video::kFbHeight);
    SDL_SetTextureScaleMode(screen, SDL_ScaleModeNearest);
    SDL_Texture* viewer = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                            DebuggerUi::kViewerW, DebuggerUi::kViewerH);
    SDL_SetTextureScaleMode(viewer, SDL_ScaleModeNearest);
    s.dbg.viewer_tex = viewer;
    uint64_t shown_frame = ~0ull;

    auto last = std::chrono::steady_clock::now();
    const auto start_time = last;

    while (!s.quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            // Ctrl+Q quits from anywhere, before the panels or the OSCA see it (not AltGr+Q, which
            // is Ctrl+Alt on Windows).
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_q && (ev.key.keysym.mod & KMOD_CTRL) &&
                !(ev.key.keysym.mod & KMOD_ALT)) {
                s.quit = true;
                break;
            }
            // In a fast run F9 also works from anywhere: the usual loop is assemble, F9.
            if (s.fast && (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && ev.key.keysym.sym == SDLK_F9 &&
                !(ev.key.keysym.mod & (KMOD_SHIFT | KMOD_CTRL | KMOD_ALT))) {
                if (ev.type == SDL_KEYDOWN && !ev.key.repeat) s.dbg.request_boot = true;
                continue;
            }
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) {
                s.quit = true;
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE &&
                       ev.window.windowID == SDL_GetWindowID(window)) {
                s.quit = true;
            } else if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && ev.key.keysym.sym == SDLK_F12 &&
                       (ev.key.keysym.mod & KMOD_CTRL)) {
                if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                    set_mouse_capture(s, !s.mouse_captured);
                }
            } else if ((ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) && (s.screen_focused || s.mouse_captured)) {
                // Screen has focus: keys go to the OSCA's PS/2 keyboard (the keyboard does its own repeat).
                const SDL_Scancode sc = ev.key.keysym.scancode;
                osca::Ps2Code code;
                if (const uint8_t jb = s.kb_joystick ? kb_joy_bit(sc) : 0) {
                    if (ev.type == SDL_KEYDOWN) s.kb_joy_bits |= jb;
                    else s.kb_joy_bits &= static_cast<uint8_t>(~jb);
                } else if (!ev.key.repeat && osca::sdl_to_ps2(sc, &code)) {
                    if (ev.type == SDL_KEYDOWN) {
                        s.machine.keyboard().key_make(code.make, code.make_len);
                        s.keys_down.insert(sc);
                    } else if (s.keys_down.erase(sc) && code.break_len) {
                        s.machine.keyboard().key_break(code.brk, code.break_len);
                    }
                }
            } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat && !s.browser.is_open()) {
                switch (ev.key.keysym.sym) {
                    case SDLK_F5: s.running = !s.running; break;
                    case SDLK_F7: if (!s.running && s.debug) s.dbg.request_step = true; break;
                    case SDLK_F8:
                        if (s.running || !s.debug) break;
                        if (ev.key.keysym.mod & KMOD_SHIFT) s.dbg.request_step_out = true;
                        else s.dbg.request_step_over = true;
                        break;
                    case SDLK_F6: if (!s.running && s.debug) s.dbg.request_frame = true; break;
                    case SDLK_F4: s.speed = s.speed == 0 ? 100 : 0; break;
                    case SDLK_F12: s.status = save_screenshot(s); break;
                    case SDLK_F2: s.status = save_state_file(s, s.state_path); break;
                    case SDLK_F3: s.status = load_state_file(s, s.state_path); break;
                    case SDLK_F9:
                        if (ev.key.keysym.mod & KMOD_SHIFT) serial_send_and_run(s, true);
                        else s.dbg.request_boot = true;
                        break;
                    case SDLK_F11: s.dbg.request_nmi = true; break;
                    case SDLK_F10:
                        if (s.fast) break;
                        s.machine.sd().inserted() ? sd_eject(s) : sd_insert(s);
                        break;
                    default: break;
                }
            } else if (ev.type == SDL_CONTROLLERDEVICEADDED || ev.type == SDL_CONTROLLERDEVICEREMOVED) {
                open_pads(s);
            } else if (ev.type == SDL_MOUSEMOTION && s.mouse_captured) {
                s.mouse_dx += ev.motion.xrel;
                s.mouse_dy -= ev.motion.yrel;  // PS/2: up is positive
            }
        }
        // Keyboard focus moved away from the screen: don't leave keys stuck down.
        if (!s.screen_focused && !s.mouse_captured && !s.keys_down.empty()) {
            release_all_keys(s);
        }
        if (!s.screen_focused && !s.mouse_captured) {
            s.kb_joy_bits = 0;
        }
        update_joysticks(s);
        // Hand the keyboard to the OSCA (not ImGui keyboard navigation) while the screen has focus.
        if (s.screen_focused || s.mouse_captured) {
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
        } else {
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        }
        if (s.mouse_captured) {
            const uint32_t b = SDL_GetRelativeMouseState(nullptr, nullptr);
            const uint8_t buttons = static_cast<uint8_t>(((b & SDL_BUTTON_LMASK) ? 1 : 0) |
                                                         ((b & SDL_BUTTON_RMASK) ? 2 : 0) |
                                                         ((b & SDL_BUTTON_MMASK) ? 4 : 0));
            const int dx = std::clamp(s.mouse_dx, -255, 255);
            const int dy = std::clamp(s.mouse_dy, -255, 255);
            if (!s.machine.mouse().streaming()) {
                s.mouse_dx = s.mouse_dy = 0;  // nobody listening
            } else if (s.machine.mouse().try_move(dx, dy, buttons)) {
                s.mouse_dx -= dx;
                s.mouse_dy -= dy;
            }
        }
        // SD image watcher.
        if (!s.fast && std::chrono::steady_clock::now() >= s.next_sd_poll) {
            s.next_sd_poll = std::chrono::steady_clock::now() + std::chrono::seconds(1);
            std::string msg;
            if (s.sd.poll(s.machine.sd(), &msg)) {
                s.status = msg;
            }
        }
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(10);
            continue;
        }

        // Debugger requests.
        if (s.dbg.request_step) {
            s.machine.step_instruction();
        }
        if (s.dbg.request_step_over) {
            step_over(s.machine, s.running);
        }
        if (s.dbg.request_step_out) {
            s.machine.stop_on().sp_above = s.machine.cpu().sp;
            s.running = true;
        }
        if (s.dbg.request_run_to >= 0) {
            s.machine.stop_on().temp_pc = s.dbg.request_run_to;
            s.running = true;
        }
        if (s.dbg.request_frame) {
            s.machine.stop_on().frame = s.machine.video().frame_count() + 1;
            s.running = true;
        }
        if (!s.running) {
            // Paused by hand: drop one-shot stops that were not reached.
            auto& st = s.machine.stop_on();
            st.temp_pc = st.sp_above = -1;
            st.frame = 0;
        }
        if (s.dbg.request_nmi) {
            s.machine.press_nmi();
        }
        if (s.dbg.request_boot) {
            restart(s);
        }
        s.dbg.request_step = s.dbg.request_step_over = s.dbg.request_nmi = s.dbg.request_boot = false;
        s.dbg.request_step_out = s.dbg.request_frame = false;
        s.dbg.request_run_to = -1;

        // Advance emulation by the real time elapsed (capped to avoid a spiral after stalls).
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::min(std::chrono::duration<double>(now - last).count(), 0.1);
        last = now;
        if (type_pending && s.machine.video().frame_count() >= 300) {  // give FLOS time to start
            s.typer.type(s.opt.type_text);
            type_pending = false;
        }
        if (s.running) {
            s.machine.clear_breakpoint_hit();  // of the last stop: Run goes on from it
            s.typer.update(s.machine.keyboard(), s.machine.clock_count());
            if (s.speed == 0) {
                // Unlimited: emulate in one-line steps for most of a 60 Hz host frame.
                const auto until = now + std::chrono::milliseconds(13);
                do {
                    s.machine.run(1024 * 16);
                    s.typer.update(s.machine.keyboard(), s.machine.clock_count());
                    serial_step(s);
                } while (!s.machine.breakpoint_hit() && std::chrono::steady_clock::now() < until);
            } else {
                // In 2 ms slices, so serial answers (each block's "OK") get through quickly.
                uint64_t left = static_cast<uint64_t>(dt * osca::kMasterClockHz * s.speed / 100);
                constexpr uint64_t kSlice = osca::kMasterClockHz / 500;
                while (left && !s.machine.breakpoint_hit()) {
                    const uint64_t n = std::min(left, kSlice);
                    left -= std::min(left, s.machine.run(n));
                    s.typer.update(s.machine.keyboard(), s.machine.clock_count());
                    serial_step(s);
                }
            }
            pump_sound(s);
            if (s.machine.breakpoint_hit()) {
                s.running = false;
                char msg[96];
                std::snprintf(msg, sizeof(msg), "Stopped at %04X: %s", s.machine.instruction_pc(),
                              s.machine.stop_reason().c_str());
                s.status = msg;
                s.dbg.stop_message = msg;
            }
        } else if (s.audio_dev) {
            SDL_ClearQueuedAudio(s.audio_dev);  // paused: stop the sound now
        }

        check_linecop_warnings(s);

        // Upload the latest completed frame. When paused, show the frame being built.
        if (s.machine.video().frame_count() != shown_frame || !s.running) {
            shown_frame = s.machine.video().frame_count();
            SDL_UpdateTexture(screen, nullptr, display_frame(s),
                              osca::Video::kFbWidth * static_cast<int>(sizeof(uint32_t)));
        }

        {
            int id = 0;
            std::string chosen;
            if (s.files.poll(&id, &chosen)) {
                file_chosen(s, id, chosen);
            }
        }
        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        // Default layout on first use (no imgui.ini entry); View > Reset layout forces it for one frame.
        s.dbg.layout_cond = s.reset_layout ? ImGuiCond_Always : ImGuiCond_FirstUseEver;
        s.reset_layout = false;
        s.max_scale = largest_scale(s, window);
        int& mode_scale = s.debug ? s.debug_scale : s.scale;
        if (mode_scale <= 0) mode_scale = s.debug ? 1 : s.max_scale;  // first use: 1x / as large as fits
        s.eff_scale = std::min(mode_scale, s.max_scale);
        draw_menu(s);
        if (s.switch_wait > 0) {
            finish_switch(s);
        } else if (s.want_debug != s.debug) {
            set_debug(s, window, s.want_debug);
        }
        if (!s.debug && s.switch_wait == 0 && (s.sized_view != s.view || s.sized_scale != s.eff_scale)) {
            size_screen_window(s, window);
        }
        draw_screen_window(s, screen);
        if (s.browser.is_open()) {
            s.running = false;  // stays paused while browsing
            if (s.browser.take_add_request() && !s.files.busy()) {
                s.files.open(kPickCardFile, "Add a file to the SD card", {}, s.add_file_path);
            }
            if (s.browser.draw()) {
                close_browser(s);
            }
        }
        if (s.debug) {
            s.dbg.draw(s.machine, s.running);
            update_min_size(s, window);
        }
        if (!s.dbg.viewer_pixels.empty()) {  // video memory viewer drew something: show it this frame
            SDL_UpdateTexture(viewer, nullptr, s.dbg.viewer_pixels.data(), DebuggerUi::kViewerW * 4);
            s.dbg.viewer_pixels.clear();
        }
        if (s.focus_screen) {
            // After the other panels: new windows take focus when they first appear.
            ImGui::SetWindowFocus(screen_window_name(s));
            s.focus_screen = false;
        }

        ImGui::Render();
        SDL_RenderSetScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 24, 24, 28, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!s.opt.screenshot.empty() &&
            std::chrono::duration<double>(now - start_time).count() >= s.opt.screenshot_after) {
            if (!save_window_ppm(renderer, s.opt.screenshot)) {
                std::fprintf(stderr, "screenshot failed: %s\n", SDL_GetError());
            }
            s.quit = true;
        }
        SDL_RenderPresent(renderer);
    }

    if (s.debug && !(SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)) {
        SDL_GetWindowSize(window, &s.debug_w, &s.debug_h);
    }
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyTexture(screen);
    SDL_DestroyTexture(viewer);
    SDL_DestroyRenderer(renderer);
    if (s.audio_dev) {
        SDL_CloseAudioDevice(s.audio_dev);
    }
    for (SDL_GameController* p : s.pads) SDL_GameControllerClose(p);
    SDL_DestroyWindow(window);
    s.dbg.stop_trace(s.machine);
    if (s.fast) {
        s.machine.sd().eject();  // Windows deletes only closed files
        s.card.remove();
    }
    if (s.opt.screenshot.empty()) {  // not for scripted screenshot runs
        save_config(s);
    }
    SDL_Quit();
    return 0;
}
