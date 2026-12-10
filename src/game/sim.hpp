// w3d game/sim.hpp — headless deterministic game simulation.
//
// The player movement model is the 1992 integer-angle sim (pre-WS7
// rewrite, pinned against WOLF3D.EXE + the 1992 id source):
//   - one sim tick = one original engine frame (tics = 1), ~70 ticks/s
//   - angles are integers in degrees [0,360); turning accumulates
//     anglefrac in units of 1/20 degree (idiv truncation, C semantics)
//   - positions are 16.16 fixed point (high word = tile, 65536 subunits
//     per cell); Thrust: xmove = (speed * costable[a]) >> 16,
//     ymove = -(speed * sintable[a]) >> 16 (FixedByFrac, 1992
//     WL_DRAW.C / EXE 0xEBCF byte-verified)
//   - ClipMove: try x+y, else try x, else try y, else keep (wall hit
//     emits SfxPushwall = the original's HALTSND)
//   - TryMove: the player's ±PLAYERSIZE box must be free of solid
//     (non-door) cells; closed doors and living enemies block when
//     within MINACTORDIST (1 cell) on BOTH axes (original soft-solids)
// The tick order (actors, door timers, pushwall timers, movement,
// activate, shoot, weapon cooldown) is the reference engine's update()
// port, with the movement block replaced by ControlMovement.
//
// Determinism: pure integer arithmetic in fixed order (the trig tables
// are built from the 1992 source formula with float32 angle
// accumulation), no randomness, no time, no unordered containers.
// tick_line() is the golden-fixture output.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "game/level.hpp"

namespace w3d::game {

// 1992 constants (WOLF3D.EXE + 1992 WL_DEF.H).
inline constexpr int kTileShift = 16;              // TILESHIFT
inline constexpr std::int32_t kTileGlobal = 1 << 16;  // TILEGLOBAL (65536)
inline constexpr std::int32_t kPlayerSize = 0x5800;  // PLAYERSIZE = MINDIST
inline constexpr std::int32_t kMinActorDist = 0x10000;  // MINACTORDIST (1 cell)
inline constexpr int kBaseMove = 35;   // PollControls BASEMOVE (walk)
inline constexpr int kRunMove = 70;    // PollControls RUNMOVE (Ctrl held)
inline constexpr int kMoveScale = 150;   // forward + strafe (MOVESCALE)
inline constexpr int kBackMoveScale = 100;  // backward (BACKMOVESCALE)
inline constexpr int kAngleScale = 20;  // ANGLESCALE = ANGLESTEP/18
inline constexpr int kAngleStep = 360;  // ANGLESTEP (full circle, degrees)
inline constexpr int kControlClamp = 100;  // |controlx|,|controly| <= 100/tic
inline constexpr std::int32_t kMaxSpeed = 0xAFFF;  // MINDIST*2-1 Thrust clamp
// Frozen reference constants (doors, animations, weapon, shooting).
inline constexpr int kDoorTicks = 64;      // door open/close duration
inline constexpr int kAnimTicks = 8;       // sprite frames per animation step
inline constexpr int kWeaponCooldown = 24; // 4 weapon frames x 6 ticks
inline constexpr double kShotSpread = 0.3; // |ry| limit for a hit

// Per-tick player input (1992 PollControls + our keymap superset).
struct SimInput {
    bool forward = false;
    bool backward = false;
    bool strafe_left = false;   // dedicated keys (q) — original: strafe button + left
    bool strafe_right = false;  // dedicated keys (d) — original: strafe button + right
    bool turn_left = false;
    bool turn_right = false;
    bool run = false;           // Ctrl held (1992 bt_run): doubles the move scale
    // Relative-mouse turn contribution (1992: controlx +=
    // mousexmove*10/(13-mouseadjustment)); + = turn right. Added to the
    // keyboard controlx before the ±100 clamp.
    std::int16_t mouse_turn = 0;
    bool activate = false;  // use: open/close door, push wall, exit elevator
    bool shoot = false;     // fire
};

struct Score {
    int kills = 0;
    int treasures = 0;
    int secrets = 0;
};

class Simulation {
public:
    explicit Simulation(Level level);

    // Advance one tick. No-ops (player frozen) once level_completed().
    void tick(const SimInput& in);

    // Player state: 16.16 fixed point (cells) and the 1992 integer angle.
    [[nodiscard]] double x() const { return px_ / static_cast<double>(kTileGlobal); }
    [[nodiscard]] double y() const { return py_ / static_cast<double>(kTileGlobal); }
    // Facing (unit vector), derived from the integer angle: the 1992
    // direction at angle a is (cos a, -sin a) in cell coordinates.
    [[nodiscard]] double dx() const;
    [[nodiscard]] double dy() const;
    // 1992 view angle in degrees, [0,360) (0 = east, 90 = north, y is
    // screen-down). Exposed for pose goldens and the WS7 HUD.
    [[nodiscard]] int angle() const { return angle_; }
    [[nodiscard]] int angle_frac() const { return anglefrac_; }
    [[nodiscard]] bool gold_key() const { return gold_; }
    [[nodiscard]] bool silver_key() const { return silver_; }
    [[nodiscard]] const Level& level() const { return level_; }
    [[nodiscard]] const Score& score() const { return score_; }
    [[nodiscard]] bool level_completed() const { return completed_; }
    [[nodiscard]] int alive_enemies() const;
    [[nodiscard]] int active_doors() const { return static_cast<int>(door_timers_.size()); }
    [[nodiscard]] int active_pushwalls() const {
        return static_cast<int>(wall_timers_.size());
    }
    [[nodiscard]] int weapon_cooldown() const { return weapon_ticks_; }
    [[nodiscard]] int thing_count() const;  // not-yet-removed actors

    // ---- Audio/sim events (WS5) ----
    // One discrete event emitted by the sim during a tick. The app reads
    // these each frame and maps them to mixer voices / music / messages.
    struct Event {
        enum Type { None, SfxWeapon, SfxDoor, SfxPickup, SfxEnemyDie,
                    SfxPlayerDie, SfxPushwall, SfxLevelExit, Message, Rumble,
                    SfxSound };
        Type type = None;
        // SfxSound: the 1992 soundname (game/sndnames.hpp). The legacy
        // Sfx* types index the app's bridge table instead (retired by WS7a).
        int sfxIndex = -1;
        double wx = 0.0, wy = 0.0;
        // Message text.
        std::string text;
        // Rumble: strength (0..1) and duration (ms).
        float rumbleStrength = 0.0f;
        int rumbleMs = 0;
        // Level exit: next level index.
        int nextLevel = -1;
    };

    // Events emitted during the most recent tick. Call clearEvents() after
    // consuming them.
    [[nodiscard]] const std::vector<Event>& events() const { return events_; }
    void clearEvents() { events_.clear(); }

    // Door / pushwall timers (reference doorTimers / wallTimers), exposed
    // read-only for the renderer's per-cell door/pushwall shift state.
    struct DoorTimer {
        std::uint16_t x, y;
        int t;
        bool was_blocking;  // reference "opening"
    };
    struct WallTimer {
        std::uint16_t x, y;
        int t;
        std::int16_t dx, dy;
        int steps;
    };
    [[nodiscard]] const std::vector<DoorTimer>& doors() const {
        return door_timers_;
    }
    [[nodiscard]] const std::vector<WallTimer>& pushwalls() const {
        return wall_timers_;
    }

    // Fixed-format deterministic tick output (golden fixture line).
    [[nodiscard]] std::string tick_line() const;

    // LOS raycast: distance in cells to the first blocking surface from
    // (x, y) in unit direction (dx, dy). Blocks on plane2 cells and map
    // bounds. (Reference zIndex[center] equivalent for all killable
    // cases — see docs/formats.md, "simulation simplifications".)
    [[nodiscard]] double ray_distance(double x, double y, double dx, double dy) const;

private:
    // 1992 sin table: 360 sign-magnitude entries (bit 31 = sign, magnitude
    // in the low 16 bits), built from the 1992 source formula: for
    // i = 0..90, value = (fixed)(65536.0 * sin(angle)) with a float32
    // angle accumulated by anglestep = f32(PI/2/90) (idsrc/WL_MAIN.C
    // BuildTables; the 90-degree entry lands on 65535 — the float32 angle
    // never reaches exactly PI/2). costable aliases sintable+90.
    struct TrigTables {
        std::array<std::int32_t, kAngleStep> sin{};
        TrigTables();
        [[nodiscard]] std::int32_t cost(int a) const {
            return sin[(a + kAngleStep / 4) % kAngleStep];
        }
    };

    Level level_;
    std::int32_t px_ = 0, py_ = 0;  // 16.16: high word = tile
    int angle_ = 0;     // 1992 view angle [0,360)
    int anglefrac_ = 0; // turn remainder, units of 1/20 degree
    bool gold_ = false, silver_ = false;
    Score score_;
    bool completed_ = false;
    int weapon_ticks_ = 0;  // 0 = ready to fire

    std::vector<DoorTimer> door_timers_;
    std::vector<WallTimer> wall_timers_;
    std::uint64_t tick_count_ = 0;

    // WS5: events emitted during the most recent tick.
    std::vector<Event> events_;

    TrigTables trig_;
    // Door cells (plane0 90..101): excluded from the solid-box test (in
    // the 1992 binary a door is an actor, not a static) and tested with
    // the MINACTORDIST rule while closed.
    std::array<bool, w3d::kMapPlaneCells> door_cell_{};

    void emit(Event::Type type, int sfxIndex, double wx, double wy);
    void control_movement(const SimInput& in);
    void thrust(int angle, std::int32_t speed);
    bool try_move() const;
    void clip_move(std::int32_t xmove, std::int32_t ymove);
    void collect_cell(int cx, int cy);
    void do_activate();
    void do_shoot();
    void update_actors();
    void update_door_timers();
    void update_wall_timers();
};

// Deterministic "walk each map" input script used by the Phase 2 acceptance
// test (movement, collision, doors, pushwalls, shooting, elevator exit).
[[nodiscard]] SimInput walk_input(std::uint32_t tick);
inline constexpr std::uint32_t kWalkTicks = 2000;

} // namespace w3d::game
