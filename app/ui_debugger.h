// Dear ImGui debugger panels.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "debug/symbols.h"

namespace osca {
class Machine;
}

// Default window layout (first start, or after View > Reset layout), for a main window of
// kMainWidth x kMainHeight times the UI scale: the Screen window (sized for the largest view,
// the raw raster, at 1x, so every screen area fits without covering anything)
// with Memory below it, then the CPU and OSCA panels in columns to the right. Nothing overlaps.
struct UiLayout {
    static constexpr float kMainWidth = 1760, kMainHeight = 960;
    struct Rect { float x, y, w, h; };
    Rect screen, memory, cpu, osca;
    static UiLayout compute(float ui_scale);
};

struct DebuggerUi {
    UiLayout layout = UiLayout::compute(1.0f);
    int layout_cond = 0;  // ImGuiCond for the next SetNextWindowPos/Size (set by the main loop)

    bool show_cpu = true;
    bool show_memory = true;
    bool show_osca = true;
    bool show_viewer = false;

    // Video memory viewer: pixels drawn by the panel, uploaded to viewer_tex by the main loop.
    static constexpr int kViewerW = 512, kViewerH = 512;
    void* viewer_tex = nullptr;               // SDL_Texture*, ARGB8888, kViewerW x kViewerH
    std::vector<uint32_t> viewer_pixels;      // kViewerW * kViewerH when there's something new
    int viewer_src = 0;                       // 0 = VRAM, 1 = sprite RAM
    int viewer_mode = 0;                      // 0 chunky 8bpp, 1 planar 1bpp, 2 blocks 8x8, 3 blocks 16x16
    char viewer_addr[24] = "0";
    int viewer_width = 320;                   // pixels per row (chunky / planar)
    int viewer_pal = -1;                      // -1 = live palette, 0 = A, 1 = B
    int viewer_zoom = 1;

    // Requests from the panels, handled by the main loop.
    bool request_step = false;
    bool request_step_over = false;
    bool request_nmi = false;
    bool request_boot = false;
    bool request_step_out = false;
    bool request_frame = false;
    int request_run_to = -1;
    std::string stop_message;  // why the last run stopped (set by the main loop)

    // Trace log: one line per instruction (before it runs), with registers; IRQ entries marked.
    char trace_path[256] = "trace.txt";
    int trace_limit_k = 1000;  // stop after this many thousand instructions
    std::FILE* trace_file = nullptr;
    uint64_t trace_count = 0;
    void start_trace(osca::Machine& m);
    void stop_trace(osca::Machine& m);

    // Symbols (disassembly labels, operand names, "go to" by name). Files are re-read when they
    // change on disk, so a rebuilt program's symbols follow along.
    osca::debug::Symbols symbols;
    std::vector<std::string> symbol_files;
    void add_symbol_file(const std::string& path);
    void reload_symbols_if_changed();

    // CPU panel
    bool follow_pc = true;
    uint16_t disasm_addr = 0;
    char bp_input[32] = "";
    char disasm_goto[32] = "";
    char watch_lo[32] = "", watch_hi[32] = "";
    int watch_kind = 1;
    int raster_input = 0;
    char sym_path[256] = "";
    char sym_filter[32] = "";
    std::string sym_status;
    std::vector<long long> symbol_mtimes;

    // Memory panel
    int mem_space = 0;  // 0 = Z80 view, 1 = system RAM, 2 = VRAM, 3 = sprite RAM, 4 = ROM
    char mem_goto[32] = "";
    int mem_edit_addr = -1;   // byte being edited (in the current space)
    char mem_edit_buf[4] = "";
    bool mem_edit_focus = false;  // the edit field still has to get keyboard focus
    char mem_find[64] = "";
    uint32_t mem_find_from = 0;
    char mem_file[256] = "";
    char mem_range_start[16] = "", mem_range_len[16] = "";
    std::string mem_status;
    int mem_scroll_to = -1;

    void draw(osca::Machine& m, bool& running);

    // Parses "1234", "$1234", "0x1234" or a symbol name.
    bool parse_address(const char* text, uint32_t& out) const;

private:
    void draw_cpu(osca::Machine& m, bool& running);
    void draw_memory(osca::Machine& m);
    void draw_osca(osca::Machine& m);
    void draw_disassembly(osca::Machine& m, uint16_t pc, bool running);
    void draw_breakpoints(osca::Machine& m);
    void draw_symbols();
    void draw_viewer(osca::Machine& m);
};
