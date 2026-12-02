// Minimal PNG writer (8-bit RGB, uncompressed deflate blocks): no dependencies.
#pragma once

#include <cstdint>
#include <string>

namespace osca {

// Writes a w x h image from 0xAARRGGBB pixels (stride in pixels). Returns false on I/O error.
bool write_png(const std::string& path, const uint32_t* argb, int w, int h, int stride);

}  // namespace osca
