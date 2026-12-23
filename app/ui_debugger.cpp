#include "app/ui_debugger.h"

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/machine.h"
#include "debug/disasm.h"
#include "imgui.h"

UiLayout UiLayout::compute(float s) {
    // Screen: raw raster at 1x (896 x 624 image pixels: the largest view) plus the window's
    // padding, border and title bar.
    const float gap = 8 * s, top = 28 * s;
    const float screen_w = 896 + 2 * 8 * s + 2 + 6 * s;
    const float screen_h = 624 + 2 * 8 * s + 2 + 22 * s;
    const float bottom = kMainHeight * s - gap;
    const float right = kMainWidth * s - gap;
    UiLayout l;
    l.screen = {gap, top, screen_w, screen_h};
    l.memory = {gap, top + screen_h + gap, screen_w, bottom - (top + screen_h + gap)};
    // OSCA: wide enough for all its tabs and a palette row of 32 colours; CPU: the rest.
    const float col_x = gap + screen_w + gap;
    const float osca_w = 464 * s;
    const float cpu_w = right - col_x - gap - osca_w;
    l.cpu = {col_x, top, cpu_w, bottom - top};
    l.osca = {col_x + cpu_w + gap, top, osca_w, bottom - top};
    return l;
}

namespace {

bool parse_hex(const char* s, uint32_t& out) {
    if (!s || !*s) {
        return false;
    }
    if (*s == '$') {
        ++s;
    }
    char* end = nullptr;
    const unsigned long v = std::strtoul(s, &end, 16);
    if (end == s || *end != 0) {
        return false;
    }
    out = static_cast<uint32_t>(v);
    return true;
}

// A grey hint, wrapped to the panel's width (re-flows when the panel is resized).
void hint(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

void flag_text(const char* name, bool on) {
    ImGui::TextColored(on ? ImVec4(0.4f, 1.0f, 0.4f, 1.0f) : ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s", name);
}

}  // namespace

void DebuggerUi::draw(osca::Machine& m, bool& running) {
    draw_cpu(m, running);
    draw_memory(m);
    draw_osca(m);
    draw_viewer(m);
}

// ---------------------------------------------------------------------------
// Video memory viewer
// ---------------------------------------------------------------------------

void DebuggerUi::draw_viewer(osca::Machine& m) {
    if (!show_viewer) {
        return;
    }
    // First opened: over the OSCA column (it's an occasional tool, so it may cover that).
    ImGui::SetNextWindowPos(ImVec2(layout.osca.x, layout.osca.y + 40), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(layout.osca.w, layout.osca.h - 40), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Video memory", &show_viewer)) {
        ImGui::End();
        return;
    }
    static const char* kSrc[] = {"Video RAM", "Sprite RAM"};
    static const char* kModes[] = {"Bitmap 8bpp (chunky)", "Bitplane 1bpp", "Blocks 8x8 (tiles)",
                                   "Blocks 16x16 (sprites, tiles)"};
    static const char* kPals[] = {"live palette", "palette A", "palette B"};
    ImGui::SetNextItemWidth(110);
    ImGui::Combo("##vsrc", &viewer_src, kSrc, IM_ARRAYSIZE(kSrc));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220);
    ImGui::Combo("##vmode", &viewer_mode, kModes, IM_ARRAYSIZE(kModes));
    ImGui::SameLine();
    int pal_sel = viewer_pal + 1;
    ImGui::SetNextItemWidth(110);
    if (ImGui::Combo("##vpal", &pal_sel, kPals, IM_ARRAYSIZE(kPals))) viewer_pal = pal_sel - 1;
    ImGui::SetNextItemWidth(110);
    ImGui::InputTextWithHint("start##vaddr", "$addr / label", viewer_addr, sizeof(viewer_addr));
    ImGui::SameLine();
    ImGui::BeginDisabled(viewer_mode >= 2);
    ImGui::SetNextItemWidth(100);
    ImGui::InputInt("width px", &viewer_width, 8, 64);
    ImGui::EndDisabled();
    viewer_width = std::clamp(viewer_width & ~7, 8, kViewerW);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::SliderInt("zoom", &viewer_zoom, 1, 4);

    uint32_t start = 0;
    parse_address(viewer_addr, start);
    const uint8_t* mem = viewer_src ? m.mem.spr.data() : m.mem.vram.data();
    const uint32_t size = viewer_src ? osca::kSpriteRamSize : osca::kVideoRamSize;

    // Paging: one screenful (what is shown), one 8KB video page, or rows (wheel).
    const int vbs = viewer_mode == 2 ? 8 : 16;
    const uint32_t row_bytes = viewer_mode == 0   ? static_cast<uint32_t>(viewer_width)
                               : viewer_mode == 1 ? static_cast<uint32_t>(viewer_width / 8)
                                                  : static_cast<uint32_t>(16 * vbs * vbs);  // a row of blocks
    const uint32_t screen_bytes = viewer_mode <= 1 ? row_bytes * kViewerH : row_bytes * (kViewerH / (vbs + 1));
    const auto move = [&](int64_t delta) {
        start = static_cast<uint32_t>(((static_cast<int64_t>(start) + delta) % size + size) % size);
        std::snprintf(viewer_addr, sizeof(viewer_addr), "$%05X", start);
    };
    if (ImGui::Button("<< screen")) move(-static_cast<int64_t>(screen_bytes));
    ImGui::SameLine();
    if (ImGui::Button("screen >>")) move(screen_bytes);
    ImGui::SameLine();
    if (ImGui::Button("<< 8K")) move(-0x2000);
    ImGui::SameLine();
    if (ImGui::Button("8K >>")) move(0x2000);
    ImGui::SameLine();
    if (ImGui::Button("align 8K")) move(-static_cast<int64_t>(start % 0x2000));
    ImGui::SameLine();
    ImGui::TextDisabled("page %u", start / 0x2000);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("8KB video page (vreg_vidpage) holding the start address");
    const int pal = viewer_pal < 0 ? m.video().live_palette() : viewer_pal;
    uint32_t lut[256];
    for (int i = 0; i < 256; ++i) lut[i] = osca::Video::rgb12_to_argb(m.video().palette_entry(pal, i));

    viewer_pixels.assign(static_cast<size_t>(kViewerW) * kViewerH, 0xFF202020u);
    int shown_w = viewer_width, shown_h = kViewerH;
    uint32_t bytes_shown = 0;
    auto px = [&](int x, int y, uint8_t idx) { viewer_pixels[static_cast<size_t>(y) * kViewerW + x] = lut[idx]; };
    if (viewer_mode == 0) {
        for (int y = 0; y < kViewerH; ++y)
            for (int x = 0; x < viewer_width; ++x) px(x, y, mem[(start + static_cast<uint32_t>(y * viewer_width + x)) % size]);
        bytes_shown = static_cast<uint32_t>(viewer_width) * kViewerH;
    } else if (viewer_mode == 1) {
        const int bpr = viewer_width / 8;
        for (int y = 0; y < kViewerH; ++y)
            for (int x = 0; x < viewer_width; ++x) {
                const uint8_t b = mem[(start + static_cast<uint32_t>(y * bpr + x / 8)) % size];
                px(x, y, (b >> (7 - (x & 7))) & 1);
            }
        bytes_shown = static_cast<uint32_t>(bpr) * kViewerH;
    } else {
        const int bs = viewer_mode == 2 ? 8 : 16;   // block side
        const int per_row = 16;                     // blocks across
        const int gap = 1;
        shown_w = per_row * (bs + gap);
        const int rows = kViewerH / (bs + gap);
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < per_row; ++c) {
                const uint32_t base = start + static_cast<uint32_t>((r * per_row + c) * bs * bs);
                for (int y = 0; y < bs; ++y)
                    for (int x = 0; x < bs; ++x)
                        px(c * (bs + gap) + x, r * (bs + gap) + y, mem[(base + static_cast<uint32_t>(y * bs + x)) % size]);
            }
        bytes_shown = static_cast<uint32_t>(rows * per_row * bs * bs);
    }
    ImGui::TextDisabled("$%05X-$%05X", start % size, (start + bytes_shown - 1) % size);

    if (ImGui::BeginChild("vimg", ImVec2(0, 0), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (ImGui::IsWindowHovered()) {
            const float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0) move((wheel > 0 ? -1 : 1) * static_cast<int64_t>(row_bytes) * (viewer_mode <= 1 ? 8 : 1));
            if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) move(-static_cast<int64_t>(screen_bytes));
            if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) move(screen_bytes);
        }
        if (viewer_tex) {
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::Image(reinterpret_cast<ImTextureID>(viewer_tex),
                         ImVec2(static_cast<float>(shown_w * viewer_zoom), static_cast<float>(shown_h * viewer_zoom)),
                         ImVec2(0, 0), ImVec2(static_cast<float>(shown_w) / kViewerW, static_cast<float>(shown_h) / kViewerH));
            if (ImGui::IsItemHovered()) {
                const ImVec2 mp = ImGui::GetMousePos();
                const int x = static_cast<int>((mp.x - origin.x) / static_cast<float>(viewer_zoom));
                const int y = static_cast<int>((mp.y - origin.y) / static_cast<float>(viewer_zoom));
                uint32_t a = 0;
                if (viewer_mode == 0) {
                    a = start + static_cast<uint32_t>(y * viewer_width + x);
                } else if (viewer_mode == 1) {
                    a = start + static_cast<uint32_t>(y * (viewer_width / 8) + x / 8);
                } else {
                    const int bs = viewer_mode == 2 ? 8 : 16;
                    const int bx = x / (bs + 1), by = y / (bs + 1);
                    const int block = by * 16 + bx;
                    a = start + static_cast<uint32_t>(block * bs * bs + (y % (bs + 1)) * bs + x % (bs + 1));
                    const uint32_t blk_addr = (start + static_cast<uint32_t>(block * bs * bs)) % size;
                    ImGui::SetTooltip("$%05X = $%02X\nblock $%05X (#%u in %d-byte units)", a % size, mem[a % size],
                                      blk_addr, blk_addr / static_cast<uint32_t>(bs * bs), bs * bs);
                    a = UINT32_MAX;
                }
                if (a != UINT32_MAX) ImGui::SetTooltip("$%05X = $%02X", a % size, mem[a % size]);
            }
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

// ---------------------------------------------------------------------------
// CPU
// ---------------------------------------------------------------------------

void DebuggerUi::draw_cpu(osca::Machine& m, bool& running) {
    if (!show_cpu) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(layout.cpu.x, layout.cpu.y), layout_cond);
    ImGui::SetNextWindowSize(ImVec2(layout.cpu.w, layout.cpu.h), layout_cond);
    if (!ImGui::Begin("CPU", &show_cpu)) {
        ImGui::End();
        return;
    }
    reload_symbols_if_changed();
    const z80_t& c = m.cpu();
    const uint16_t pc = m.instruction_pc();

    const auto tip = [](const char* t) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", t);
    };
    if (ImGui::Button(running ? "Pause" : " Run ")) {
        running = !running;
    }
    tip("F5");
    ImGui::SameLine();
    ImGui::BeginDisabled(running);
    if (ImGui::Button("Step")) request_step = true;
    tip("F7: one instruction");
    ImGui::SameLine();
    if (ImGui::Button("Over")) request_step_over = true;
    tip("F8: step over CALL / RST / DJNZ / block instructions");
    ImGui::SameLine();
    if (ImGui::Button("Out")) request_step_out = true;
    tip("Shift+F8: run until the current routine returns");
    ImGui::SameLine();
    if (ImGui::Button("Frame")) request_frame = true;
    tip("F6: run to the end of the frame");
    ImGui::EndDisabled();
    // Machine buttons at the right end of the bar, apart from the debugging ones.
    {
        const ImGuiStyle& st = ImGui::GetStyle();
        const float w = ImGui::CalcTextSize("NMI").x + ImGui::CalcTextSize("Restart").x + 4 * st.FramePadding.x +
                        st.ItemSpacing.x;
        ImGui::SameLine();
        const float right = ImGui::GetWindowContentRegionMax().x - w;
        if (right > ImGui::GetCursorPosX() + 2 * st.ItemSpacing.x) {
            ImGui::SetCursorPosX(right);
        } else {
            ImGui::SameLine(0, 2 * st.ItemSpacing.x);
        }
    }
    if (ImGui::Button("NMI")) request_nmi = true;
    tip("F11: the board's NMI button");
    ImGui::SameLine();
    if (ImGui::Button("Restart")) request_boot = true;
    tip("F9: reload and start FLOS");
    if (!running && !stop_message.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%s", stop_message.c_str());
    }

    ImGui::Separator();
    ImGui::Text("AF %04X  AF' %04X   IX %04X", c.af, c.af2, c.ix);
    ImGui::Text("BC %04X  BC' %04X   IY %04X", c.bc, c.bc2, c.iy);
    ImGui::Text("DE %04X  DE' %04X   SP %04X", c.de, c.de2, c.sp);
    const std::string where = symbols.describe(pc);
    ImGui::Text("HL %04X  HL' %04X   PC %04X %s", c.hl, c.hl2, pc, where.c_str());
    ImGui::Text("I %02X  R %02X  IM %d", c.i, c.r, c.im);
    ImGui::SameLine();
    flag_text("IFF1", c.iff1);
    ImGui::SameLine();
    flag_text("IFF2", c.iff2);
    ImGui::SameLine();
    flag_text("INT", m.int_line());
    const char* fn = "SZ5H3PNC";
    for (int b = 7; b >= 0; --b) {
        const char s[2] = {fn[7 - b], 0};
        flag_text(s, (c.f >> b) & 1);
        ImGui::SameLine();
    }
    ImGui::NewLine();
    const uint64_t clk = m.clock_count();
    ImGui::Text("Clock %llu (%.3f s)  line %d  frame %llu", static_cast<unsigned long long>(clk),
                static_cast<double>(clk) / osca::kMasterClockHz, m.video().line(),
                static_cast<unsigned long long>(m.video().frame_count()));
    // Stack, with a hint for words that look like return addresses (the instruction before is a CALL / RST).
    ImGui::Text("Stack:");
    for (int i = 0; i < 6; ++i) {
        const uint16_t a = static_cast<uint16_t>(c.sp + i * 2);
        const uint16_t w = static_cast<uint16_t>(m.peek(a) | (m.peek(static_cast<uint16_t>(a + 1)) << 8));
        ImGui::SameLine();
        const uint8_t op3 = m.peek(static_cast<uint16_t>(w - 3)), op1 = m.peek(static_cast<uint16_t>(w - 1));
        const bool ret = op3 == 0xCD || (op3 & 0xC7) == 0xC4 || (op1 & 0xC7) == 0xC7;
        if (ret) {
            ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "%04X", w);
            if (ImGui::IsItemHovered()) {
                const std::string d = symbols.describe(static_cast<uint16_t>(w - (op3 == 0xCD || (op3 & 0xC7) == 0xC4 ? 3 : 1)));
                ImGui::SetTooltip("return address%s%s", d.empty() ? "" : ", called from ", d.c_str());
            }
        } else {
            ImGui::Text("%04X", w);
        }
    }

    ImGui::Separator();
    if (ImGui::BeginTabBar("cputabs")) {
        if (ImGui::BeginTabItem("Disassembly")) {
            draw_disassembly(m, pc, running);
            ImGui::EndTabItem();
        }
        char bp_label[48];
        const size_t nbp = m.breakpoint_list().size() + m.watchpoints().size();
        std::snprintf(bp_label, sizeof(bp_label), "Breakpoints (%zu)###bps", nbp);
        if (ImGui::BeginTabItem(bp_label)) {
            draw_breakpoints(m);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(trace_file ? "Trace (on)###trace" : "Trace###trace")) {
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##tp", trace_path, sizeof(trace_path));
            ImGui::SetNextItemWidth(120);
            ImGui::InputInt("thousand instructions max", &trace_limit_k);
            trace_limit_k = std::max(1, trace_limit_k);
            if (!m.on_instruction) {
                if (ImGui::Button("Start trace")) start_trace(m);
            } else {
                if (ImGui::Button("Stop trace")) stop_trace(m);
                ImGui::SameLine();
                ImGui::Text("%llu instructions%s", static_cast<unsigned long long>(trace_count),
                            trace_file ? "" : " (limit reached)");
            }
            hint("One line per instruction, before it runs: clock, raster line, PC, bytes, "
                 "instruction, registers. Emulation slows down while tracing.");
            ImGui::EndTabItem();
        }
        char sym_label[48];
        std::snprintf(sym_label, sizeof(sym_label), "Symbols (%zu)###syms", symbols.size());
        if (ImGui::BeginTabItem(sym_label)) {
            draw_symbols();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void DebuggerUi::draw_disassembly(osca::Machine& m, uint16_t pc, bool running) {
    ImGui::Checkbox("Follow PC", &follow_pc);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::InputTextWithHint("##dgoto", "go to addr / label", disasm_goto, sizeof(disasm_goto),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        uint32_t a;
        if (parse_address(disasm_goto, a)) {
            disasm_addr = static_cast<uint16_t>(a);
            follow_pc = false;
        }
    }
    (void)running;
    ImGui::SameLine();
    const bool to_pc = ImGui::Button("Go to PC");
    if (follow_pc || to_pc) {
        uint16_t a = pc;
        for (int i = 0; i < 4; ++i) {
            a = osca::debug::previous_instruction(m, a);
        }
        disasm_addr = a;
    }
    hint("click: breakpoint   right-click: run to here / more   wheel, PgUp/PgDn, arrows: scroll");
    const float bar_w = ImGui::GetStyle().ScrollbarSize + 4;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const int rows = std::max(1, static_cast<int>((avail.y - 2 * ImGui::GetStyle().WindowPadding.y) /
                                                  ImGui::GetTextLineHeightWithSpacing()));
    auto scroll = [&](int lines) {  // + down, - up (instructions)
        follow_pc = false;
        for (int i = 0; i < lines; ++i) {
            const auto l = osca::debug::disassemble(m, disasm_addr);
            disasm_addr = static_cast<uint16_t>(disasm_addr + (l.length ? l.length : 1));
        }
        for (int i = 0; i < -lines; ++i) disasm_addr = osca::debug::previous_instruction(m, disasm_addr);
    };
    if (ImGui::BeginChild("disasm", ImVec2(avail.x - bar_w, avail.y), ImGuiChildFlags_Borders)) {
        if (ImGui::IsWindowHovered()) {
            const float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0) scroll(wheel > 0 ? -3 : 3);
            if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) scroll(-(rows - 2));
            if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) scroll(rows - 2);
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) scroll(-1);
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) scroll(1);
        }
        uint16_t a = disasm_addr;
        for (int i = 0; i < rows; ++i) {
            if (const std::string* label = symbols.name_of(a)) {
                ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "%s:", label->c_str());
                if (++i >= rows) break;
            }
            const auto line = osca::debug::disassemble(m, a);
            char bytes[16] = "";
            int n = 0;
            for (int b = 0; b < line.length && b < 4; ++b) {
                n += std::snprintf(bytes + n, sizeof(bytes) - n, "%02X", line.bytes[b]);
            }
            const bool is_pc = a == pc;
            const bool bp = m.has_breakpoint(a);
            ImGui::PushID(i);
            char label[64];
            std::snprintf(label, sizeof(label), "%s%c %04X", is_pc ? ">" : " ", bp ? '*' : ' ', a);
            if (bp) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.4f, 0.4f, 1.0f));
            } else if (is_pc) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.3f, 1.0f));
            }
            if (ImGui::Selectable(label, is_pc, 0, ImVec2(80, 0))) {
                m.set_breakpoint(a, !bp);
            }
            if (bp || is_pc) {
                ImGui::PopStyleColor();
            }
            if (ImGui::BeginPopupContextItem()) {
                ImGui::TextDisabled("%04X", a);
                if (ImGui::MenuItem("Run to here")) request_run_to = a;
                if (ImGui::MenuItem(bp ? "Remove breakpoint" : "Set breakpoint")) m.set_breakpoint(a, !bp);
                if (ImGui::MenuItem("Show in memory")) {
                    mem_space = 0;
                    mem_scroll_to = a;
                }
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            ImGui::Text("%-8s  %s", bytes, symbols.annotate(line.text).c_str());
            ImGui::PopID();
            a = static_cast<uint16_t>(a + (line.length ? line.length : 1));
        }
    }
    ImGui::EndChild();
    // Scrollbar over the whole 64KB (top = $0000). Dragging starts decoding at that address.
    ImGui::SameLine(0, 2);
    int pos = disasm_addr;
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_ScrollbarBg));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab, ImGui::GetStyleColorVec4(ImGuiCol_ScrollbarGrab));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ImGui::GetStyleColorVec4(ImGuiCol_ScrollbarGrabActive));
    if (ImGui::VSliderInt("##dbar", ImVec2(bar_w - 2, avail.y), &pos, 0xFFFF, 0, "")) {
        disasm_addr = static_cast<uint16_t>(pos);
        follow_pc = false;
    }
    ImGui::PopStyleColor(3);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetTooltip("$%04X", disasm_addr);
}

void DebuggerUi::draw_breakpoints(osca::Machine& m) {
    // PC breakpoints.
    ImGui::SeparatorText("Execution (PC)");
    ImGui::SetNextItemWidth(140);
    const bool enter = ImGui::InputTextWithHint("##bp", "addr / label", bp_input, sizeof(bp_input),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Add") || enter) {
        uint32_t a;
        if (parse_address(bp_input, a)) {
            m.set_breakpoint(static_cast<uint16_t>(a), true);
            bp_input[0] = 0;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear##pc")) {
        m.clear_breakpoints();
    }
    for (uint16_t a : m.breakpoint_list()) {
        ImGui::PushID(a);
        if (ImGui::SmallButton("x")) {
            m.set_breakpoint(a, false);
        }
        ImGui::SameLine();
        const std::string d = symbols.describe(a);
        ImGui::Text("%04X  %s", a, d.c_str());
        ImGui::PopID();
    }

    // Data watchpoints.
    ImGui::SeparatorText("Data (memory / I/O)");
    static const char* kKinds[] = {"mem read", "mem write", "port IN", "port OUT"};
    ImGui::SetNextItemWidth(100);
    ImGui::Combo("##wk", &watch_kind, kKinds, IM_ARRAYSIZE(kKinds));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    ImGui::InputTextWithHint("##wlo", "from", watch_lo, sizeof(watch_lo));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    const bool wenter = ImGui::InputTextWithHint("##whi", "to (optional)", watch_hi, sizeof(watch_hi),
                                                 ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Add##w") || wenter) {
        uint32_t lo, hi;
        if (parse_address(watch_lo, lo)) {
            if (!parse_address(watch_hi, hi) || hi < lo) hi = lo;
            const bool io = watch_kind >= 2;
            m.watchpoints().push_back({static_cast<osca::Machine::WatchKind>(watch_kind),
                                       static_cast<uint16_t>(io ? lo & 0xFF : lo),
                                       static_cast<uint16_t>(io ? hi & 0xFF : hi)});
            m.update_debug_hooks();
            watch_lo[0] = watch_hi[0] = 0;
        }
    }
    auto& w = m.watchpoints();
    for (size_t i = 0; i < w.size(); ++i) {
        ImGui::PushID(static_cast<int>(i) + 0x10000);
        bool del = ImGui::SmallButton("x");
        ImGui::SameLine();
        if (ImGui::Checkbox("##en", &w[i].enabled)) m.update_debug_hooks();
        ImGui::SameLine();
        const bool io = w[i].kind == osca::Machine::WatchKind::IoRead || w[i].kind == osca::Machine::WatchKind::IoWrite;
        const std::string d = io ? std::string() : symbols.describe(w[i].lo);
        if (w[i].lo == w[i].hi) {
            ImGui::Text(io ? "%-9s $%02X" : "%-9s $%04X  %s", kKinds[static_cast<int>(w[i].kind)], w[i].lo, d.c_str());
        } else {
            ImGui::Text(io ? "%-9s $%02X-$%02X" : "%-9s $%04X-$%04X  %s", kKinds[static_cast<int>(w[i].kind)], w[i].lo,
                        w[i].hi, d.c_str());
        }
        ImGui::PopID();
        if (del) {
            w.erase(w.begin() + static_cast<std::ptrdiff_t>(i));
            m.update_debug_hooks();
            break;
        }
    }
    hint("Memory: Z80 addresses; opcode fetches excluded (operands count). I/O: low byte of the port.");

    // Events.
    ImGui::SeparatorText("Events");
    auto& st = m.stop_on();
    ImGui::Checkbox("Interrupt taken (IRQ / NMI)", &st.irq);
    bool raster = st.raster_line >= 0;
    if (ImGui::Checkbox("Raster line", &raster)) {
        st.raster_line = raster ? raster_input : -1;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(100);
    if (ImGui::InputInt("##rl", &raster_input)) {
        raster_input = std::clamp(raster_input, 0, 311);
        if (raster) st.raster_line = raster_input;
    }
    hint("Raster line = the software line counter (as in the raster IRQ register).");
}

void DebuggerUi::start_trace(osca::Machine& m) {
    stop_trace(m);
    trace_file = std::fopen(trace_path, "w");
    if (!trace_file) {
        stop_message = std::string("can't write ") + trace_path;
        return;
    }
    trace_count = 0;
    std::fprintf(trace_file, "; clock      line PC   bytes     instruction              AF   BC   DE   HL   IX   IY   SP\n");
    m.on_instruction = [this](const osca::Machine& mm) {
        if (!trace_file) return;
        const z80_t& c = mm.cpu();
        const uint16_t pc = mm.instruction_pc();
        const auto line = osca::debug::disassemble(mm, pc);
        char bytes[12] = "";
        int n = 0;
        for (int b = 0; b < line.length && b < 4; ++b) n += std::snprintf(bytes + n, sizeof(bytes) - n, "%02X", line.bytes[b]);
        if (const std::string* label = symbols.name_of(pc)) std::fprintf(trace_file, "%s:\n", label->c_str());
        std::fprintf(trace_file, "%-12llu %3d %04X %-9s %-24s %04X %04X %04X %04X %04X %04X %04X%s\n",
                     static_cast<unsigned long long>(mm.clock_count()), mm.video().line(), pc, bytes,
                     symbols.annotate(line.text).c_str(), c.af, c.bc, c.de, c.hl, c.ix, c.iy, c.sp,
                     (pc == 0x0038 || pc == 0x0066) ? "   <- interrupt" : "");
        if (++trace_count >= static_cast<uint64_t>(trace_limit_k) * 1000) {
            std::fprintf(trace_file, "; limit reached\n");
            std::fclose(trace_file);
            trace_file = nullptr;
        }
    };
}

void DebuggerUi::stop_trace(osca::Machine& m) {
    m.on_instruction = nullptr;
    if (trace_file) {
        std::fclose(trace_file);
        trace_file = nullptr;
    }
}

void DebuggerUi::draw_symbols() {
    ImGui::SetNextItemWidth(-90);
    const bool enter = ImGui::InputTextWithHint("##sympath", "symbol file (pasmo --equ, *.symbol)", sym_path,
                                                sizeof(sym_path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Load") || enter) {
        add_symbol_file(sym_path);
    }
    if (!sym_status.empty()) hint(sym_status.c_str());
    for (size_t i = 0; i < symbol_files.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const bool del = ImGui::SmallButton("x");
        ImGui::SameLine();
        ImGui::TextUnformatted(symbol_files[i].c_str());
        ImGui::PopID();
        if (del) {
            symbol_files.erase(symbol_files.begin() + static_cast<std::ptrdiff_t>(i));
            symbol_mtimes.clear();  // forces a reload of the rest
            break;
        }
    }
    ImGui::SetNextItemWidth(160);
    ImGui::InputTextWithHint("##symf", "filter", sym_filter, sizeof(sym_filter));
    if (ImGui::BeginChild("symlist", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        std::string f = sym_filter;
        for (char& ch : f) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        for (const auto& [name, addr] : symbols.all()) {
            if (!f.empty() && name.find(f) == std::string::npos) continue;
            ImGui::PushID(name.c_str());
            char text[96];
            std::snprintf(text, sizeof(text), "%04X  %s", addr, name.c_str());
            ImGui::Selectable(text);
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem("Disassemble here")) {
                    disasm_addr = addr;
                    follow_pc = false;
                }
                if (ImGui::MenuItem("Show in memory")) {
                    mem_space = 0;
                    mem_scroll_to = addr;
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

namespace {
long long file_mtime(const std::string& path) {
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return -1;
#if defined(_WIN32)
    return static_cast<long long>(st.st_mtime) * 1000000000LL;  // whole seconds only
#else
    return static_cast<long long>(st.st_mtime) * 1000000000LL + st.st_mtim.tv_nsec;
#endif
}
}  // namespace

void DebuggerUi::add_symbol_file(const std::string& path) {
    if (path.empty()) return;
    for (const auto& f : symbol_files) {
        if (f == path) return;
    }
    osca::debug::Symbols probe;
    std::string err;
    const int n = probe.load(path, &err);
    if (n < 0) {
        sym_status = err;
        return;
    }
    symbol_files.push_back(path);
    symbol_mtimes.clear();
    sym_status = std::to_string(n) + " symbols from " + path;
}

void DebuggerUi::reload_symbols_if_changed() {
    static std::chrono::steady_clock::time_point next_check{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next_check && symbol_mtimes.size() == symbol_files.size()) return;
    next_check = now + std::chrono::seconds(1);
    std::vector<long long> mt;
    for (const auto& f : symbol_files) mt.push_back(file_mtime(f));
    if (mt == symbol_mtimes) return;
    symbol_mtimes = mt;
    symbols.clear();
    for (const auto& f : symbol_files) symbols.load(f, nullptr);
}

bool DebuggerUi::parse_address(const char* text, uint32_t& out) const {
    std::string t = text ? text : "";
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.front()))) t.erase(t.begin());
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    if (t.empty()) return false;
    const int sym = symbols.find(t);
    if (sym >= 0) {
        out = static_cast<uint32_t>(sym);
        return true;
    }
    if (osca::debug::parse_number(t, out)) return true;  // $1234, 0x1234, 1234h, decimal
    return parse_hex(t.c_str(), out);                    // plain hex (1234, A000)
}

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

void DebuggerUi::draw_memory(osca::Machine& m) {
    if (!show_memory) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(layout.memory.x, layout.memory.y), layout_cond);
    ImGui::SetNextWindowSize(ImVec2(layout.memory.w, layout.memory.h), layout_cond);
    if (!ImGui::Begin("Memory", &show_memory)) {
        ImGui::End();
        return;
    }
    static const char* kSpaces[] = {"Z80 view (64KB)", "System RAM (512KB)", "Video RAM (512KB)",
                                    "Sprite RAM (128KB)", "ROM (512B)"};
    ImGui::SetNextItemWidth(180);
    if (ImGui::Combo("##space", &mem_space, kSpaces, IM_ARRAYSIZE(kSpaces))) {
        mem_edit_addr = -1;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::InputTextWithHint("##mgoto", "go to addr / label", mem_goto, sizeof(mem_goto),
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
        uint32_t a;
        if (parse_address(mem_goto, a)) {
            mem_scroll_to = static_cast<int>(a);
        }
    }

    uint32_t size = 0x10000;
    switch (mem_space) {
        case 1: size = osca::kSysRamSize; break;
        case 2: size = osca::kVideoRamSize; break;
        case 3: size = osca::kSpriteRamSize; break;
        case 4: size = osca::kRomSize; break;
        default: break;
    }
    auto read = [&](uint32_t a) -> uint8_t {
        a %= size;
        switch (mem_space) {
            case 1: return m.mem.sys[a];
            case 2: return m.mem.vram[a];
            case 3: return m.mem.spr[a];
            case 4: return m.mem.rom[a];
            default: return m.peek(static_cast<uint16_t>(a));
        }
    };
    // Edits change what the view shows. Z80 view: the byte the CPU would read there (ROM, RAM,
    // VRAM window), not where a CPU write would go (palette, registers, sprite window).
    auto write = [&](uint32_t a, uint8_t v) {
        a %= size;
        switch (mem_space) {
            case 1: m.mem.sys[a] = v; break;
            case 2: m.mem.vram[a] = v; break;
            case 3: m.mem.spr[a] = v; break;
            case 4: m.mem.rom[a] = v; break;
            default:
                if (!m.poke(static_cast<uint16_t>(a), v)) {
                    char msg[80];
                    std::snprintf(msg, sizeof(msg), "$%04X is a status register: it can't be edited", a);
                    mem_status = msg;
                }
                break;
        }
    };

    // Search: hex bytes ("C3 00 50") or "text" in quotes.
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    const bool find_enter = ImGui::InputTextWithHint("##mfind", "find: C3 00 50 / \"text\"", mem_find,
                                                     sizeof(mem_find), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Next") || find_enter) {
        std::vector<uint8_t> pat;
        const std::string q = mem_find;
        if (q.size() >= 2 && q.front() == '"') {
            const size_t end = q.find('"', 1);
            pat.assign(q.begin() + 1, end == std::string::npos ? q.end() : q.begin() + static_cast<std::ptrdiff_t>(end));
        } else {
            std::string tok;
            for (size_t i = 0; i <= q.size(); ++i) {
                if (i == q.size() || std::isspace(static_cast<unsigned char>(q[i])) || q[i] == ',') {
                    uint32_t v;
                    if (!tok.empty() && parse_hex(tok.c_str(), v)) pat.push_back(static_cast<uint8_t>(v));
                    tok.clear();
                } else {
                    tok.push_back(q[i]);
                }
            }
        }
        mem_status = "nothing to find";
        if (!pat.empty()) {
            mem_status = "not found";
            for (uint32_t n = 0; n < size; ++n) {
                const uint32_t a = (mem_find_from + n) % size;
                size_t k = 0;
                while (k < pat.size() && read(a + static_cast<uint32_t>(k)) == pat[k]) ++k;
                if (k == pat.size()) {
                    char msg[48];
                    std::snprintf(msg, sizeof(msg), "found at $%05X", a);
                    mem_status = msg;
                    mem_scroll_to = static_cast<int>(a);
                    mem_edit_addr = -1;
                    mem_find_from = a + 1;
                    break;
                }
            }
        }
    }

    // Save / load a range of the current space.
    if (ImGui::CollapsingHeader("File")) {
        ImGui::SetNextItemWidth(90);
        ImGui::InputTextWithHint("##rs", "start", mem_range_start, sizeof(mem_range_start));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::InputTextWithHint("##rl", "length", mem_range_len, sizeof(mem_range_len));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-130);
        ImGui::InputTextWithHint("##mf", "file", mem_file, sizeof(mem_file));
        ImGui::SameLine();
        const bool save = ImGui::Button("Save");
        ImGui::SameLine();
        const bool load = ImGui::Button("Load");
        uint32_t start = 0, len = 0;
        if ((save || load) && (!parse_address(mem_range_start, start) || !mem_file[0])) {
            mem_status = "need a start address and a file name";
        } else if (save) {
            if (!parse_address(mem_range_len, len) || len == 0) len = size - start % size;
            if (FILE* f = std::fopen(mem_file, "wb")) {
                for (uint32_t i = 0; i < len; ++i) std::fputc(read(start + i), f);
                std::fclose(f);
                char msg[96];
                std::snprintf(msg, sizeof(msg), "saved $%X bytes from $%05X", len, start);
                mem_status = msg;
            } else {
                mem_status = std::string("can't write ") + mem_file;
            }
        } else if (load) {
            if (FILE* f = std::fopen(mem_file, "rb")) {
                const bool limit = parse_address(mem_range_len, len) && len > 0;
                uint32_t n = 0;
                for (int ch; (!limit || n < len) && (ch = std::fgetc(f)) != EOF; ++n) {
                    write(start + n, static_cast<uint8_t>(ch));
                }
                std::fclose(f);
                char msg[96];
                std::snprintf(msg, sizeof(msg), "loaded $%X bytes at $%05X", n, start);
                mem_status = msg;
            } else {
                mem_status = std::string("can't read ") + mem_file;
            }
        }
        hint("Start / length accept $hex, labels or decimal; no length = to the end. "
             "Z80 view: edits change the byte the CPU reads there.");
    }
    if (!mem_status.empty()) {
        hint(mem_status.c_str());
    }

    const int rows = static_cast<int>(size / 16);
    if (ImGui::BeginChild("hex", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        const float row_h = ImGui::GetTextLineHeightWithSpacing();
        if (mem_scroll_to >= 0) {
            ImGui::SetScrollY(static_cast<float>((static_cast<uint32_t>(mem_scroll_to) % size) / 16) * row_h);
            mem_scroll_to = -1;
        }
        const float cw = ImGui::CalcTextSize("0").x;
        ImGuiListClipper clip;
        clip.Begin(rows, row_h);
        while (clip.Step()) {
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                const uint32_t base = static_cast<uint32_t>(r) * 16;
                ImGui::Text("%05X:", base);
                char ascii[17];
                for (int i = 0; i < 16; ++i) {
                    const uint32_t a = base + static_cast<uint32_t>(i);
                    const uint8_t b = read(a);
                    ascii[i] = (b >= 32 && b < 127) ? static_cast<char>(b) : '.';
                    ImGui::SameLine(0, i == 8 ? cw * 2 : cw);
                    ImGui::PushID(static_cast<int>(a));
                    if (static_cast<int>(a) == mem_edit_addr) {
                        // Exactly the size of the two digits it replaces: no frame padding, so the
                        // row keeps its height and the following bytes don't move.
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
                        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                        ImGui::SetNextItemWidth(cw * 2);
                        // Ask for focus until the field has it: ImGui ignores the request while the
                        // mouse button from the double-click is still down (that click counts as
                        // the start of a window move).
                        if (mem_edit_focus) {
                            ImGui::SetKeyboardFocusHere();
                        }
                        const bool done = ImGui::InputText(
                            "##e", mem_edit_buf, 3,
                            ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue |
                                ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_AlwaysOverwrite);
                        ImGui::PopStyleVar(2);
                        if (ImGui::IsItemActive()) {
                            mem_edit_focus = false;
                        }
                        if (done) {
                            uint32_t v;
                            if (parse_hex(mem_edit_buf, v)) write(a, static_cast<uint8_t>(v));
                            // Move on to the next byte, like a hex editor.
                            mem_edit_addr = static_cast<int>((a + 1) % size);
                            mem_edit_focus = true;
                            std::snprintf(mem_edit_buf, sizeof(mem_edit_buf), "%02X", read(a + 1));
                        } else if (ImGui::IsItemDeactivated()) {
                            mem_edit_addr = -1;  // Esc, or a click anywhere else: cancel
                        }
                    } else {
                        ImGui::Text("%02X", b);
                        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
                            mem_edit_addr = static_cast<int>(a);
                            mem_edit_focus = true;
                            std::snprintf(mem_edit_buf, sizeof(mem_edit_buf), "%02X", b);
                        }
                        if (mem_space == 0 && ImGui::IsItemHovered()) {
                            const std::string d = symbols.describe(static_cast<uint16_t>(a));
                            if (!d.empty()) ImGui::SetTooltip("%04X %s", a, d.c_str());
                        }
                    }
                    ImGui::PopID();
                }
                ascii[16] = 0;
                ImGui::SameLine(0, cw * 2);
                ImGui::TextUnformatted(ascii);
            }
        }
    }
    ImGui::EndChild();
    hint("double-click a byte to edit (Enter: write and go to the next, Esc: stop)");
    ImGui::End();
}

// ---------------------------------------------------------------------------
// OSCA hardware
// ---------------------------------------------------------------------------

void DebuggerUi::draw_osca(osca::Machine& m) {
    if (!show_osca) {
        return;
    }
    ImGui::SetNextWindowPos(ImVec2(layout.osca.x, layout.osca.y), layout_cond);
    ImGui::SetNextWindowSize(ImVec2(layout.osca.w, layout.osca.h), layout_cond);
    if (!ImGui::Begin("OSCA", &show_osca)) {
        ImGui::End();
        return;
    }
    const auto& p = m.ports();
    const auto& v = m.video();

    if (ImGui::BeginTabBar("osca_tabs")) {
        if (ImGui::BeginTabItem("System")) {
            ImGui::SeparatorText("Memory paging");
            const uint8_t ms = p.mem_select;
            const uint8_t alt = p.alt_write_page;
            uint32_t hp = ms & 0xF;
            if (hp == 0 && !(alt & 0x20)) hp = 1;
            ImGui::Text("sys_mem_select      $%02X", ms);
            ImGui::Text("sys_alt_write_page  $%02X", alt);
            ImGui::Text("sys_low_page        $%02X", p.low_page);
            ImGui::Spacing();
            ImGui::Text("$0000-$7FFF : sys $%05X", (p.low_page & 0xF) << 15);
            ImGui::Text("$8000-$FFFF : sys $%05X (read)  $%05X (write)", hp << 15,
                        (ms & 0x10) ? (alt & 0xF) << 15 : hp << 15);
            ImGui::Text("$0000-$01FF : read %s, write %s", (alt & 0x50) ? "RAM" : "ROM",
                        ((alt & 0x10) || !(alt & 0x40)) ? "palette" : "RAM");
            ImGui::Text("$0200-$07FF : %s", (alt & 0x80) ? "RAM" : "video registers");
            const int vloc = (p.vram_location & 7) < 2 ? 1 : (p.vram_location & 7);
            ImGui::Text("VRAM window : %s at $%04X, page %d (VRAM $%05X)", (ms & 0x40) ? "on " : "off",
                        vloc * 0x2000, p.video_page, p.video_page << 13);
            ImGui::Text("Sprite win. : %s, page %d (SPR $%05X)", (ms & 0x80) ? "on " : "off", p.sprite_page,
                        p.sprite_page << 12);
            ImGui::Text("Direct video write : %s%s", (ms & 0x20) ? "ON" : "off",
                        ((ms & 0x60) == 0x60) ? " (excl. $0000-$0FFF)" : "");

            ImGui::SeparatorText("Interrupts");
            const char* names[] = {"KB", "Mouse", "Timer", "Video", "Audio", "-", "Serial", "-"};
            const uint8_t st = m.irq_status();
            ImGui::Text("Enabled:");
            for (int b = 0; b < 8; ++b) {
                if (names[b][0] == '-') continue;
                ImGui::SameLine();
                flag_text(names[b], (p.irq_enable >> b) & 1);
            }
            ImGui::Text("Pending:");
            for (int b = 0; b < 8; ++b) {
                if (names[b][0] == '-') continue;
                ImGui::SameLine();
                flag_text(names[b], (st >> b) & 1);
            }
            ImGui::Text("Timer: count $%02X reload $%02X", m.timer_count(), p.timer_reload);

            ImGui::SeparatorText("Other ports");
            ImGui::Text("ps2_joy_control     $%02X", p.ps2_joy_control);
            ImGui::Text("hw_settings         $%02X", p.hw_settings);
            ImGui::Text("sd_ctrl1            $%02X", p.sd_ctrl1);
            ImGui::Text("sd_ctrl2            $%02X", p.sd_ctrl2);
            ImGui::Text("baud rate           $%02X", p.baud_rate);
            ImGui::Text("audio flags         $%02X", m.audio().flags());
            ImGui::Text("audio panning       $%02X", m.audio().panning());
            ImGui::Text("mult result         $%04X", m.mult_result());
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Video")) {
            ImGui::Text("Raster: line %d  clock %d  (%s, %d lines)", v.line(), v.hclock(),
                        v.sixty_hz() ? "60 Hz" : "50 Hz", v.lines_per_frame());
            ImGui::Text("Status register $%02X", m.bus_read(0x700));
            const uint8_t vc = v.vidctrl();
            const bool tile = vc & 1;
            ImGui::Text("vidctrl $%02X: %s", vc,
                        tile ? "tilemap" : ((vc & 0x80) ? "chunky bitmap" : "planar bitmap"));
            ImGui::Text("ext_vidctrl $%02X  xhws $%02X  bplcount %d", v.ext_vidctrl(), v.xhws(), v.bplcount());
            const uint8_t wx = v.window_x(), wy = v.window_y();
            ImGui::Text("Window X $%02X: %d-%d (%d px)", wx, (wx >> 4) * 16, 256 + (wx & 15) * 16,
                        256 + (wx & 15) * 16 - (wx >> 4) * 16);
            ImGui::Text("Window Y $%02X: %d-%d (%d lines)", wy, (wy >> 4) * 8, 160 + (wy & 15) * 8,
                        160 + (wy & 15) * 8 - (wy >> 4) * 8);
            if (tile) {
                const bool ext = v.ext_vidctrl() & 1;
                ImGui::Text("Tiles: %s, %s, %s", ext ? "extended" : "legacy",
                            (ext && (vc & 0x08)) ? "8x8" : "16x16", (vc & 0x80) ? "dual playfield" : "single playfield");
                ImGui::Text("PF A: buffer %d  x scroll %d  y scroll %d%s", (vc >> 5) & 1, v.xhws() & 15, v.yscroll(0),
                            (!ext && (vc & 0x08)) ? "  tile set B" : "");
                ImGui::Text("PF B: buffer %d  x scroll %d  y scroll %d%s", (vc >> 6) & 1, v.xhws() >> 4, v.yscroll(1),
                            (!ext && (vc & 0x10)) ? "  tile set B" : "");
                ImGui::Text("In front: PF %s%s", (v.ext_vidctrl() & 2) ? "A" : "B",
                            (ext && (vc & 0x10)) ? "  (definitions swapped)" : "");
            } else if (vc & 0x80) {
                ImGui::Text("Chunky: flood %d  expand %s", (vc >> 6) & 1,
                            (vc & 0x08) ? std::to_string((v.bplcount() & 7) + 1).c_str() : "off");
            }
            ImGui::Text("Wide border %d  inhibit %d  hi-res %d  interlace %d", (vc >> 1) & 1, (vc >> 2) & 1,
                        (v.ext_vidctrl() >> 3) & 1, (v.ext_vidctrl() >> 2) & 1);
            ImGui::Text("Raster IRQ line %d  flag %d", v.raster_line(), v.raster_irq());
            ImGui::Text("Bitmap offset $%05X  modulo %d", v.bitmap_offset(), v.modulo());
            if (ImGui::BeginTable("bpl", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
                ImGui::TableSetupColumn("Plane");
                ImGui::TableSetupColumn("Set A");
                ImGui::TableSetupColumn("Set B");
                ImGui::TableHeadersRow();
                for (int i = 0; i < 8; ++i) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", i);
                    ImGui::TableNextColumn();
                    ImGui::Text("$%05X", v.bitplane_loc(i));
                    ImGui::TableNextColumn();
                    ImGui::Text("$%05X", v.bitplane_loc(i + 8));
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Sprites")) {
            const uint8_t sc = v.sprctrl();
            ImGui::Text("sprctrl $%02X: %s%s%s%s%s%s", sc, (sc & 1) ? "enabled" : "disabled",
                        (sc & 2) ? ", interleave" : "", (sc & 0x08) ? ((sc & 4) ? ", bank 1" : ", bank 0") : "",
                        (sc & 0x10) ? ", modify MSBs" : "", (sc & 0x20) ? ", matte" : "",
                        (sc & 0x40) ? ", colours low" : "");
            ImGui::Text("Sprites on the last built line: %d", v.sprites_on_last_line());
            ImGui::Text("Priority masks:");
            for (int g = 0; g < 16; ++g) {
                ImGui::SameLine();
                ImGui::Text("%X", v.priority_mask(g));
            }
            static bool show_all = false;
            ImGui::Checkbox("Show unused registers", &show_all);
            if (ImGui::BeginTable("spr", 6,
                                  ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY,
                                  ImVec2(0, ImGui::GetContentRegionAvail().y))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                for (const char* h : {"#", "X", "Y", "H", "Def", "Flags"}) ImGui::TableSetupColumn(h);
                ImGui::TableHeadersRow();
                const auto& regs = v.sprite_regs();
                const int bank = ((sc & 0x0C) == 0x0C) ? 0x100 : 0;
                for (int i = 0; i < v.sprite_count(); ++i) {
                    const uint8_t* r = &regs[(bank + i * 4) & 0x1FF];
                    if (!show_all && !(r[0] | r[1] | r[2] | r[3])) continue;
                    const auto s = v.decode_sprite(i);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::Text("%d", i);
                    ImGui::TableNextColumn(); ImGui::Text("%d", s.x);
                    ImGui::TableNextColumn(); ImGui::Text("%d", s.y);
                    ImGui::TableNextColumn(); ImGui::Text("%d", s.height);
                    ImGui::TableNextColumn(); ImGui::Text("%d ($%05X)", s.def, s.def * 256);
                    ImGui::TableNextColumn();
                    ImGui::Text("%s%s%s", s.mirror ? "mirror " : "", s.matte ? "matte " : "",
                                s.msb < 0 ? "" : (s.msb ? "msb1" : "msb0"));
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("LineCop")) {
            ImGui::Text("%s  start $%05X  PC $%05X", m.linecop_enabled() ? "enabled" : "disabled",
                        m.linecop_start(), m.linecop_pc());
            ImGui::Text("register $%03X  %s line %d", m.linecop_register(),
                        m.linecop_waiting() ? "waiting for" : "last wait", m.linecop_wait_line());
            const auto& warnings = m.linecop_warnings();
            const ImVec4 warn_colour(1.0f, 0.55f, 0.35f, 1.0f);
            if (!warnings.empty()) {
                ImGui::SeparatorText("Goes wrong on real hardware");
                for (const auto& w : warnings) {
                    ImGui::PushStyleColor(ImGuiCol_Text, warn_colour);
                    ImGui::TextWrapped("%s (%llu x)", w.text().c_str(), static_cast<unsigned long long>(w.count));
                    ImGui::PopStyleColor();
                }
                if (ImGui::SmallButton("Clear warnings")) m.clear_linecop_warnings();
            }
            ImGui::Separator();
            if (ImGui::BeginChild("lclist")) {
                uint32_t a = m.linecop_start();
                for (int n = 0; n < 256; ++n, a += 2) {
                    const uint16_t w = static_cast<uint16_t>(m.mem.sys[a & 0x7FFFF] | m.mem.sys[(a + 1) & 0x7FFFF] << 8);
                    char text[64];
                    if ((w & 0xC000) == 0xC000) {
                        std::snprintf(text, sizeof(text), "WAIT  %d", w & 0x1FF);
                    } else if (w & 0x8000) {
                        std::snprintf(text, sizeof(text), "SEL   $%03X", w & 0x7FF);
                    } else {
                        std::snprintf(text, sizeof(text), "WRITE $%02X%s%s%s", w & 0xFF, (w & 0x4000) ? " +reg" : "",
                                      (w & 0x2000) ? " +wait" : "", (w & 0x1000) ? " restart" : "");
                    }
                    const bool cur = (a & 0x7FFFF) == m.linecop_pc();
                    const bool warned = std::any_of(warnings.begin(), warnings.end(),
                                                    [&](const auto& x) { return x.addr == (a & 0x7FFFF); });
                    ImGui::TextColored(cur ? ImVec4(1, 1, 0.3f, 1) : warned ? warn_colour
                                                                            : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                                       "%s%05X  %04X  %s", cur ? ">" : " ", a & 0x7FFFF, w, text);
                    if ((w & 0x9000) == 0x1000) break;  // write + restart ends the list
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Palette")) {
            ImGui::Text("Live palette: %c   Write palette: %c", 'A' + v.live_palette(),
                        'A' + v.write_palette_select());
            // 32 per row, as large as the panel allows (at least 6 pixels).
            const float sw = std::max(6.0f, std::floor((ImGui::GetContentRegionAvail().x - 31) / 32));
            for (int pal = 0; pal < 2; ++pal) {
                ImGui::SeparatorText(pal ? "Palette B" : "Palette A");
                for (int i = 0; i < 256; ++i) {
                    const uint16_t e = v.palette_entry(pal, i);
                    const ImVec4 col(((e >> 8) & 15) / 15.0f, ((e >> 4) & 15) / 15.0f, (e & 15) / 15.0f, 1.0f);
                    if (i % 32) {
                        ImGui::SameLine(0, 1);
                    }
                    char id[24];
                    std::snprintf(id, sizeof(id), "%c%02X: $%03X##p%d", 'A' + pal, i, e & 0xFFF, pal * 256 + i);
                    ImGui::ColorButton(id, col, ImGuiColorEditFlags_NoBorder, ImVec2(sw, sw));
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Blitter")) {
            const auto& b = m.blitter();
            ImGui::Text("Busy: %s", b.busy() ? "yes" : "no");
            ImGui::Text("src  $%01X:%04X  mod %d", b.src_msb() & 7, b.src_loc(), b.src_mod());
            ImGui::Text("dst  $%01X:%04X  mod %d", b.dst_msb() & 7, b.dst_loc(), b.dst_mod());
            ImGui::Text("width %d  height %d  (bytes x lines)", b.width() + 1, b.height() + 1);
            const uint8_t mi = b.misc();
            ImGui::Text("misc $%02X: %s%s", mi, (mi & 0x40) ? "ascending" : "descending",
                        (mi & 0x80) ? ", transparent" : "");
            ImGui::Separator();
            const auto& ld = m.linedraw();
            ImGui::Text("Line draw busy: %s  colour $%02X  addr $%05X  pixels left %d",
                        ld.busy() ? "yes" : "no", ld.colour(), ld.address(), ld.remaining());
            for (int set = 0; set < 2; ++set) {
                const uint16_t comp = ld.reg(set * 4 + 3);
                const uint32_t addr = ld.reg(set * 4 + 2) | ((comp & 0x0E00u) << 7) | ((comp & 0x8000u) << 1);
                ImGui::Text("set %d: r0 %6d  r1 %6d  addr $%05X  len %3d  %s%s%s", set,
                            static_cast<int16_t>(ld.reg(set * 4)), static_cast<int16_t>(ld.reg(set * 4 + 1)),
                            addr & 0x7FFFF, comp & 0x1FF, (comp & 0x4000) ? "steep " : "",
                            (comp & 0x2000) ? "down " : "up ", (comp & 0x1000) ? "left" : "right");
            }
            ImGui::Text("octant LUT:");
            for (int i = 0; i < 8; ++i) {
                ImGui::SameLine();
                ImGui::Text("%d", static_cast<int16_t>(ld.reg(8 + i)));
            }
            ImGui::Text("CPU stall clocks (video fetch / LineCop): %llu",
                        static_cast<unsigned long long>(m.cpu_stall_clocks()));
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Audio")) {
            const auto& au = m.audio();
            const uint8_t fl = au.flags(), pan = au.panning();
            ImGui::Text("flags $%02X  panning $%02X  IRQ %s", fl, pan, au.irq() ? "pending" : "-");
            if (ImGui::BeginTable("aud", 10, ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit)) {
                for (const char* h : {"ch", "state", "loc", "len", "per", "Hz", "vol", "pos", "side", "hear"}) {
                    ImGui::TableSetupColumn(h);
                }
                ImGui::TableHeadersRow();
                for (int i = 0; i < 4; ++i) {
                    const auto c = au.channel(i);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(); ImGui::Text("%d", i);
                    ImGui::TableNextColumn(); ImGui::Text("%s%s", c.playing ? "play" : "stop", (fl >> (4 + i)) & 1 ? " L" : "");
                    ImGui::TableNextColumn(); ImGui::Text("$%05X", c.loc);
                    ImGui::TableNextColumn(); ImGui::Text("%u", c.len);
                    ImGui::TableNextColumn(); ImGui::Text("%u", c.per);
                    ImGui::TableNextColumn(); ImGui::Text("%u", c.per ? 16000000u / c.per : 0u);
                    ImGui::TableNextColumn(); ImGui::Text("$%02X", c.vol);
                    ImGui::TableNextColumn(); ImGui::Text("$%05X", c.pos);
                    ImGui::TableNextColumn();
                    ImGui::Text("%s%s", (pan >> (4 + i)) & 1 ? "L" : "", (pan >> i) & 1 ? "R" : "");
                    ImGui::TableNextColumn();
                    bool on = !((m.audio().mute_mask() >> i) & 1);
                    ImGui::PushID(i);
                    if (ImGui::Checkbox("##hear", &on)) {
                        m.audio().set_mute_mask(static_cast<uint8_t>(m.audio().mute_mask() ^ (1 << i)));
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::TextDisabled("L in state = loop flag set");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}
