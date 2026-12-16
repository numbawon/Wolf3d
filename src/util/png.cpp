// src/util/png.cpp — minimal RGBA PNG writer (stored deflate, no deps).
//
// Layout: 8-byte signature, IHDR (8-bit RGBA), IDAT (zlib stream of stored
// deflate blocks over filter-0 RGBA rows), IEND. CRC32/Adler32 per spec.
#include "png.hpp"

#include <algorithm>
#include <fstream>
#include <vector>

namespace w3d::util {

namespace {

uint32_t g_crc[256];
bool g_crc_ready = false;

void init_crc() {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        g_crc[i] = c;
    }
    g_crc_ready = true;
}

uint32_t crc32(const uint8_t* d, size_t n) {
    if (!g_crc_ready)
        init_crc();
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i)
        c = g_crc[(c ^ d[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

uint32_t adler32(const uint8_t* d, size_t n) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < n; ++i) {
        a = (a + d[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void put_u32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>(x >> 24));
    v.push_back(static_cast<uint8_t>(x >> 16));
    v.push_back(static_cast<uint8_t>(x >> 8));
    v.push_back(static_cast<uint8_t>(x));
}

void chunk(std::vector<uint8_t>& out, const char type[4],
           const std::vector<uint8_t>& data) {
    put_u32(out, static_cast<uint32_t>(data.size()));
    const size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put_u32(out, crc32(out.data() + crc_start, out.size() - crc_start));
}

}  // namespace

bool write_png(const std::filesystem::path& path, uint32_t w, uint32_t h,
               const uint8_t* rgba) {
    // Raw image: one filter byte (0 = None) then the RGBA row, per row.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + w * 4));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t* src = rgba + static_cast<size_t>(y) * w * 4;
        raw.insert(raw.end(), src, src + static_cast<size_t>(w) * 4);
    }

    // zlib: header, stored deflate blocks (<=65535 bytes each), adler32.
    std::vector<uint8_t> z;
    z.reserve(raw.size() / 60000 * 6 + 8);
    z.push_back(0x78);
    z.push_back(0x01);
    size_t off = 0;
    for (;;) {
        const size_t block = std::min<size_t>(65535, raw.size() - off);
        const bool last = (off + block) >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(block & 0xFF));
        z.push_back(static_cast<uint8_t>(block >> 8));
        z.push_back(static_cast<uint8_t>(~block & 0xFF));
        z.push_back(static_cast<uint8_t>((~block >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + off, raw.begin() + off + block);
        off += block;
        if (last)
            break;
    }
    put_u32(z, adler32(raw.data(), raw.size()));

    std::vector<uint8_t> out;
    const uint8_t sig[8] = {0x89, 0x50, 0x4E, 0x47,
                            0x0D, 0x0A, 0x1A, 0x0A};
    out.insert(out.end(), sig, sig + 8);
    std::vector<uint8_t> ihdr;
    put_u32(ihdr, w);
    put_u32(ihdr, h);
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(6);  // color type: RGBA
    ihdr.push_back(0);  // compression: deflate
    ihdr.push_back(0);  // filter method
    ihdr.push_back(0);  // interlace: none
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});

    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.write(reinterpret_cast<const char*>(out.data()),
            static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(f);
}

}  // namespace w3d::util