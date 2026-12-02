#include "debug/disasm.h"

#include "core/machine.h"
#include "util/z80dasm.h"

namespace osca::debug {

namespace {
struct Ctx {
    const Machine* m;
    uint16_t pc;
    DisasmLine* line;
};

uint8_t in_cb(void* user) {
    auto* c = static_cast<Ctx*>(user);
    const uint8_t b = c->m->peek(c->pc++);
    if (c->line->length < 4) {
        c->line->bytes[c->line->length] = b;
    }
    ++c->line->length;
    return b;
}

void out_cb(char ch, void* user) {
    static_cast<Ctx*>(user)->line->text.push_back(ch);
}
}  // namespace

DisasmLine disassemble(const Machine& m, uint16_t addr) {
    DisasmLine line;
    line.addr = addr;
    Ctx ctx{&m, addr, &line};
    z80dasm_op(addr, in_cb, out_cb, &ctx);
    return line;
}

uint16_t previous_instruction(const Machine& m, uint16_t addr) {
    // Decode forward from progressively closer start points; the first (furthest back)
    // start whose instruction chain lands exactly on addr gives the most context and is
    // most likely to be aligned with the real code.
    for (int back = 24; back >= 1; --back) {
        uint16_t a = static_cast<uint16_t>(addr - back);
        uint16_t prev = a;
        int guard = 0;
        while (static_cast<uint16_t>(addr - a) <= static_cast<uint16_t>(back) && a != addr && guard++ < 32) {
            prev = a;
            const uint8_t len = disassemble(m, a).length;
            a = static_cast<uint16_t>(a + (len ? len : 1));
        }
        if (a == addr) {
            return prev;
        }
    }
    return static_cast<uint16_t>(addr - 1);
}

}  // namespace osca::debug
