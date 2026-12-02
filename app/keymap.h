// Host (SDL) key -> PS/2 scancode set 2 translation.
#pragma once

#include <SDL.h>

#include <cstdint>

namespace osca {

struct Ps2Code {
    uint8_t make[8];
    int make_len = 0;
    uint8_t brk[8];
    int break_len = 0;
};

// Positional mapping (by physical key), like a real PS/2 keyboard. Returns false for unmapped keys.
bool sdl_to_ps2(SDL_Scancode sc, Ps2Code* out);

}  // namespace osca
