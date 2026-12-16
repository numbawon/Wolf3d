// w3d app/menu.hpp — full-res 2D menu model for the modern menus (WS2).
//
// Decision 1 of the phase plan: title/pause/options menus render
// full-resolution with a clean modern layout, so this is a plain 2D draw
// description (boxes + text runs) that the renderer's menu compute pass
// (menu.comp) executes at window resolution — independent of the 320x200
// internal game frame.
//
// MenuDraw is a POD: its exact byte layout is consumed by the GLSL shader
// as a std430 SSBO. Do not reorder members or change sizes without
// updating menu.comp (and the static_asserts).
//
// Text: embedded 8x16 bitmap font (font8x16.inc) — a compact public-domain-
//style bitmap so the menu pass has no font dependency (per the phase plan;
// the VGAGRAPH fonts are 320x200-scale pixel art and stay on the in-game
// HUD).
#pragma once

#include <array>
#include <cstdint>

namespace w3d::app {

class SceneState;  // scene.hpp

inline constexpr int kMaxMenuElements = 20;
inline constexpr int kMenuTextLen = 40;  // longest episode name is 38 chars

enum MenuFlags : std::uint32_t {
    kMenuBox = 1,        // draw the item box
    kMenuSelected = 2,   // selected: box + text use the selected palette
    kMenuHovered = 4,    // mouse hover: box brightened
    kMenuAccent = 8,     // text uses the accent (gold) color
};

// One menu element (80 bytes; std430 layout in menu.comp).
struct MenuElement {
    float x, y, w, h;    // item box, logical px (drawn only with kMenuBox)
    float tx, ty;        // text origin, logical px
    float scale;         // text scale 1..4 (glyph cell = 8*scale x 16*scale)
    float len;           // text length in characters
    std::uint32_t flags;
    std::uint32_t pad;
    std::uint8_t text[kMenuTextLen];  // ASCII, NUL-padded
};
static_assert(sizeof(MenuElement) == 80);

// Palette slot indexes inside MenuDraw::palette (RGBA bytes each).
enum MenuPalette : int {
    kPalBg = 0,
    kPalItem = 1,
    kPalSel = 2,
    kPalText = 3,
    kPalTextSel = 4,
    kPalAccent = 5,
};

// One full menu frame. sizeof == 1640 (std430 SSBO size in menu.comp;
// the shader declares the same Element els[20] bound).
struct MenuDraw {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t count;
    std::uint32_t pad[1];
    MenuElement els[kMaxMenuElements];
    std::uint8_t palette[24];  // 6 x RGBA, 0..255
};
static_assert(sizeof(MenuDraw) == 1640);

// Geometry of one menu item, logical px.
struct MenuLayout {
    int x, y, w, h;
    bool operator==(const MenuLayout& o) const {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
};

// Vertical list of 420x32 boxes (the episode-list geometry), `count` of
// them (1..4), 12 px apart, horizontally centered, top offset `top` below
// the vertical center. Shared by the render pass and the mouse hit-test
// so what the cursor sees is what the cursor picks.
void layout_v_items(int w, int h, int count, int top,
                    std::array<MenuLayout, 4>& out);
// Episode-item layout for a window of (w, h): four boxes (the original
// geometry — layout_v_items with count 4, top 28).
void layout_episode_items(int w, int h,
                          std::array<MenuLayout, 4>& out);
// -1 if (mx, my) is outside every box.
[[nodiscard]] int hit_v_items(const std::array<MenuLayout, 4>& lay,
                              int count, int mx, int my);
[[nodiscard]] int hit_episode_item(const std::array<MenuLayout, 4>& lay,
                                   int mx, int my);

// Options screen (WS4): four tab labels across the top, up to 13 option
// rows below (the Controls tab carries sensitivity + the 11 rebind
// actions + reset). Row count per tab is SceneState::kOptTabRows; rows
// beyond the laid-out count stay zero-sized (never hit-tested).
struct OptionsLayout {
    MenuLayout tabs[4];
    MenuLayout rows[13];
};
// Lays out the tab row plus `rows` option rows (clamped to 13), the block
// centered so a 5-row tab isn't stranded under a 13-row skeleton.
void layout_options(int w, int h, int rows, OptionsLayout& out);
[[nodiscard]] int hit_options_tab(const OptionsLayout& lay, int mx, int my);
[[nodiscard]] int hit_options_row(const OptionsLayout& lay, int mx, int my);

// Compose the menu frame for the current scene (count = 0 for Game — the
// app renders the 3D frame instead).
void build_menu(const SceneState& s, int w, int h, MenuDraw& out);

}  // namespace w3d::app
