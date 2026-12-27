// Windowless runner: boot, run for a number of frames, dump the screen.
//
// Usage: osca_headless [--rom FILE] [--os FILE] [--frames N] [--vga] [--out FILE.ppm]
//                      [--sd IMAGE] [--sd-ro] [--sdhc] [--type TEXT [--type-after FRAMES]]
//                      [--shots N,N,... --shot-prefix PATH] [PROGRAM.flx | LIST.fls [ARGUMENTS]]
// PROGRAM.flx / LIST.fls runs a program from a temporary SD card (core/fast_run.h).
// --shots also saves the screen after each listed frame count, to PATH<N>.ppm.
// --joy PORT,BITS@FRAME sets a joystick port (0 = A, 1 = B; bits 0 up 1 down 2 left 3 right
// 4 fire 1 5 fire 2) from that frame on (repeatable).
// --mouse DX,DY,BUTTONS@FRAME sends one mouse packet (once the mouse is enabled; repeatable).
// --serial-pty PATH connects the serial port to a pseudo-terminal linked at PATH.
// --serial-send FILE@FRAME sends FILE with the FLOS serial link at that frame (FLOS must be in RX).
// --load-state FILE starts from a save state (after the normal boot); --save-state FILE saves
// one at the end. Frame counts (--frames, --shots, ...) are counted from the loaded state.
// --wav FILE saves the sound output of the run (48 kHz, 16-bit stereo).
// --disasm ADDR[,COUNT] disassembles (hex address) after the run; --dump-z80 FILE saves
// the Z80's 64 KB view.
// --view picks the screen area written (default raw: the whole raster, one row per hardware line).
// TEXT understands \n (Enter), \b, \e (Escape) and \t.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "core/fast_run.h"
#include "core/machine.h"
#include "app/paths.h"
#include "app/serial_pty.h"
#include "app/serial_sender.h"
#include "debug/png.h"
#include "core/ps2_text.h"
#include "core/sd_host.h"
#include "debug/disasm.h"

namespace {

bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

// Screen area written by write_ppm: 0 = TV, 1 = whole display, 2 = raw raster.
int g_view = 2;

bool write_ppm(const std::string& path, const osca::Video& v) {
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ".png") == 0) {
        const osca::Video::Area a = g_view == 0 ? v.tv_area() : g_view == 1 ? v.display_area() : v.raw_area();
        return osca::write_png(path, v.frame() + a.y0 * osca::Video::kFbWidth + (a.x0 - osca::Video::kFbFirstX) * 2,
                               (a.x1 - a.x0) * 2, a.y1 - a.y0, osca::Video::kFbWidth);
    }
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const osca::Video::Area a = g_view == 0 ? v.tv_area() : g_view == 1 ? v.display_area() : v.raw_area();
    const int w = (a.x1 - a.x0) * 2;  // hi-res pixels
    const int h = a.y1 - a.y0;
    const int left = (a.x0 - osca::Video::kFbFirstX) * 2;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    const uint32_t* px = v.frame();
    std::vector<uint8_t> row(static_cast<size_t>(w) * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint32_t c = px[(a.y0 + y) * osca::Video::kFbWidth + left + x];
            row[x * 3 + 0] = static_cast<uint8_t>(c >> 16);
            row[x * 3 + 1] = static_cast<uint8_t>(c >> 8);
            row[x * 3 + 2] = static_cast<uint8_t>(c);
        }
        std::fwrite(row.data(), 1, row.size(), f);
    }
    std::fclose(f);
    return true;
}

bool write_wav(const std::string& path, const std::vector<int16_t>& s, int rate) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) {
        return false;
    }
    const auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) std::fputc(static_cast<int>((v >> (8 * i)) & 0xFF), f); };
    const auto u16 = [&](uint16_t v) { std::fputc(v & 0xFF, f); std::fputc(v >> 8, f); };
    const uint32_t data = static_cast<uint32_t>(s.size() * 2);
    std::fwrite("RIFF", 1, 4, f); u32(36 + data); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(2); u32(static_cast<uint32_t>(rate)); u32(static_cast<uint32_t>(rate) * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(data);
    for (int16_t v : s) u16(static_cast<uint16_t>(v));
    std::fclose(f);
    return true;
}

std::string unescape(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '\\' || i + 1 == in.size()) {
            out += in[i];
            continue;
        }
        switch (in[++i]) {
            case 'n': out += '\n'; break;
            case 'b': out += '\b'; break;
            case 't': out += '\t'; break;
            case 'e': out += '\x1b'; break;
            default: out += in[i]; break;
        }
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    std::string rom_path;  // empty: from the data folders (paths.h)
    std::string os_path;
    std::string out_path = "screen.ppm";
    int frames = 100;
    bool vga = false;
    osca::SdHost sd;
    // --type TEXT [--type-after N] may repeat: each text is typed once its frame count is reached.
    struct TypeJob { std::string text; int after; };
    std::vector<TypeJob> type_jobs;
    bool dump_video = false;
    std::vector<int> shots;
    std::vector<std::pair<int, int>> disasm;
    std::string dump_z80;
    std::string wav_path;
    std::string load_state_path, save_state_path;
    std::string serial_pty_path;
    std::string serial_send_file;  // --serial-send FILE@FRAME: built-in sender (FLOS must be in RX)
    int serial_send_frame = 0;  // --serial-pty PATH: serial port on a pseudo-terminal linked here  // --load-state FILE (after boot), --save-state FILE (at the end)
    struct MouseJob { int dx, dy, buttons, frame; };
    std::vector<MouseJob> mouse_jobs;
    struct JoyJob { int port, bits, frame; };
    std::vector<JoyJob> joy_jobs;  // --joy PORT,BITS@FRAME (repeatable): joystick state from that frame  // --mouse DX,DY,BUTTONS@FRAME (repeatable; dy up-positive)  // --wav FILE: the sound output of the whole run (48 kHz stereo)  // --dump-z80 FILE: the Z80's 64 KB view after the run  // --disasm ADDR[,COUNT] (hex address) at the end
    std::string shot_prefix = "shot_";
    std::string run_file, run_args;
    bool rest = false;  // after "--": all for the program

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (!run_file.empty() && (rest || a.compare(0, 2, "--") != 0)) {
            run_args += (run_args.empty() ? "" : " ") + a;
            continue;
        }
        if (!run_file.empty() && a == "--") {
            rest = true;
            continue;
        }
        if (a.compare(0, 2, "--") != 0 && osca::fast_run_file(a)) {
            run_file = a;
            continue;
        }
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for %s\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--version") {
            std::printf("OSCA emulator (headless) %s\n", OSCA_VERSION);
            return 0;
        }
        if (a == "--rom") rom_path = next();
        else if (a == "--os") os_path = next();
        else if (a == "--frames") frames = std::atoi(next().c_str());
        else if (a == "--out") out_path = next();
        else if (a == "--vga") vga = true;
        else if (a == "--sd") sd.path = next();
        else if (a == "--sd-ro") sd.read_only = true;
        else if (a == "--sdhc") sd.sdhc = true;
        else if (a == "--type") type_jobs.push_back({unescape(next()), 150});
        else if (a == "--dump-video") dump_video = true;
        else if (a == "--shot-prefix") shot_prefix = next();
        else if (a == "--dump-z80") dump_z80 = next();
        else if (a == "--wav") wav_path = next();
        else if (a == "--load-state") load_state_path = next();
        else if (a == "--serial-pty") serial_pty_path = next();
        else if (a == "--serial-send") {
            const std::string v = next();
            const size_t at = v.rfind('@');
            serial_send_file = v.substr(0, at);
            serial_send_frame = at == std::string::npos ? 0 : std::atoi(v.c_str() + at + 1);
        }
        else if (a == "--save-state") save_state_path = next();
        else if (a == "--joy") {
            JoyJob j{};
            if (std::sscanf(next().c_str(), "%d,%i@%d", &j.port, &j.bits, &j.frame) != 3) {
                std::fprintf(stderr, "--joy PORT,BITS@FRAME\n");
                return 2;
            }
            joy_jobs.push_back(j);
        }
        else if (a == "--mouse") {
            MouseJob j{};
            if (std::sscanf(next().c_str(), "%d,%d,%d@%d", &j.dx, &j.dy, &j.buttons, &j.frame) != 4) {
                std::fprintf(stderr, "--mouse DX,DY,BUTTONS@FRAME\n");
                return 2;
            }
            mouse_jobs.push_back(j);
        }
        else if (a == "--disasm") {
            const std::string v = next();
            const size_t c = v.find(',');
            disasm.push_back({static_cast<int>(std::strtol(v.c_str(), nullptr, 16)),
                              c == std::string::npos ? 16 : std::atoi(v.c_str() + c + 1)});
        }
        else if (a == "--view") {
            const std::string v = next();
            g_view = v == "tv" ? 0 : v == "display" ? 1 : v == "raw" ? 2 : -1;
            if (g_view < 0) {
                std::fprintf(stderr, "--view: tv, display or raw\n");
                return 2;
            }
        }
        else if (a == "--shots") {
            const std::string list = next();
            for (size_t p = 0; p < list.size();) {
                shots.push_back(std::atoi(list.c_str() + p));
                const size_t c = list.find(',', p);
                p = (c == std::string::npos) ? list.size() : c + 1;
            }
        }
        else if (a == "--type-after") {
            const int n = std::atoi(next().c_str());
            if (type_jobs.empty()) {
                std::fprintf(stderr, "--type-after must follow --type\n");
                return 2;
            }
            type_jobs.back().after = n;
        }
        else {
            std::fprintf(stderr, "usage: %s [--rom FILE] [--os FILE] [--frames N] [--vga] [--out FILE.ppm]\n"
                         "       [--sd IMAGE] [--sd-ro] [--sdhc] [--type TEXT [--type-after FRAMES]]\n"
                         "       [--shots N,N,... --shot-prefix PATH] [--view tv|display|raw] [--dump-video]\n"
                         "       [PROGRAM.flx | LIST.fls [ARGUMENTS]]\n", argv[0]);
            return 2;
        }
    }

    osca::Machine m;
    m.set_vga_jumper(vga);
    std::vector<uint8_t> rom, osf;
    std::string err;
    for (auto* p : {&rom_path, &os_path}) {
        if (!p->empty()) continue;
        const char* name = p == &rom_path ? "rom_617.bin" : "FLOSv614.OSF";
        *p = paths::find_data(name);
        if (p->empty()) {
            std::fprintf(stderr, "%s not found; looked in:\n", name);
            for (const auto& d : paths::data_dirs()) std::fprintf(stderr, "  %s\n", d.c_str());
            return 1;
        }
    }
    if (!read_file(rom_path, rom) || !m.load_rom(rom, &err)) {
        std::fprintf(stderr, "ROM %s: %s\n", rom_path.c_str(), err.empty() ? "cannot read" : err.c_str());
        return 1;
    }
    osca::TempCard card;
    if (!run_file.empty()) {
        osca::FastRunPlan plan;
        if (!sd.path.empty()) {
            std::fprintf(stderr, "--sd can't be used with a program file: it runs from its own card\n");
            return 2;
        }
        const std::string commands = paths::find_data("commands");
        if (!osca::plan_fast_run(run_file, run_args, &plan, &err) || !card.create(plan, commands, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        if (!m.sd().insert(card.path(), sd.read_only, sd.sdhc, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        card.opened();
        std::printf("Running %s (%zu files on the card)\n", plan.command().c_str(), plan.items.size());
        type_jobs.insert(type_jobs.begin(), {plan.command() + "\n", 25});  // FLOS takes keys from ~frame 20
    }
    if (!sd.path.empty()) {
        std::string msg;
        const bool ok = sd.insert(m.sd(), &msg);
        std::fprintf(ok ? stdout : stderr, "%s\n", msg.c_str());
        if (!ok) {
            return 1;
        }
    }
    if (!read_file(os_path, osf) || !m.fast_boot(osf, &err)) {
        std::fprintf(stderr, "OS %s: %s\n", os_path.c_str(), err.empty() ? "cannot read" : err.c_str());
        return 1;
    }

    if (!load_state_path.empty()) {
        std::vector<uint8_t> st;
        if (!read_file(load_state_path, st) || !m.load_state(st, &err)) {
            std::fprintf(stderr, "state %s: %s\n", load_state_path.c_str(), err.empty() ? "cannot read" : err.c_str());
            return 1;
        }
    }
    SerialPty pty;
    SerialSender sender;
    if (!serial_pty_path.empty()) {
        if (!pty.open(serial_pty_path, &err)) {
            std::fprintf(stderr, "%s\n", err.c_str());
            return 1;
        }
        std::fprintf(stderr, "serial port: %s -> %s\n", serial_pty_path.c_str(), pty.device().c_str());
    }
    const uint64_t start = m.video().frame_count();
    const uint64_t target = start + static_cast<uint64_t>(frames);
    osca::KeyTyper typer;
    size_t next_job = 0;
    std::vector<int16_t> sound;
    size_t next_shot = 0;
    std::sort(shots.begin(), shots.end());
    while (m.video().frame_count() < target) {
        const uint64_t before = m.video().frame_count();
        m.run(10000);
        if (!serial_send_file.empty() && m.video().frame_count() >= start + static_cast<uint64_t>(serial_send_frame)) {
            if (!sender.start(serial_send_file, m.clock_count(), &err)) {
                std::fprintf(stderr, "%s\n", err.c_str());
            }
            serial_send_file.clear();
        }
        if (sender.active()) {
            if (sender.pump(m.serial(), m.clock_count())) std::printf("%s\n", sender.message().c_str());
        } else {
            pty.pump(m.serial());
        }
        if (!wav_path.empty()) {
            m.audio().take_samples(sound);
        }
        if (m.video().frame_count() != before) {
            while (next_shot < shots.size() && m.video().frame_count() >= start + static_cast<uint64_t>(shots[next_shot])) {
                write_ppm(shot_prefix + std::to_string(shots[next_shot]) + ".ppm", m.video());
                ++next_shot;
            }
        }
        while (next_job < type_jobs.size() &&
               m.video().frame_count() >= start + static_cast<uint64_t>(type_jobs[next_job].after)) {
            typer.type(type_jobs[next_job].text);
            ++next_job;
        }
        typer.update(m.keyboard(), m.clock_count());
        for (auto it = joy_jobs.begin(); it != joy_jobs.end();) {
            if (m.video().frame_count() >= start + static_cast<uint64_t>(it->frame)) {
                m.set_joystick(it->port, static_cast<uint8_t>(it->bits));
                it = joy_jobs.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = mouse_jobs.begin(); it != mouse_jobs.end();) {
            if (m.video().frame_count() >= start + static_cast<uint64_t>(it->frame) &&
                m.mouse().try_move(it->dx, it->dy, static_cast<uint8_t>(it->buttons))) {
                it = mouse_jobs.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (m.sd().inserted()) {
        std::printf("SD: %llu sectors read, %llu written\n", static_cast<unsigned long long>(m.sd().sectors_read()),
                    static_cast<unsigned long long>(m.sd().sectors_written()));
    }
    m.sd().eject();  // so the temporary card can be deleted (Windows)
    const auto& c = m.cpu();
    std::printf("after %d frames: PC=%04X SP=%04X AF=%04X BC=%04X DE=%04X HL=%04X IFF1=%d IM=%d\n", frames,
                m.instruction_pc(), c.sp, c.af, c.bc, c.de, c.hl, c.iff1, c.im);
    if (!mouse_jobs.empty()) {
        std::printf("%zu mouse packets not delivered (mouse not streaming)\n", mouse_jobs.size());
    }
    if (!save_state_path.empty()) {
        const std::vector<uint8_t> st = m.save_state();
        FILE* f = std::fopen(save_state_path.c_str(), "wb");
        if (!f || std::fwrite(st.data(), 1, st.size(), f) != st.size()) {
            std::fprintf(stderr, "cannot write %s\n", save_state_path.c_str());
        }
        if (f) std::fclose(f);
    }
    if (!wav_path.empty() && !write_wav(wav_path, sound, m.audio().output_rate())) {
        std::fprintf(stderr, "cannot write %s\n", wav_path.c_str());
    }
    if (!dump_z80.empty()) {
        if (FILE* f = std::fopen(dump_z80.c_str(), "wb")) {
            for (int a = 0; a < 0x10000; ++a) std::fputc(m.peek(static_cast<uint16_t>(a)), f);
            std::fclose(f);
        }
    }
    for (const auto& d : disasm) {
        uint16_t pc = static_cast<uint16_t>(d.first);
        for (int i = 0; i < d.second; ++i) {
            const auto l = osca::debug::disassemble(m, pc);
            std::printf("%04X  %-20s", pc, l.text.c_str());
            for (int b = 0; b < l.length; ++b) std::printf(" %02X", l.bytes[b]);
            std::printf("\n");
            pc = static_cast<uint16_t>(pc + l.length);
        }
    }
    if (dump_video) {
        const osca::Video& v = m.video();
        std::printf("vidctrl=%02X ext=%02X sprctrl=%02X xhws=%02X bplcount=%02X yscroll=%X/%X win x=%02X y=%02X "
                    "modulo=%02X live_pal=%d sprites(last line)=%d\n",
                    v.vidctrl(), v.ext_vidctrl(), v.sprctrl(), v.xhws(), v.bplcount(), v.yscroll(0), v.yscroll(1),
                    v.window_x(), v.window_y(), v.modulo(), v.live_palette(), v.sprites_on_last_line());
        std::printf("raster irq line=%d  mouse streaming=%d\n", v.raster_line(), m.mouse().streaming());
        std::printf("audio flags=%02X panning=%02X\n", m.audio().flags(), m.audio().panning());
        for (int i = 0; i < 4; ++i) {
            const auto ch = m.audio().channel(i);
            std::printf("  ch%d %s loc=%05X len=%u per=%u vol=%u pos=%05X left=%u\n", i, ch.playing ? "play" : "stop", ch.loc,
                        ch.len, ch.per, ch.vol, ch.pos, ch.remaining);
        }
        std::printf("bitplanes:");
        for (int i = 0; i < 16; ++i) std::printf(" %05X", v.bitplane_loc(i));
        std::printf("\npriority:");
        for (int i = 0; i < 16; ++i) std::printf(" %X", v.priority_mask(i));
        std::printf("\nsprites:\n");
        for (int i = 0; i < v.sprite_count(); ++i) {
            const auto sp = v.decode_sprite(i);
            if (sp.x || sp.y || sp.def) {
                std::printf("  %3d x=%3d y=%3d h=%3d def=%3d%s%s\n", i, sp.x, sp.y, sp.height, sp.def,
                            sp.mirror ? " mirror" : "", sp.matte ? " matte" : "");
            }
        }
        const auto& hw = m.hw_shadow();
        std::printf("linecop addr: %02X %02X %02X\n", hw[0x0D], hw[0x0E], hw[0x0F]);
    }
    if (!write_ppm(out_path, m.video())) {
        std::fprintf(stderr, "cannot write %s\n", out_path.c_str());
        return 1;
    }
    std::printf("screen written to %s\n", out_path.c_str());
    for (const auto& w : m.linecop_warnings()) {
        std::fprintf(stderr, "warning: %s (first in frame %llu, %llu times)\n", w.text().c_str(),
                     static_cast<unsigned long long>(w.frame), static_cast<unsigned long long>(w.count));
    }
    return 0;
}
