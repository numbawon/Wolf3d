// w3d render/hud.cpp — the 1992 status bar + message line compositor.
// See hud.hpp for the layout derivation (idsrc WL_AGENT.C).
#include "render/hud.hpp"

#include <algorithm>
#include <cstdio>

namespace w3d::render {

namespace {

// The output bar is always 320*S x 40*S pixels.
inline int bar_w(int S) { return 320 * S; }
inline int bar_h(int S) { return 40 * S; }

// Blit one opaque tile at 1992 coordinates (tx in 8-px TILE units, ty in
// pixels from the bar top), nearest-upscaled by S.
void blit_scaled(const HudTile& t, int tx, int ty, int S,
                 std::vector<std::uint8_t>& out) {
    if (t.rgba == nullptr || t.w <= 0 || t.h <= 0)
        return;
    const int bw = bar_w(S), bh = bar_h(S);
    const int x0 = tx * 8 * S, y0 = ty * S;
    for (int y = 0; y < t.h; ++y) {
        const int dy = y0 + y * S;
        if (dy < 0 || dy + S > bh)
            continue;
        for (int x = 0; x < t.w; ++x) {
            const int dx = x0 + x * S;
            if (dx < 0 || dx + S > bw)
                continue;
            const std::uint8_t* src =
                t.rgba + (static_cast<std::size_t>(y) * t.w + x) * 4;
            for (int sy = 0; sy < S; ++sy) {
                std::uint8_t* row =
                    out.data() +
                    (static_cast<std::size_t>(dy + sy) * bw + dx) * 4;
                for (int sx = 0; sx < S; ++sx) {
                    row[sx * 4 + 0] = src[0];
                    row[sx * 4 + 1] = src[1];
                    row[sx * 4 + 2] = src[2];
                    row[sx * 4 + 3] = 255;
                }
            }
        }
    }
}

// 1992 LatchNumber: right-justify the value in `width` 8-px tiles, pad
// the left with N_BLANKPIC, left-clip digits that overflow the width.
void latch_number(const HudTiles& tiles, int tx, int ty, int width,
                  long value, int S, std::vector<std::uint8_t>& out) {
    if (value < 0)
        value = 0;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%ld", value);
    int len = 0;
    while (buf[len])
        ++len;
    const int start = len > width ? len - width : 0;  // left-clip
    const int shown = len - start;
    const int pad = width - shown;
    for (int i = 0; i < pad; ++i)
        blit_scaled(tiles.num_blank, tx + i, ty, S, out);
    for (int i = 0; i < shown; ++i)
        blit_scaled(tiles.num[buf[start + i] - '0'], tx + pad + i, ty, S,
                    out);
}

}  // namespace

bool make_hud_tiles(const w3d::VgaGraph& vg, HudTiles& out) {
    out = HudTiles{};
    if (vg.pics.size() <= 128)
        return false;  // needs the full base-game table
    // VgaGraph::pics is indexed by pic index i (IGRAB chunk = i + 3); the
    // constants below are the GFXV_WL6.H chunk numbers, hence the - 3.
    auto put = [&](HudTile& t, int chunk) {
        const auto& p = vg.pics[static_cast<std::size_t>(chunk - 3)];
        if (p.rgba.empty() || p.w == 0 || p.h == 0)
            return false;
        t.rgba = p.rgba.data();
        t.w = static_cast<int>(p.w);
        t.h = static_cast<int>(p.h);
        return true;
    };
    if (!put(out.bar, 86))  // STATUSBARPIC 320x40
        return false;
    for (int i = 0; i < 4; ++i)
        if (!put(out.weapon[i], 91 + i))
            return false;
    if (!put(out.key_no, 95) || !put(out.key_gold, 96) ||
        !put(out.key_silver, 97))
        return false;
    if (!put(out.num_blank, 98))
        return false;
    for (int i = 0; i < 10; ++i)
        if (!put(out.num[i], 99 + i))
            return false;
    for (int i = 0; i < 23; ++i)
        if (!put(out.face[i], 109 + i))
            return false;
    out.message_font = &vg.smallFont;
    return true;
}

void compose_status_bar(const HudTiles& tiles, const HudState& st, int S,
                        std::vector<std::uint8_t>& out) {
    const int bw = bar_w(S), bh = bar_h(S);
    out.assign(static_cast<std::size_t>(bw) * static_cast<std::size_t>(bh) * 4, 0);
    // 1. The bar background (320x40 at (0,0)) covers every pixel.
    blit_scaled(tiles.bar, 0, 0, S, out);
    // 2. Counters (1992 LatchNumber placements; x in tiles, y in px).
    latch_number(tiles, 2, 16, 2, st.mapon + 1, S, out);
    latch_number(tiles, 6, 16, 6, st.score, S, out);
    latch_number(tiles, 14, 16, 1, st.lives, S, out);
    latch_number(tiles, 21, 16, 3, st.health, S, out);
    latch_number(tiles, 27, 16, 2, st.ammo, S, out);
    // 3. Weapon icon (48x24 at tile 32).
    blit_scaled(tiles.weapon[std::clamp(st.weapon, 0, 3)], 32, 8, S, out);
    // 4. Keys (8x16).
    blit_scaled((st.keys & 1) ? tiles.key_gold : tiles.key_no, 30, 4, S, out);
    blit_scaled((st.keys & 2) ? tiles.key_silver : tiles.key_no, 30, 20, S,
                out);
    // 5. Face (1992 DrawFace): health frame, dead, or got-gatling.
    int face;
    if (st.health <= 0) {
        face = 130 - 109;  // FACE8APIC
    } else if (st.faceGatling) {
        face = 131 - 109;  // GOTGATLINGPIC
    } else {
        const int stage = (100 - std::clamp(st.health, 1, 100)) / 16;  // 0..6
        face = stage * 3 + std::clamp(st.faceframe, 0, 2);  // A/B/C blink
    }
    blit_scaled(tiles.face[face], 17, 4, S, out);
}

void compose_message(const w3d::VgaFont& font, const char* text, int S,
                     std::vector<std::uint8_t>& bar) {
    if (!text || !*text || font.height == 0)
        return;
    const int bw = bar_w(S), bh = bar_h(S);
    if (bar.size() < static_cast<std::size_t>(bw) * bh * 4)
        return;
    int cx = 8 * S;  // pixel x = 8 (tile 1), bar top strip rows 0..9
    for (const char* p = text; *p && cx < bw; ++p) {
        const w3d::VgaGlyph& g = font.glyph(static_cast<std::uint8_t>(*p));
        for (int gy = 0; gy < font.height; ++gy) {
            for (int gx = 0; gx < static_cast<int>(g.width); ++gx) {
                const int dx = cx + gx * S;
                if (dx + S > bw)
                    break;
                const std::uint8_t v =
                    g.px[static_cast<std::size_t>(gy) * g.width + gx];
                if (v == 0)
                    continue;  // transparent: the bar shows through
                const std::uint32_t c = w3d::vga_gamepal_packed(v);
                for (int sy = 0; sy < S; ++sy) {
                    std::uint8_t* row =
                        bar.data() +
                        (static_cast<std::size_t>(gy * S + sy) * bw + dx) * 4;
                    for (int sx = 0; sx < S; ++sx) {
                        row[sx * 4 + 0] =
                            static_cast<std::uint8_t>(c & 0xFF);
                        row[sx * 4 + 1] =
                            static_cast<std::uint8_t>((c >> 8) & 0xFF);
                        row[sx * 4 + 2] =
                            static_cast<std::uint8_t>((c >> 16) & 0xFF);
                        row[sx * 4 + 3] = 255;
                    }
                }
            }
        }
        cx += g.width * S;
    }
}

}  // namespace w3d::render
