// w3d render/frame.hpp — CPU-side per-tick scene data for the Vulkan passes.
//
// The reference engine (vpoupet/wolfenstein, js/engine.js) renders per screen
// column: a grid DDA finds the first blocking surface (wall / door /
// pushwall), then a 64-texel vertical DDA fills the wall strip. This module
// ports the DDA and the sprite setup to the CPU in double precision (the
// reference's float64 arithmetic, same order of operations), producing:
//   - one record per column (ray distance t, wall half-height h, texture u,
//     texture index) that the wall compute pass expands to pixels;
//   - one record per renderable thing (screen rect, scale, resolved sprite
//     index, distance) that the sprite compute pass tests per pixel.
// Everything is deterministic: no time, no randomness, fixed order.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

#include "game/sim.hpp"

namespace w3d::render {

// Base internal resolution (reference setZoom(2): 320x200). WS3 (P5)
// parameterizes the raycaster by an integer scale S in 1..4: the internal
// frame is (320*S, 200*S) and the same DDA/sprite math runs over it
// (S=1 is the pixel-perfect acceptance baseline). The per-column records
// therefore number (320*S) and are stored with the S=4 capacity.
inline constexpr int kColumns = 320;
inline constexpr int kRows = 200;
inline constexpr int kMaxSprites = 256;
inline constexpr int kMaxScale = 4;

// Camera (P5.pre-WS7 bugfix #3/#4): the ORIGINAL id 1992 projection
// (WL_MAIN.C CalcProjection + WL_DEF.H), NOT the JS reference's simplified
// fov=1 (90 deg, camera at the player) camera. The focal point sits
// FOCALLENGTH (0x5700 global, 1 tile = 0x10000) BEHIND the player along
// the view axis; per-pixel ray angles come from the original pixelangle[]
// table (atan(j*VIEWGLOBAL/viewwidth/facedist) quantized to fine angles,
// 10 per degree, facedist = FOCALLENGTH + MINDIST) giving a 72 deg
// horizontal FOV. The DDA runs from the FOCAL POINT (the original's
// viewx/viewy, WL_DRAW.C WallRefresh), so its accumulated parameter t is
// the perpendicular distance from the focal point = the original's
// CalcHeight nx, and the texture hit (tx) lands on the original's wall
// point. The vertical scale is the original heightnumerator chain (scale =
// halfview*facedist/(VIEWGLOBAL/2) truncated to 'fixed' = 218,
// heightnumerator = (TILEGLOBAL*scale)>>6 = 223232), drawn through the
// scaler table's even-pixel quantization. Net effect vs the 90 deg
// reference camera: side walls wrap the frame edges ~18 deg less and
// features at distance D read 1.36*D/(D+0.34) times larger (a 7-cell far
// door: +30%). See docs/phase-5-plan.md (pre-WS7 bugfix #3/#4).
inline constexpr double kFocal = 0x5700 / 65536.0;  // FOCALLENGTH in cells
inline constexpr double kMinDistCells = 0x5800 / 65536.0;  // MINDIST (clamp)
inline constexpr std::uint32_t kHeightNumerator = (65536u * 218u) >> 6;
// Original per-pixel ray tangents. The S=1 table reproduces the id
// pixelangle[] geometry: for column i of 320, j = distance from the
// central PAIR (159/160, both 0) in columns, tan = atan(j*VIEWGLOBAL/
// viewwidth / facedist) quantized to fine angles (10 per degree) — the
// edges land on exactly 36.0 deg (72 deg FOV). For S > 1 the frame is the
// SAME 72-deg pinhole at S-times the angular resolution: even columns
// take the S=1 value exactly (bit-identical rays — the even-column
// identity), odd columns the tangent-space midpoint of their S=1
// neighbors (a pinhole image plane is linear in tan, so midpoints are
// the exact half-pixel ray angles). Signed: negative left.
// The S=1 entry of the table (the id pixelangle geometry, signed).
// Faithful to CalcProjection (WL_MAIN.C): (long)i*VIEWGLOBAL/viewwidth is
// INTEGER division, and only the final /facedist is floating point —
// the two arithmetic flavors disagree by one fine unit (0.1 deg) at
// columns 122/197, so the integer step must not be "simplified" away.
[[nodiscard]] inline double ray_tangent_base(int i) {
    const int center = 160;
    const int j = (i < center) ? center - 1 - i : i - center;
    const int tang_int = (j * 65536) / 320;  // C long division (trunc)
    const double tang = static_cast<double>(tang_int) / 44800.0;
    const double fine = std::atan(tang) * (3600.0 / (2.0 * std::numbers::pi));
    const int fine_i = static_cast<int>(std::floor(std::abs(fine)));
    const double rad =
        static_cast<double>(fine_i) * (std::numbers::pi / 1800.0);
    return i < center ? -std::tan(rad) : std::tan(rad);
}
inline const std::array<double, 320>& base_ray_tangents() {
    static const std::array<double, 320> t = [] {
        std::array<double, 320> v{};
        for (int i = 0; i < 320; ++i)
            v[i] = ray_tangent_base(i);
        return v;
    }();
    return t;
}
inline double ray_tangent(int i, int W) {
    const int s = W / 320;  // 1..4
    const auto& tb = base_ray_tangents();
    if (s == 1)
        return tb[static_cast<std::size_t>(i)];
    if (s == 2) {
        // Pinned WS3 scheme (bit-identical, pre-bugfix #5): even columns
        // exact S=1, odd columns the tangent-space midpoint.
        if ((i & 1) == 0)
            return tb[static_cast<std::size_t>(i >> 1)];
        const int j = i >> 1;
        if (j + 1 < 320)
            return 0.5 * (tb[static_cast<std::size_t>(j)] +
                          tb[static_cast<std::size_t>(j + 1)]);
        return tb[static_cast<std::size_t>(j)];
    }
    // s in {3, 4} (P5.pre-WS7 bugfix #5): column i sits at base-pixel
    // position i/s of the S=1 table — an integer position takes the S=1
    // value exactly (the 1/s-th-column identity), a fractional one the
    // tangent-space linear blend of the neighboring S=1 values (a pinhole
    // image plane is linear in tan, so the 1/s sub-pixel steps are the
    // exact sub-pixel ray angles). The pre-fix code indexed tb[i >> 1]
    // for every even i (the s == 2 index), which read PAST THE END of the
    // 320-entry table for i >= 640 at s = 3/4: the left 640 columns
    // rendered the whole 72 deg FOV at 2x density and the rest of the
    // frame cast garbage rays (UB: std::array out-of-bounds read).
    const double p = static_cast<double>(i) / static_cast<double>(s);
    const int k = static_cast<int>(std::floor(p));
    if (k + 1 >= 320)
        return tb[static_cast<std::size_t>(319)];  // edge clamp (as s == 2)
    const double fr = p - static_cast<double>(k);
    if (fr == 0.0)
        return tb[static_cast<std::size_t>(k)];
    return tb[static_cast<std::size_t>(k)] +
           fr * (tb[static_cast<std::size_t>(k + 1)] -
                 tb[static_cast<std::size_t>(k)]);
}
// Original vertical scale: the id 1992 heightnumerator chain.
// raw(d) = 223232 / (d_global >> 8) with the MINDIST clamp (CalcHeight /
// TransformTile: idiv by the HIGH WORD of nx). The DRAWN full height of a
// 1-cell wall/sprite is (raw & ~7) >> 2 px: ScalePost masks the low 3 bits
// and indexes fullscalefarcall, whose scaler i was built for height 2i
// (WL_SCALE.C BuildCompScale(i*2)) — drawn full = 4*(raw>>3), an even
// pixel count; index 0 falls back to the 2-px scaler and the max is
// clamped to kMaxScaler.
[[nodiscard]] inline std::uint64_t wall_height_raw(double d) {
    const std::uint64_t d8 =
        static_cast<std::uint64_t>(std::floor(d * 65536.0)) >> 8;
    const std::uint64_t mind8 =
        static_cast<std::uint64_t>(0x5800) >> 8;  // = 88
    const std::uint64_t dd8 = d8 < mind8 ? mind8 : d8;
    return kHeightNumerator / dd8;
}
// Original maxscale: SetupScaling(viewwidth*1.5) with viewwidth = 320
// (WL_MAIN.C:1295) -> maxscale = 320*1.5/2 - 1 = 239. The original culls
// sprites whose raw height >> 3 leaves [1, 239] (ScaleShape: !scale ||
// scale > maxscale — "too close or far away") and clamps wall heights to
// the 239 scaler (478 px full).
inline constexpr std::uint32_t kMaxScaler = 239;
// Drawn HALF height (px) of a 1-cell wall at perpendicular distance d
// (cells) from the FOCAL point, at scale S.
[[nodiscard]] inline std::uint64_t scaler_height_index(std::uint64_t idx) {
    // Original scaler-table sharing (SetupScaling, WL_SCALE.C): at
    // idx >= stepbytwo = viewheight/2 = 80 (the 1992 160-px view) three
    // indices share one scaler: the effective index is 80 + 3*((idx-80)/3)
    // (fullscalefarcall[i+1] = fullscalefarcall[i+2] = fullscalefarcall[i]).
    return idx < 80u ? idx : 80u + 3u * ((idx - 80u) / 3u);
}
[[nodiscard]] inline double wall_half_height(double d, std::uint32_t S) {
    const std::uint64_t idx = (wall_height_raw(d) & ~7u) >> 3;
    const std::uint64_t scl = idx < 1u
                                  ? 1u  // fullscalefarcall[0] = [1] (2 px)
                                  : (idx > kMaxScaler ? kMaxScaler
                                                      : scaler_height_index(idx));
    return static_cast<double>(scl) * static_cast<double>(S);
}

// M4 fog: distance (in cells, the reference's zIndex units) per fog level.
// 24 levels -> full fog at 24 * kFogStep cells. Visually equivalent to the
// original's 24-palette fog table (PLAN); the brown ramp constants live in
// the shaders (walls.comp / sprites.comp, kept identical).
inline constexpr double kFogStep = 1.25;

// M5.1 fog row table (P5.pre-WS7 bugfix #3, original camera): a floor
// point 0.5 cells below the eye, at perpendicular distance D from the
// player, projects 109.375/(D + kFocal) px below the view center — half
// the original's continuous vertical focal (218.75 px per cell at unit
// distance from the focal point, the heightnumerator chain without
// integer jitter). Solving for D gives the row table:
//   D(row) = kFogRowFocal * S / |row - mid| - kFocal.
inline constexpr double kFogRowFocal = 218.75 / 2.0;  // 109.375

// Per-column DDA result (focal-origin DDA, P5.pre-WS7 bugfix #4).
struct ColumnRecord {
    double t = 1.0;  // perpendicular ray distance from the PLAYER, in
                     // cells (fog coordinate: matches the row table and the
                     // sprite fog). = DDA parameter - kFocal (focal mode),
                     // the DDA parameter itself (player fallback).
    double h = 0.0;  // wall half-height in px = wall_half_height(t + kFocal,
                     // scale) — the original id chain at the focal distance
    double tx = 0.0;   // texture u on the wall tile, 0 <= tx < 1 (the
                       // focal-origin ray's hit point — the original's)
    std::uint32_t tex = 0;  // wall/door texture index (VSWAP wall bank)
    std::uint32_t rawh = 0;  // the chain's RAW value at the focal distance
                             // (sprite z test, original ScaleShape form)
};

// Per-thing sprite setup (original TransformTile/TransformActor +
// ScaleShape).
struct SpriteRecord {
    double x0 = 0.0;   // screen column of the sprite's left edge
    double y0 = 0.0;   // screen row of the sprite's top edge
    double s = 0.0;    // texel -> px factor = th / 64 (scan bound only)
    double dist = 0.0;  // forward distance from the player (fog only — the
                        // z test compares rawh, not distances)
    double th = 0.0;    // sprite full height in px: the original places
                        // texel column c's block at x0 + ~~(c * th / 64)
                        // left-to-right, so the shader multiplies by th and
                        // divides by 64
    std::uint32_t scale = 1;  // ceil(th / 64) (block width)
    std::uint32_t sprite = 0; // resolved VSWAP sprite index
    std::uint32_t rawh = 0;   // the chain's RAW value at the fudged focal
                              // distance (z test vs the column's rawh —
                              // original: wallheight[pixx] >= height ->
                              // obscured; the 0x2000/0x4000 fudge is baked
                              // into this height, so a thing slightly
                              // BEHIND a wall still draws there, exactly as
                              // in the original)
};

// Player pose at a point in the tick cycle.
struct Pose {
    double x = 0.5, y = 0.5, dx = 0.0, dy = -1.0;
};

// Per-tick frame state handed to the renderer.
struct Frame {
    // Grid (copied from the sim level; pushwalls rewrite plane0/plane1 and
    // the blocking flag, so these move between ticks).
    std::array<std::uint16_t, 4096> plane0{};
    std::array<std::uint16_t, 4096> plane1{};
    std::array<std::uint8_t, 4096> blocking{};
    // Per-cell door openness for door cells (90..101): 0 = closed, 1 = open.
    // Reference: timer progress while moving, else the plane2 flag.
    std::array<float, 4096> door_shift{};
    // Per-cell pushwall timer state (only m1 == 98 cells with an active
    // timer are nonzero): shift = t/64, axis = (dx, dy).
    std::array<float, 4096> wall_shift{};
    std::array<float, 4096> wall_dx{};
    std::array<float, 4096> wall_dy{};

    std::array<ColumnRecord, kColumns * kMaxScale> columns{};
    std::array<SpriteRecord, kMaxSprites> sprites{};
    int sprite_count = 0;
    // Internal render scale (WS3): the columns[] / sprite geometry above are
    // authored for (320*scale, 200*scale).
    std::uint32_t scale = 1;

    double px = 0.5, py = 0.5, pdx = 0.0, pdy = -1.0;
    std::uint32_t weapon_sprite = 416;  // weapon view sprite (416 + 5*w + frame)

    // Flash event detected this frame by diffing actor state:
    // 0 = none, 1 = yellow (treasure), 2 = white (other pickup), 3 = red
    // (shot kill). The renderer owns the Flash state machine.
    int flash_event = 0;

    // Actor snapshot for the next frame's diff (index-keyed into the sim's
    // actor list, which is fixed per level).
    struct ActorSnap {
        std::uint8_t removed = 0;
        std::uint8_t alive = 1;
        std::uint16_t sprite = 0;
    };
    std::array<ActorSnap, kMaxSprites> actor_snap{};
    int actor_snap_count = 0;

    // WS7b: the status bar + message line (render/hud.hpp). build_frame
    // fills the sim-derived fields; the app fills mapon-independent state
    // (message text, the --no-hud switch) before render_frame.
    struct HudDraw {
        int health = 100;
        int ammo = 0;
        int weapon = 1;
        int lives = 3;
        int score = 0;
        int mapon = 0;      // 0-based 1992 mapon (drawn as mapon+1)
        int keys = 0;       // bit 1 = gold, bit 2 = silver
        int faceframe = 0;  // 0..2 (1992 UpdateFace A/B/C blink)
        bool faceGatling = false;
        bool enabled = true;  // false = no bar (--no-hud; the S=1 pixel-
                              // diff baseline vs the JS reference needs it)
        std::array<char, 48> message{};  // "" = no message
    };
    HudDraw hud{};
};

// One reference-engine flash effect (game.js Flash + flashPalette).
struct Flash {
    bool active = false;
    double red = 0.0, green = 0.0, blue = 0.0;
    int timer = 0;
};

// Advance the flash one frame. `event` replaces an in-flight flash exactly
// like the reference does (a new Flash object resets the timer).
void update_flash(Flash& fl, int event);
// Effective palette for the current flash state (reference flashPalette,
// from the base gamePalette).
void effective_palette(const Flash& fl,
                       std::array<std::uint32_t, 256>& out);

// Fill `f` from one simulation state (call after each tick). The
// projection (walls and things alike) uses the post-tick pose — the
// original's ThreeDRefresh takes one view (viewx/viewy/viewsin/viewcos)
// from the current player for the whole frame. `prev_snap` is
// the previous frame's actor snapshot (all-present on the first frame); it
// drives the flash event detection. `weapon` / `weaponframe` are the sim's
// current weapon (0..3) and attackinfo animation frame (0..4, 0 = ready) —
// the weapon view sprite is 416 + 5*w + frame (weapon_view_sprite).
// `weapon_shift` is the VSWAP bank offset of the weapon frames (0 for the
// base bank; -15 for SOD, whose re-packed VSWAP holds the byte-identical
// pistol at 406..410). `scale` is the
// internal render scale (WS3, 1..4): the DDA runs (320*scale) columns and
// the wall/sprite geometry is authored in (320*scale, 200*scale) pixel
// space — at scale 1 every value is exactly the reference 320x200 one.
void build_frame(Frame& f, const game::Simulation& sim,
                 const std::array<Frame::ActorSnap, kMaxSprites>& prev_snap,
                 int prev_snap_count, int weapon, int weaponframe,
                 int weapon_shift, std::uint32_t scale = 1);

// 1992 weapon view sprite (renderings verified, scratch w3d_ref): the base
// is 416 + 5*w — knife 416, pistol 421, MG 426, chaingun 431 — with the
// attackinfo animation frame (+0..+4, 0 = ready) added. The 1992 plays the
// frame from attackinfo[weapon][attackframe] each tick (T_Attack), so the
// sprite tracks the sim's weaponstate exactly.
[[nodiscard]] std::uint32_t weapon_view_sprite(int weapon, int weaponframe);

}  // namespace w3d::render
