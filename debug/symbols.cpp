#include "debug/symbols.h"

#include <cctype>
#include <fstream>
#include <sstream>

namespace osca::debug {

namespace {
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool is_ident(const std::string& s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    for (char c : s) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '.' && c != '@') return false;
    }
    return true;
}
}  // namespace

bool parse_number(const std::string& in, uint32_t& out) {
    std::string s = in;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.empty()) return false;
    int base = 10;
    if (s[0] == '$' || s[0] == '#') { base = 16; s = s.substr(1); }
    else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s = s.substr(2); }
    else if (s[0] == '%') { base = 2; s = s.substr(1); }
    else if (s.back() == 'h' || s.back() == 'H') { base = 16; s.pop_back(); }
    if (s.empty()) return false;
    uint32_t v = 0;
    for (char c : s) {
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        if (d >= base) return false;
        v = v * static_cast<uint32_t>(base) + static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

int Symbols::load(const std::string& path, std::string* error) {
    std::ifstream f(path);
    if (!f) {
        if (error) *error = "can't read " + path;
        return -1;
    }
    int added = 0;
    std::string line;
    while (std::getline(f, line)) {
        if (const auto sc = line.find(';'); sc != std::string::npos) line.resize(sc);
        std::istringstream ss(line);
        std::string name, op, value;
        if (!(ss >> name >> op)) continue;
        if (!name.empty() && name.back() == ':') name.pop_back();
        if (lower(op) == "equ" || op == "=") {
            if (!(ss >> value)) continue;
        } else if (op.size() > 1 && op[0] == '=') {
            value = op.substr(1);
        } else {
            continue;
        }
        uint32_t v;
        if (!is_ident(name) || !parse_number(value, v) || v > 0xFFFF) continue;
        by_name_[lower(name)] = static_cast<uint16_t>(v);
        if (v >= 0x100) {  // below: mostly I/O ports and small constants, not labels
            by_addr_.emplace(static_cast<uint16_t>(v), name);
        } else {
            low_[static_cast<uint8_t>(v)].push_back(name);
        }
        ++added;
    }
    files_.push_back(path);
    return added;
}

void Symbols::clear() {
    by_name_.clear();
    by_addr_.clear();
    low_.clear();
    files_.clear();
}

const std::string* Symbols::name_of(uint16_t addr) const {
    const auto it = by_addr_.find(addr);
    return it == by_addr_.end() ? nullptr : &it->second;
}

int Symbols::find(const std::string& name) const {
    const auto it = by_name_.find(lower(name));
    return it == by_name_.end() ? -1 : it->second;
}

namespace {
// OSCA port directions (hardware manual, port list). 'R' read only, 'W' write only, 'B' both.
char osca_port_dir(const std::string& lname) {
    static const std::map<std::string, char> kDirs = {
        {"sys_mem_select", 'B'}, {"sys_irq_ps2_flags", 'R'}, {"sys_irq_enable", 'W'},
        {"sys_keyboard_data", 'R'}, {"sys_clear_irq_flags", 'W'}, {"sys_mouse_data", 'R'},
        {"sys_ps2_joy_control", 'W'}, {"sys_serial_port", 'B'}, {"sys_joy_com_flags", 'R'},
        {"sys_sdcard_ctrl1", 'W'}, {"sys_sdcard_ctrl2", 'B'}, {"sys_vreg_read", 'R'}, {"sys_timer", 'W'},
        {"sys_audio_flags", 'R'}, {"sys_audio_enable", 'W'}, {"sys_hw_flags", 'R'}, {"sys_hw_settings", 'W'},
        {"sys_spi_port", 'B'}, {"sys_alt_write_page", 'B'}, {"sys_baud_rate", 'W'}, {"sys_eeprom_byte", 'R'},
        {"sys_pic_comms", 'W'}, {"sys_io_pins", 'B'}, {"sys_io_dir", 'B'}, {"sys_low_page", 'B'},
        {"sys_vram_location", 'W'}, {"sys_audio_panning", 'W'}, {"sys_mult_read", 'R'},
        {"sys_mult_read_lo", 'R'}, {"sys_mult_read_hi", 'R'}, {"sys_mult_write", 'W'},
        {"sys_mult_write_lo", 'W'}, {"sys_mult_write_hi", 'W'}, {"sys_mult_index", 'W'},
    };
    const auto it = kDirs.find(lname);
    if (it != kDirs.end()) return it->second;
    if (lname.rfind("audchan", 0) == 0) return 'W';  // audchanN_loc/len/per/vol/loc_hi
    return 0;
}
}  // namespace

const std::string* Symbols::port_name(uint8_t port, bool write) const {
    const auto it = low_.find(port);
    if (it == low_.end()) return nullptr;
    const std::string* any_port = nullptr;
    for (const std::string& n : it->second) {
        const char d = osca_port_dir(lower(n));
        if (d == 'B' || d == (write ? 'W' : 'R')) return &n;
        if (d && !any_port) any_port = &n;
    }
    return any_port ? any_port : &it->second.front();
}

std::string Symbols::annotate(const std::string& text) const {
    // IN A,(n) / OUT (n),A: the port, written "(nnh)" or "(0nnh)".
    const bool is_in = text.rfind("IN ", 0) == 0, is_out = text.rfind("OUT ", 0) == 0;
    if ((is_in || is_out) && !low_.empty()) {
        const size_t open = text.find('('), close = text.find("h)");
        uint32_t v;
        if (open != std::string::npos && close != std::string::npos && close > open + 1 &&
            parse_number(text.substr(open + 1, close - open), v) && v < 0x100) {
            if (const std::string* n = port_name(static_cast<uint8_t>(v), is_out)) {
                return text.substr(0, open + 1) + *n + text.substr(close + 1);
            }
        }
    }
    if (by_addr_.empty()) return text;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        // A 4-hex-digit token followed by 'h', not part of a longer word.
        if (i + 5 <= text.size() && (text[i + 4] == 'h') && (i == 0 || !std::isalnum(static_cast<unsigned char>(text[i - 1]))) &&
            (i + 5 == text.size() || !std::isalnum(static_cast<unsigned char>(text[i + 5])))) {
            uint32_t v;
            if (parse_number(text.substr(i, 5), v)) {
                if (const std::string* n = name_of(static_cast<uint16_t>(v))) {
                    out += *n;
                    i += 5;
                    continue;
                }
            }
        }
        out.push_back(text[i++]);
    }
    return out;
}

std::string Symbols::describe(uint16_t addr, int max_offset) const {
    auto it = by_addr_.upper_bound(addr);
    if (it == by_addr_.begin()) return {};
    --it;
    const int off = addr - it->first;
    if (off > max_offset) return {};
    return off ? it->second + "+" + std::to_string(off) : it->second;
}

}  // namespace osca::debug
