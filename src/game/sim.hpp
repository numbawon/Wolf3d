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
//     emits kHalt = the original's HALTSND)
//   - TryMove: the player's ±PLAYERSIZE box must be free of solid
//     (non-door) cells; closed doors and living enemies block when
//     within MINACTORDIST (1 cell) on BOTH axes (original soft-solids)
//
// WS7a: the 1992 player state machine (idsrc WL_AGENT.C / WL_STATE.C /
// WL_ACT2.C, the 1992 id release — see docs/formats.md): health/ammo/
// weapon/keys/score/lives, the 24-tick attack state machine
// (attackinfo[4][4]), the 1992 target projection (TransformActor) and
// damage tables, enemy hit points by difficulty, kill points and drops,
// the 1992 bonus dispatch (GetBonus), and the face timer (UpdateFace).
// All randomness is the 1992 US_RndT (ID_US_A.ASM table-driven PRNG)
// with a FIXED seed — the 1992 game seeded it from the system clock,
// which broke run-to-run determinism; our sim trades that one byte of
// fidelity for reproducible goldens (documented in docs/formats.md).
//
// The tick order is the 1992 PlayLoop port (pinned): MoveDoors() first
// (WL_PLAY.C:1406, before the DoActor list), then actor animations /
// death-scream exits, pushwall timers, then the 1992 player state
// (T_Player: UpdateFace, CheckWeaponChange, Cmd_Use, Cmd_Fire,
// ControlMovement; T_Attack: UpdateFace, ControlMovement, attack
// dispatch).
//
// Determinism: pure integer arithmetic in fixed order (the trig tables
// are built from the 1992 source formula with float32 angle
// accumulation), no time, no unordered containers.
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
inline constexpr std::int32_t kMinSight = 0x18000;  // MINSIGHT (1.5 cells, 16.16)
inline constexpr std::int32_t kRunSpeed = 6000;  // RUNSPEED (thrustspeed run check)
inline constexpr int kBaseMove = 35;   // PollControls BASEMOVE (walk)
inline constexpr int kRunMove = 70;    // PollControls RUNMOVE (Ctrl held)
inline constexpr int kMoveScale = 150;   // forward + strafe (MOVESCALE)
inline constexpr int kBackMoveScale = 100;  // backward (BACKMOVESCALE)
inline constexpr int kAngleScale = 20;  // ANGLESCALE = ANGLESTEP/18
inline constexpr int kAngleStep = 360;  // ANGLESTEP (full circle, degrees)
inline constexpr int kControlClamp = 100;  // |controlx|,|controly| <= 100/tic
inline constexpr std::int32_t kMaxSpeed = 0xAFFF;  // MINDIST*2-1 Thrust clamp
// Frozen reference constants (doors, animations).
inline constexpr int kDoorTicks = 64;      // door open/close duration
inline constexpr int kDoorOpenTicks = 300;  // 1992 OPENTICS: hold-open
inline constexpr int kNumAreas = 37;      // 1992 NUMAREAS (WL_DEF.H)
inline constexpr int kAreaTile = 107;     // 1992 AREATILE (plane0 marker)
inline constexpr int kAnimTicks = 8;       // sprite frames per animation step
// Drop cap: the frame buffer holds kMaxSprites (256) sprite records; the
// 1992's own MAXSTATS is 400, but beyond 256 our renderer cannot show the
// extras, so kill drops stop there (documented in docs/formats.md).
inline constexpr int kMaxActors = 256;

// 1992 player / run state (idsrc WL_AGENT.C, WL_STATE.C, WL_GAME.C,
// WL_MAIN.C).
inline constexpr int kStartHealth = 100;    // level start (WL_GAME.C)
inline constexpr int kStartAmmo = 8;        // STARTAMMO
inline constexpr int kAmmoMax = 99;         // GiveAmmo cap
inline constexpr int kLivesNew = 3;         // new game (WL_MAIN.C)
inline constexpr int kLivesMax = 9;         // GiveExtraMan cap
inline constexpr int kExtraPoints = 40000;  // EXTRAPOINTS
// 1992 weapons (wp_ enum, WL_DEF.H): keys 1..4 select these.
inline constexpr int kWpKnife = 0, kWpPistol = 1,
                     kWpMachinegun = 2, kWpChaingun = 3;
inline constexpr int kNumWeapons = 4;
// 1992 shoot projection (idsrc WL_MAIN.C CalcProjection / WL_DRAW.C
// TransformActor, at the logical 320x200 view):
//   viewx = centerx + ny*scale/nx,  scale = halfview*(FOCALLENGTH+MINDIST)/(VIEWGLOBAL/2)
//   = 160 * (0x5700+0x5800) / 32768 = 218 (integer division),
//   shootdelta = viewwidth/10 = 32,  ACTORSIZE = 0x4000, MINDIST = 0x5800.
inline constexpr std::int32_t kShootScale = 218;
inline constexpr std::int32_t kShootDelta = 32;
inline constexpr std::int32_t kActorSize = 0x4000;  // ACTORSIZE
inline constexpr std::int32_t kMindist = 0x5800;    // MINDIST (16.16)
inline constexpr std::int32_t kKnifeRange = 0x18000;  // 1.5 cells (16.16)

// Difficulty: see actors.hpp (1992 gamestate.difficulty; the config's
// 0 recruit / 1 regular / 2 hardcore selects the starthitpoints row,
// idsrc WL_ACT2.C).

// Run-wide state (persists across levels in one play session).
struct RunState {
    int lives = kLivesNew;
    int score = 0;
    int nextextra = kExtraPoints;
};

// Player state visible to the app (WS7b HUD). Mirrors the 1992
// gamestate fields the status bar reads.
struct PlayerState {
    int health = kStartHealth;
    int ammo = kStartAmmo;
    int weapon = kWpPistol;
    int bestweapon = kWpPistol;
    int chosenweapon = kWpPistol;
    int weaponframe = 0;    // 0 = ready pose, 1..4 = attack frames
    int keys = 0;           // bits: 1 = gold, 2 = silver (1992 keys mask)
    int faceframe = 0;      // 0..2 (1992 US_RndT()>>6, 3 remapped to 1)
    bool faceGatling = false;  // GOTGATLING face shown (chaingun pickup)
};

// Per-tick construction context for the 1992 state machine. The app
// carries run/player across level rebuilds (the 1992 gamestate persists
// across levels within a run; only a new game / death resets it — see
// docs/formats.md).
struct SimContext {
    RunState run{};
    PlayerState player{};  // 1992 new-game defaults on a fresh run
    Difficulty difficulty = Difficulty::kNormal;
    int map_index = 0;  // episode-local map number, 0-based (1992 mapon)
    bool sod = false;   // Spear of Destiny episode (A_DeathScream maps)
};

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
    bool shoot = false;     // fire (one-shot: key-down edge / click)
    bool shoot_held = false;  // fire button held (1992 bt_attack hold:
                              // chaingun auto-fire checks this)
    int selectweapon = -1;  // one-shot: 1992 keys 1..4 -> weapon 0..3
};

struct Score {
    int kills = 0;
    int treasures = 0;
    int secrets = 0;
};

class Simulation {
public:
    explicit Simulation(Level level);
    Simulation(Level level, const SimContext& ctx);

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
    [[nodiscard]] bool gold_key() const { return (player_.keys & 1) != 0; }
    [[nodiscard]] bool silver_key() const { return (player_.keys & 2) != 0; }
    [[nodiscard]] const Level& level() const { return level_; }
    [[nodiscard]] const Score& score() const { return score_; }
    [[nodiscard]] const RunState& run() const { return run_; }
    [[nodiscard]] const PlayerState& player() const { return player_; }
    [[nodiscard]] int weapon() const { return player_.weapon; }
    [[nodiscard]] int weaponframe() const { return player_.weaponframe; }
    [[nodiscard]] bool attack_active() const { return in_attack_; }
    [[nodiscard]] Difficulty difficulty() const { return difficulty_; }
    [[nodiscard]] bool level_completed() const { return completed_; }
    // 1992 playstate ex_died: the play loop froze (the death screen is WS8).
    [[nodiscard]] bool player_dead() const { return player_dead_; }
    [[nodiscard]] int alive_enemies() const;
    [[nodiscard]] int mapon() const { return mapon_; }  // WS7b: HUD level
                                                        // counter (0-based)
    [[nodiscard]] int active_doors() const;
    [[nodiscard]] int active_pushwalls() const {
        return static_cast<int>(wall_timers_.size());
    }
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

    // 1992 door objects (id_WL_ACT1.C doorobjlist / doorposition): the
    // state machine + slide position, exposed read-only for the renderer's
    // per-cell door shift state. Action enum (WL_DEF.H dr_*): 0 closed,
    // 1 opening, 2 open, 3 closing.
    struct Door {
        std::uint16_t x = 0, y = 0;  // door cell
        bool vertical = false;       // 1992 SpawnDoor vertical flag
        int lock = 0;                // 0 none; 1..4 = dr_lock1..4 (key bits)
        int action = 0;
        int ticcount = 0;            // dr_open hold counter (OPENTICS)
        std::uint32_t position = 0;  // slide 0..0xffff (tics<<10 per tick)
    };
    struct WallTimer {
        std::uint16_t x, y;
        int t;
        std::int16_t dx, dy;
        int steps;
    };
    [[nodiscard]] const std::vector<Door>& doors() const { return doors_; }
    // 1992 areabyplayer: area i connects to the player's area through
    // open doors (sound / sight gating). Exposed for tests.
    [[nodiscard]] bool area_by_player(int area) const {
        return area >= 0 && area < kNumAreas && areabyplayer_[area];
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
    Score score_;
    bool completed_ = false;

    // WS7a: 1992 player / run state.
    RunState run_;
    Difficulty difficulty_ = Difficulty::kNormal;
    PlayerState player_;
    int attackframe_ = 0;   // 0..3 into attackinfo[weapon]
    int attackcount_ = 0;   // ticks until the next attack step
    bool in_attack_ = false;  // 1992 s_attack state
    int facecount_ = 0;   // 1992 face timer
    int mapon_ = 0;       // 1992 mapon (episode-local, 0-based)
    bool spear_ = false;
    int rndindex_ = 0;    // 1992 US_RndT state (fixed seed: deterministic)
    // 1992 madenoise (WL_PLAY.C): true when the player fired or any actor
    // took damage this tick — cleared at the top of every tick, so the
    // player phase (which runs before the AI pass) can alert the AI in the
    // same tick. SightPlayer skips the CheckSight gate while it is set.
    bool madenoise_ = false;
    // 1992 thrustspeed (WL_AGENT.C): the raw per-tick thrust speeds the
    // player applied (ControlMovement zeroes it, Thrust accumulates).
    // T_Shoot reads it for the running-penalty hit branch (>= RUNSPEED).
    std::int32_t thrustspeed_ = 0;
    bool player_dead_ = false;  // 1992 playstate ex_died: the play loop froze

    // 1992 doors (id_WL_ACT1.C): state machine + area connectivity.
    std::vector<Door> doors_;
    std::array<std::uint8_t, kNumAreas * kNumAreas> areaconnect_{};
    std::array<bool, kNumAreas> areabyplayer_{};
    int player_area_ = 0;  // area of the player's spawn cell (plane0 marker)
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
    void emit_message(const std::string& text, double wx, double wy);
    void control_movement(const SimInput& in);
    void thrust(int angle, std::int32_t speed);
    bool try_move() const;
    void clip_move(std::int32_t xmove, std::int32_t ymove);
    void collect_cell(int cx, int cy);
    void do_activate();
    void update_actors();
    // 1992 door model (id_WL_ACT1.C): MoveDoors per tick + the
    // open/close/operate state machine and area connectivity.
    void move_doors();
    // 1992 enemy AI (WS7b): walker state machine (id_WL_ACT2.C tables +
    // WL_STATE.C movement/sight). Slice 1 = spawn dispatch + path walking;
    // slice 2 = sight (CheckSight/CheckLine/SightPlayer/FirstSighting),
    // chase, combat (T_Shoot/T_Bite/DamageActor/TakeDamage) and the
    // officer/SS/mutant/dog tables. Bosses stay static (TODO: boss AI).
    void ai_init();
    void update_ai();
    void ai_do_actor(Actor& a);
    void ai_new_state(Actor& a, int idx);
    bool ai_try_walk(Actor& a, int& door_idx);
    void ai_select_path_dir(Actor& a);
    void ai_select_chase_dir(Actor& a);
    void ai_select_dodge_dir(Actor& a);
    void ai_move_obj(Actor& a, int move);
    void ai_t_stand(Actor& a);
    void ai_t_path(Actor& a);
    void ai_t_chase(Actor& a);
    void ai_t_dog_chase(Actor& a);
    void ai_t_shoot(Actor& a);
    void ai_t_bite(Actor& a);
    void ai_run_think(Actor& a);
    bool ai_sight_player(Actor& a);
    [[nodiscard]] bool ai_check_sight(const Actor& a) const;
    [[nodiscard]] bool ai_check_line(const Actor& a) const;
    void ai_first_sighting(Actor& a);
    [[nodiscard]] int ai_door_at(int x, int y) const;
    [[nodiscard]] const Actor* ai_actor_at(int x, int y) const;
    void open_door(int i);
    void close_door(int i);
    void operate_door(int i);
    void connect_areas();
    [[nodiscard]] int area_of_cell(int x, int y) const;
    void update_wall_timers();

    // WS7a: 1992 player state machine (idsrc WL_AGENT.C / WL_STATE.C /
    // WL_ACT2.C).
    [[nodiscard]] int rnd8();
    void update_face();
    void check_weapon_change(int sel);
    void start_attack();
    void update_attack(bool fire_held);
    [[nodiscard]] const Actor* find_shoot_target(std::int32_t* out_nx,
                                                 bool check_wall) const;
    void gun_attack();
    void knife_attack();
    void damage_actor(Actor* a, int damage);
    void kill_actor(Actor* a);
    // 1992 TakeDamage (WL_AGENT.C): enemy -> player damage. gd_baby
    // (our kRecruit — the 4-tier 1992 difficulty collapses to 3 in this
    // port) quarters the points; health 0 freezes the play loop (the
    // death screen is WS8).
    void take_damage(int points);
    // 1992 A_DeathScream, in full: performs the US_RndT draws in the
    // 1992 call order (easter-egg draw on the egg maps, then the guard
    // table draw) and returns the soundname to emit.
    [[nodiscard]] int death_scream_sound(const Actor& a);
    void get_bonus(Actor& a);
    void heal_self(int points);
    void give_ammo(int n);
    void give_weapon(int weapon);
    void give_key(int key);
    void give_points(int points);
    void give_extra_man();
};

// Deterministic "walk each map" input script used by the Phase 2 acceptance
// test (movement, collision, doors, pushwalls, shooting, elevator exit).
[[nodiscard]] SimInput walk_input(std::uint32_t tick);
inline constexpr std::uint32_t kWalkTicks = 2000;

} // namespace w3d::game
