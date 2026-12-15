// w3d game/sim.cpp — headless deterministic game simulation.
//
// Movement: the 1992 integer-angle sim (byte-verified against WOLF3D.EXE,
// see the header). Player state (WS7a): the 1992 state machine verbatim
// (idsrc WL_AGENT.C / id_WL_STATE.C / WL_ACT2.C / WL_DRAW.C): health/
// ammo/weapon/keys/score/lives, the attackinfo[4][4] attack state
// machine, the 1992 target projection (TransformActor) with the LOS
// simplification (docs/formats.md), damage by Chebyshev tile distance
// with the non-combat double-damage fudge, enemy hit points by
// difficulty, kill points, drops, the 1992 GetBonus dispatch, the face
// timer (UpdateFace) and the A_DeathScream timing (die1 state exit
// action, delayed by the die1 tictime; schabbs/realHitler additionally
// scream explicitly on the kill tick, exactly as the 1992 KillActor
// does). All randomness is the 1992 US_RndT table PRNG with a FIXED
// seed (index starts 0; the 1992 seeded it from the system clock — we
// trade that one byte for reproducible goldens, docs/formats.md).
#include "game/sim.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "game/sndnames.hpp"

namespace w3d::game {

namespace {

// 1992 FixedByFrac (idsrc/WL_DRAW.C, byte-verified at WOLF3D.EXE 0xEBCF):
// multiply a 16.16 two's-complement value a by a 16-bit fraction b
// (passed sign-magnitude in 32 bits: bit 31 sign, low 16 bits magnitude).
// result = (|a| * b_low) >> 16, sign = (b negative) XOR (a negative).
// The /65536 is implicit in the 16x16 multiply keeping the high word.
std::int32_t fixed_by_frac(std::int32_t a, std::int32_t b) {
    const std::uint32_t mag = (a < 0) ? static_cast<std::uint32_t>(-a)
                                      : static_cast<std::uint32_t>(a);
    const std::uint32_t frac = static_cast<std::uint32_t>(b) & 0xFFFFu;
    std::int32_t r = static_cast<std::int32_t>((mag * frac) >> 16);
    if ((b < 0) != (a < 0))
        r = -r;
    return r;
}

// 1992 US_RndT table (idsrc id_ID_US_A.ASM rndtable, 256 bytes verbatim).
// US_RndT post-increments rndindex (mod 256) then reads — the first draw
// from a zeroed index is table[1].
constexpr std::uint8_t kRndTable[256] = {
    0,   8,   109, 220, 222, 241, 149, 107, 75,  248, 254, 140, 16,  66,
    74,  21,  211, 47,  80,  242, 154, 27,  205, 128, 161, 89,  77,  36,
    95,  110, 85,  48,  212, 140, 211, 249, 22,  79,  200, 50,  28,  188,
    52,  140, 202, 120, 68,  145, 62,  70,  184, 190, 91,  197, 152, 224,
    149, 104, 25,  178, 252, 182, 202, 182, 141, 197, 4,   81,  181, 242,
    145, 42,  39,  227, 156, 198, 225, 193, 219, 93,  122, 175, 249, 0,
    175, 143, 70,  239, 46,  246, 163, 53,  163, 109, 168, 135, 2,   235,
    25,  92,  20,  145, 138, 77,  69,  166, 78,  176, 173, 212, 166, 113,
    94,  161, 41,  50,  239, 49,  111, 164, 70,  60,  2,   37,  171, 75,
    136, 156, 11,  56,  42,  146, 138, 229, 73,  146, 77,  61,  98,  196,
    135, 106, 63,  197, 195, 86,  96,  203, 113, 101, 170, 247, 181, 113,
    80,  250, 108, 7,   255, 237, 129, 226, 79,  107, 112, 166, 103, 241,
    24,  223, 239, 120, 198, 58,  60,  82,  128, 3,   184, 66,  143, 224,
    145, 224, 81,  206, 163, 45,  63,  90,  168, 114, 59,  33,  159, 95,
    28,  139, 123, 98,  125, 196, 15,  70,  194, 253, 54,  14,  109, 226,
    71,  17,  161, 93,  186, 87,  244, 138, 20,  52,  123, 251, 26,  36,
    17,  46,  52,  231, 232, 76,  31,  221, 84,  37,  216, 165, 212, 106,
    197, 242, 98,  43,  39,  175, 254, 145, 190, 84,  118, 222, 187, 136,
    120, 163, 236, 249,
};

// 1992 attackinfo (idsrc WL_AGENT.C — identical in WOLF3D.EXE):
// {tics, attack, frame} per weapon, 4 steps of 6 tics each.
//   attack: -1 = end of the sequence (restore weapon), 0 = nothing,
//   1 = gun fire, 2 = knife strike, 3 = MG auto (jump to step 0 if held),
//   4 = chaingun step (fall through to fire; jump to step 0 if held).
// The MG fires repeatedly while held (case 3); the chaingun burst-fires
// twice per tap (case 4 falls through to case 1) and repeats while held.
struct AtkInfo {
    int tics;
    int attack;
    int frame;
};
constexpr AtkInfo kAttackInfo[kNumWeapons][4] = {
    {{6, 0, 1}, {6, 2, 2}, {6, 0, 3}, {6, -1, 4}},  // knife
    {{6, 0, 1}, {6, 1, 2}, {6, 0, 3}, {6, -1, 4}},  // pistol
    {{6, 0, 1}, {6, 1, 2}, {6, 3, 3}, {6, -1, 4}},  // machine gun
    {{6, 0, 1}, {6, 1, 2}, {6, 4, 3}, {6, -1, 4}},  // chaingun
};

// 1992 A_DeathScream easter-egg class set (mutant/guard/officer/ss/dog).
bool easter_scream_class(EnemyType t) {
    switch (t) {
        case EnemyType::kZombie:
        case EnemyType::kGuard:
        case EnemyType::kOfficer:
        case EnemyType::kSS:
        case EnemyType::kDog:
            return true;
        default:
            return false;
    }
}

// 1992 A_DeathScream local (SD_PlaySound, not PlaySoundLocActor) classes:
// the scream plays at the player's position, no panning.
bool local_scream_class(EnemyType t) {
    switch (t) {
        case EnemyType::kHans:
        case EnemyType::kSchabbs:
        case EnemyType::kFakeHitler:
        case EnemyType::kHitler:
        case EnemyType::kGretel:
        case EnemyType::kOtto:
        case EnemyType::kFettgesicht:
            return true;
        default:
            return false;
    }
}

// 1992 PlaceItemType: the drop item's map value (its def/sprite) — the
// statinfo entry whose type matches the item (idsrc id_WL_ACT1.C).
std::uint16_t drop_map_value(Bonus b) {
    switch (b) {
        case Bonus::kClip2: return 49;      // clip sprite, +4 effect
        case Bonus::kMachinegun: return 50;
        case Bonus::kKey1: return 43;
        default: return 0;
    }
}

}  // namespace

// ---- 1992 trig tables ----

Simulation::TrigTables::TrigTables() {
    // BuildTables (idsrc/WL_MAIN.C): float angle = 0;
    // anglestep = PI/2/ANGLEQUAD (ANGLEQUAD = 90); for i = 0..90:
    //   value = GLOBAL1 * sin(angle)   // GLOBAL1 = (1l<<16), fixed = long
    //   sintable[i] = sintable[180-i] = value
    //   sintable[360-i] = sintable[180+i] = value | 0x80000000l
    //   angle += anglestep
    // The 1992 PI macro is 3.141592657 (not full precision); its f32
    // truncation of PI/2/90 is 0x3C8EFA35 — identical to the full-
    // precision value, so the tables are the same either way. sin() is
    // double (float arg promoted by the C ABI) and 65536 is a power of
    // two (exact in double), so the only sensitivity is the float32
    // angle accumulation; every entry is >= 1e-9 from an integer
    // boundary (i = 0 is exactly 0), so any IEEE double sin produces
    // this table. The float32 angle never lands exactly on PI/2, so the
    // 90-degree entry truncates to 65535 (bit 31 clear; the high-word
    // drop in FixedByFrac is inert for every entry).
    const float anglestep = static_cast<float>(3.14159265358979323846 / 2.0 /
                                              90.0);
    float angle = 0.0f;
    for (int i = 0; i <= 90; ++i) {
        const std::int32_t value = static_cast<std::int32_t>(
            65536.0 * std::sin(static_cast<double>(angle)));
        if (i == 0) {
            sin[0] = 0;
            sin[180] = 0;  // the signed-zero alias (450-entry [360]) is unused
        } else {
            sin[i] = value;
            sin[180 - i] = value;
            sin[kAngleStep - i] = value | 0x80000000;
            sin[180 + i] = value | 0x80000000;
        }
        angle += anglestep;
    }
}

double Simulation::dx() const {
    return std::cos(angle_ * 3.14159265358979323846 / 180.0);
}

double Simulation::dy() const {
    return -std::sin(angle_ * 3.14159265358979323846 / 180.0);
}

Simulation::Simulation(Level level)
    : Simulation(std::move(level), SimContext{}) {}

Simulation::Simulation(Level level, const SimContext& ctx)
    : level_(std::move(level)),
      run_(ctx.run),
      difficulty_(ctx.difficulty),
      player_(ctx.player),
      mapon_(ctx.map_index),
      spear_(ctx.sod) {
    px_ = static_cast<std::int32_t>(
        std::llround(level_.px * static_cast<double>(kTileGlobal)));
    py_ = static_cast<std::int32_t>(
        std::llround(level_.py * static_cast<double>(kTileGlobal)));
    // Spawn facing (level.pdx/pdy are exact cardinals) -> 1992 angle.
    // Direction at angle a is (cos a, -sin a).
    int deg = static_cast<int>(
        std::llround(std::atan2(-level_.pdy, level_.pdx) * 180.0 /
                     3.14159265358979323846));
    angle_ = deg % kAngleStep;
    if (angle_ < 0)
        angle_ += kAngleStep;
    // 1992 doors: spawn the state machine from the level door table; the
    // area graph seeds at the player's spawn area (1992 InitAreas).
    for (const auto& ds : level_.doors) {
        Door d;
        d.x = ds.x;
        d.y = ds.y;
        d.vertical = ds.vertical;
        d.lock = ds.lock;
        doors_.push_back(d);
    }
    player_area_ = area_of_cell(px_ >> kTileShift, py_ >> kTileShift);
    areabyplayer_.fill(false);
    areabyplayer_[player_area_] = true;
    for (std::uint16_t y = 0; y < w3d::kMapSide; ++y)
        for (std::uint16_t x = 0; x < w3d::kMapSide; ++x) {
            const auto idx = static_cast<std::size_t>(y) * w3d::kMapSide + x;
            const std::uint16_t m0 = level_.cell0(x, y);
            if (90 <= m0 && m0 <= 101)
                door_cell_[idx] = true;
        }
    // 1992 SpawnStand/Spawn*: hit points from the difficulty table.
    for (auto& a : level_.actors)
        if (a.def && a.def->killable && a.alive)
            a.hitpoints = enemy_hitpoints(a.def->enemy, difficulty_);
}

// Emit one discrete event for the app to handle (audio, messages, rumble).
void Simulation::emit(Event::Type type, int sfxIndex, double wx, double wy) {
    Event e;
    e.type = type;
    e.sfxIndex = sfxIndex;
    e.wx = wx;
    e.wy = wy;
    events_.push_back(std::move(e));
}

// WS7b: a Message event carrying the text for the status-bar message
// line (plan-approved addition — the 1992 base game has no in-game
// text; the style follows the Spear-era message line).
void Simulation::emit_message(const std::string& text, double wx, double wy) {
    Event e;
    e.type = Event::Message;
    e.text = text;
    e.wx = wx;
    e.wy = wy;
    events_.push_back(std::move(e));
}

// ------------------------------------------------------------- actors

void Simulation::update_actors() {
    for (auto& a : level_.actors) {
        if (a.removed)
            continue;
        if (a.animating) {
            a.anim_timer += 1;
            if (a.anim_timer >= kAnimTicks) {
                a.anim_timer = 0;
                if (a.anim_frame >= a.anim_frames - 1) {
                    if (a.anim_loop) {
                        a.anim_frame = 0;
                    } else {
                        a.animating = false;  // stays on the final frame
                    }
                } else {
                    a.anim_frame += 1;
                }
                a.sprite = a.anim_sprites[a.anim_frame];
            }
        }
        // 1992 death scream: the die1 state's exit action, delayed by the
        // die1 tictime (set on the kill tick; ticks down once per actor
        // pass, so it fires `t` ticks after the kill).
        if (!a.alive && a.scream_ticks > 0) {
            a.scream_ticks -= 1;
            if (a.scream_ticks == 0) {
                a.scream_ticks = -1;
                const int snd = death_scream_sound(a);
                if (snd >= 0) {
                    if (local_scream_class(a.def->enemy))
                        emit(Event::SfxSound, snd, x(), y());  // local
                    else
                        emit(Event::SfxSound, snd, a.wx(), a.wy());
                }
            }
        }
    }
}

// ------------------------------------------------------------- doors
//
// 1992 door model (id_WL_ACT1.C, ported verbatim where the source is
// unambiguous): doorobjlist state machine (dr_closed/opening/open/
// closing), doorposition 0..0xffff sliding tics<<10 per tick (64 ticks to
// open, 64 to close), OPENTICS=300 hold-open then CloseDoor, CloseDoor
// refuses while anything solid overlaps the doorway, DoorClosing re-opens
// when something got inside, and the area graph (areaconnect/
// areabyplayer, BFS from the player's area) gates the door sounds.
//
// Documented deviations: (1) the player/actor area number is taken from the
// cell's plane0 area marker at spawn only (the 1992 release source assigns
// it only at spawn / on the AMBUSHTILE path; the EXE's move-time update is
// not in the release); (2) area indices outside 0..36 clamp to 0 instead of
// indexing out of bounds; (3) the close-refusal box test is symmetric
// center±MINDIST against the door tile (the 1992 left-edge arithmetic is
// asymmetric between the east and west side cells).

int Simulation::area_of_cell(int x, int y) const {
    const std::uint16_t v = level_.cell0(x, y);
    if (v >= kAreaTile && v - kAreaTile < kNumAreas)
        return v - kAreaTile;
    return 0;
}

void Simulation::connect_areas() {
    // 1992 ConnectAreas + RecursiveConnect: mark every area reachable
    // from the player's area over areaconnect > 0.
    areabyplayer_.fill(false);
    areabyplayer_[player_area_] = true;
    std::vector<int> stack{player_area_};
    while (!stack.empty()) {
        const int a = stack.back();
        stack.pop_back();
        for (int i = 0; i < kNumAreas; ++i) {
            if (areaconnect_[static_cast<std::size_t>(a) * kNumAreas + i] &&
                !areabyplayer_[i]) {
                areabyplayer_[i] = true;
                stack.push_back(i);
            }
        }
    }
}

void Simulation::open_door(int i) {
    Door& d = doors_[static_cast<std::size_t>(i)];
    if (d.action == 2)  // dr_open: reset the hold-open timer
        d.ticcount = 0;
    else
        d.action = 1;  // dr_opening
}

void Simulation::close_door(int i) {
    Door& d = doors_[static_cast<std::size_t>(i)];
    const int tx = d.x, ty = d.y;
    // Don't close on anything solid in the doorway (1992 CloseDoor). The
    // refusal box matches the closed-door solid box in try_move()
    // (kMinActorDist per axis): a narrower box (1992's 0.5+MINDIST) lets
    // the close start while the player still overlaps the solid box,
    // pinning them against the closing door. Deviation 4 from the literal
    // 1992 box; see the WS7b plan notes.
    const double md =
        kMinActorDist / static_cast<double>(kTileGlobal);  // in cells
    const auto covered = [&](double wx, double wy) {
        return std::abs(wx - (tx + 0.5)) < md && std::abs(wy - (ty + 0.5)) < md;
    };
    if (covered(px_ / static_cast<double>(kTileGlobal),
                py_ / static_cast<double>(kTileGlobal)))
        return;
    for (const auto& a : level_.actors) {
        if (a.alive && !a.removed && covered(a.wx(), a.wy()))
            return;
    }
    // Door sound only in an area connected to the player's (1992 gate).
    if (areabyplayer_[area_of_cell(tx, ty)])
        emit(Event::SfxSound, kCloseDoor, tx + 0.5, ty + 0.5);
    d.action = 3;  // dr_closing
    // The door space is solid again while closing.
    level_.blocking[static_cast<std::size_t>(ty) * w3d::kMapSide + tx] = true;
}

void Simulation::operate_door(int i) {
    Door& d = doors_[static_cast<std::size_t>(i)];
    // 1992 OperateDoor: locked doors need the key bit (dr_lock1..4 ->
    // keys bit 0..3); locked = NOWAYSND (+ our plan-approved message).
    if (d.lock >= 1 && d.lock <= 4) {
        if (!((player_.keys >> (d.lock - 1)) & 1)) {
            emit(Event::SfxSound, kNoWay, d.x + 0.5, d.y + 0.5);
            emit_message("That door is locked", d.x + 0.5, d.y + 0.5);
            return;
        }
    }
    switch (d.action) {
    case 0:  // dr_closed
    case 3:  // dr_closing
        open_door(i);
        break;
    case 1:  // dr_opening
    case 2:  // dr_open
        close_door(i);
        break;
    default:
        break;
    }
}

void Simulation::move_doors() {
    // 1992 MoveDoors (WL_PLAY.C:1406, before the DoActor list).
    for (std::size_t i = 0; i < doors_.size(); ++i) {
        Door& d = doors_[i];
        const int idx =
            static_cast<std::size_t>(d.y) * w3d::kMapSide + d.x;
        switch (d.action) {
        case 2:  // dr_open: hold OPENTICS, then close
            if (++d.ticcount >= kDoorOpenTicks)
                close_door(static_cast<int>(i));
            break;
        case 1: {  // dr_opening
            if (d.position == 0) {
                // Just starting to open: connect the two areas (1992
                // DoorOpening). Side cells follow the door orientation:
                // vertical doors connect east/west, others north/south.
                const int a1 = d.vertical ? area_of_cell(d.x + 1, d.y)
                                          : area_of_cell(d.x, d.y + 1);
                const int a2 = d.vertical ? area_of_cell(d.x - 1, d.y)
                                          : area_of_cell(d.x, d.y - 1);
                auto& c12 =
                    areaconnect_[static_cast<std::size_t>(a1) * kNumAreas + a2];
                auto& c21 =
                    areaconnect_[static_cast<std::size_t>(a2) * kNumAreas + a1];
                if (c12 < 255)
                    ++c12;
                if (c21 < 255)
                    ++c21;
                connect_areas();
                if (areabyplayer_[a1])
                    emit(Event::SfxSound, kOpenDoor, d.x + 0.5, d.y + 0.5);
            }
            d.position += 1024;  // tics<<10 with tics = 1
            if (d.position >= 0xffff) {
                d.position = 0xffff;
                d.ticcount = 0;
                d.action = 2;
                level_.blocking[idx] = false;  // fully open: passable
            }
            break;
        }
        case 3: {  // dr_closing
            // Something got inside the door -> re-open (1992 DoorClosing).
            const bool player_in = (px_ >> kTileShift) == d.x &&
                                   (py_ >> kTileShift) == d.y;
            bool actor_in = false;
            for (const auto& a : level_.actors) {
                if (a.alive && !a.removed && a.x == d.x && a.y == d.y) {
                    actor_in = true;
                    break;
                }
            }
            if (player_in || actor_in) {
                open_door(static_cast<int>(i));
                break;
            }
            if (d.position <= 1024) {
                d.position = 0;
                d.action = 0;  // dr_closed
                // Fully closed: disconnect the areas (1992 DoorClosing).
                const int a1 = d.vertical ? area_of_cell(d.x + 1, d.y)
                                          : area_of_cell(d.x, d.y + 1);
                const int a2 = d.vertical ? area_of_cell(d.x - 1, d.y)
                                          : area_of_cell(d.x, d.y - 1);
                auto& c12 =
                    areaconnect_[static_cast<std::size_t>(a1) * kNumAreas + a2];
                auto& c21 =
                    areaconnect_[static_cast<std::size_t>(a2) * kNumAreas + a1];
                if (c12)
                    --c12;
                if (c21)
                    --c21;
                connect_areas();
            } else {
                d.position -= 1024;
            }
            break;
        }
        default:
            break;
        }
    }
}

int Simulation::active_doors() const {
    int n = 0;
    for (const auto& d : doors_)
        if (d.action == 1 || d.action == 3)
            ++n;  // mid-slide (the old timer window)
    return n;
}

void Simulation::update_wall_timers() {
    for (std::size_t i = 0; i < wall_timers_.size(); ++i) {
        WallTimer& tm = wall_timers_[i];
        tm.t += 1;
        if (tm.t != kDoorTicks)  // reference: exactly t === 64
            continue;
        const int x = tm.x, y = tm.y;
        const int dx = tm.dx, dy = tm.dy;
        const std::uint16_t wall_value = level_.cell0(x, y);
        level_.set_cell0(x, y, level_.cell0(x - dx, y - dy));  // copy from behind
        level_.set_cell0(x + dx, y + dy, wall_value);
        level_.set_cell1(x, y, 0);
        level_.blocking[static_cast<std::size_t>(y) * w3d::kMapSide + x] = false;
        level_.blocking[static_cast<std::size_t>(y + dy) * w3d::kMapSide + (x + dx)] = true;
        tm.steps -= 1;
        if (tm.steps > 0 && !level_.is_blocking(x + 2 * dx, y + 2 * dy)) {
            level_.set_cell1(x + dx, y + dy, 98);  // marker keeps moving
            tm.t = 0;
            tm.x = static_cast<std::uint16_t>(x + dx);
            tm.y = static_cast<std::uint16_t>(y + dy);
        } else {
            wall_timers_.erase(wall_timers_.begin() + static_cast<long>(i));
            --i;
        }
    }
}

// ------------------------------------------------------------- player
// (1992 ControlMovement / Thrust / ClipMove / TryMove)

// ControlMovement (WOLF3D.EXE 0x12063, binary-decoded; PollControls from
// the 1992 id source). Order: build controlx/controly (keyboard scale
// 35/70, mouse contribution, clamp ±100); strafe mode XOR rotate mode
// (the 1992 strafe button switches the direction keys' role — our q/d
// keys are the dedicated equivalent, so held strafe keys suppress
// turning exactly like the original); then forward (angle, M*150) or
// backward (angle+180, M*100).
void Simulation::control_movement(const SimInput& in) {
    const int m = in.run ? kRunMove : kBaseMove;
    int controly = 0;
    if (in.forward)
        controly -= m;
    if (in.backward)
        controly += m;
    if (controly > kControlClamp)
        controly = kControlClamp;
    if (controly < -kControlClamp)
        controly = -kControlClamp;

    if (in.strafe_left || in.strafe_right) {
        // Strafe mode (1992: strafe button held): the direction input is
        // the strafe key (right -> angle-90, left -> angle+90), speed =
        // |controlx| * MOVESCALE; turning is suppressed (original
        // semantics: no simultaneous turn + strafe).
        int controlx = 0;
        if (in.strafe_right)
            controlx += m;
        if (in.strafe_left)
            controlx -= m;
        controlx += in.mouse_turn;
        if (controlx > kControlClamp)
            controlx = kControlClamp;
        if (controlx < -kControlClamp)
            controlx = -kControlClamp;
        if (controlx != 0) {
            int angle = angle_;
            if (controlx > 0)
                angle -= kAngleStep / 4;
            else
                angle += kAngleStep / 4;
            if (angle < 0)
                angle += kAngleStep;
            if (angle >= kAngleStep)
                angle -= kAngleStep;
            thrust(angle, static_cast<std::int32_t>(
                              (controlx > 0 ? controlx : -controlx) *
                              kMoveScale));
        }
    } else {
        // Rotate mode: anglefrac in 1/20-degree units; idiv truncation
        // (C integer division), right key decreases the angle.
        int controlx = 0;
        if (in.turn_right)
            controlx += m;
        if (in.turn_left)
            controlx -= m;
        controlx += in.mouse_turn;
        if (controlx > kControlClamp)
            controlx = kControlClamp;
        if (controlx < -kControlClamp)
            controlx = -kControlClamp;
        if (controlx != 0) {
            anglefrac_ += controlx;
            const int units = anglefrac_ / kAngleScale;
            anglefrac_ -= units * kAngleScale;
            angle_ -= units;
            if (angle_ >= kAngleStep)
                angle_ -= kAngleStep;
            if (angle_ < 0)
                angle_ += kAngleStep;
        }
    }

    if (controly < 0) {
        thrust(angle_, static_cast<std::int32_t>(-controly * kMoveScale));
    } else if (controly > 0) {
        int angle = angle_ + kAngleStep / 2;
        if (angle >= kAngleStep)
            angle -= kAngleStep;
        thrust(angle, static_cast<std::int32_t>(controly * kBackMoveScale));
    }
}

// Thrust (WOLF3D.EXE 0x12A71; Spear wl_agent.c Thrust). Clamp the speed
// to MINDIST*2-1, build the 16.16 displacement from the tables, clip it,
// then collect on tile entry. (thrustspeed — the gun-bob accumulator — is
// a render-side effect and is not modeled; the EXITTILE check maps to
// our activate-based elevator exit.)
void Simulation::thrust(int angle, std::int32_t speed) {
    if (speed >= 2 * kPlayerSize)
        speed = kMaxSpeed;  // 0xAFFF = MINDIST*2-1
    const std::int32_t xmove = fixed_by_frac(speed, trig_.cost(angle));
    const std::int32_t ymove = -fixed_by_frac(speed, trig_.sin[angle]);
    const int old_tx = px_ >> kTileShift;
    const int old_ty = py_ >> kTileShift;
    clip_move(xmove, ymove);
    const int tx = px_ >> kTileShift;
    const int ty = py_ >> kTileShift;
    if (tx != old_tx || ty != old_ty)
        collect_cell(tx, ty);
}

// TryMove (WOLF3D.EXE 0x127A4; Spear wl_agent.c TryMove, Spear-exact).
// 1) the ±PLAYERSIZE box must be free of solid cells (doors are actors,
//    not statics, in the 1992 model — excluded here); 2) closed doors and
//    living killable actors block when within MINACTORDIST on BOTH axes
//    (the original's soft-solids; corpses, ghosts, props do not).
bool Simulation::try_move() const {
    const std::int32_t xl = (px_ - kPlayerSize) >> kTileShift;
    const std::int32_t yl = (py_ - kPlayerSize) >> kTileShift;
    const std::int32_t xh = (px_ + kPlayerSize) >> kTileShift;
    const std::int32_t yh = (py_ + kPlayerSize) >> kTileShift;
    for (int y = yl; y <= yh; ++y) {
        for (int x = xl; x <= xh; ++x) {
            if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
                return false;  // map bounds act as walls
            const auto idx =
                static_cast<std::size_t>(y) * w3d::kMapSide + x;
            if (level_.blocking[idx] && !door_cell_[idx])
                return false;
        }
    }
    int al = static_cast<int>(yl), ah = static_cast<int>(yh);
    int bl = static_cast<int>(xl), bh = static_cast<int>(xh);
    if (al > 0)
        --al;
    if (ah < static_cast<int>(w3d::kMapSide) - 1)
        ++ah;
    if (bl > 0)
        --bl;
    if (bh < static_cast<int>(w3d::kMapSide) - 1)
        ++bh;
    // Closed doors (actors while closed in the 1992 model).
    for (int y = al; y <= ah; ++y) {
        for (int x = bl; x <= bh; ++x) {
            if (x < 0 || y < 0 || x >= w3d::kMapSide || y >= w3d::kMapSide)
                continue;
            const auto idx =
                static_cast<std::size_t>(y) * w3d::kMapSide + x;
            if (!door_cell_[idx] || !level_.blocking[idx])
                continue;
            const std::int32_t cx =
                static_cast<std::int32_t>(x) * kTileGlobal + kTileGlobal / 2;
            const std::int32_t cy =
                static_cast<std::int32_t>(y) * kTileGlobal + kTileGlobal / 2;
            const std::int32_t dx = px_ - cx;
            if (dx < -kMinActorDist || dx > kMinActorDist)
                continue;
            const std::int32_t dy = py_ - cy;
            if (dy < -kMinActorDist || dy > kMinActorDist)
                continue;
            return false;
        }
    }
    // Living enemies / bosses (shootable actors).
    for (const auto& a : level_.actors) {
        if (a.removed || !a.alive || !a.def || !a.def->killable)
            continue;
        if (a.x < static_cast<std::uint16_t>(bl) ||
            a.x > static_cast<std::uint16_t>(bh) ||
            a.y < static_cast<std::uint16_t>(al) ||
            a.y > static_cast<std::uint16_t>(ah))
            continue;
        const std::int32_t cx =
            static_cast<std::int32_t>(a.x) * kTileGlobal + kTileGlobal / 2;
        const std::int32_t cy =
            static_cast<std::int32_t>(a.y) * kTileGlobal + kTileGlobal / 2;
        const std::int32_t dx = px_ - cx;
        if (dx < -kMinActorDist || dx > kMinActorDist)
            continue;
        const std::int32_t dy = py_ - cy;
        if (dy < -kMinActorDist || dy > kMinActorDist)
            continue;
        return false;
    }
    return true;
}

// ClipMove (idsrc WL_AGENT.C; WOLF3D.EXE 0x1292D): try x+y, then x alone,
// then y alone, else keep the old position. The rejected combined move
// plays HITWALLSND when no sound is already playing (SD_SoundPlaying
// gate — the sim emits per blocked move and the app dedupes). The
// noclip branch is not modeled (no noclip in the sim). Note: HALTSND is
// the guard's FirstSighting shout (enemy AI), not the wall hit.
void Simulation::clip_move(std::int32_t xmove, std::int32_t ymove) {
    const std::int32_t basex = px_;
    const std::int32_t basey = py_;
    px_ = basex + xmove;
    py_ = basey + ymove;
    if (try_move())
        return;
    emit(Event::SfxSound, kHitWall, x(), y());
    px_ = basex + xmove;
    py_ = basey;
    if (try_move())
        return;
    px_ = basex;
    py_ = basey + ymove;
    if (try_move())
        return;
    px_ = basex;
    py_ = basey;
}

// ------------------------------------------------------------- things

// WS7b: message-line text for a successfully picked-up bonus (Spear-era
// style; the 1992 base game is silent on pickups — see the WS7b plan
// notes). "" = no message.
namespace {
const char* bonus_message(Bonus b) {
    switch (b) {
        case Bonus::kFirstAid:   return "First aid kit";
        case Bonus::kKey1:       return "Gold key";
        case Bonus::kKey2:       return "Silver key";
        case Bonus::kCross:      return "Cross";
        case Bonus::kChalice:    return "Chalice";
        case Bonus::kBible:      return "Bible";
        case Bonus::kCrown:      return "Crown";
        case Bonus::kClip:
        case Bonus::kClip2:      return "Ammo";
        case Bonus::kMachinegun: return "Machine gun";
        case Bonus::kChaingun:   return "Chaingun";
        case Bonus::kFood:       return "Food";
        case Bonus::kFullHeal:   return "Power pill";
        case Bonus::kAlpo:       return "Alpo";
        case Bonus::kGibs:       return "Gibs";
        default:                 return "";
    }
}
}  // namespace

// 1992 GetBonus (idsrc WL_AGENT.C), dispatching on the actor's OWN
// bonus field (a dropped clip2 carries kClip2 although it renders as
// the clip sprite). Items whose effect cannot be applied STAY (early
// return, exactly like the 1992).
void Simulation::get_bonus(Actor& a) {
    const double wx = static_cast<double>(a.x) + 0.5;
    const double wy = static_cast<double>(a.y) + 0.5;
    switch (a.bonus) {
        case Bonus::kFirstAid:
            if (player_.health == 100)
                return;
            emit(Event::SfxSound, kHealth2, wx, wy);
            heal_self(25);
            break;
        case Bonus::kKey1:
        case Bonus::kKey2:
            give_key(static_cast<int>(a.bonus) - static_cast<int>(Bonus::kKey1));
            emit(Event::SfxSound, kGetKey, wx, wy);
            break;
        case Bonus::kCross:
            emit(Event::SfxSound, kBonus1, wx, wy);
            give_points(100);
            score_.treasures += 1;
            break;
        case Bonus::kChalice:
            emit(Event::SfxSound, kBonus2, wx, wy);
            give_points(500);
            score_.treasures += 1;
            break;
        case Bonus::kBible:
            emit(Event::SfxSound, kBonus3, wx, wy);
            give_points(1000);
            score_.treasures += 1;
            break;
        case Bonus::kCrown:
            emit(Event::SfxSound, kBonus4, wx, wy);
            give_points(5000);
            score_.treasures += 1;
            break;
        case Bonus::kClip:
            if (player_.ammo == kAmmoMax)
                return;
            emit(Event::SfxSound, kGetAmmo, wx, wy);
            give_ammo(8);
            break;
        case Bonus::kClip2:
            if (player_.ammo == kAmmoMax)
                return;
            emit(Event::SfxSound, kGetAmmo, wx, wy);
            give_ammo(4);
            break;
        case Bonus::kMachinegun:
            emit(Event::SfxSound, kGetMachine, wx, wy);
            give_weapon(kWpMachinegun);
            break;
        case Bonus::kChaingun:
            emit(Event::SfxSound, kGetGatling, wx, wy);
            give_weapon(kWpChaingun);
            facecount_ = 0;
            player_.faceGatling = true;  // GOTGATLING face (WS7a model)
            break;
        case Bonus::kFullHeal:
            emit(Event::SfxSound, kBonus1Up, wx, wy);
            heal_self(99);
            give_ammo(25);
            give_extra_man();
            score_.treasures += 1;
            break;
        case Bonus::kFood:
            if (player_.health == 100)
                return;
            emit(Event::SfxSound, kHealth1, wx, wy);
            heal_self(10);
            break;
        case Bonus::kAlpo:
            if (player_.health == 100)
                return;
            emit(Event::SfxSound, kHealth1, wx, wy);
            heal_self(4);
            break;
        case Bonus::kGibs:
            if (player_.health > 10)
                return;
            emit(Event::SfxSound, kSlurpie, wx, wy);
            heal_self(1);
            break;
        default:
            return;  // no bonus: the item is inert
    }
    // WS7b: message line (successful pickups only — the 1992
    // early-return cases, full health/ammo, stay silent).
    const char* msg = bonus_message(a.bonus);
    if (*msg)
        emit_message(msg, wx, wy);
    a.removed = true;  // 1992: check->shapenum = -1
}

void Simulation::collect_cell(int cx, int cy) {
    if (cx < 0 || cy < 0 || cx >= w3d::kMapSide || cy >= w3d::kMapSide)
        return;
    for (auto& a : level_.actors) {
        if (a.removed || a.x != cx || a.y != cy)
            continue;
        const ActorDef* d = a.def;
        if (!d || !d->collectible)
            continue;
        get_bonus(a);
    }
}

// ------------------------------------------------------------- 1992 player state

// US_RndT (idsrc id_ID_US_A.ASM): post-increment the index (mod 256),
// then read the table. Fixed seed: rndindex_ starts 0.
int Simulation::rnd8() {
    rndindex_ = static_cast<int>((rndindex_ + 1) & 0xFF);
    return kRndTable[rndindex_];
}

// 1992 UpdateFace (idsrc WL_AGENT.C): facecount += tics; when
// facecount > US_RndT(), faceframe = US_RndT()>>6 (3 remapped to 1) and
// facecount = 0. The 1992 early-returns while the GETGATLING sound
// plays; our pinned model (docs/formats.md): the faceGatling flag
// suppresses the face while set, the timer keeps running, and the
// redraw that fires clears the flag (HealSelf clears it immediately).
void Simulation::update_face() {
    if (player_.faceGatling) {
        facecount_ += 1;
        if (facecount_ > rnd8()) {
            int f = rnd8() >> 6;
            if (f == 3)
                f = 1;
            player_.faceframe = f;
            facecount_ = 0;
            player_.faceGatling = false;  // the face redraw clears it
        }
        return;
    }
    facecount_ += 1;
    if (facecount_ > rnd8()) {
        int f = rnd8() >> 6;
        if (f == 3)
            f = 1;
        player_.faceframe = f;
        facecount_ = 0;
    }
}

// 1992 CheckWeaponChange (idsrc WL_AGENT.C): keys 1-4 select weapons
// 0-3, but only up to bestweapon, and never while out of ammo.
void Simulation::check_weapon_change(int sel) {
    if (sel < 0)
        return;
    if (player_.ammo == 0)
        return;  // must use knife with no ammo
    if (sel <= player_.bestweapon)
        player_.weapon = player_.chosenweapon = sel;
}

// 1992 Cmd_Fire (idsrc WL_AGENT.C): enter the s_attack state at step 0.
void Simulation::start_attack() {
    player_.weaponframe = 0;
    in_attack_ = true;
    attackframe_ = 0;
    attackcount_ = kAttackInfo[player_.weapon][0].tics;
    player_.weaponframe = kAttackInfo[player_.weapon][0].frame;
}

// 1992 T_Attack (idsrc WL_AGENT.C), verbatim port. The post-switch
// increments ALWAYS run (the no-ammo case 1 path advances attackframe
// twice, exactly as the 1992).
void Simulation::update_attack(bool fire_held) {
    attackcount_ -= 1;
    while (attackcount_ <= 0) {
        const AtkInfo& cur = kAttackInfo[player_.weapon][attackframe_];
        switch (cur.attack) {
            case -1:
                in_attack_ = false;
                if (player_.ammo == 0) {
                    player_.weapon = kWpKnife;
                } else if (player_.weapon != player_.chosenweapon) {
                    player_.weapon = player_.chosenweapon;
                }
                attackframe_ = player_.weaponframe = 0;
                return;
            case 4:  // chaingun: jump to step 0 if held, then fall
                     // through and fire
                if (player_.ammo == 0)
                    break;
                if (fire_held)
                    attackframe_ -= 2;
            case 1:  // gun fire
                if (player_.ammo == 0) {
                    // can only happen with the chaingun
                    attackframe_ += 1;
                    break;
                }
                gun_attack();
                player_.ammo -= 1;
                if (player_.ammo == 0)
                    // WS7b: one-shot transition message (base game:
                    // the weapon silently falls back to the knife).
                    emit_message("Out of ammo", x(), y());
                break;
            case 2:  // knife strike
                knife_attack();
                break;
            case 3:  // MG: repeat step 0 while held
                if (player_.ammo != 0 && fire_held)
                    attackframe_ -= 2;
                break;
            default:  // 0: nothing
                break;
        }
        attackcount_ += kAttackInfo[player_.weapon][attackframe_].tics;
        attackframe_ += 1;
        player_.weaponframe = kAttackInfo[player_.weapon][attackframe_].frame;
    }
}

// 1992 TransformActor target projection (idsrc WL_DRAW.C): the closest
// killable, on-screen (|viewx - centerx| < shootdelta) actor whose
// fudged focal distance nx = gx*viewcos - gy*viewsin - ACTORSIZE is
// >= MINDIST. The 1992 CheckLine (per-target wall trace) is the
// documented LOS simplification: nx must be in front of the CENTER
// RAY's first wall (guns only; the 1992 knife has no wall check at
// all). Returns the target (list order wins exact ties) and its nx.
const Actor* Simulation::find_shoot_target(std::int32_t* out_nx,
                                           bool check_wall) const {
    const double px = x(), py = y();
    const double pdx = dx(), pdy = dy();
    const std::int32_t c = trig_.cost(angle_);  // viewcos
    const std::int32_t s = trig_.sin[angle_];   // viewsin
    const int64_t px16 = px_;
    const int64_t py16 = py_;
    const int64_t wall16 = static_cast<int64_t>(
        ray_distance(px, py, pdx, pdy) * static_cast<double>(kTileGlobal));
    const Actor* best = nullptr;
    std::int32_t best_nx = 0;
    for (const auto& a : level_.actors) {
        if (a.removed || !a.alive || !a.def || !a.def->killable)
            continue;
        // 16.16 offsets from the focal point (the player); the map is
        // 64x64, so they always fit the 1992's int32 (16.16) arithmetic.
        const std::int32_t gx =
            static_cast<std::int32_t>(
                static_cast<std::int32_t>(a.x) * kTileGlobal + kTileGlobal /
                    2 -
                px16);
        const std::int32_t gy =
            static_cast<std::int32_t>(
                static_cast<std::int32_t>(a.y) * kTileGlobal + kTileGlobal /
                    2 -
                py16);
        // FixedByFrac per term, exactly as the 1992 (independent 16x16
        // multiplies, high word kept).
        const int64_t nx = static_cast<int64_t>(fixed_by_frac(gx, c)) -
                           static_cast<int64_t>(fixed_by_frac(gy, s)) -
                           kActorSize;
        if (nx < kMindist)
            continue;  // too close (1992: no transform, skipped)
        const int64_t ny = static_cast<int64_t>(fixed_by_frac(gy, c)) +
                           static_cast<int64_t>(fixed_by_frac(gx, s));
        // viewx = centerx + ny*scale/nx (C integer arithmetic; nx > 0).
        const int64_t off = (ny * kShootScale) / nx;
        if (off <= -kShootDelta || off >= kShootDelta)
            continue;  // off screen
        if (check_wall && nx >= wall16)
            continue;  // behind the center ray's first wall
        if (!best || nx < best_nx) {
            best = &a;
            best_nx = static_cast<std::int32_t>(nx);
        }
    }
    if (out_nx)
        *out_nx = best_nx;
    return best;
}

// 1992 GunAttack (idsrc WL_AGENT.C): weapon sound, closest on-screen
// target with the LOS gate, then damage by Chebyshev tile distance:
//   d<2: rnd/4; d<4: rnd/6; else miss if rnd/12 < d, else rnd/6.
void Simulation::gun_attack() {
    const double px = x(), py = y();
    switch (player_.weapon) {
        case kWpPistol:
            emit(Event::SfxSound, kAtkPistol, px, py);
            break;
        case kWpMachinegun:
            emit(Event::SfxSound, kAtkMachineGun, px, py);
            break;
        case kWpChaingun:
            emit(Event::SfxSound, kAtkGatling, px, py);
            break;
        default:
            break;
    }
    std::int32_t nx = 0;
    const Actor* t = find_shoot_target(&nx, true);
    if (!t)
        return;  // all missed
    const int ptx = static_cast<int>(px_ >> kTileShift);
    const int pty = static_cast<int>(py_ >> kTileShift);
    const int dx = t->x > static_cast<std::uint16_t>(ptx) ?
                       static_cast<int>(t->x) - ptx : ptx - static_cast<int>(t->x);
    const int dy = t->y > static_cast<std::uint16_t>(pty) ?
                       static_cast<int>(t->y) - pty : pty - static_cast<int>(t->y);
    const int dist = dx > dy ? dx : dy;  // Chebyshev, 1992
    int damage = 0;
    if (dist < 2) {
        damage = rnd8() / 4;
    } else if (dist < 4) {
        damage = rnd8() / 6;
    } else {
        if (rnd8() / 12 < dist)
            return;  // missed (ammo already spent)
        damage = rnd8() / 6;
    }
    damage_actor(const_cast<Actor*>(t), damage);
}

// 1992 KnifeAttack (idsrc WL_AGENT.C): sound first, closest on-screen
// target (NO wall check — the 1992 knife stabs through walls), range
// 0x18000 on the fudged focal distance, damage rnd >> 4.
void Simulation::knife_attack() {
    emit(Event::SfxSound, kAtkKnife, x(), y());
    std::int32_t nx = 0;
    const Actor* t = find_shoot_target(&nx, false);
    if (!t || nx > kKnifeRange)
        return;  // missed
    damage_actor(const_cast<Actor*>(t), rnd8() >> 4);
}

// 1992 DamageActor (idsrc id_WL_STATE.C): double damage against an
// actor that is not in attack mode. Our enemies never enter combat
// mode (no enemy AI), so the fudge is always on (docs/formats.md).
// Pain states are visual-only in the 1992 and are not modeled.
void Simulation::damage_actor(Actor* a, int damage) {
    damage <<= 1;
    a->hitpoints -= damage;
    if (a->hitpoints <= 0)
        kill_actor(a);
}

// 1992 KillActor (idsrc id_WL_STATE.C): GivePoints, the die1 state
// (scream delayed by the die1 tictime via the state's exit action),
// the drop (PlaceItemType — capped at kMaxActors, our render-bound),
// the explicit schabbs/realHitler scream (the 1992 calls A_DeathScream
// directly here, in addition to the die1 exit action), killcount, and
// the corpse (alive=false, death animation; the 1992 die chain ends in
// a self-looping final frame, so the corpse stays).
void Simulation::kill_actor(Actor* a) {
    const EnemyType t = a->def->enemy;
    give_points(enemy_kill_points(t));
    a->scream_ticks = enemy_scream_ticks(t);
    if (t == EnemyType::kSchabbs || t == EnemyType::kHitler) {
        // 1992 KillActor's explicit A_DeathScream (kill tick).
        const int snd = death_scream_sound(*a);
        if (snd >= 0) {
            if (local_scream_class(t))
                emit(Event::SfxSound, snd, x(), y());
            else
                emit(Event::SfxSound, snd, a->wx(), a->wy());
        }
    }
    const Bonus drop = enemy_drop(t, player_.bestweapon);
    if (drop != Bonus::kNone &&
        static_cast<int>(level_.actors.size()) < kMaxActors) {
        const std::uint16_t mv = drop_map_value(drop);
        Actor d;
        d.x = a->x;
        d.y = a->y;
        d.def = &classify_actor(mv);
        d.sprite = d.def->sprite;
        d.bonus = drop;  // instance effect (clip2 != the def's clip)
        d.alive = true;
        level_.actors.push_back(d);
    }
    score_.kills += 1;
    a->alive = false;  // no longer shootable / blocking
    // Death animation (reference frame rate: 8 ticks per frame).
    a->animating = true;
    a->anim_loop = false;
    a->anim_frame = 0;
    a->anim_timer = 0;
    a->anim_frames = a->def->death_frames;
    for (int f = 0; f < a->def->death_frames; ++f)
        a->anim_sprites[f] = a->def->death[f];
    a->sprite = a->def->death[0];
}

// 1992 A_DeathScream (idsrc id_WL_ACT2.C) with its US_RndT draws, in
// the 1992 call order: (1) the easter-egg draw on the egg maps (mapon
// 9 base / 18-19 SoD) — 75 for the five regular classes, falling
// through otherwise; (2) the guard's 8-scream table draw (guards only).
// Returns the soundname (the caller emits it).
int Simulation::death_scream_sound(const Actor& a) {
    const EnemyType t = a.def->enemy;
    const bool egg_map = mapon_ == 9 || (spear_ && (mapon_ == 18 ||
                                                    mapon_ == 19));
    if (egg_map) {
        if (rnd8() == 0 && easter_scream_class(t))
            return kDeathScream6;  // 75
    }
    if (t == EnemyType::kGuard)
        return enemy_death_sound(t, rnd8() % 8);
    return enemy_death_sound(t, 0);
}

// 1992 HealSelf (idsrc WL_AGENT.C): +points, cap 100, clear the
// GOTGATLING face (gotgatgun = 0) and redraw.
void Simulation::heal_self(int points) {
    player_.health += points;
    if (player_.health > 100)
        player_.health = 100;
    player_.faceGatling = false;
}

// 1992 GiveAmmo (idsrc WL_AGENT.C): restore the chosen weapon when the
// knife was out (and we are not mid-attack), +n, cap 99.
void Simulation::give_ammo(int n) {
    if (player_.ammo == 0) {
        if (attackframe_ == 0)
            player_.weapon = player_.chosenweapon;
    }
    player_.ammo += n;
    if (player_.ammo > kAmmoMax)
        player_.ammo = kAmmoMax;
}

// 1992 GiveWeapon (idsrc WL_AGENT.C): +6 ammo, then take the weapon
// when it beats bestweapon.
void Simulation::give_weapon(int weapon) {
    give_ammo(6);
    if (player_.bestweapon < weapon)
        player_.bestweapon = player_.weapon = player_.chosenweapon = weapon;
}

// 1992 GiveKey (idsrc WL_AGENT.C): keys |= 1 << key (key1 = gold bit 1,
// key2 = silver bit 2).
void Simulation::give_key(int key) {
    player_.keys |= (1 << key);
}

// 1992 GivePoints (idsrc WL_AGENT.C): +points; every EXTRAPOINTS
// threshold crossed grants an extra man.
void Simulation::give_points(int points) {
    run_.score += points;
    while (run_.score >= run_.nextextra) {
        run_.nextextra += kExtraPoints;
        give_extra_man();
    }
}

// 1992 GiveExtraMan (idsrc WL_AGENT.C): +1 life (cap 9); the
// BONUS1UP sound plays even when the cap is already reached.
void Simulation::give_extra_man() {
    if (run_.lives < kLivesMax)
        run_.lives += 1;
    emit(Event::SfxSound, kBonus1Up, x(), y());
}

// ------------------------------------------------------------- activate

void Simulation::do_activate() {
    const double px = x(), py = y();
    const double pdx = dx(), pdy = dy();
    int dx = 0, dy = 0;
    int cx = static_cast<int>(std::floor(px));
    int cy = static_cast<int>(std::floor(py));
    if (std::abs(pdx) >= std::abs(pdy)) {
        dx = pdx >= 0 ? 1 : -1;
        cx += dx;
    } else {
        dy = pdy >= 0 ? 1 : -1;
        cy += dy;
    }
    if (cx < 0 || cy < 0 || cx >= w3d::kMapSide || cy >= w3d::kMapSide)
        return;
    const std::uint16_t m0 = level_.cell0(cx, cy);
    const std::uint16_t m1 = level_.cell1(cx, cy);

    if (m0 == 21 && dx != 0) {
        // elevator shaft wall (textures 40/41): exit the level
        completed_ = true;
        // 1992: LEVELDONESND on the elevator.
        emit(Event::SfxSound, kLevelDone, static_cast<double>(cx) + 0.5,
             static_cast<double>(cy) + 0.5);
        return;
    }
    if (90 <= m0 && m0 <= 101) {
        // 1992 OperateDoor on the door object for this cell: the lock
        // check, sound gating and refusal rules live in the door model.
        for (std::size_t i = 0; i < doors_.size(); ++i) {
            if (doors_[i].x == cx && doors_[i].y == cy) {
                operate_door(static_cast<int>(i));
                return;
            }
        }
        return;
    } else if (m1 == 98) {
        // pushwall: must be able to move into the cell behind it
        const bool has_timer = std::any_of(wall_timers_.begin(), wall_timers_.end(),
                                           [&](const WallTimer& t) {
                                               return t.x == cx && t.y == cy;
                                           });
        const std::uint16_t behind =
            (cx + dx >= 0 && cy + dy >= 0 && cx + dx < w3d::kMapSide &&
             cy + dy < w3d::kMapSide)
                ? level_.cell0(cx + dx, cy + dy)
                : 0;  // bounds act as walls (reference: undefined comparison)
        if (!has_timer && behind >= 106) {
            wall_timers_.push_back({static_cast<std::uint16_t>(cx),
                                    static_cast<std::uint16_t>(cy), 0,
                                    static_cast<std::int16_t>(dx),
                                    static_cast<std::int16_t>(dy), 2});
            score_.secrets += 1;
            // 1992 PushWall (id_WL_ACT1.C): PUSHWALLSND when the push
            // starts (once per wall, not per step).
            emit(Event::SfxSound, kPushWall, static_cast<double>(cx) + 0.5,
                 static_cast<double>(cy) + 0.5);
        } else if (!has_timer) {
            // 1992 Cmd_Use else branch: nothing to do.
            emit(Event::SfxSound, kDoNothing, x(), y());
        }
    } else {
        // 1992 Cmd_Use else branch: nothing to use.
        emit(Event::SfxSound, kDoNothing, x(), y());
    }
}

// ------------------------------------------------------------- LOS

double Simulation::ray_distance(double x, double y, double dx, double dy) const {
    // grid DDA; t in cell units; blocks on plane2 cells and the map bounds
    const double inf = 1e30;
    int cx = static_cast<int>(std::floor(x));
    int cy = static_cast<int>(std::floor(y));
    double t = 0.0;
    double tdx = dx > 0 ? (cx + 1.0 - x) / dx : (dx < 0 ? (x - cx) / -dx : inf);
    double tdy = dy > 0 ? (cy + 1.0 - y) / dy : (dy < 0 ? (y - cy) / -dy : inf);
    const int sx = dx > 0 ? 1 : -1;
    const int sy = dy > 0 ? 1 : -1;
    const double ddx = dx != 0 ? 1.0 / std::abs(dx) : inf;
    const double ddy = dy != 0 ? 1.0 / std::abs(dy) : inf;
    for (int i = 0; i < 512; ++i) {
        if (tdx < tdy) {
            t = tdx;
            tdx += ddx;
            cx += sx;
        } else {
            t = tdy;
            tdy += ddy;
            cy += sy;
        }
        if (cx < 0 || cy < 0 || cx >= w3d::kMapSide || cy >= w3d::kMapSide)
            return t;
        if (level_.blocking[static_cast<std::size_t>(cy) * w3d::kMapSide + cx])
            return t;
    }
    return t;
}

// ------------------------------------------------------------- tick
//
// 1992 tick order (pinned): actors (DoActor: animations + the death
// scream exit actions) -> door timers -> pushwall timers -> the 1992
// player state (T_Player: UpdateFace, CheckWeaponChange, Cmd_Use,
// Cmd_Fire, ControlMovement; T_Attack: UpdateFace, ControlMovement,
// attack dispatch).

void Simulation::tick(const SimInput& in) {
    events_.clear();  // events() reports the most recent tick only
    if (completed_)
        return;  // reference: loadNextLevel(); headless: freeze
    ++tick_count_;

    move_doors();  // 1992 PlayLoop: MoveDoors precedes the DoActor list
    update_actors();
    update_wall_timers();
    update_face();  // T_Player and T_Attack both start with UpdateFace

    if (in_attack_) {
        // T_Attack: movement, then the attack state machine.
        control_movement(in);
        update_attack(in.shoot_held);
    } else {
        // T_Player: Cmd_Use, Cmd_Fire (one-shot edge), ControlMovement.
        check_weapon_change(in.selectweapon);
        if (in.activate)
            do_activate();
        if (in.shoot)
            start_attack();
        control_movement(in);
    }
}

// ------------------------------------------------------------- output

int Simulation::alive_enemies() const {
    int n = 0;
    for (const auto& a : level_.actors)
        if (!a.removed && a.alive && a.def && a.def->killable)
            ++n;
    return n;
}

int Simulation::thing_count() const {
    int n = 0;
    for (const auto& a : level_.actors)
        if (!a.removed)
            ++n;
    return n;
}

std::string Simulation::tick_line() const {
    char buf[320];
    std::snprintf(buf, sizeof buf,
                  "t=%07llu x=%.9f y=%.9f fx=%.9f fy=%.9f%s%s ang=%03d "
                  "kills=%02d/%02d "
                  "trs=%02d/%02d sec=%02d/%02d ent=%03d drs=%02d pus=%02d "
                  "hp=%3d am=%2d wpn=%d.%d score=%d lives=%d%s\n",
                  static_cast<unsigned long long>(tick_count_), x(), y(), dx(),
                  dy(), gold_key() ? " g" : "  ", silver_key() ? "s" : " ",
                  angle_, score_.kills, level_.total_kills,
                  score_.treasures, level_.total_treasures,
                  score_.secrets, level_.total_secrets, alive_enemies(),
                  active_doors(), active_pushwalls(), player_.health,
                  player_.ammo, player_.weapon, player_.weaponframe,
                  run_.score, run_.lives, completed_ ? " EXIT" : "");
    return buf;
}

// ------------------------------------------------------------- walk script

SimInput walk_input(std::uint32_t tick) {
    SimInput in;
    in.forward = true;
    in.backward = (tick % 512) >= 480;
    in.strafe_right = (tick % 64) >= 56;
    in.turn_right = (tick % 128) < 32;
    in.turn_left = (tick % 128) >= 96;
    in.run = (tick % 256) >= 128;  // 1992 Ctrl-hold coverage
    in.activate = (tick % 40) == 0;
    in.shoot = (tick % 25) == 0;
    return in;
}

} // namespace w3d::game
