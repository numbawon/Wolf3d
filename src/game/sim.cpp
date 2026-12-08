// w3d game/sim.cpp — headless simulation (1992 integer-angle movement
// model, reference port for doors/pushwalls/shooting).
#include "game/sim.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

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

// 1992 door-close guard (reference door logic, frozen): a closing door
// refuses to shut on the player within this distance of the cell edge.
constexpr double kDoorCloseGuard = 0.25;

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
    : level_(std::move(level)) {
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
    for (std::uint16_t y = 0; y < w3d::kMapSide; ++y)
        for (std::uint16_t x = 0; x < w3d::kMapSide; ++x) {
            const auto idx = static_cast<std::size_t>(y) * w3d::kMapSide + x;
            const std::uint16_t m0 = level_.cell0(x, y);
            if (90 <= m0 && m0 <= 101)
                door_cell_[idx] = true;
        }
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

// ------------------------------------------------------------- actors

void Simulation::update_actors() {
    for (auto& a : level_.actors) {
        if (a.removed)
            continue;
        if (!a.animating)
            continue;
        a.anim_timer += 1;
        if (a.anim_timer < kAnimTicks)
            continue;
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

// ------------------------------------------------------------- doors

void Simulation::update_door_timers() {
    for (std::size_t i = 0; i < door_timers_.size(); ++i) {
        DoorTimer& tm = door_timers_[i];
        tm.t += 1;
        if (tm.t < kDoorTicks)
            continue;
        if (tm.was_blocking)  // reference: opening -> unblocks at t >= 64
            level_.blocking[static_cast<std::size_t>(tm.y) * w3d::kMapSide + tm.x] = false;
        door_timers_.erase(door_timers_.begin() + static_cast<long>(i));
        --i;
    }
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

// ClipMove (WOLF3D.EXE 0x1292D; Spear wl_agent.c ClipMove, Spear-exact):
// try x+y, then x alone, then y alone, else keep the old position. The
// rejected combined move emits the wall-hit sound (the 1992 binary plays
// HALTSND = PCM 0 — the original's "Halt!" — when no sound is already
// playing; the sim emits per blocked move and the app dedupes). The
// noclip branch is not modeled (no noclip in the sim).
void Simulation::clip_move(std::int32_t xmove, std::int32_t ymove) {
    const std::int32_t basex = px_;
    const std::int32_t basey = py_;
    px_ = basex + xmove;
    py_ = basey + ymove;
    if (try_move())
        return;
    emit(Event::SfxPushwall, 5, x(), y());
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

void Simulation::collect_cell(int cx, int cy) {
    if (cx < 0 || cy < 0 || cx >= w3d::kMapSide || cy >= w3d::kMapSide)
        return;
    for (auto& a : level_.actors) {
        if (a.removed || a.x != cx || a.y != cy)
            continue;
        const ActorDef* d = a.def;
        if (!d || !d->collectible)
            continue;
        if (d->treasure) {
            score_.treasures += 1;  // reference: sprites 31-35 (m1 52-56)
        } else if (d->sprite == 22) {
            gold_ = true;           // reference: gold key
        } else if (d->sprite == 23) {
            silver_ = true;         // reference: silver key
        }
        a.removed = true;
        // WS5: pickup sound at the item's cell.
        emit(Event::SfxPickup, 2, static_cast<double>(cx) + 0.5,
             static_cast<double>(cy) + 0.5);
    }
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
        // WS5: level exit sound.
        emit(Event::SfxLevelExit, 4, static_cast<double>(cx) + 0.5,
             static_cast<double>(cy) + 0.5);
        return;
    }
    if (90 <= m0 && m0 <= 101) {
        // door
        if ((m0 == 92 || m0 == 93) && !gold_)
            return;
        if ((m0 == 94 || m0 == 95) && !silver_)
            return;
        const bool has_timer = std::any_of(door_timers_.begin(), door_timers_.end(),
                                           [&](const DoorTimer& t) {
                                               return t.x == cx && t.y == cy;
                                           });
        if (has_timer)
            return;
        const auto idx = static_cast<std::size_t>(cy) * w3d::kMapSide + cx;
        const bool was_blocking = level_.blocking[idx];
        if (!was_blocking) {
            // currently open: the door cannot close onto the player
            if ((dx > 0 && cx - px <= kDoorCloseGuard) ||
                (dx < 0 && px - cx - 1 <= kDoorCloseGuard) ||
                (dy > 0 && cy - py <= kDoorCloseGuard) ||
                (dy < 0 && py - cy - 1 <= kDoorCloseGuard))
                return;
            level_.blocking[idx] = true;  // closing blocks immediately
        }
        door_timers_.push_back({static_cast<std::uint16_t>(cx),
                                static_cast<std::uint16_t>(cy), 0, was_blocking});
        // WS5: door sound (open or close) at the door's cell.
        emit(Event::SfxDoor, 1, static_cast<double>(cx) + 0.5,
             static_cast<double>(cy) + 0.5);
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
        }
    }
}

// ------------------------------------------------------------- shoot

void Simulation::do_shoot() {
    if (weapon_ticks_ > 0)
        return;  // reference: only when the weapon animation is idle
    weapon_ticks_ = kWeaponCooldown;
    const double px = x(), py = y();
    const double pdx = dx(), pdy = dy();
    // WS5: weapon fire sound at the player's position.
    emit(Event::SfxWeapon, 0, px, py);
    const double d = ray_distance(px, py, pdx, pdy);

    // reference: stable-sort things by rx descending, iterate in reverse
    struct Rx {
        Actor* a;
        double rx;
    };
    std::vector<Rx> sorted;
    sorted.reserve(level_.actors.size());
    for (auto& a : level_.actors) {
        if (a.removed)
            continue;
        const double rx0 = a.wx() - px;
        const double ry0 = a.wy() - py;
        sorted.push_back({&a, rx0 * pdx + ry0 * pdy});
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Rx& p, const Rx& q) { return p.rx > q.rx; });
    for (std::size_t i = sorted.size(); i > 0; --i) {
        const Rx& e = sorted[i - 1];
        if (e.rx < 0)
            continue;
        if (e.rx >= d)
            break;
        Actor* a = e.a;
        const double ry0 = a->wy() - py;
        const double rx0 = a->wx() - px;
        const double ry = -rx0 * pdy + ry0 * pdx;
        if (std::abs(ry) <= kShotSpread && a->alive &&
            a->def && a->def->killable) {
            a->alive = false;
            score_.kills += 1;
            // WS5: enemy death sound at the enemy's position.
            emit(Event::SfxEnemyDie, 3, a->wx(), a->wy());
            // start the dying animation (reference die())
            a->animating = true;
            a->anim_loop = false;
            a->anim_frame = 0;
            a->anim_timer = 0;
            a->anim_frames = a->def->death_frames;
            for (int f = 0; f < a->def->death_frames; ++f)
                a->anim_sprites[f] = a->def->death[f];
            a->sprite = a->def->death[0];
            return;
        }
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

void Simulation::tick(const SimInput& in) {
    events_.clear();  // events() reports the most recent tick only
    if (completed_)
        return;  // reference: loadNextLevel(); headless: freeze
    ++tick_count_;

    update_actors();
    update_door_timers();
    update_wall_timers();

    // 1992 ControlMovement: strafe/rotate, then forward/backward.
    control_movement(in);

    if (in.activate)
        do_activate();
    if (in.shoot)
        do_shoot();

    if (weapon_ticks_ > 0)
        weapon_ticks_ -= 1;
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
    char buf[256];
    std::snprintf(buf, sizeof buf,
                  "t=%07llu x=%.9f y=%.9f fx=%.9f fy=%.9f%s%s ang=%03d "
                  "kills=%02d/%02d "
                  "trs=%02d/%02d sec=%02d/%02d ent=%03d drs=%02d pus=%02d "
                  "wpn=%02d %s\n",
                  static_cast<unsigned long long>(tick_count_), x(), y(), dx(),
                  dy(), gold_ ? " g" : "  ", silver_ ? "s" : " ", angle_,
                  score_.kills, level_.total_kills, score_.treasures,
                  level_.total_treasures, score_.secrets, level_.total_secrets,
                  alive_enemies(), active_doors(), active_pushwalls(),
                  weapon_ticks_, completed_ ? "EXIT" : "PLAY");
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
