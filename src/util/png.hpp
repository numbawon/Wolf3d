// src/util/png.hpp — minimal RGBA PNG writer (no dependencies).
//
// The F12 screenshot path needs a PNG exporter (SDL3 has none). The phase
// plan suggested stb_image_write; a stored-deflate (uncompressed) PNG is
// dependency-free and decodes everywhere, at the cost of larger files —
// acceptable for screenshots and keeps the repo's zero-dependency story.
#pragma once

#include <cstdint>
#include <filesystem>

namespace w3d::util {

// Writes `rgba` (w*h*4 bytes, top-down, RGBA) to `path` as an 8-bit RGBA PNG.
[[nodiscard]] bool write_png(const std::filesystem::path& path, uint32_t w,
                             uint32_t h, const uint8_t* rgba);

}  // namespace w3d::util