// w3d render/hud.hpp — the 1992 status bar + message line compositor.
//
// Pure CPU composition (no GPU): builds the (320*S x 40*S) RGBA bar from
// the pre-expanded VGAGRAPH tiles exactly the way the 1992 engine's
// StatusDrawPic/DrawFace/LatchNumber/Draw* do (idsrc WL_AGENT.C):
//
//   The bar is STATUSBARPIC (pic 86, 320x40) at screen rows 160..199.
//   Every element is placed in the 1992 coordinate convention — x in
//   8x8 TILE units, y in PIXELS from the bar top:
//
//     level   LatchNumber(2, 16, w2, mapon+1)
//     score   LatchNumber(6, 16, w6, score)
//     lives   LatchNumber(14, 16, w1, lives)
//     health  LatchNumber(21, 16, w3, health)
//     ammo    LatchNumber(27, 16, w2, ammo)
//     weapon  pic 91+weapon (8x8) at (32, 8)
//     gold key pic 96/95 (held/no) at (30, 4)
//     silver key pic 97/95 (held/no) at (30, 20)
//     face    pic 109 + 3*((100-health)/16) + faceframe (10x10) at (17, 4)
//             health 0 -> FACE8APIC (130); chaingun pickup ->
//             GOTGATLINGPIC (131, until death)
//
//   LatchNumber right-justifies the value in `width` 8-px tiles, padding
//   with N_BLANKPIC (98) and left-clipping digits that overflow.
//
// The message line is a plan-approved addition (the 1992 base game has no
// in-game text — see the WS7b notes in docs/phase-5-plan.md): small-font
// (height 10) text on the bar's top strip (rows 0..9), starting at pixel
// x = 8, rendered in the font's own palette colors over the bar art.
//
// The compositor is testable headless: it writes into a caller-provided
// RGBA buffer the renderer has mapped (see Renderer::load_hud and the
// vkCmdCopyBufferToImage step in render_frame).

#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

#include "w3d/vga.hpp"

namespace w3d::render {

// One pre-expanded HUD tile (opaque RGBA, A = 255).
struct HudTile {
    const std::uint8_t* rgba = nullptr;  // w*h x 4, row-major
    int w = 0;
    int h = 0;
};

// The tile set the status bar reads (base VGAGRAPH pic indices; the SOD
// table carries the same indices in the same slots).
struct HudTiles {
    HudTile bar{};      // 86 STATUSBARPIC (320x40)
    HudTile weapon[4]{};  // 91..94 (knife, pistol, MG, chaingun)
    HudTile key_no{};   // 95 NOKEYPIC
    HudTile key_gold{};  // 96 GOLDKEYPIC
    HudTile key_silver{};  // 97 SILVERKEYPIC
    HudTile num_blank{};  // 98 N_BLANKPIC
    HudTile num[10]{};  // 99..108 N_0PIC..N_9PIC
    HudTile face[23]{};  // 109..131 (21 health frames + dead + gotgatling)
    // Message-line font (non-owning; valid while the VgaGraph lives).
    const w3d::VgaFont* message_font = nullptr;
};

// Pull the HUD tiles out of a decoded VGAGRAPH. False (and out untouched
// beyond zero-initialization) when the file lacks the base-game pics.
[[nodiscard]] bool make_hud_tiles(const w3d::VgaGraph& vg, HudTiles& out);

// The 1992 gamestate fields the bar reads (mirrors sim PlayerState +
// RunState; see frame.hpp HudDraw for the per-frame carrier).
struct HudState {
    int health = 100;  // 0..100 (0 = dead face)
    int ammo = 0;      // 0..99
    int weapon = 1;    // 0..3 (wp_*)
    int lives = 3;     // 1..9
    int score = 0;     // 0..999999+ (left-clipped at 6 digits)
    int mapon = 0;     // 0-based 1992 mapon (drawn as mapon+1)
    int keys = 0;      // bit 1 = gold, bit 2 = silver
    int faceframe = 0;  // 0..2 (1992 UpdateFace A/B/C blink)
    bool faceGatling = false;  // GOTGATLING face (chaingun pickup)
};

// Compose the status bar into out: out must hold 320*S*40*S*4 bytes; it
// is fully overwritten (the bar background covers every pixel). `S` is
// the internal render scale 1..4 (nearest-neighbor: source pixel (x,y)
// fills the S x S block at (x*S, y*S)).
void compose_status_bar(const HudTiles& tiles, const HudState& st, int S,
                        std::vector<std::uint8_t>& out);

// Overlay the message text on an already-composed bar (same S): small
// font, rows 0..9, starting at pixel x = 8. Empty text = no-op. Glyph
// pixels keep the font's own palette colors (0 = transparent, the bar
// shows through).
void compose_message(const w3d::VgaFont& font, const char* text, int S,
                     std::vector<std::uint8_t>& bar);

}  // namespace w3d::render
