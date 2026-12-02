// Runs Frank Cringle's ZEXDOC / ZEXALL Z80 instruction exercisers on the Z80 core,
// inside a minimal CP/M environment.
//
// The BDOS is trapped through the CPU's own bus, without patching the PC:
//   $0000: HALT              - warm boot = end of test
//   $0005: OUT ($FF),A ; RET - BDOS entry; the OUT is handled here using C/E/DE
//
// Usage: z80_zex <file.com>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "chips/z80.h"

namespace {

constexpr uint8_t kBdosPort = 0xFF;

uint8_t mem[1 << 16];
std::string output;

bool load(const char* path) {
    FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::perror(path);
        return false;
    }
    const size_t n = std::fread(&mem[0x100], 1, sizeof(mem) - 0x100, f);
    std::fclose(f);
    return n > 0;
}

void put(char c) {
    output.push_back(c);
    std::putchar(c);
    if (c == '\n') {
        std::fflush(stdout);
    }
}

void bdos(const z80_t& cpu) {
    switch (cpu.c) {
        case 2:  // console output: E
            put(static_cast<char>(cpu.e));
            break;
        case 9: {  // print string at DE, terminated by '$'
            uint16_t a = cpu.de;
            while (mem[a] != '$') {
                put(static_cast<char>(mem[a++]));
            }
            break;
        }
        default:
            std::printf("\n[unhandled BDOS function %u]\n", cpu.c);
            break;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <zexdoc.com|zexall.com>\n", argv[0]);
        return 2;
    }
    std::memset(mem, 0, sizeof(mem));
    if (!load(argv[1])) {
        return 2;
    }
    mem[0x0000] = 0x76;                                       // HALT
    mem[0x0005] = 0xD3; mem[0x0006] = kBdosPort;              // OUT ($FF),A
    mem[0x0007] = 0xC9;                                       // RET

    z80_t cpu;
    uint64_t pins = z80_init(&cpu);
    cpu.sp = 0xF000;
    pins = z80_prefetch(&cpu, 0x0100);

    const auto t0 = std::chrono::steady_clock::now();
    uint64_t ticks = 0;
    for (;;) {
        pins = z80_tick(&cpu, pins);
        ++ticks;
        if (pins & Z80_HALT) {
            break;
        }
        if (pins & Z80_MREQ) {
            const uint16_t addr = Z80_GET_ADDR(pins);
            if (pins & Z80_RD) {
                Z80_SET_DATA(pins, mem[addr]);
            } else if (pins & Z80_WR) {
                mem[addr] = Z80_GET_DATA(pins);
            }
        } else if ((pins & Z80_IORQ) && (pins & Z80_WR) && (Z80_GET_ADDR(pins) & 0xFF) == kBdosPort) {
            bdos(cpu);
        }
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\n%llu T-states in %.1f s (%.0f MHz equivalent)\n",
                static_cast<unsigned long long>(ticks), secs, ticks / secs / 1e6);

    const bool error = output.find("ERROR") != std::string::npos;
    const bool done = output.find("Tests complete") != std::string::npos;
    if (error || !done) {
        std::printf("RESULT: FAIL%s\n", done ? "" : " (did not complete)");
        return 1;
    }
    std::printf("RESULT: PASS\n");
    return 0;
}
