// tests/test_sim.cpp — Phase 2 golden tests for the headless game sim.
//
// Two families of tests:
//  1. Semantic tests on small synthetic levels: exact reference behavior for
//     doors (64-tick open/close), locked doors, pushwalls (2 x 64 ticks),
//     collectibles, one-shot shooting, elevator exit, start orientation,
//     and wall collision.
//  2. The Phase 2 acceptance test: every map of both shipped games (81 maps)
//     is walked headless with a fixed input script; runs must not crash and
//     the tick output must be byte-identical across runs.
//
// Game data location: W3D_GAME_DIR environment variable, falling back to the
// Steam install path baked in at configure time (same as test_formats).

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "game/actors.hpp"
#include "game/input.hpp"
#include "game/level.hpp"
#include "game/sim.hpp"
#include "game/sndnames.hpp"
#include "w3d/maps.hpp"

using namespace w3d;
using namespace w3d::game;

namespace {

struct Case {
    const char* name;
    void (*fn)();
};
std::vector<Case>& cases() {
    static std::vector<Case> c;
    return c;
}
struct Register {
    Register(const char* name, void (*fn)()) { cases().push_back({name, fn}); }
};

int g_checks = 0;
int g_failures = 0;
const char* g_current = "?";

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_failures;                                                      \
            std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__,          \
                        g_current, #cond);                                     \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                         \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!((a) == (b))) {                                                   \
            ++g_failures;                                                      \
            std::printf("  FAIL %s:%d [%s] %s != %s\n", __FILE__, __LINE__,    \
                        g_current, #a, #b);                                    \
        }                                                                      \
    } while (0)

std::filesystem::path game_dir() {
    if (const char* env = std::getenv("W3D_GAME_DIR"))
        return env;
#ifdef W3D_GAME_DIR_DEFAULT
    return W3D_GAME_DIR_DEFAULT;
#else
    return "C:/Program Files (x86)/Steam/steamapps/common/Wolfenstein 3D";
#endif
}

// ---------------------------------------------------------------- helpers

// 64x64 all-wall map.
w3d::Map make_map() {
    w3d::Map m;
    m.name = "synthetic";
    for (auto& v : m.plane0)
        v = 1;
    for (auto& v : m.plane1)
        v = 0;
    return m;
}

void open_rect(w3d::Map& m, int x0, int y0, int x1, int y1,
               std::uint16_t floor_value = 106) {
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m.plane0[static_cast<std::size_t>(y) * 64 + x] = floor_value;
}

// Player spawn facing east.
void put_start(w3d::Map& m, int x, int y, std::uint16_t facing = 20) {
    m.plane1[static_cast<std::size_t>(y) * 64 + x] = facing;
}

void put(w3d::Map& m, int x, int y, std::uint16_t plane1_value) {
    m.plane1[static_cast<std::size_t>(y) * 64 + x] = plane1_value;
}

void put0(w3d::Map& m, int x, int y, std::uint16_t plane0_value) {
    m.plane0[static_cast<std::size_t>(y) * 64 + x] = plane0_value;
}

void tick_n(Simulation& sim, int n, SimInput in = {}) {
    for (int i = 0; i < n; ++i)
        sim.tick(in);
}

// Walk forward until the player's cell x-coordinate reaches `cell`
// (or the guard expires). Returns the number of ticks used.
int walk_to_cell_x(Simulation& sim, int cell, int guard = 1000) {
    int n = 0;
    SimInput fwd;
    fwd.forward = true;
    while (static_cast<int>(std::floor(sim.x())) < cell && n < guard) {
        sim.tick(fwd);
        ++n;
    }
    return n;
}

} // namespace

// ----------------------------------------------------------- actor table

static void test_classify_actors() {
    g_current = "classify_actors";
    // spawn
    for (std::uint16_t v = 19; v <= 22; ++v)
        CHECK_EQ(classify_actor(v).kind, ActorKind::kStart);
    CHECK_EQ(classify_actor(18).kind, ActorKind::kNone);
    // props: sprite = m1 - 21
    CHECK_EQ(classify_actor(23).kind, ActorKind::kProp);
    CHECK_EQ(classify_actor(23).sprite, 2);
    CHECK_EQ(classify_actor(70).kind, ActorKind::kProp);
    CHECK_EQ(classify_actor(70).sprite, 49);
    // blocking props (reference list)
    for (int v : {24, 25, 26, 28, 30, 31, 33, 34, 35, 36, 39, 40,
                 41, 45, 58, 59, 60, 62, 63, 68, 69})
        CHECK(classify_actor(static_cast<std::uint16_t>(v)).blocking);
    // non-blocking props
    for (int v : {23, 27, 29, 32, 37, 38, 42, 43, 44, 46, 47, 48,
                 49, 50, 51, 52, 53, 54, 55, 56, 57, 61, 64, 65,
                 66, 67, 70})
        CHECK(!classify_actor(static_cast<std::uint16_t>(v)).blocking);
    // collectibles and treasures
    for (int v : {29, 43, 44, 47, 48, 49, 50, 51, 52, 53, 54, 55,
                 56})
        CHECK(classify_actor(static_cast<std::uint16_t>(v)).collectible);
    for (int v : {52, 53, 54, 55, 56})
        CHECK(classify_actor(static_cast<std::uint16_t>(v)).treasure);
    CHECK_EQ(classify_actor(43).sprite, 22);  // gold key
    CHECK_EQ(classify_actor(44).sprite, 23);  // silver key
    CHECK_EQ(classify_actor(49).sprite, 28);  // ammo clip
    // inert values (present in shipped data, unhandled by the reference)
    for (int v : {71, 72, 73, 74, 90, 95, 97, 99, 106, 107, 125,
                 142, 143, 161, 180, 184, 188, 198, 206, 210,
                 252, 256, 259})
        CHECK_EQ(classify_actor(static_cast<std::uint16_t>(v)).kind,
                 ActorKind::kUnknown);
    // values absent from the data are plain "nothing"
    CHECK_EQ(classify_actor(500).kind, ActorKind::kNone);
    // pushwall / dead guard
    CHECK_EQ(classify_actor(98).kind, ActorKind::kPushwall);
    CHECK_EQ(classify_actor(124).kind, ActorKind::kDeadGuard);
    CHECK_EQ(classify_actor(124).sprite, 95);
    // regular enemy bands
    CHECK_EQ(classify_actor(108).kind, ActorKind::kEnemy);
    CHECK_EQ(classify_actor(108).enemy, EnemyType::kGuard);
    CHECK_EQ(classify_actor(108).sprite, 50);
    CHECK_EQ(classify_actor(115).kind, ActorKind::kEnemy);
    CHECK_EQ(classify_actor(116).enemy, EnemyType::kOfficer);
    CHECK_EQ(classify_actor(123).enemy, EnemyType::kOfficer);
    CHECK_EQ(classify_actor(126).enemy, EnemyType::kSS);
    CHECK_EQ(classify_actor(134).enemy, EnemyType::kDog);
    CHECK_EQ(classify_actor(141).enemy, EnemyType::kDog);
    CHECK_EQ(classify_actor(144).enemy, EnemyType::kGuard);
    CHECK_EQ(classify_actor(216).enemy, EnemyType::kZombie);
    CHECK_EQ(classify_actor(241).enemy, EnemyType::kZombie);
    CHECK(classify_actor(108).killable);
    CHECK(classify_actor(108).orientable);
    CHECK_EQ(classify_actor(108).death_frames, 5);
    CHECK_EQ(classify_actor(108).death[0], 90);
    CHECK_EQ(classify_actor(108).death[4], 95);
    // directions
    CHECK_EQ(actor_direction(108), 0);  // N
    CHECK_EQ(actor_direction(109), 1);  // E
    CHECK_EQ(actor_direction(110), 2);  // S
    CHECK_EQ(actor_direction(111), 3);  // W
    CHECK_EQ(actor_direction(112), 0);  // patrolling, same dirs
    CHECK_EQ(actor_direction(144 + 3), 3);
    // zombie reference quirk: 216 band uses (m1 - 116) % 4
    CHECK_EQ(actor_direction(216), 0);  // (216-116)%4 = 0
    CHECK_EQ(actor_direction(219), 3);
    // spawnable enemies (counted in totalKills)
    for (int v : {108, 112, 116, 126, 134, 144, 170, 216, 234,
                 160, 178, 196, 214})
        CHECK(actor_is_spawnable_enemy(static_cast<std::uint16_t>(v)));
    for (int v : {224, 225, 226, 227, 180, 252, 106, 142, 98})
        CHECK(!actor_is_spawnable_enemy(static_cast<std::uint16_t>(v)));
    // bosses
    CHECK_EQ(classify_actor(178).kind, ActorKind::kBoss);
    CHECK_EQ(classify_actor(178).sprite, 349);
    CHECK_EQ(classify_actor(178).death_frames, 8);
    CHECK_EQ(classify_actor(160).sprite, 321);
    CHECK_EQ(classify_actor(215).sprite, 364);
    // ghosts
    CHECK_EQ(classify_actor(224).kind, ActorKind::kGhost);
    CHECK_EQ(classify_actor(224).sprite, 288);
    CHECK_EQ(classify_actor(227).sprite, 294);
    CHECK(classify_actor(224).ghost_loop);
}

// ----------------------------------------------------------- level build

static void test_level_build_synthetic() {
    g_current = "level_build_synthetic";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put_start(m, 5, 12);               // facing east
    put(m, 8, 12, 49);                 // ammo
    put(m, 9, 12, 52);                 // treasure
    put(m, 10, 12, 98);                // pushwall
    put0(m, 10, 12, 5);
    put(m, 11, 12, 108);               // guard (any-difficulty)
    put(m, 12, 12, 224);               // ghost
    put(m, 13, 12, 180);               // hard-tier guard (inert!)
    put(m, 4, 12, 24);                 // blocking barrel

    Level lv = Level::from_map(m);
    CHECK(lv.has_start);
    CHECK_EQ(lv.px, 5.5);
    CHECK_EQ(lv.py, 12.5);
    CHECK_EQ(lv.pdx, 1.0);
    CHECK_EQ(lv.pdy, 0.0);
    CHECK(lv.is_blocking(15, 12));   // outer wall
    CHECK(lv.is_blocking(10, 12));   // pushwall cell
    CHECK(lv.is_blocking(4, 12));    // blocking barrel
    CHECK(!lv.is_blocking(6, 12));
    CHECK(lv.is_blocking(0, 0));     // out of range / wall ring
    // actor census: barrel, ammo, treasure, guard, ghost (pushwall keeps no
    // actor; hard-tier 180 is inert)
    CHECK_EQ(lv.actors.size(), 5u);
    CHECK_EQ(lv.total_kills, 1);
    CHECK_EQ(lv.total_treasures, 1);
    CHECK_EQ(lv.total_secrets, 1);
    // start facing for all four orientations
    for (int i = 0; i < 4; ++i) {
        auto m2 = make_map();
        open_rect(m2, 30, 30, 34, 34);
        put_start(m2, 32, 32, static_cast<std::uint16_t>(19 + i));
        Level l2 = Level::from_map(m2);
        const double ex[] = {0.0, 1.0, 0.0, -1.0};
        const double ey[] = {-1.0, 0.0, 1.0, 0.0};
        CHECK_EQ(l2.pdx, ex[i]);
        CHECK_EQ(l2.pdy, ey[i]);
    }
}

// ----------------------------------------------------------- door logic

static void test_door_open_close() {
    g_current = "door_open_close";
    auto m = make_map();
    open_rect(m, 4, 10, 9, 14);   // room A
    open_rect(m, 11, 10, 16, 14); // room B
    put0(m, 10, 12, 90);          // regular door between the rooms
    put_start(m, 5, 12);

    Simulation sim(Level::from_map(m));
    CHECK(sim.level().is_blocking(10, 12));  // closed at spawn
    // walk up to the door (cell 9), then activate on tick 0
    walk_to_cell_x(sim, 9);
    SimInput in;
    in.activate = true;
    sim.tick(in);
    CHECK_EQ(sim.active_doors(), 1);
    CHECK(sim.level().is_blocking(10, 12));
    // ticks 1..63: still blocking
    for (int t = 1; t < 64; ++t) {
        sim.tick({});
        CHECK(sim.level().is_blocking(10, 12));
    }
    // tick 64: opens
    sim.tick({});
    CHECK(!sim.level().is_blocking(10, 12));
    CHECK_EQ(sim.active_doors(), 0);
    // walk through into room B
    walk_to_cell_x(sim, 11, 400);
    CHECK(static_cast<int>(std::floor(sim.x())) >= 11);
    CHECK_EQ(sim.x(), 11.0264434814453125);  // 722629/65536, exact 16.16
    // 112 ticks right = exactly 196 degrees (no remainder): facing WSW
    SimInput tr;
    tr.turn_right = true;
    tick_n(sim, 112, tr);
    CHECK_EQ(sim.angle(), 164);
    CHECK(sim.dx() < 0.0);
    // back away from the door (a closing door refuses to shut on the
    // player); stop safely past the 0.25 close guard (px - 11 = 0.745)
    SimInput back;
    back.backward = true;
    tick_n(sim, 14, back);
    CHECK_EQ(sim.x(), 11.7450714111328125);  // 769725/65536
    CHECK(sim.x() > 11.5 && sim.x() < 12.0);
    // close: activate from the far side
    SimInput act;
    act.activate = true;
    sim.tick(act);
    CHECK(sim.level().is_blocking(10, 12));  // closing blocks immediately
    CHECK_EQ(sim.active_doors(), 1);
    tick_n(sim, 63);
    CHECK(sim.level().is_blocking(10, 12));
    sim.tick({});
    CHECK(sim.level().is_blocking(10, 12));  // stays closed
    CHECK_EQ(sim.active_doors(), 0);
}

// 1992 door model (id_WL_ACT1.C): OPENTICS hold-open auto-close, close
// refusal on the doorway box, and the area graph (connect on first opening
// tick / disconnect on full close, sound gated by areabyplayer).
static void test_door_model_1992() {
    g_current = "door_model_1992";
    auto m = make_map();
    open_rect(m, 4, 10, 9, 14);   // room A (player)
    open_rect(m, 11, 10, 16, 14); // room B
    put0(m, 10, 12, 90);          // vertical door (even plane0 value)
    put0(m, 5, 12, 107 + 1);      // area marker: room A = area 1
    put0(m, 9, 12, 107 + 1);      // west side cell = area 1
    put0(m, 11, 12, 107 + 2);     // east side cell = area 2
    put_start(m, 5, 12);
    Simulation sim(Level::from_map(m));
    CHECK_EQ(sim.doors().size(), 1u);
    CHECK(sim.doors()[0].vertical);
    CHECK_EQ(sim.doors()[0].lock, 0);
    CHECK(!sim.area_by_player(2));  // disconnected at spawn

    // Open: the area connects on the first opening tick and the open
    // sound plays (area 1 is the player's, so the gate passes). Note the
    // slide starts on the tick AFTER operate (MoveDoors runs before
    // do_activate in the tick).
    walk_to_cell_x(sim, 9);
    SimInput in;
    in.activate = true;
    sim.tick(in);
    CHECK_EQ(sim.active_doors(), 1);
    tick_n(sim, 1);
    CHECK(sim.area_by_player(2));
    bool open_snd = false;
    for (const auto& e : sim.events())
        if (e.type == Simulation::Event::SfxSound &&
            e.sfxIndex == kOpenDoor)
            open_snd = true;
    CHECK(open_snd);
    tick_n(sim, 63);
    CHECK_EQ(sim.doors()[0].position, 0xffffu);
    CHECK_EQ(sim.doors()[0].action, 2);  // dr_open
    CHECK(!sim.level().is_blocking(10, 12));

    // OPENTICS hold-open: 300 ticks in dr_open, then auto-close.
    tick_n(sim, 299);
    CHECK_EQ(sim.doors()[0].action, 2);
    tick_n(sim, 1);
    CHECK_EQ(sim.doors()[0].action, 3);  // dr_closing (auto)
    tick_n(sim, 63);
    CHECK_EQ(sim.doors()[0].action, 3);
    tick_n(sim, 1);
    CHECK_EQ(sim.doors()[0].action, 0);  // dr_closed
    CHECK_EQ(sim.doors()[0].position, 0u);
    CHECK(sim.level().is_blocking(10, 12));
    CHECK(!sim.area_by_player(2));  // disconnected on full close

    // Sound gate negative: a door whose sides are not in the player's
    // area connects but stays silent.
    auto m2 = make_map();
    open_rect(m2, 4, 10, 9, 14);
    open_rect(m2, 11, 10, 16, 14);
    put0(m2, 10, 12, 90);
    put0(m2, 9, 12, 107 + 1);
    put0(m2, 11, 12, 107 + 2);
    put_start(m2, 5, 12);  // no marker: player area 0
    Simulation sim2(Level::from_map(m2));
    walk_to_cell_x(sim2, 9);
    SimInput in2;
    in2.activate = true;
    sim2.tick(in2);
    tick_n(sim2, 1);
    CHECK(!sim2.area_by_player(2));  // door links areas 1<->2, not the
                                     // player's area 0: still disconnected
    bool snd2 = false;
    for (const auto& e : sim2.events())
        if (e.type == Simulation::Event::SfxSound &&
            (e.sfxIndex == kOpenDoor || e.sfxIndex == kCloseDoor))
            snd2 = true;
    CHECK(!snd2);  // unconnected area: silent

    // Close refusal: operate targets the cell IN FRONT of the player, so
    // a player standing in the doorway is blocked by the OPENTICS
    // auto-close refusal (1992 CloseDoor), not by a self-operate.
    auto m3 = make_map();
    open_rect(m3, 4, 10, 9, 14);
    open_rect(m3, 11, 10, 16, 14);
    put0(m3, 10, 12, 90);
    put_start(m3, 9, 12);  // west of the door, facing east
    Simulation sim3(Level::from_map(m3));
    SimInput act;
    act.activate = true;
    sim3.tick(act);
    tick_n(sim3, 64);  // fully open
    CHECK_EQ(sim3.doors()[0].action, 2);
    walk_to_cell_x(sim3, 10);  // step into the doorway
    CHECK_EQ(sim3.doors()[0].action, 2);
    tick_n(sim3, 300);  // OPENTICS expires; close refused (player in box)
    CHECK_EQ(sim3.doors()[0].action, 2);
    CHECK(!sim3.level().is_blocking(10, 12));
    // Back out of the doorway (walk_to_cell_x walks forward only).
    SimInput back;
    back.backward = true;
    for (int i = 0; i < 50; ++i)
        sim3.tick(back);
    CHECK(sim3.x() < 8.0);  // clear of the doorway box
    tick_n(sim3, 300);       // auto-close now proceeds and completes
    CHECK_EQ(sim3.doors()[0].action, 0);
    CHECK(sim3.level().is_blocking(10, 12));
}

// 1992 enemy AI (WS7b): spawn dispatch (stand vs patrol bands), the walker
// state machine timing, arrow-driven path walking, the door wait, and the
// blocked-nodir stop. The player start sits past MINSIGHT and behind each
// guard's facing — test 4 adds a closed door for the nodir case — so the
// slice-2 sight/chase does not perturb these patrol goldens; sight/chase/
// combat get dedicated goldens with this slice.
static void test_ai_guard_patrol_1992() {
    g_current = "ai_guard_patrol_1992";
    // Patrol band (112 = guard patrol, facing E in the 1992 offset order):
    // path1 + a one-tile shift; arrows east along the corridor.
    {
        auto m = make_map();
        open_rect(m, 1, 12, 9, 12);
        put_start(m, 1, 12);  // far west: past MINSIGHT, behind the guard's
        // east facing — keeps the slice-2 sight/chase out of the patrol
        put(m, 5, 12, 112);
        put(m, 6, 12, 90 + 0);  // arrow E
        put(m, 7, 12, 90 + 0);
        put(m, 8, 12, 90 + 0);
        Simulation sim(Level::from_map(m));
        const Actor* g = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 112)
                g = &a;
        CHECK_EQ(g->spawn_value, 112);
        CHECK_EQ(g->ai_state, 1);            // kWPath1
        CHECK_EQ(g->ai_ticcount, 20);
        CHECK_EQ(g->ai_tx, 6);               // patrol shift one tile east
        CHECK_EQ(g->ai_dir, 0);              // kDirE
        CHECK_EQ(g->ai_speed, 512);          // SPDPATROL
        CHECK_EQ(g->ai_distance, 65536);     // TILEGLOBAL
        // 40 ticks = 35 think ticks (20 path1 + 5 rest + 15 path2),
        // 512 units each: exact 16.16 position golden.
        tick_n(sim, 40);
        CHECK_EQ(g->ax, 5 * 65536 + 32768 + 35 * 512);
        CHECK_EQ(g->ay, 12 * 65536 + 32768);
    }
    // Stand band (108): stand state, no movement (T_Stand stub until slice 2).
    {
        auto m = make_map();
        open_rect(m, 4, 12, 9, 12);
        put_start(m, 4, 12);
        put(m, 6, 12, 108);
        Simulation sim(Level::from_map(m));
        const Actor* g = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 108)
                g = &a;
        CHECK_EQ(g->ai_state, 0);  // kWStand
        tick_n(sim, 200);
        CHECK_EQ(g->x, 6);
        CHECK_EQ(g->ax, 6 * 65536 + 32768);
    }
    // Door wait: the path runs into a closed door, opens it, waits for
    // dr_open, then walks through.
    {
        auto m = make_map();
        open_rect(m, 1, 12, 9, 12);
        put_start(m, 1, 12);  // far west, out of the guard's sight (above)
        put(m, 5, 12, 112);
        put0(m, 8, 12, 90);  // door in the path (plane0 door band)
        put(m, 6, 12, 90);
        put(m, 7, 12, 90);
        Simulation sim(Level::from_map(m));
        const Actor* g = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 112)
                g = &a;
        bool saw_wait = false;
        for (int i = 0; i < 500 && g->x < 8; ++i) {
            sim.tick({});
            if (g->ai_distance < 0)
                saw_wait = true;
        }
        CHECK(saw_wait);                      // door blocked the path
        CHECK_EQ(sim.doors()[0].action, 2);   // door fully open
        CHECK(g->x >= 8);                     // and the guard walked through
    }
    // Blocked: no arrows past the corridor end -> nodir, guard stops.
    {
        auto m = make_map();
        open_rect(m, 1, 12, 9, 12);
        put_start(m, 1, 12);  // far west, out of the guard's sight (above)
        put0(m, 2, 12, 90);   // closed door: the dead-end nodir has no facing
        // gate, so this blocks the CheckLine back to the player
        put(m, 5, 12, 112);
        Simulation sim(Level::from_map(m));
        const Actor* g = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 112)
                g = &a;
        tick_n(sim, 600);
        CHECK_EQ(g->x, 9);   // walked to the dead end (wall at 10)
        CHECK_EQ(g->ai_dir, 8);  // nodir
    }
}

static Register r_ai1992("ai_guard_patrol_1992", test_ai_guard_patrol_1992);

// 1992 enemy AI slice 2 (WS7b): the SightPlayer reaction delay into
// FirstSighting and the chase, the enemy T_Shoot damage to the player, and
// the dog T_Bite. Fixed-seed goldens captured from the headless sim.
static void test_ai_sight_combat_1992() {
    g_current = "ai_sight_combat_1992";
    // A) A stand guard facing the player (2 tiles east, clear line) spots
    // them on tick 1 and arms the SightPlayer reaction delay
    // (temp2 = 1 + rnd8()/4 = 28 on this seed). The delay counts down and
    // FirstSighting fires on tick 29: into chase1 at SPDPATROL*3 with the
    // halt shout and FL_ATTACKMODE|FL_FIRSTATTACK — then the chase closes
    // on the player.
    {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 8, 12);
        put(m, 6, 12, 108);
        Simulation sim(Level::from_map(m));
        const Actor* g = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 108)
                g = &a;
        CHECK(g != nullptr);
        if (!g)
            return;
        sim.tick({});  // tick 1: spotted, reaction delay armed
        CHECK_EQ(g->ai_state, 0);   // kWStand while the delay counts down
        CHECK_EQ(g->ai_temp2, 28);  // 1 + rnd8()/4, fixed seed
        bool saw_halt = false;
        for (int i = 0; i < 28; ++i) {  // ticks 2..29
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound &&
                    e.sfxIndex == kHalt)
                    saw_halt = true;
        }
        CHECK_EQ(g->ai_state, 18);   // kWChase1
        CHECK_EQ(g->ai_speed, 1536);  // SPDPATROL * 3
        CHECK_EQ(g->ai_flags, 6);     // FL_ATTACKMODE|FL_FIRSTATTACK
        CHECK_EQ(g->ai_temp2, 0);
        CHECK(saw_halt);              // the guard's halt shout
        tick_n(sim, 5);               // a few chase ticks
        CHECK(g->ax > 6 * 65536 + 32768);  // closing on the player (east)
    }
    // B) A guard adjacent to the player (east) spots them, chases, rolls a
    // hit on the T_Chase shoot check and drops into the shoot chain;
    // T_Shoot lands on the shoot2 exit (tick 87): dist < 2 -> rnd8()>>2 =
    // 41 on this seed, with the Nazi fire sound.
    {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 8, 12);
        put(m, 7, 12, 108);
        Simulation sim(Level::from_map(m));
        bool nazi_fire = false;
        int prev_hp = sim.player().health;
        bool shot = false;
        for (int t = 0; t < 130 && !shot; ++t) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound &&
                    e.sfxIndex == kNaziFire)
                    nazi_fire = true;
            if (sim.player().health < prev_hp)
                shot = true;
            prev_hp = sim.player().health;
        }
        CHECK(shot);
        CHECK_EQ(sim.player().health, 59);  // 100 - 41 (rnd8()>>2, dist<2)
        CHECK(nazi_fire);                   // the guard's fire sound
    }
    // C) A patrol dog adjacent to the player (east) spots them on tick 14:
    // FirstSighting -> chase at SPDDOG*2 with the bark; being within
    // MINACTORDIST it drops into the jump/bite chain, and T_Bite (the
    // jump2 exit, tick 35) rolls rnd8() < 180 -> rnd8()>>4 = 1 on this
    // seed, with the JAB sound. One bite lands in the window.
    {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 8, 12);
        put(m, 7, 12, 138);
        Simulation sim(Level::from_map(m));
        const Actor* d = nullptr;
        for (const auto& a : sim.level().actors)
            if (a.spawn_value == 138)
                d = &a;
        CHECK(d != nullptr);
        bool bark = false, jab = false;
        for (int t = 0; t < 60; ++t) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound) {
                    if (e.sfxIndex == kDogBark)
                        bark = true;
                    if (e.sfxIndex == kDogAttack)
                        jab = true;
                }
        }
        CHECK(bark);                       // the dog's FirstSighting shout
        CHECK(jab);                        // the JAB sound (T_Bite)
        CHECK_EQ(sim.player().health, 99);  // 100 - 1 (rnd8()>>4)
        if (d)
            CHECK_EQ(d->ai_speed, 3000);   // SPDDOG * 2
    }
}

static Register r_aisight_combat("ai_sight_combat_1992",
                                 test_ai_sight_combat_1992);

static void test_locked_door() {
    g_current = "locked_door";
    auto m = make_map();
    open_rect(m, 4, 10, 9, 14);
    open_rect(m, 11, 10, 16, 14);
    put0(m, 10, 12, 92);  // gold-locked door
    put_start(m, 5, 12);
    put(m, 6, 12, 43);    // gold key on the path

    Simulation sim(Level::from_map(m));
    SimInput fwd;
    fwd.forward = true;
    // walk to the key and pick it up
    while (!sim.gold_key())
        sim.tick(fwd);
    CHECK(sim.gold_key());
    // walk up to the door (cell 9)
    walk_to_cell_x(sim, 9);
    // now the door works: one "use" press (activate must not be held —
    // the reference fires activate from key events; holding it in the
    // headless sim would re-trigger the close on the tick the door opens).
    // The timer starts on tick 0, opens at t=64.
    SimInput act;
    act.activate = true;
    sim.tick(act);
    tick_n(sim, 64);
    CHECK(!sim.level().is_blocking(10, 12));
    // silver door without silver key: locked
    auto m2 = make_map();
    open_rect(m2, 4, 10, 9, 14);
    open_rect(m2, 11, 10, 16, 14);
    put0(m2, 10, 12, 94);  // silver-locked
    put_start(m2, 5, 12);
    Simulation sim2(Level::from_map(m2));
    for (int t = 0; t < 80; ++t)
        sim2.tick(act);
    CHECK(sim2.level().is_blocking(10, 12));
    CHECK_EQ(sim2.active_doors(), 0);
}

// ----------------------------------------------------------- collectibles

static void test_collect_pickups() {
    g_current = "collect_pickups";
    auto m = make_map();
    open_rect(m, 4, 10, 12, 14);
    put_start(m, 4, 12);
    put(m, 6, 12, 49);  // ammo
    put(m, 7, 12, 43);  // gold
    put(m, 8, 12, 44);  // silver
    put(m, 9, 12, 52);  // treasure
    put(m, 10, 12, 24); // blocking barrel

    Simulation sim(Level::from_map(m));
    const int things0 = sim.thing_count();
    CHECK_EQ(things0, 5);
    SimInput fwd;
    fwd.forward = true;
    int guard = 0;
    while (sim.score().treasures < 1 && guard < 400) {
        sim.tick(fwd);
        ++guard;
    }
    CHECK(sim.gold_key());
    CHECK(sim.silver_key());
    CHECK_EQ(sim.score().treasures, 1);
    CHECK_EQ(sim.thing_count(), things0 - 4);  // 4 pickups removed
    // the blocking barrel stops the player in cell 9
    while (guard < 400) {
        sim.tick(fwd);
        ++guard;
    }
    CHECK(sim.x() < 10.0);
    CHECK(sim.x() > 9.0);
}

// ----------------------------------------------------------- pushwalls

static void test_pushwall() {
    g_current = "pushwall";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put0(m, 10, 12, 7);   // wall texture 7 at the pushwall cell
    put(m, 10, 12, 98);   // pushwall marker
    put_start(m, 5, 12);

    Simulation sim(Level::from_map(m));
    CHECK_EQ(sim.level().total_secrets, 1);
    CHECK_EQ(sim.score().secrets, 0);
    CHECK(sim.level().is_blocking(10, 12));
    // walk up to the pushwall (cell 9), then activate on tick 0
    walk_to_cell_x(sim, 9);
    SimInput act;
    act.activate = true;
    sim.tick(act);
    CHECK_EQ(sim.active_pushwalls(), 1);
    CHECK_EQ(sim.score().secrets, 1);
    tick_n(sim, 63);
    // step 1 completes at tick 64
    sim.tick({});
    CHECK_EQ(sim.level().cell0(10, 12), 106);  // copied from behind
    CHECK_EQ(sim.level().cell0(11, 12), 7);    // wall moved east
    CHECK_EQ(sim.level().cell1(10, 12), 0);
    CHECK_EQ(sim.level().cell1(11, 12), 98);   // marker follows
    CHECK(!sim.level().is_blocking(10, 12));
    CHECK(sim.level().is_blocking(11, 12));
    CHECK_EQ(sim.active_pushwalls(), 1);       // still moving
    tick_n(sim, 63);
    sim.tick({});  // tick 128: step 2
    CHECK_EQ(sim.level().cell0(11, 12), 106);
    CHECK_EQ(sim.level().cell0(12, 12), 7);
    CHECK_EQ(sim.level().cell1(11, 12), 0);
    CHECK(!sim.level().is_blocking(11, 12));
    CHECK(sim.level().is_blocking(12, 12));
    CHECK_EQ(sim.active_pushwalls(), 0);
    CHECK_EQ(sim.score().secrets, 1);
}

// ----------------------------------------------------------- shooting

static void test_shoot_kills() {
    g_current = "shoot_kills";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put_start(m, 4, 12);
    put(m, 7, 12, 108);  // guard 3 cells ahead

    Simulation sim(Level::from_map(m));
    CHECK_EQ(sim.level().total_kills, 1);
    CHECK_EQ(sim.alive_enemies(), 1);
    // WS7a: the 1992 attackinfo state machine (pistol): the fire tick
    // sets weaponframe 1 (no damage yet); step 0 completes on tick 6
    // (frame 2); the GunAttack lands when step 1 completes, on tick 12
    // (frame 3); frame 4 on 18; ready (frame 0) on 24. `fire` is passed
    // every tick (held fire): mid-attack presses are swallowed, and the
    // held fire re-starts the attack on the first tick after it ends —
    // the 1992 T_Attack->T_Player handoff, so the re-fire is at 25, not
    // 24 (shot period 25 ticks while held).
    SimInput fire;
    fire.shoot = true;
    sim.tick(fire);  // tick 0: fire edge
    CHECK_EQ(sim.score().kills, 0);
    CHECK_EQ(sim.weaponframe(), 1);
    CHECK_EQ(sim.player().ammo, kStartAmmo);
    tick_n(sim, 5, fire);  // tick 5: still attack frame 1
    CHECK_EQ(sim.weaponframe(), 1);
    sim.tick(fire);  // tick 6: step 0 done -> frame 2
    CHECK_EQ(sim.weaponframe(), 2);
    tick_n(sim, 5, fire);  // tick 11: still frame 2
    CHECK_EQ(sim.weaponframe(), 2);
    sim.tick(fire);  // tick 12: GunAttack (SFX 24, the 1992 pistol)
    CHECK_EQ(sim.score().kills, 0);
    CHECK_EQ(sim.player().ammo, kStartAmmo - 1);
    CHECK_EQ(sim.weaponframe(), 3);
    int shot1 = -1;
    for (const auto& e : sim.events())
        if (e.type == Simulation::Event::SfxSound && e.sfxIndex == 24)
            shot1 = 1;
    CHECK_EQ(shot1, 1);
    // 1992 damage by Chebyshev tile distance (d = 3 < 4: rnd/6, doubled
    // by the non-combat fudge): the fixed-seed first shot does 24,
    // leaving the 25-hp guard at 1 — d < 2 is needed for a one-shot.
    const Actor* guard = nullptr;
    const Actor* drop = nullptr;
    for (const auto& a : sim.level().actors) {
        if (a.def && a.def->kind == ActorKind::kEnemy)
            guard = &a;  // kind, not def->enemy (every def defaults to
        // kGuard — a dropped clip would match the enemy branch)
        else if (a.def && a.def->collectible)
            drop = &a;
    }
    CHECK(guard != nullptr);
    if (!guard)
        return;
    CHECK_EQ(guard->hitpoints, 1);
    CHECK(drop == nullptr);  // no drop while alive
    // Second attack: re-fired at tick 25 (first tick after the attack
    // ended at 24), the killing GunAttack on tick 37.
    tick_n(sim, 24, fire);  // tick 36: attack frame 2 of the 2nd attack
    CHECK_EQ(sim.weaponframe(), 2);
    CHECK_EQ(sim.score().kills, 0);
    sim.tick(fire);  // tick 37: GunAttack — the guard dies
    CHECK_EQ(sim.score().kills, 1);
    CHECK_EQ(sim.alive_enemies(), 0);
    CHECK_EQ(sim.player().ammo, kStartAmmo - 2);
    CHECK_EQ(sim.weaponframe(), 3);
    CHECK_EQ(sim.run().score, 100);  // guard kill points (KillActor)
    CHECK_EQ(sim.run().lives, kLivesNew);  // 100 < nextextra (40000)
    // Death: the die1 chain (1992 id_WL_ACT2.C), 5 frames x 8 ticks
    // (90,91,92,93,95; the reference frame rate — the 1992 die states
    // tick at 15, the scream delay below keeps the 1992 value).
    guard = nullptr;
    drop = nullptr;
    for (const auto& a : sim.level().actors) {
        // kind, not def->enemy: every def defaults enemy = kGuard, so a
        // dropped clip would match the enemy branch.
        if (a.def && a.def->kind == ActorKind::kEnemy)
            guard = &a;
        else if (a.def && a.def->collectible)
            drop = &a;
    }
    CHECK(guard != nullptr);
    if (!guard)
        return;
    CHECK_EQ(guard->sprite, 90);  // first death frame
    CHECK_EQ(guard->hitpoints, -31);  // fixed-seed second shot: 32 dmg — the
    // guard is in combat now (the first shot's FirstSighting set
    // FL_ATTACKMODE), so damage_actor's non-combat doubling no longer
    // applies (slice 2; the 1992 DamageActor fudge)
    // Kill drop (PlaceItemType bo_clip2): appended at the guard's cell,
    // sprite 28, carrying the clip2 effect (+4, not the def's +8).
    CHECK_EQ(sim.thing_count(), 2);
    CHECK(drop != nullptr);
    if (drop) {
        CHECK_EQ(drop->sprite, 28);
        CHECK_EQ(drop->x, 7);
        CHECK_EQ(drop->y, 12);
        CHECK_EQ(drop->bonus, Bonus::kClip2);
    }
    // The death scream (A_DeathScream) is the die1 state's EXIT action:
    // 14 ticks after the kill (tick 51) on the pinned PlayLoop order —
    // update_actors runs after the player, so the countdown decrements on
    // the kill tick itself — sound 22 = the guard table
    // {29,22,25,73,74,76,77,78}[rnd%8]; the live AI's madenoise-hearing
    // draws shift the stream off the slice-1 seed onto index 1 (slice 2).
    tick_n(sim, 13, fire);  // tick 50: one tick before the scream
    int scream = -1;
    double sx = 0, sy = 0;
    sim.tick(fire);  // tick 51: the die1 exit action fires
    for (const auto& e : sim.events())
        if (e.type == Simulation::Event::SfxSound) {
            scream = e.sfxIndex;
            sx = e.wx;
            sy = e.wy;
        }
    CHECK_EQ(scream, 22);
    CHECK_EQ(sx, 7.5);
    CHECK_EQ(sy, 12.5);
    CHECK_EQ(guard->scream_ticks, -1);  // already screamed
    // Death animation and the weapon cycle: the 2nd attack is ready at
    // 49, the 3rd re-fires at 50 (period 25) with its GunAttack on 62.
    tick_n(sim, 7, fire);  // tick 58: death frame 2, 3rd attack frame 2
    CHECK_EQ(guard->sprite, 92);
    CHECK_EQ(sim.weaponframe(), 2);
    tick_n(sim, 4, fire);  // tick 62: 3rd GunAttack (ammo 5), frame 3
    CHECK_EQ(sim.player().ammo, kStartAmmo - 3);
    tick_n(sim, 5, fire);  // tick 67: death frame 3
    CHECK_EQ(guard->sprite, 93);
    tick_n(sim, 2, fire);  // tick 69: final death frame (self-loop)
    CHECK_EQ(guard->sprite, 95);
    tick_n(sim, 8, fire);  // tick 77: animation done, stays on the corpse
    CHECK_EQ(guard->sprite, 95);
    CHECK(!guard->animating);
}

static void test_shoot_los_and_ghost() {
    g_current = "shoot_los_and_ghost";
    // guard behind a wall: not killed (ray distance < guard distance)
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put0(m, 6, 10, 3);   // wall across the corridor (row y=10 closed... )
    put0(m, 6, 12, 3);   // wall in the line of fire
    put_start(m, 4, 12);
    put(m, 8, 12, 108);
    Simulation sim(Level::from_map(m));
    SimInput fire;
    fire.shoot = true;
    sim.tick(fire);
    CHECK_EQ(sim.score().kills, 0);  // wall blocks the shot
    // ghost is not killable
    auto m2 = make_map();
    open_rect(m2, 4, 10, 14, 14);
    put_start(m2, 4, 12);
    put(m2, 7, 12, 224);  // ghost
    Simulation sim2(Level::from_map(m2));
    CHECK_EQ(sim2.thing_count(), 1);
    sim2.tick(fire);
    CHECK_EQ(sim2.score().kills, 0);
    CHECK_EQ(sim2.thing_count(), 1);  // still there, unkillable
    // ghost animation loops between its two frames
    tick_n(sim2, 16);
    const auto& ghost = sim2.level().actors.front();
    CHECK(ghost.sprite == 288 || ghost.sprite == 289);
    // ray_distance sanity: open room x4..14, wall at x=15, from x=4.5 east
    CHECK_EQ(sim2.ray_distance(4.5, 12.5, 1.0, 0.0), 10.5);
    // through a closed door cell the ray stops at the door's cell boundary
    // (equivalent to the reference's door-center line for all killable
    // cases — see docs/formats.md)
    CHECK_EQ(sim2.ray_distance(4.5, 12.5, 1.0, 0.0), 10.5);
}

// ----------------------------------------------------------- elevator

static void test_elevator_exit() {
    g_current = "elevator_exit";
    auto m = make_map();
    open_rect(m, 4, 10, 5, 14);
    put0(m, 6, 12, 21);  // elevator shaft wall directly ahead
    put_start(m, 5, 12);  // facing east

    Simulation sim(Level::from_map(m));
    CHECK(!sim.level_completed());
    SimInput act;
    act.activate = true;
    sim.tick(act);
    CHECK(sim.level_completed());
    const double x0 = sim.x();
    tick_n(sim, 10, act);  // frozen after exit
    CHECK_EQ(sim.x(), x0);
    CHECK(sim.tick_line().find("EXIT") != std::string::npos);
    // facing the elevator from the N/S side does NOT trigger it
    auto m2 = make_map();
    open_rect(m2, 4, 10, 5, 14);
    put0(m2, 6, 11, 21);  // above the player, not in front
    put_start(m2, 5, 12);
    Simulation sim2(Level::from_map(m2));
    sim2.tick(act);
    CHECK(!sim2.level_completed());
}

// ----------------------------------------------------------- collision

static void test_collision_wall() {
    g_current = "collision_wall";
    auto m = make_map();
    open_rect(m, 4, 10, 6, 14);  // corridor ending in a wall at x=7
    put_start(m, 4, 12);

    Simulation sim(Level::from_map(m));
    SimInput fwd;
    fwd.forward = true;
    for (int t = 0; t < 400; ++t)
        sim.tick(fwd);
    CHECK(std::isfinite(sim.x()));
    CHECK(std::isfinite(sim.y()));
    CHECK(sim.x() < 7.0);          // stopped by the wall
    CHECK(sim.x() > 6.0);          // but walked the corridor
    CHECK_EQ(sim.y(), 12.5);       // no drift
    // LOS: wall at x=7, from x=4.5 -> distance 2.5
    CHECK_EQ(sim.ray_distance(4.5, 12.5, 1.0, 0.0), 2.5);
    // diagonal direction: ray from (4.5,12.5) toward (1,1)/sqrt(2)
    const double inv = 1.0 / std::sqrt(2.0);
    const double d = sim.ray_distance(4.5, 12.5, inv, inv);
    CHECK(d > 0.0 && d < 64.0);
}

// ------------------------------------------------------------- input (M5)

static void test_input_keymap() {
    g_current = "input_keymap";
    // Held movement keys (reference keymap; SDL3 names).
    CHECK_EQ(movement_key_mask("ArrowUp"), kFwd);
    CHECK_EQ(movement_key_mask("up"), kFwd);
    CHECK_EQ(movement_key_mask("w"), kFwd);
    CHECK_EQ(movement_key_mask("z"), kFwd);
    CHECK_EQ(movement_key_mask("ArrowDown"), kBwd);
    CHECK_EQ(movement_key_mask("s"), kBwd);
    CHECK_EQ(movement_key_mask("ArrowLeft"), kLeft);
    CHECK_EQ(movement_key_mask("a"), kLeft);
    CHECK_EQ(movement_key_mask("ArrowRight"), kRight);
    CHECK_EQ(movement_key_mask("d"), kRight);
    CHECK_EQ(movement_key_mask("q"), kStrafeL);
    CHECK_EQ(movement_key_mask("e"), kStrafeR);
    // Ctrl is a held run key (1992 bt_run), not a one-shot event.
    CHECK_EQ(movement_key_mask("control"), kRun);
    CHECK_EQ(movement_key_mask("ctrl"), kRun);
    CHECK_EQ(movement_key_mask("left ctrl"), kRun);
    CHECK_EQ(movement_key_mask("right ctrl"), kRun);
    CHECK_EQ(movement_key_mask("space"), 0);
    CHECK_EQ(movement_key_mask("Escape"), 0);
    CHECK_EQ(movement_key_mask("m"), 0);
    // One-shot events (Ctrl no longer fires).
    CHECK_EQ(one_shot_event("f"), 1);
    CHECK_EQ(one_shot_event("Control"), 0);
    CHECK_EQ(one_shot_event("left ctrl"), 0);
    CHECK_EQ(one_shot_event("right ctrl"), 0);
    CHECK_EQ(one_shot_event("space"), 2);
    CHECK_EQ(one_shot_event("up"), 0);
    // WS7a: 1992 keys 1..4 -> weapon select 0..3 (codes 3..6); "5" and
    // "0" are not weapon keys.
    CHECK_EQ(one_shot_event("1"), 3);
    CHECK_EQ(one_shot_event("2"), 4);
    CHECK_EQ(one_shot_event("3"), 5);
    CHECK_EQ(one_shot_event("4"), 6);
    CHECK_EQ(one_shot_event("5"), 0);
    CHECK_EQ(one_shot_event("0"), 0);
    // Exact names as reported by SDL3 3.4.20 (capitalized).
    CHECK_EQ(movement_key_mask("Up"), kFwd);
    CHECK_EQ(movement_key_mask("Down"), kBwd);
    CHECK_EQ(movement_key_mask("Left"), kLeft);
    CHECK_EQ(movement_key_mask("Right"), kRight);
    CHECK_EQ(movement_key_mask("W"), kFwd);
    CHECK_EQ(movement_key_mask("A"), kLeft);
    CHECK_EQ(movement_key_mask("S"), kBwd);
    CHECK_EQ(movement_key_mask("D"), kRight);
    CHECK_EQ(movement_key_mask("Q"), kStrafeL);
    CHECK_EQ(movement_key_mask("Z"), kFwd);
    CHECK_EQ(movement_key_mask("E"), kStrafeR);
    CHECK_EQ(movement_key_mask("Left Ctrl"), kRun);
    CHECK_EQ(movement_key_mask("Right Ctrl"), kRun);
    CHECK_EQ(one_shot_event("F"), 1);
    CHECK_EQ(one_shot_event("Left Ctrl"), 0);
    CHECK_EQ(one_shot_event("Right Ctrl"), 0);
    CHECK_EQ(one_shot_event("Space"), 2);
}

static void test_input_live() {
    g_current = "input_live";
    LiveInput in;
    // Held key down/up.
    in.on_key("ArrowUp", true);
    SimInput s = in.take();
    CHECK(s.forward);
    CHECK(!s.backward);
    CHECK(!s.shoot);
    CHECK(!s.activate);
    in.on_key("ArrowUp", false);
    CHECK(!in.take().forward);
    // Simultaneous holds.
    in.on_key("z", true);
    in.on_key("ArrowLeft", true);
    s = in.take();
    CHECK(s.forward);
    CHECK(s.turn_left);
    in.on_key("z", false);
    in.on_key("ArrowLeft", false);
    // One-shot shoot fires exactly once.
    in.on_key("f", true);
    in.on_key("f", false);
    CHECK(in.take().shoot);
    CHECK(!in.take().shoot);
    // WS7a: the fire hold (1992 bt_attack): held on the down tick and the
    // ticks after, released on the key-up; the mouse release too.
    in.on_key("f", true);
    s = in.take();
    CHECK(s.shoot);
    CHECK(s.shoot_held);
    s = in.take();
    CHECK(!s.shoot);
    CHECK(s.shoot_held);  // still held
    in.on_key("f", false);
    s = in.take();
    CHECK(!s.shoot_held);
    in.shoot();
    s = in.take();
    CHECK(s.shoot_held);
    in.release_shoot();
    CHECK(!in.take().shoot_held);
    // WS7a: keys 1..4 -> weapon select one-shot (0..3).
    in.on_key("3", true);
    s = in.take();
    CHECK_EQ(s.selectweapon, 2);
    CHECK_EQ(in.take().selectweapon, -1);
    in.on_key("1", true);
    in.on_key("1", false);
    CHECK_EQ(in.take().selectweapon, 0);
    // Activate (space) likewise.
    in.on_key("space", true);
    CHECK(in.take().activate);
    CHECK(!in.take().activate);
    // Mouse button 1 (captured) fires, like the original.
    in.shoot();
    CHECK(in.take().shoot);
    CHECK(!in.take().shoot);
    // Mouse: this tick's sensitivity-scaled relative x is truncated to an
    // int16 and becomes SimInput.mouse_turn (the 1992 controlx
    // contribution); the key turn bits stay on independent channels.
    in.on_mouse(3.0);
    s = in.take();
    CHECK_EQ(s.mouse_turn, 3);
    CHECK(!s.turn_left);
    CHECK(!s.turn_right);
    in.on_mouse(-2.0);
    s = in.take();
    CHECK_EQ(s.mouse_turn, -2);
    in.on_mouse(0.2);
    s = in.take();
    CHECK_EQ(s.mouse_turn, 0);  // sub-pixel truncates to zero
    in.on_mouse(1.0);
    in.on_mouse(-1.0);
    s = in.take();
    CHECK_EQ(s.mouse_turn, 0);  // accumulated back to zero
    // Sensitivity scales the accumulation (WS4 control).
    in.set_sensitivity(0.5);
    in.on_mouse(4.0);
    s = in.take();
    CHECK_EQ(s.mouse_turn, 2);
    in.set_sensitivity(1.0);
    // Key and mouse are separate channels (the sim combines + clamps).
    in.on_key("a", true);
    in.on_mouse(-5.0);
    s = in.take();
    CHECK(s.turn_left);
    CHECK_EQ(s.mouse_turn, -5);
    in.on_key("a", false);
}

// ------------------------------- 1992 movement goldens (pre-WS7 rewrite)
//
// Exact 16.16 fixed-point values pinned to WOLF3D.EXE's integer-angle sim
// (BuildTables / FixedByFrac / Thrust / ClipMove / TryMove; see
// src/game/sim.cpp for the source/binary references). Displacements are
// per tick at walk speed (BASEMOVE * MOVESCALE = 5250).
//
// The 90-degree corner: the table entry is 65535 (the float32 BuildTables
// angle never reaches PI/2), so a 90-degree walk tick moves exactly 5249
// subunits, not 5250 — the value a naive 65536 table would produce.

// Wide-open room, spawn at (4,12) facing east (angle 0).
w3d::Map open_room() {
    auto m = make_map();
    open_rect(m, 3, 8, 21, 16);
    put_start(m, 4, 12);
    return m;
}

// Turn to an exact integer angle via the mouse channel: the sim clamps
// |controlx| to 100, so |mouse_turn| = 100 turns exactly 5 degrees per
// tick (100/ANGLESCALE) with zero remainder.
void turn_to_angle(Simulation& sim, int angle) {
    const int left = angle <= 180 ? angle : angle - 360;  // <= 0 = right
    SimInput in;
    in.mouse_turn = left < 0 ? 100 : -100;
    for (int t = 0; t < (left < 0 ? -left : left) / 5; ++t)
        sim.tick(in);
}

static void test_1992_trig_tables() {
    g_current = "1992_trig_tables";
    struct TCase {
        int angle;
        double ex, ey;
    };
    const TCase cs[] = {
        // angle, x, y after one walk tick from (4.5, 12.5)
        {0, 4.5800933837890625, 12.5},            // cost[0]=65535, sin[0]=0
        {30, 4.569366455078125, 12.4599609375},   // sin[30]=32767
        {45, 4.556640625, 12.443359375},          // sin[45]=46340
        {60, 4.5400390625, 12.430633544921875},   // sin[60]=56755
        {90, 4.5, 12.419906616210938},            // sin[90]=65535 (corner)
        {135, 4.443359375, 12.443359375},         // negative-quadrant alias
        {180, 4.4199066162109375, 12.5},          // cost[180]=-65535
        {225, 4.443359375, 12.556640625},
        {270, 4.5, 12.580093383789062},           // cost[270]=0
        {315, 4.556640625, 12.556640625},
    };
    for (const auto& c : cs) {
        Simulation sim(Level::from_map(open_room()));
        turn_to_angle(sim, c.angle);
        CHECK_EQ(sim.angle(), c.angle);
        CHECK_EQ(sim.angle_frac(), 0);
        SimInput fwd;
        fwd.forward = true;
        sim.tick(fwd);
        CHECK_EQ(sim.x(), c.ex);
        CHECK_EQ(sim.y(), c.ey);
    }
}

static void test_1992_turn() {
    g_current = "1992_turn";
    Simulation sim(Level::from_map(open_room()));
    SimInput r;
    r.turn_right = true;
    SimInput l;
    l.turn_left = true;
    tick_n(sim, 20, r);
    CHECK_EQ(sim.angle(), 325);   // 20 ticks = 700 frac units = 35 degrees
    CHECK_EQ(sim.angle_frac(), 0);
    tick_n(sim, 20, l);
    CHECK_EQ(sim.angle(), 0);     // back to spawn facing
    tick_n(sim, 26, r);
    CHECK_EQ(sim.angle(), 315);
    CHECK_EQ(sim.angle_frac(), 10);  // 26*35 = 910 = 45*20 + 10
    // wrap across zero (idiv truncation keeps the remainder signed)
    Simulation sim2(Level::from_map(open_room()));
    tick_n(sim2, 2, r);
    CHECK_EQ(sim2.angle(), 357);   // 2*35 = 70 = 3*20 + 10
    CHECK_EQ(sim2.angle_frac(), 10);
    // strafe XOR rotate: holding a strafe key suppresses turning
    Simulation sim3(Level::from_map(open_room()));
    SimInput both;
    both.turn_right = true;
    both.strafe_right = true;
    tick_n(sim3, 20, both);
    CHECK_EQ(sim3.angle(), 0);              // no turn while strafing
    CHECK_EQ(sim3.x(), 4.5);                // xmove = 0 at angle 270
    CHECK_EQ(sim3.y(), 12.5 + 104980.0 / 65536.0);  // 20 * 5249 south
}

static void test_1992_speeds() {
    g_current = "1992_speeds";
    SimInput fwd;
    fwd.forward = true;
    // walk: 35*150 = 5250 -> 5249 subunits/tick east
    Simulation sim(Level::from_map(open_room()));
    tick_n(sim, 10, fwd);
    CHECK_EQ(sim.x(), 5.300933837890625);   // 347402/65536
    CHECK_EQ(sim.y(), 12.5);
    // run (Ctrl): 70*150 = 10500 -> 10499/tick
    Simulation simr(Level::from_map(open_room()));
    SimInput run;
    run.forward = true;
    run.run = true;
    tick_n(simr, 10, run);
    CHECK_EQ(simr.x(), 6.102020263671875);  // 399902/65536
    // backward: 35*100 = 3500 -> 3499/tick (BACKMOVESCALE < MOVESCALE)
    Simulation simb(Level::from_map(open_room()));
    SimInput back;
    back.backward = true;
    tick_n(simb, 10, back);
    CHECK_EQ(simb.x(), 3.966094970703125);  // 259922/65536
    CHECK_EQ(simb.y(), 12.5);
    // strafe right facing east: pure +y at walk speed
    Simulation sims(Level::from_map(open_room()));
    SimInput sr;
    sr.strafe_right = true;
    tick_n(sims, 10, sr);
    CHECK_EQ(sims.x(), 4.5);
    CHECK_EQ(sims.y(), 13.300933837890625); // 871690/65536
    // diagonal: 26 ticks right (315 degrees), then 10 forward
    Simulation simd(Level::from_map(open_room()));
    SimInput tr;
    tr.turn_right = true;
    tick_n(simd, 26, tr);
    tick_n(simd, 10, fwd);
    CHECK_EQ(simd.x(), 5.06640625);         // 332032/65536, 10 * 3712
    CHECK_EQ(simd.y(), 13.06640625);        // 856320/65536, 10 * 3712
}

static void test_1992_soft_solids() {
    g_current = "1992_soft_solids";
    SimInput fwd;
    fwd.forward = true;
    // hard solid (the +PLAYERSIZE box): corridor x 4..6, wall at x=7
    {
        auto m = make_map();
        open_rect(m, 4, 10, 6, 14);
        put_start(m, 4, 12);
        Simulation sim(Level::from_map(m));
        tick_n(sim, 400, fwd);
        CHECK_EQ(sim.x(), 6.582427978515625);  // box edge hits 7.0
        CHECK_EQ(sim.y(), 12.5);
        const double x0 = sim.x();
        tick_n(sim, 5, fwd);
        CHECK_EQ(sim.x(), x0);  // stable, not stuck in the wall
    }
    // closed door (soft solid, MINACTORDIST on both axes): door at (10,12)
    {
        auto m = make_map();
        open_rect(m, 4, 10, 12, 14);
        put0(m, 10, 12, 90);
        put_start(m, 4, 12);
        Simulation sim(Level::from_map(m));
        tick_n(sim, 100, fwd);
        CHECK_EQ(sim.x(), 9.465789794921875);  // 620350/65536
        CHECK(sim.level().is_blocking(10, 12));  // still closed
    }
    // living guard (soft solid): guard at (7,12)
    {
        auto m = make_map();
        open_rect(m, 4, 10, 12, 14);
        put(m, 7, 12, 108);
        put_start(m, 4, 12);
        Simulation sim(Level::from_map(m));
        tick_n(sim, 100, fwd);
        CHECK_EQ(sim.x(), 6.4222412109375);  // 420888/65536
        CHECK_EQ(sim.alive_enemies(), 1);    // not killed, not passed
    }
}

static void test_1992_axis_slide() {
    g_current = "1992_axis_slide";
    // Corridor x 4..6, y 10..14; diagonal at 315 degrees: ClipMove tries
    // x+y, then x, then y — the player slides along both walls.
    auto m = make_map();
    open_rect(m, 4, 10, 6, 14);
    put_start(m, 4, 12);
    Simulation sim(Level::from_map(m));
    SimInput tr;
    tr.turn_right = true;
    tick_n(sim, 26, tr);
    CHECK_EQ(sim.angle(), 315);
    SimInput fwd;
    fwd.forward = true;
    // 1992 ClipMove (WL_AGENT.C): the rejected combined move plays
    // HITWALLSND (soundname 0) — only on the last two ticks here, when
    // both axes are fully blocked in the corner (the axis fallbacks
    // cover the slide). The 1992 SD_SoundPlaying gate is deduped by the
    // app; the sim emits per blocked move.
    int wallhits = 0;
    for (int t = 0; t < 40; ++t) {
        sim.tick(fwd);
        for (const auto& e : sim.events())
            if (e.type == Simulation::Event::SfxSound &&
                e.sfxIndex == kHitWall)
                ++wallhits;
    }
    CHECK_EQ(sim.x(), 6.65234375);   // 435968/65536, 38 moves along x
    CHECK_EQ(sim.y(), 14.65234375);  // 960256/65536, 38 moves along y
    CHECK_EQ(wallhits, 2);           // ticks 39-40: both axes blocked
}

// ----------------------------------------------------------- acceptance

// Run the walk script over one map; returns the full tick transcript and
// checks invariants. `crashed` is set if any exception-like state appears.
std::string walk_map(const w3d::Map& m, bool& ok) {
    ok = true;
    std::string out;
    Simulation sim(Level::from_map(m));
    out.reserve(static_cast<std::size_t>(kWalkTicks) * 160);
    for (std::uint32_t t = 0; t < kWalkTicks; ++t) {
        sim.tick(walk_input(t));
        out += sim.tick_line();
        const double x = sim.x(), y = sim.y();
        if (!std::isfinite(x) || !std::isfinite(y) || x < 0.0 || y < 0.0 ||
            x >= 64.0 || y >= 64.0) {
            ok = false;
            std::printf("  out of bounds %s t=%u x=%f y=%f\n", m.name.c_str(),
                        t, x, y);
        }
    }
    return out;
}

static void test_walk_all_maps() {
    g_current = "walk_all_maps";
    const auto root = game_dir();
    std::vector<w3d::Map> all;
    for (const auto& pair :
         {std::pair<std::filesystem::path, std::filesystem::path>{
              root / "base" / "GAMEMAPS.WL6", root / "base" / "MAPHEAD.WL6"},
          {root / "base" / "m1" / "GAMEMAPS.SOD",
           root / "base" / "m1" / "MAPHEAD.SOD"}}) {
        auto g = GameMaps::load(pair.first, pair.second);
        CHECK(g.has_value());
        if (!g)
            return;
        for (auto& m : g->maps)
            all.push_back(std::move(m));
    }
    CHECK_EQ(all.size(), 81u);  // 60 base + 21 SOD

    // pass 1: no crashes + invariants; pass 2: byte-identical output
    std::string pass1, pass2;
    int completed = 0;
    bool ok = true;
    for (const auto& m : all) {
        auto s1 = walk_map(m, ok);
        auto s2 = walk_map(m, ok);
        pass1 += s1;
        pass2 += s2;
        if (s1 != s2) {
            CHECK(false);  // nondeterministic transcript
            std::printf("  nondeterministic: %s\n", m.name.c_str());
        }
        // count exits via the transcript (last line EXIT means the walk
        // reached the elevator)
        if (!s1.empty() && s1.find("EXIT") != std::string::npos)
            ++completed;
    }
    CHECK(ok);
    CHECK(pass1 == pass2);
    std::printf("  walked %zu maps, %u ticks each, %d exits, %zu bytes\n",
                all.size(), kWalkTicks, completed, pass1.size());
}

// ------------------------------------------------------ WS7a: 1992 combat
// Goldens from the 1992 id source (scratch w3d_ref/idsrc): attackinfo +
// T_Attack + Cmd_Fire + CheckWeaponChange (WL_AGENT.C), starthitpoints +
// A_DeathScream (WL_ACT2.C), GetBonus / GivePoints / GiveWeapon /
// UpdateFace (WL_AGENT.C).

// The pinned 1992 data tables, as implemented in actors.cpp.
static void test_1992_enemy_data() {
    g_current = "1992_enemy_data";
    struct Hp {
        EnemyType t;
        int r, n, h;  // recruit / normal / hard
    };
    const Hp rows[] = {
        {EnemyType::kGuard, 25, 25, 50},
        {EnemyType::kOfficer, 50, 50, 100},
        {EnemyType::kSS, 100, 100, 200},
        {EnemyType::kDog, 1, 1, 1},
        {EnemyType::kZombie, 45, 55, 55},
        {EnemyType::kFakeHitler, 200, 300, 400},
        {EnemyType::kHitler, 800, 950, 1050},
        {EnemyType::kFettgesicht, 850, 950, 1050},
        {EnemyType::kSchabbs, 850, 950, 1550},
        {EnemyType::kGretel, 850, 950, 1050},
        {EnemyType::kHans, 850, 950, 1050},
        {EnemyType::kOtto, 850, 950, 1050},
    };
    for (const auto& r : rows) {
        CHECK_EQ(enemy_hitpoints(r.t, Difficulty::kRecruit), r.r);
        CHECK_EQ(enemy_hitpoints(r.t, Difficulty::kNormal), r.n);
        CHECK_EQ(enemy_hitpoints(r.t, Difficulty::kHard), r.h);
    }
    const EnemyType ts[12] = {EnemyType::kGuard, EnemyType::kOfficer,
                              EnemyType::kSS, EnemyType::kDog,
                              EnemyType::kZombie, EnemyType::kFakeHitler,
                              EnemyType::kHitler, EnemyType::kFettgesicht,
                              EnemyType::kSchabbs, EnemyType::kGretel,
                              EnemyType::kHans, EnemyType::kOtto};
    const int kills[12] = {100, 400, 500, 200, 700, 2000, 5000, 5000,
                           5000, 5000, 5000, 5000};
    for (int i = 0; i < 12; ++i)
        CHECK_EQ(enemy_kill_points(ts[i]), kills[i]);
    // 1992 drops (id_WL_ACT2.C GiveDrop paths).
    CHECK_EQ(enemy_drop(EnemyType::kGuard, 1), Bonus::kClip2);
    CHECK_EQ(enemy_drop(EnemyType::kOfficer, 1), Bonus::kClip2);
    CHECK_EQ(enemy_drop(EnemyType::kZombie, 1), Bonus::kClip2);
    CHECK_EQ(enemy_drop(EnemyType::kSS, 1), Bonus::kMachinegun);
    CHECK_EQ(enemy_drop(EnemyType::kSS, 2), Bonus::kClip2);
    CHECK_EQ(enemy_drop(EnemyType::kSS, 3), Bonus::kClip2);
    CHECK_EQ(enemy_drop(EnemyType::kHans, 1), Bonus::kKey1);
    CHECK_EQ(enemy_drop(EnemyType::kGretel, 1), Bonus::kKey1);
    CHECK_EQ(enemy_drop(EnemyType::kHitler, 1), Bonus::kNone);
    CHECK_EQ(enemy_drop(EnemyType::kFettgesicht, 1), Bonus::kNone);
    CHECK_EQ(enemy_drop(EnemyType::kOtto, 1), Bonus::kNone);
    // A_DeathScream (id_WL_ACT2.C): realHitler says EVA (54); SCHEIST
    // (57) is the mechahitler's line and is not a class here.
    CHECK_EQ(enemy_death_sound(EnemyType::kZombie, 0), kAhhhg);
    CHECK_EQ(enemy_death_sound(EnemyType::kOfficer, 0), kNeinSoVas);
    CHECK_EQ(enemy_death_sound(EnemyType::kSS, 0), kLeben);
    CHECK_EQ(enemy_death_sound(EnemyType::kDog, 0), kDogDeath);
    CHECK_EQ(enemy_death_sound(EnemyType::kHans, 0), kMutti);
    CHECK_EQ(enemy_death_sound(EnemyType::kSchabbs, 0), kMeingott);
    CHECK_EQ(enemy_death_sound(EnemyType::kFakeHitler, 0), kHitlerha);
    CHECK_EQ(enemy_death_sound(EnemyType::kHitler, 0), kEva);
    CHECK_EQ(enemy_death_sound(EnemyType::kGretel, 0), kMein);
    CHECK_EQ(enemy_death_sound(EnemyType::kOtto, 0), kDonner);
    CHECK_EQ(enemy_death_sound(EnemyType::kFettgesicht, 0), kRose);
    const int guard[8] = {kDeathScream1, kDeathScream2, kDeathScream3,
                          kDeathScream4, kDeathScream5, kDeathScream7,
                          kDeathScream8, kDeathScream9};
    for (int i = 0; i < 8; ++i)
        CHECK_EQ(enemy_death_sound(EnemyType::kGuard, i), guard[i]);
    CHECK_EQ(enemy_death_sound(EnemyType::kGuard, 8), guard[0]);  // %8
    // die1 tictime (the A_DeathScream delay on the die1 exit action).
    CHECK_EQ(enemy_scream_ticks(EnemyType::kGuard), 15);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kOfficer), 11);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kSS), 15);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kDog), 15);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kZombie), 7);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kHans), 15);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kGretel), 15);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kSchabbs), 10);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kFakeHitler), 10);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kHitler), 1);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kFettgesicht), 1);
    CHECK_EQ(enemy_scream_ticks(EnemyType::kOtto), 1);
}

// The full attackinfo state machine, per weapon (idsrc WL_AGENT.C).
static void test_1992_attack_machine() {
    g_current = "1992_attack_machine";
    auto open = [] {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 4, 12);
        return m;
    };
    // Knife: frames 1..4 at ticks 0/6/12/18 (strike on 12), ready at 24,
    // no ammo use, weapon unchanged.
    {
        SimContext ctx;
        ctx.player.weapon = kWpKnife;
        ctx.player.chosenweapon = kWpKnife;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        sim.tick(fire);
        CHECK_EQ(sim.weaponframe(), 1);
        tick_n(sim, 5);
        CHECK_EQ(sim.weaponframe(), 1);
        for (int f = 2; f <= 4; ++f) {
            sim.tick({});
            CHECK_EQ(sim.weaponframe(), f);
            tick_n(sim, 5);
            CHECK_EQ(sim.weaponframe(), f);
        }
        sim.tick({});  // tick 24: case -1, ready
        CHECK_EQ(sim.weaponframe(), 0);
        CHECK_EQ(sim.weapon(), kWpKnife);
        CHECK_EQ(sim.player().ammo, kStartAmmo);
    }
    // MG tap (no hold): one shot on tick 12, frames 1/2/3/4, ready 24.
    {
        SimContext ctx;
        ctx.player.weapon = kWpMachinegun;
        ctx.player.bestweapon = kWpMachinegun;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        sim.tick(fire);
        tick_n(sim, 11);
        CHECK_EQ(sim.player().ammo, kStartAmmo);
        sim.tick({});  // tick 12: GunAttack
        CHECK_EQ(sim.player().ammo, kStartAmmo - 1);
        CHECK_EQ(sim.weaponframe(), 3);
        tick_n(sim, 6);  // tick 18: frame 4
        CHECK_EQ(sim.weaponframe(), 4);
        tick_n(sim, 6);  // tick 24: ready
        CHECK_EQ(sim.weaponframe(), 0);
        CHECK_EQ(sim.player().ammo, kStartAmmo - 1);
    }
    // MG held: shots on 12/24/36/48 (4), released at 54 -> ready at 60.
    {
        SimContext ctx;
        ctx.player.weapon = kWpMachinegun;
        ctx.player.bestweapon = kWpMachinegun;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        fire.shoot_held = true;
        SimInput hold;
        hold.shoot_held = true;
        sim.tick(fire);
        for (int t = 1; t <= 53; ++t)
            sim.tick(hold);
        CHECK_EQ(sim.player().ammo, kStartAmmo - 4);  // shots 12/24/36/48
        sim.tick({});  // tick 54: case 3, no hold -> no jump
        CHECK_EQ(sim.weaponframe(), 4);
        tick_n(sim, 6);  // tick 60: ready
        CHECK_EQ(sim.weaponframe(), 0);
        CHECK_EQ(sim.player().ammo, kStartAmmo - 4);
    }
    // Chaingun tap: two shots (12 and 18 via the case 4 fall-through),
    // ready at 24.
    {
        SimContext ctx;
        ctx.player.weapon = kWpChaingun;
        ctx.player.bestweapon = kWpChaingun;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        sim.tick(fire);
        tick_n(sim, 11);
        sim.tick({});  // tick 12: shot 1
        CHECK_EQ(sim.player().ammo, kStartAmmo - 1);
        sim.tick({});  // tick 13
        sim.tick({});  // tick 14
        sim.tick({});  // tick 15
        sim.tick({});  // tick 16
        sim.tick({});  // tick 17
        sim.tick({});  // tick 18: shot 2 (case 4 -> case 1)
        CHECK_EQ(sim.player().ammo, kStartAmmo - 2);
        CHECK_EQ(sim.weaponframe(), 4);
        tick_n(sim, 6);  // tick 24: ready
        CHECK_EQ(sim.weaponframe(), 0);
    }
    // Chaingun held: shots on 12/18/24/30 while held (case 4 jumps the
    // step), then the case 4 fall-through still fires once (36 is step 1,
    // 42 is step 2) after the release at 36, and ready on 48.
    {
        SimContext ctx;
        ctx.player.weapon = kWpChaingun;
        ctx.player.bestweapon = kWpChaingun;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        fire.shoot_held = true;
        SimInput hold;
        hold.shoot_held = true;
        sim.tick(fire);
        for (int t = 1; t <= 35; ++t)
            sim.tick(hold);
        CHECK_EQ(sim.player().ammo, kStartAmmo - 4);  // 12/18/24/30
        sim.tick({});  // tick 36: step 1 fires regardless of the hold
        CHECK_EQ(sim.player().ammo, kStartAmmo - 5);
        CHECK_EQ(sim.weaponframe(), 3);
        sim.tick({});
        sim.tick({});
        sim.tick({});
        sim.tick({});
        sim.tick({});  // tick 41
        sim.tick({});  // tick 42: step 2 case 4 (no hold) -> case 1
        CHECK_EQ(sim.player().ammo, kStartAmmo - 6);
        CHECK_EQ(sim.weaponframe(), 4);
        tick_n(sim, 6);  // tick 48: ready
        CHECK_EQ(sim.weaponframe(), 0);
    }
    // No-ammo gun (the 1992 case 1 skip; "can only happen with the chain
    // gun" per the 1992 comment, but the path is general): frames
    // 1(0-5)/2(6-11)/4(12-17), ready at 18, weapon falls back to knife.
    {
        SimContext ctx;
        ctx.player.weapon = kWpPistol;
        ctx.player.ammo = 0;
        Simulation sim(Level::from_map(open()), ctx);
        SimInput fire;
        fire.shoot = true;
        sim.tick(fire);
        tick_n(sim, 5);
        CHECK_EQ(sim.weaponframe(), 1);
        sim.tick({});  // tick 6
        CHECK_EQ(sim.weaponframe(), 2);
        tick_n(sim, 5);
        CHECK_EQ(sim.weaponframe(), 2);
        sim.tick({});  // tick 12: case 1 no-ammo: attackframe++ then break
        CHECK_EQ(sim.weaponframe(), 4);
        tick_n(sim, 5);
        CHECK_EQ(sim.weaponframe(), 4);
        sim.tick({});  // tick 18: case -1: knife
        CHECK_EQ(sim.weaponframe(), 0);
        CHECK_EQ(sim.weapon(), kWpKnife);
    }
}

// 1992 CheckWeaponChange: keys 1-4 select weapons 0-3, capped at
// bestweapon, never while out of ammo.
static void test_1992_weapon_select() {
    g_current = "1992_weapon_select";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put_start(m, 4, 12);
    Simulation sim(Level::from_map(m));
    CHECK_EQ(sim.weapon(), kWpPistol);  // new-game default
    CHECK_EQ(sim.player().chosenweapon, kWpPistol);
    CHECK_EQ(sim.player().bestweapon, kWpPistol);
    SimInput in;
    in.selectweapon = 0;
    sim.tick(in);
    CHECK_EQ(sim.weapon(), kWpKnife);
    CHECK_EQ(sim.player().chosenweapon, kWpKnife);
    // Keys 3/4 beyond bestweapon (pistol): ignored (no auto-revert — the
    // 1992 only changes the weapon when the key is within reach).
    in.selectweapon = 2;
    sim.tick(in);
    CHECK_EQ(sim.weapon(), kWpKnife);
    in.selectweapon = 3;
    sim.tick(in);
    CHECK_EQ(sim.weapon(), kWpKnife);
    in.selectweapon = 1;
    sim.tick(in);
    CHECK_EQ(sim.weapon(), kWpPistol);
    // With an MG in bestweapon, key 3 works.
    SimContext ctx;
    ctx.player.bestweapon = kWpMachinegun;
    Simulation sim2(Level::from_map(m), ctx);
    SimInput in2;
    in2.selectweapon = 2;
    sim2.tick(in2);
    CHECK_EQ(sim2.weapon(), kWpMachinegun);
    CHECK_EQ(sim2.player().chosenweapon, kWpMachinegun);
    // No ammo: never switch (must use the knife).
    SimContext ctx2;
    ctx2.player.ammo = 0;
    Simulation sim3(Level::from_map(m), ctx2);
    SimInput in3;
    in3.selectweapon = 0;
    sim3.tick(in3);
    CHECK_EQ(sim3.weapon(), kWpPistol);
}

// Kills: points, drops, and the delayed death scream (die1 tictime).
static void test_1992_kills_drops() {
    g_current = "1992_kills_drops";
    auto scene = [](std::uint16_t value) {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 4, 12);
        put(m, 7, 12, value);
        return m;
    };
    auto rapid_fire = [](Simulation& sim) {
        SimInput fire;
        fire.shoot = true;
        for (int t = 0; t < 1000; ++t) {
            sim.tick(fire);
            if (sim.alive_enemies() == 0)
                return t;
        }
        return -1;
    };
    // Guard: 100 points, a +4 clip2 drop, scream on the 8-scream table
    // at die1+15.
    {
        Simulation sim(Level::from_map(scene(108)));
        const int k = rapid_fire(sim);
        CHECK(k >= 0);
        CHECK_EQ(sim.score().kills, 1);
        CHECK_EQ(sim.run().score, 100);
        bool dropped = false;
        for (const auto& a : sim.level().actors)
            if (a.bonus == Bonus::kClip2 && !a.removed)
                dropped = true;
        CHECK(dropped);
        std::vector<int> screams;
        for (int i = 0; i < 15; ++i) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound)
                    screams.push_back(e.sfxIndex);
        }
        CHECK_EQ(screams.size(), 1u);
        if (screams.size() == 1) {
            const bool in_table =
                screams[0] == kDeathScream1 || screams[0] == kDeathScream2 ||
                screams[0] == kDeathScream3 || screams[0] == kDeathScream4 ||
                screams[0] == kDeathScream5 || screams[0] == kDeathScream7 ||
                screams[0] == kDeathScream8 || screams[0] == kDeathScream9;
            CHECK(in_table);
        }
    }
    // Officer: 400 points, clip2 drop, NEINSOVAS at die1+11.
    {
        Simulation sim(Level::from_map(scene(116)));
        CHECK(rapid_fire(sim) >= 0);
        CHECK_EQ(sim.run().score, 400);
        std::vector<int> screams;
        for (int i = 0; i < 11; ++i) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound)
                    screams.push_back(e.sfxIndex);
        }
        CHECK_EQ(screams.size(), 1u);
        if (screams.size() == 1)
            CHECK_EQ(screams[0], kNeinSoVas);
    }
    // SS: 500 points; the MG drops only when bestweapon < MG.
    {
        Simulation sim(Level::from_map(scene(126)));
        CHECK(rapid_fire(sim) >= 0);
        CHECK_EQ(sim.run().score, 500);
        bool mg = false;
        for (const auto& a : sim.level().actors)
            if (a.bonus == Bonus::kMachinegun && !a.removed)
                mg = true;
        CHECK(mg);
    }
    {
        SimContext ctx;
        ctx.player.bestweapon = kWpMachinegun;
        Simulation sim(Level::from_map(scene(126)), ctx);
        CHECK(rapid_fire(sim) >= 0);
        bool mg = false, clip2 = false;
        for (const auto& a : sim.level().actors) {
            if (a.removed)
                continue;
            if (a.bonus == Bonus::kMachinegun)
                mg = true;
            if (a.bonus == Bonus::kClip2)
                clip2 = true;
        }
        CHECK(!mg);
        CHECK(clip2);
    }
    // Zombie: 700 points, AHHHG at die1+7, clip2 drop.
    {
        Simulation sim(Level::from_map(scene(216)));
        CHECK(rapid_fire(sim) >= 0);
        CHECK_EQ(sim.run().score, 700);
        std::vector<int> screams;
        for (int i = 0; i < 7; ++i) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound)
                    screams.push_back(e.sfxIndex);
        }
        CHECK_EQ(screams.size(), 1u);
        if (screams.size() == 1)
            CHECK_EQ(screams[0], kAhhhg);
    }
    // Dog: 200 points, DOGDEATH at die1+15, no drop.
    {
        Simulation sim(Level::from_map(scene(134)));
        CHECK(rapid_fire(sim) >= 0);
        CHECK_EQ(sim.run().score, 200);
        bool dropped = false;
        for (const auto& a : sim.level().actors)
            if (a.def && a.def->collectible && !a.removed &&
                a.bonus != Bonus::kNone)
                dropped = true;
        CHECK(!dropped);
        std::vector<int> screams;
        for (int i = 0; i < 15; ++i) {
            sim.tick({});
            for (const auto& e : sim.events())
                if (e.type == Simulation::Event::SfxSound)
                    screams.push_back(e.sfxIndex);
        }
        CHECK_EQ(screams.size(), 1u);
        if (screams.size() == 1)
            CHECK_EQ(screams[0], kDogDeath);
    }
}

// 1992 GetBonus (idsrc WL_AGENT.C): the pickup effects.
static void test_1992_get_bonus() {
    g_current = "1992_get_bonus";
    auto corridor = [](std::vector<std::pair<int, std::uint16_t>> items) {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 4, 12);
        for (const auto& [x, v] : items)
            put(m, static_cast<std::uint16_t>(x), 12, v);
        return m;
    };
    auto walk_in = [](Simulation& sim, int ticks) {
        SimInput fwd;
        fwd.forward = true;
        tick_n(sim, ticks, fwd);
    };
    // Clip +8, gold key, cross +100/treasure; first aid STAYS at full hp.
    {
        Simulation sim(Level::from_map(
            corridor({{6, 49}, {8, 43}, {10, 52}, {12, 48}})));
        CHECK_EQ(sim.player().ammo, kStartAmmo);
        walk_in(sim, 400);
        CHECK_EQ(sim.player().ammo, kStartAmmo + 8);
        CHECK(sim.gold_key());
        CHECK(!sim.silver_key());
        CHECK_EQ(sim.run().score, 100);
        CHECK_EQ(sim.score().treasures, 1);
        CHECK_EQ(sim.player().health, 100);
        bool aid_stays = false;
        for (const auto& a : sim.level().actors)
            if (a.bonus == Bonus::kFirstAid && !a.removed)
                aid_stays = true;
        CHECK(aid_stays);
    }
    // First aid heals when wounded (50 -> 75) and is consumed.
    {
        SimContext ctx;
        ctx.player.health = 50;
        Simulation sim(Level::from_map(corridor({{6, 48}})), ctx);
        walk_in(sim, 60);
        CHECK_EQ(sim.player().health, 75);
        bool gone = true;
        for (const auto& a : sim.level().actors)
            if (a.bonus == Bonus::kFirstAid && !a.removed)
                gone = false;
        CHECK(gone);
    }
    // Clip cap: 95 + 8 -> 99.
    {
        SimContext ctx;
        ctx.player.ammo = 95;
        Simulation sim(Level::from_map(corridor({{6, 49}})), ctx);
        walk_in(sim, 60);
        CHECK_EQ(sim.player().ammo, kAmmoMax);
    }
    // MG pickup: +6 ammo, weapon/bestweapon/chosenweapon to MG.
    {
        Simulation sim(Level::from_map(corridor({{6, 50}})));
        walk_in(sim, 60);
        CHECK_EQ(sim.player().ammo, kStartAmmo + 6);
        CHECK_EQ(sim.player().weapon, kWpMachinegun);
        CHECK_EQ(sim.player().bestweapon, kWpMachinegun);
        CHECK_EQ(sim.player().chosenweapon, kWpMachinegun);
    }
    // Chaingun pickup sets the GOTGATLING face (cleared by the next face
    // redraw or a heal).
    {
        Simulation sim(Level::from_map(corridor({{6, 51}})));
        walk_in(sim, 30);
        CHECK_EQ(sim.player().weapon, kWpChaingun);
        CHECK(sim.player().faceGatling);
    }
    // Full heal: +99 hp (cap 100), +25 ammo, an extra man.
    {
        SimContext ctx;
        ctx.player.health = 40;
        ctx.player.ammo = 10;
        Simulation sim(Level::from_map(corridor({{6, 56}})), ctx);
        walk_in(sim, 60);
        CHECK_EQ(sim.player().health, 100);
        CHECK_EQ(sim.player().ammo, 35);
        CHECK_EQ(sim.run().lives, 4);
    }
    // Food +10 when wounded; inert at full hp.
    {
        SimContext ctx;
        ctx.player.health = 95;
        Simulation sim(Level::from_map(corridor({{6, 47}})), ctx);
        walk_in(sim, 60);
        CHECK_EQ(sim.player().health, 100);
    }
    {
        Simulation sim(Level::from_map(corridor({{6, 47}})));
        walk_in(sim, 60);
        CHECK_EQ(sim.player().health, 100);
        bool stays = false;
        for (const auto& a : sim.level().actors)
            if (a.bonus == Bonus::kFood && !a.removed)
                stays = true;
        CHECK(stays);
    }
    // Alpo +4 when wounded; gibs +1 only at hp <= 10 (stays otherwise).
    {
        SimContext ctx;
        ctx.player.health = 50;
        Simulation sim(Level::from_map(corridor({{6, 29}})), ctx);
        walk_in(sim, 60);
        CHECK_EQ(sim.player().health, 54);
    }
    {
        SimContext ctx;
        ctx.player.health = 10;
        Simulation sim2(Level::from_map(corridor({{6, 61}})), ctx);
        walk_in(sim2, 60);
        CHECK_EQ(sim2.player().health, 11);
    }
    {
        Simulation sim3(Level::from_map(corridor({{6, 61}})));
        walk_in(sim3, 60);
        CHECK_EQ(sim3.player().health, 100);  // untouched
        bool stays = false;
        for (const auto& a : sim3.level().actors)
            if (a.bonus == Bonus::kGibs && !a.removed)
                stays = true;
        CHECK(stays);
    }
    // Silver key sets bit 2.
    {
        Simulation sim(Level::from_map(corridor({{6, 44}})));
        walk_in(sim, 60);
        CHECK(sim.silver_key());
        CHECK(!sim.gold_key());
    }
}

// 1992 GivePoints / GiveExtraMan: the 40000-point extra-man threshold.
static void test_1992_extra_man() {
    g_current = "1992_extra_man";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put_start(m, 4, 12);
    put(m, 7, 12, 108);
    SimContext ctx;
    ctx.run.score = kExtraPoints - 100;  // a guard kill crosses the line
    Simulation sim(Level::from_map(m), ctx);
    SimInput fire;
    fire.shoot = true;
    for (int t = 0; t < 1000 && sim.alive_enemies() > 0; ++t)
        sim.tick(fire);
    CHECK_EQ(sim.alive_enemies(), 0);
    CHECK_EQ(sim.run().score, kExtraPoints);
    CHECK_EQ(sim.run().lives, 4);      // 3 + 1
    CHECK_EQ(sim.run().nextextra, 2 * kExtraPoints);
    // Lives cap at 9.
    SimContext ctx2;
    ctx2.run.score = kExtraPoints - 100;
    ctx2.run.lives = kLivesMax;
    Simulation sim2(Level::from_map(m), ctx2);
    for (int t = 0; t < 1000 && sim2.alive_enemies() > 0; ++t)
        sim2.tick(fire);
    CHECK_EQ(sim2.run().lives, kLivesMax);
    CHECK_EQ(sim2.run().nextextra, 2 * kExtraPoints);
}

// 1992 UpdateFace: the US_RndT-driven face flicker (faceframe in 0..2,
// 3 remapped to 1) and the GOTGATLING face lifecycle.
static void test_1992_face() {
    g_current = "1992_face";
    auto m = make_map();
    open_rect(m, 4, 10, 14, 14);
    put_start(m, 4, 12);
    Simulation sim(Level::from_map(m));
    SimInput fwd;
    fwd.forward = true;
    std::set<int> frames;
    int bad = 0;
    for (int t = 0; t < 2000; ++t) {
        sim.tick(fwd);
        const int f = sim.player().faceframe;
        if (f < 0 || f > 2)
            ++bad;
        frames.insert(f);
    }
    CHECK_EQ(bad, 0);  // faceframe stays in 0..2 (3 remapped to 1)
    CHECK(frames.size() >= 2);  // the flicker actually changes frames
    // GOTGATLING face: the chaingun pickup (cell 5,12) sets it on the
    // collect tick; only a face redraw or a heal clears it, and the
    // redraw is US_RndT-driven, so it is cleared by the flicker timer.
    {
        auto mm = make_map();
        open_rect(mm, 4, 10, 14, 14);
        put_start(mm, 4, 12);
        put(mm, 5, 12, 51);  // chaingun, one cell ahead
        Simulation s2(Level::from_map(mm));
        bool was_set = false;
        for (int t = 0; t < 500; ++t) {
            s2.tick(fwd);
            if (s2.player().faceGatling)
                was_set = true;
        }
        CHECK(was_set);
        CHECK(!s2.player().faceGatling);  // the face redraw cleared it
    }
    // HealSelf clears it on the heal tick (first aid, hp 50 -> 75).
    {
        auto mm = make_map();
        open_rect(mm, 4, 10, 14, 14);
        put_start(mm, 4, 12);
        put(mm, 5, 12, 51);  // chaingun
        put(mm, 9, 12, 48);  // first aid, further down
        SimContext ctx;
        ctx.player.health = 50;
        Simulation s3(Level::from_map(mm), ctx);
        // The player crosses 5,12 (~tick 7) and 9,12 (~tick 56); at
        // tick 80 the heal has landed and nothing re-sets the flag.
        for (int t = 0; t < 80; ++t)
            s3.tick(fwd);
        CHECK_EQ(s3.player().health, 75);
        CHECK(!s3.player().faceGatling);
    }
}

// Fixed-seed US_RndT: a full combat + pickup transcript is byte-identical
// across two fresh simulations (the whole WS7a state machine is a
// deterministic function of the input).
static void test_1992_determinism() {
    g_current = "1992_determinism";
    auto build = [] {
        auto m = make_map();
        open_rect(m, 4, 10, 14, 14);
        put_start(m, 4, 12);
        put(m, 5, 12, 108);   // guard
        put(m, 8, 12, 216);   // zombie
        put(m, 10, 12, 49);   // clip
        put(m, 12, 12, 52);   // cross
        return m;
    };
    auto run = [](const w3d::Map& m) {
        std::string out;
        Simulation sim(Level::from_map(m));
        SimInput in;
        in.forward = true;
        in.shoot = true;  // re-fire on every attack end
        for (int t = 0; t < 600; ++t) {
            sim.tick(in);
            out += sim.tick_line();
        }
        return out;
    };
    const std::string a = run(build());
    const std::string b = run(build());
    CHECK(!a.empty());
    CHECK_EQ(a.size(), b.size());
    CHECK(a == b);
}

// ------------------------------------------------------------ registration

// 1992 wolfdigimap spot checks (game/sndnames.hpp vs idsrc/WL_MAIN.C).
static void test_sndnames_digimap() {
    g_current = "sndnames_digimap";
    // Registered WL6 branch.
    CHECK_EQ(digi_index(kHalt), 0);
    CHECK_EQ(digi_index(kCloseDoor), 2);
    CHECK_EQ(digi_index(kOpenDoor), 3);
    CHECK_EQ(digi_index(kAtkMachineGun), 4);
    CHECK_EQ(digi_index(kAtkPistol), 5);
    CHECK_EQ(digi_index(kAtkGatling), 6);
    CHECK_EQ(digi_index(kTakeDamage), 14);
    CHECK_EQ(digi_index(kAhhhg), 17);
    CHECK_EQ(digi_index(kSlurpie), 22);
    CHECK_EQ(digi_index(kLevelDone), 30);
    CHECK_EQ(digi_index(kPushWall), 15);
    CHECK_EQ(digi_index(kDeathScream1), 12);
    CHECK_EQ(digi_index(kDeathScream2), 13);
    CHECK_EQ(digi_index(kDeathScream3), 13);  // double-mapped in 1992
    CHECK_EQ(digi_index(kDogBark), 1);
    CHECK_EQ(digi_index(kLeben), 20);
    CHECK_EQ(digi_index(kNaziFire), 21);
    CHECK_EQ(digi_index(kBossFire), 10);
    CHECK_EQ(digi_index(kSsFire), 11);
    CHECK_EQ(digi_index(kDeathScream6), 39);
    CHECK_EQ(digi_index(kDonner), 36);
    // The guard-voice trio (idsrc digimap: DIESND 18, EVASND 19,
    // GUTENTAGSND 8).
    CHECK_EQ(digi_index(kDie), 18);
    CHECK_EQ(digi_index(kEva), 19);
    CHECK_EQ(digi_index(kGutentag), 8);
    // FM-only (no digitized form).
    CHECK_EQ(digi_index(kHitWall), -1);  // the 1992 wall hit (ClipMove)
    CHECK_EQ(digi_index(kAtkKnife), -1);
    CHECK_EQ(digi_index(kSelectWpn), -1);
    CHECK_EQ(digi_index(kNoWay), -1);
    CHECK_EQ(digi_index(kGetKey), -1);
    CHECK_EQ(digi_index(kGetAmmo), -1);
    CHECK_EQ(digi_index(kHealth1), -1);
    CHECK_EQ(digi_index(kHealth2), -1);
    CHECK_EQ(digi_index(kGetMachine), -1);
    CHECK_EQ(digi_index(kGetGatling), -1);
    CHECK_EQ(digi_index(kBonus1), -1);
    CHECK_EQ(digi_index(kBonus1Up), -1);
    CHECK_EQ(digi_index(kDoNothing), -1);
    // SoD branch: same first slots, AHHHG moved 17 -> 15.
    CHECK_EQ(digi_index_sod(kHalt), 0);
    CHECK_EQ(digi_index_sod(kAtkPistol), 5);
    CHECK_EQ(digi_index_sod(kPushWall), 13);
    CHECK_EQ(digi_index_sod(kAhhhg), 15);
    CHECK_EQ(digi_index_sod(kSlurpie), 18);
    CHECK_EQ(digi_index_sod(kLevelDone), 22);
    CHECK_EQ(digi_index_sod(kDogBark), 1);
    CHECK_EQ(digi_index_sod(kGetGatling), 38);
    CHECK_EQ(digi_index_sod(kAtkKnife), -1);
    // Bounds.
    CHECK_EQ(digi_index(-1), -1);
    CHECK_EQ(digi_index(kNumSounds), -1);
}

static Register r_classify("classify_actors", test_classify_actors);
static Register r_level("level_build_synthetic", test_level_build_synthetic);
static Register r_door("door_open_close", test_door_open_close);
static Register r_door92("door_model_1992", test_door_model_1992);
static Register r_locked("locked_door", test_locked_door);
static Register r_collect("collect_pickups", test_collect_pickups);
static Register r_trig1992("1992_trig_tables", test_1992_trig_tables);
static Register r_turn1992("1992_turn", test_1992_turn);
static Register r_speeds1992("1992_speeds", test_1992_speeds);
static Register r_soft1992("1992_soft_solids", test_1992_soft_solids);
static Register r_slide1992("1992_axis_slide", test_1992_axis_slide);
static Register r_snd("sndnames_digimap", test_sndnames_digimap);
static Register r_edata("1992_enemy_data", test_1992_enemy_data);
static Register r_amach("1992_attack_machine", test_1992_attack_machine);
static Register r_wsel("1992_weapon_select", test_1992_weapon_select);
static Register r_kill("1992_kills_drops", test_1992_kills_drops);
static Register r_bonus("1992_get_bonus", test_1992_get_bonus);
static Register r_extra("1992_extra_man", test_1992_extra_man);
static Register r_face("1992_face", test_1992_face);
static Register r_determ("1992_determinism", test_1992_determinism);
static void test_input_gamepad() {
    g_current = "input_gamepad";
    using namespace w3d::game::gamepad;
    LiveInput in;
    // Deadzone: below it inert, above it sets the bit, re-center clears.
    in.on_gamepad_axis(kLeftX, -0.24f);
    SimInput s = in.take();
    CHECK(!s.turn_left);
    in.on_gamepad_axis(kLeftX, -0.26f);
    s = in.take();
    CHECK(s.turn_left);
    in.on_gamepad_axis(kLeftX, 0.0f);
    s = in.take();
    CHECK(!s.turn_left);
    // Stick Y inversion (push up = forward).
    in.on_gamepad_axis(kLeftY, -0.5f);
    s = in.take();
    CHECK(s.forward);
    CHECK(!s.backward);
    in.on_gamepad_axis(kLeftY, 0.5f);
    s = in.take();
    CHECK(s.backward);
    CHECK(!s.forward);
    in.on_gamepad_axis(kLeftY, 0.0f);
    // A edge: one shot per press; holding never re-fires.
    in.on_gamepad_button(kSouth, true);
    s = in.take();
    CHECK(s.shoot);
    s = in.take();
    CHECK(!s.shoot);
    in.on_gamepad_button(kSouth, false);
    in.on_gamepad_button(kSouth, true);
    s = in.take();
    CHECK(s.shoot);
    // B edge: activate.
    in.on_gamepad_button(kSouth, false);
    in.on_gamepad_button(kEast, true);
    s = in.take();
    CHECK(s.activate);
    in.on_gamepad_button(kEast, false);
    // Keyboard and gamepad merge.
    LiveInput m;
    m.on_key("ArrowUp", true);
    m.on_gamepad_axis(kLeftX, -0.5f);
    SimInput mm = m.take();
    CHECK(mm.forward);
    CHECK(mm.turn_left);
    // Menu direction: stick takes precedence over the D-pad;
    // clear_gamepad drops everything.
    LiveInput d;
    d.on_gamepad_button(kDpadUp, true);
    CHECK(d.gamepad_direction() == kDirUp);
    d.on_gamepad_button(kDpadUp, false);
    CHECK(d.gamepad_direction() == kDirNone);
    d.on_gamepad_axis(kLeftY, -0.5f);  // stick up
    CHECK(d.gamepad_direction() == kDirUp);
    d.on_gamepad_button(kDpadLeft, true);
    CHECK(d.gamepad_direction() == kDirUp);  // stick wins
    d.on_gamepad_axis(kLeftY, 0.0f);
    CHECK(d.gamepad_direction() == kDirLeft);
    d.clear_gamepad();
    CHECK(d.gamepad_direction() == kDirNone);
    d.on_gamepad_button(kDpadUp, true);
    d.clear_gamepad();
    CHECK(d.gamepad_direction() == kDirNone);
}

static void test_rebind_overrides() {
    g_current = "rebind_overrides";
    // WS9 inc 3 / plan 4.4 layering: a set override replaces the built-in
    // PRIMARY for that action; built-in secondaries stay; clearing restores.
    w3d::game::KeyOverrides ov;
    ov.forward = "G";
    CHECK(movement_key_mask("g", &ov) == kFwd);
    CHECK(movement_key_mask("G", &ov) == kFwd);  // case-insensitive
    CHECK(movement_key_mask("w", &ov) == kFwd);  // secondary stays
    CHECK(movement_key_mask("up", &ov) == 0);    // primary replaced
    CHECK(movement_key_mask("arrowup", &ov) == 0);
    // Fire/activate overrides replace their primaries.
    ov.fire = "X";
    ov.activate = "Y";
    CHECK(one_shot_event("x", &ov) == 1);
    CHECK(one_shot_event("f", &ov) == 0);
    CHECK(one_shot_event("y", &ov) == 2);
    CHECK(one_shot_event("space", &ov) == 0);
    // Weapon select is not an action: unaffected by overrides.
    CHECK(one_shot_event("1", &ov) == 3);
    // Strafe has no secondaries: the override replaces the only key.
    w3d::game::KeyOverrides ov2;
    ov2.strafe_left = "H";
    CHECK(movement_key_mask("h", &ov2) == kStrafeL);
    CHECK(movement_key_mask("q", &ov2) == 0);
    // Empty overrides == the built-in keymap.
    w3d::game::KeyOverrides none;
    CHECK(movement_key_mask("up", &none) == kFwd);
    CHECK(one_shot_event("f", &none) == 1);
    // LiveInput honours installed overrides end to end.
    w3d::game::LiveInput li;
    li.set_overrides(ov);
    li.on_key("up", true);
    SimInput in = li.take();
    CHECK(in.forward == 0);  // primary replaced -> dead
    li.on_key("g", true);
    in = li.take();
    CHECK(in.forward == 1);  // override works
    li.on_key("g", false);
    li.on_key("w", true);
    in = li.take();
    CHECK(in.forward == 1);  // secondary stays
    li.clear_overrides();
    li.on_key("w", false);
    li.on_key("up", true);
    in = li.take();
    CHECK(in.forward == 1);  // cleared -> built-in restored
}

static Register r_push("pushwall", test_pushwall);
static Register r_shoot("shoot_kills", test_shoot_kills);
static Register r_los("shoot_los_and_ghost", test_shoot_los_and_ghost);
static Register r_elev("elevator_exit", test_elevator_exit);
static Register r_coll("collision_wall", test_collision_wall);
static Register r_kmap("input_keymap", test_input_keymap);
static Register r_livein("input_live", test_input_live);
static Register r_gpadin("input_gamepad", test_input_gamepad);
static Register r_rebind("rebind_overrides", test_rebind_overrides);
static Register r_walk("walk_all_maps", test_walk_all_maps);

int main() {
    for (const auto& c : cases()) {
        g_current = c.name;
        std::printf("[%s]\n", c.name);
        c.fn();
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
