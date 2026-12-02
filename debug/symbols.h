// Debugger symbols: name <-> address, loaded from assembler symbol files.
//
// Accepted line formats (one symbol per line, others ignored):
//   name EQU 01234H      (pasmo --equ / FLOS_variables.symbol)
//   name: EQU $1234      name = $1234      name = 0x1234      name equ 1234h
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace osca::debug {

class Symbols {
public:
    // Adds the symbols from a file. Returns the number added, or -1 if it can't be read.
    int load(const std::string& path, std::string* error);
    void clear();

    // First name defined for addr (nullptr if none). Values below $100 (mostly port numbers and
    // small constants) are only found by name, never used as labels.
    const std::string* name_of(uint16_t addr) const;
    // Address of a name (case-insensitive), or -1.
    int find(const std::string& name) const;
    // Replaces 16-bit operands ("1234h", 4 hex digits, as the disassembler prints them) that
    // have a name, and the port of IN A,(n) / OUT (n),A with its name.
    std::string annotate(const std::string& text) const;
    // Name for I/O port n as read (IN) or written (OUT), or nullptr. Among the loaded names with
    // that value, the OSCA manual's name for that direction wins (port $01 reads as
    // sys_irq_ps2_flags, writes as sys_irq_enable), then any OSCA port name, then the first loaded.
    const std::string* port_name(uint8_t port, bool write) const;
    // Nearest symbol at or below addr, within max_offset: "name+off" (empty if none).
    std::string describe(uint16_t addr, int max_offset = 256) const;

    size_t size() const { return by_name_.size(); }
    const std::vector<std::string>& files() const { return files_; }
    const std::map<std::string, uint16_t>& all() const { return by_name_; }

private:
    std::map<std::string, uint16_t> by_name_;    // lower-case name -> address
    std::map<uint16_t, std::string> by_addr_;    // address -> first name (as written)
    std::map<uint8_t, std::vector<std::string>> low_;  // values < $100 -> names, in load order
    std::vector<std::string> files_;
};

// Parses a number written as $1234, 0x1234, 1234h, %1010 or decimal. Returns false if it isn't one.
bool parse_number(const std::string& s, uint32_t& out);

}  // namespace osca::debug
