// Z80 disassembly of the machine's current memory map (no side effects).
#pragma once

#include <cstdint>
#include <string>

namespace osca {
class Machine;
}

namespace osca::debug {

struct DisasmLine {
    uint16_t addr = 0;
    uint8_t length = 0;
    uint8_t bytes[4] = {};
    std::string text;
};

DisasmLine disassemble(const Machine& m, uint16_t addr);

// Address of the instruction that ends right before `addr` (best effort: Z80 code
// cannot be decoded backwards reliably; this tries to resynchronise).
uint16_t previous_instruction(const Machine& m, uint16_t addr);

}  // namespace osca::debug
