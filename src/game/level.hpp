// w3d game/level.hpp — level model on the Phase 1 map layer.
//
// Mirrors the reference engine's setupLevel (game.js): a 64x64 grid plus a
// "plane2" blocking array, a thing list, the player start, and the score
// totals. plane0/plane1 are copied (mutable: pushwalls rewrite them, exactly
// like the reference's setMap0/setMap1).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "game/actors.hpp"
#include "w3d/maps.hpp"

namespace w3d::game {

// One map thing (reference Thing/Enemy).
struct Actor {
    std::uint16_t x = 0;  // cell
    std::uint16_t y = 0;
    const ActorDef* def = nullptr;
    std::uint8_t direction = 0;  // 1992 map offset (0=E, 1=N, 2=W, 3=S)
    // 1992 state (WS7a): current hit points (set by the Simulation from
    // the difficulty table on construction; 0 for non-enemies) and the
    // item effect this instance carries (collectibles: the def's bo_
    // number; kill drops: overridden — a dropped clip2 renders as the
    // clip sprite but grants +4, the 1992 PlaceItemType model).
    int hitpoints = 0;
    Bonus bonus = Bonus::kNone;
    // state
    bool alive = true;    // enemies: false once shot
    bool removed = false; // collected things leave the list
    // animation (reference Thing.update: 8 ticks per frame)
    bool animating = false;
    std::uint16_t anim_sprites[8]{};
    std::uint8_t anim_frames = 0;
    std::uint8_t anim_frame = 0;
    std::uint8_t anim_timer = 0;
    bool anim_loop = false;
    // WS7a: ticks remaining until the death scream (1992 die1 state
    // tictime); -1 = already screamed / none pending.
    int scream_ticks = -1;
    // 1992 AI (WS7b): the plane1 value this actor spawned from (band
    // decode: stand vs patrol) and the AI state-machine fields. ax/ay are
    // the 16.16 sub-cell position (x/y stay the current cell for legacy
    // consumers); ai_tx/ai_ty are the TryWalk destination cell (the 1992
    // tilex/tiley); ai_distance is the 16.16 budget left before the next
    // tile-center snap, or -doornum-1 while waiting at a door.
    std::uint16_t spawn_value = 0;
    std::int32_t ax = 0, ay = 0;
    std::int16_t ai_tx = 0, ai_ty = 0;
    std::int32_t ai_speed = 0;   // 1992 speed units (SPDPATROL = 512)
    int ai_dir = 8;              // dirtype: 0=E 1=NE 2=N 3=NW 4=W 5=SW 6=S 7=SE, 8=nodir
    int ai_state = -1;           // walker state-table index; -1 = no AI (static)
    int ai_ticcount = 0;
    int ai_area = 0;
    int ai_distance = 0;
    std::uint16_t ai_flags = 0;  // FL_AMBUSH (1) / FL_FIRSTATTACK (2) /
                                 // FL_ATTACKMODE (4, slice 2)
    // 1992 temp2: the SightPlayer reaction-delay countdown (ticks left
    // before FirstSighting fires once the actor has reacted).
    int ai_temp2 = 0;
    // 1992 FL_VISABLE: the actor was in the previous frame's vislist (the
    // renderer's draw pass sets it; T_Shoot reads it for the dodge-adjusted
    // hit chance). Stays false until the renderer wiring lands — headless
    // runs and the test suites therefore use the not-visible hit branch.
    bool ai_visible = false;
    // current rendered sprite (main sprite or animation frame)
    std::uint16_t sprite = 0;

    [[nodiscard]] double wx() const { return x + 0.5; }  // reference centers
    [[nodiscard]] double wy() const { return y + 0.5; }  // things in cells
};

struct Level {
    std::string name;
    std::array<std::uint16_t, w3d::kMapPlaneCells> plane0{};
    std::array<std::uint16_t, w3d::kMapPlaneCells> plane1{};
    std::array<bool, w3d::kMapPlaneCells> blocking{};  // reference plane2
    std::vector<Actor> actors;
    // 1992 door spawns (plane0 90..101), WL_GAME.C mapping: even values
    // -> SpawnDoor(vertical=1, lock=(tile-90)/2), odd values ->
    // SpawnDoor(vertical=0, lock=(tile-91)/2). The Simulation turns these
    // into its door state machine.
    struct DoorSpawn {
        std::uint16_t x = 0, y = 0;
        bool vertical = false;
        int lock = 0;
    };
    std::vector<DoorSpawn> doors;
    // player start (cell center + facing)
    bool has_start = false;
    double px = 0.5, py = 0.5, pdx = 0.0, pdy = -1.0;
    // score totals, filled while building (reference setupLevel)
    int total_kills = 0;
    int total_treasures = 0;
    int total_secrets = 0;

    [[nodiscard]] std::uint16_t cell0(int x, int y) const {
        if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
            return 0;  // out of range reads as wall (reference: undefined)
        return plane0[static_cast<std::size_t>(y) * w3d::kMapSide + x];
    }
    [[nodiscard]] std::uint16_t cell1(int x, int y) const {
        if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
            return 0;
        return plane1[static_cast<std::size_t>(y) * w3d::kMapSide + x];
    }
    [[nodiscard]] bool is_blocking(int x, int y) const {
        if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
            return true;  // map bounds act as walls
        return blocking[static_cast<std::size_t>(y) * w3d::kMapSide + x];
    }
    // Out-of-range writes are silently dropped (the reference writes into a
    // JS array, where out-of-range stores are harmless no-ops).
    void set_cell0(int x, int y, std::uint16_t v) {
        if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
            return;
        plane0[static_cast<std::size_t>(y) * w3d::kMapSide + x] = v;
    }
    void set_cell1(int x, int y, std::uint16_t v) {
        if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
            return;
        plane1[static_cast<std::size_t>(y) * w3d::kMapSide + x] = v;
    }

    // Build from a decoded map (reference setupLevel loop, cell order y,x).
    static Level from_map(const w3d::Map& m);
};

} // namespace w3d::game
