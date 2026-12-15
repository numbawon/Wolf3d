// w3d render/frame.cpp — CPU-side scene build (reference DDA port).
//
// The column DDA below is a line-for-line port of the reference engine's
// drawWalls (js/engine.js) inner loop: same grid walk, same boundary
// comparisons, same double-precision operations in the same order, so the
// per-column records are bit-identical to the reference's. The sprite setup
// ports drawThings/drawSprite (engine.js) and Thing.update (game.js).
#include "render/frame.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

#include "game/actors.hpp"
#include "w3d/palette.hpp"

namespace w3d::render {
namespace {

using game::Simulation;

// JS ~~x (ToInt32) truncates toward zero; positions are >= 0 here.
inline double js_trunc(double x) { return std::trunc(x); }

// The reference reads out-of-range cells as `undefined`, which never blocks;
// the shipped maps are fully walled so this is unreachable. Terminate the
// ray on a synthetic wall (texture 1) instead of looping forever.
constexpr std::uint16_t kOobWall = 1;

struct WallTimerLookup {
    const Simulation::WallTimer* at(int x, int y) const {
        for (const auto& w : walls)
            if (w.x == x && w.y == y)
                return &w;
        return nullptr;
    }
    const std::vector<Simulation::WallTimer>& walls;
};

void build_columns(Frame& f, const Simulation& sim, std::uint32_t scale) {
    const WallTimerLookup wall_lookup{sim.pushwalls()};
    // WS3: the DDA runs one ray per internal column, over W = 320*scale
    // columns. P5.pre-WS7 bugfix #3/#4: the ray angles come from the
    // original id pixelangle geometry (72 deg FOV, ray_tangent), the DDA
    // runs from the FOCAL POINT (kFocal behind the player along the view
    // axis — the original's viewx/viewy, WL_DRAW.C WallRefresh), and the
    // wall height is the original heightnumerator chain at the focal
    // distance (the DDA parameter t is the perpendicular distance from the
    // focal point = the original's CalcHeight nx). rec.t stores the
    // PLAYER-frame distance (t - kFocal) so the fog row table and the
    // sprite fog stay in one coordinate system.
    //
    // Starting cell: the original DDA (AsmRefresh) initializes
    // xtile = focaltx + xtilestep — the focal cell itself is never
    // tested. In the original that cannot matter (PLAYERSIZE == MINDIST
    // = 0.34375 > FOCALLENGTH = 0.33984 keeps the focal point out of wall
    // cells), but our 0.25 collision radius is smaller, so the focal
    // point can sit in a wall cell when the player hugs a wall behind
    // them. The faithful behavior is the original's structure: the ray
    // begins inside the cell and simply exits it (the pre-step below); a
    // wall there is behind the image plane and occludes nothing.
    const int W = kColumns * static_cast<int>(scale);

    auto map0 = [&](int x, int y) -> std::uint16_t {
        if (x < 0 || y < 0 || x >= 64 || y >= 64)
            return kOobWall;
        return f.plane0[static_cast<std::size_t>(y) * 64 + x];
    };
    auto map1 = [&](int x, int y) -> std::uint16_t {
        if (x < 0 || y < 0 || x >= 64 || y >= 64)
            return 0;
        return f.plane1[static_cast<std::size_t>(y) * 64 + x];
    };

    // Focal point (original DDA origin, WL_DRAW.C WallRefresh).
    const double focx = f.px - kFocal * f.pdx;
    const double focy = f.py - kFocal * f.pdy;

    // Wide-post state (the original's lastside/lastintercept/lasttilehit/
    // postsource plus the post's first-column height): HitVertWall /
    // HitHorizWall / Hit*Door copy the post's first column height into
    // every later column of the same post (wallheight[pixx] =
    // wallheight[pixx-1]) when they hit the same wall face (same side,
    // same intercept cell, same tile) at the same texel column — so both
    // the drawn height and the sprite z-test use the post's height.
    int post_side = -1;       // -1 none, 1 NS wall, 0 EW wall, 2 door
    int post_intercept = 0;   // the hit cell (x for NS, y for EW walls)
    std::uint16_t post_tile = 0;
    int post_texcol = 0;
    double post_h = 0.0;
    std::uint32_t post_rawh = 0;

    for (int i = 0; i < W; ++i) {
        // current column's ray tangent (original pixelangle geometry,
        // signed: negative left)
        const double shift = ray_tangent(i, W);
        // direction of the ray
        double dx = f.pdx - shift * f.pdy;
        double dy = f.pdy + shift * f.pdx;

        // direction in which the ray moves along each axis
        const int stepx = dx >= 0 ? 1 : -1;
        const int stepy = dy >= 0 ? 1 : -1;
        // take absolute values of ray direction
        dx = stepx * dx;
        dy = stepy * dy;
        // DDA origin: the focal point (the original's viewx/viewy).
        // cell position of the ray on the map
        int cx = static_cast<int>(js_trunc(focx));
        int cy = static_cast<int>(js_trunc(focy));
        // remaining distance to the next cell (0 <= rfx, rfy <= 1). A ray
        // exactly on a cell boundary has a zero step there; the
        // unconditional pre-step below consumes it in one move (the
        // original's xpartial == 0 case: the adjacent cell is simply
        // tested first, at the same t).
        const double fx = focx - std::floor(focx);
        const double fy = focy - std::floor(focy);
        double rfx = stepx > 0 ? 1 - fx : fx;
        double rfy = stepy > 0 ? 1 - fy : fy;

        // total time traveled by the ray
        double t = 0;

        // The original DDA never tests the focal cell (AsmRefresh starts
        // at focaltx + xtilestep): take the first step unconditionally,
        // so a ray whose focal point sits in a wall cell (possible with
        // our 0.25 collision radius) simply exits it.
        if (rfx * dy <= rfy * dx) {
            const double dt = rfx / dx;
            t += dt;
            rfx = 1;
            cx += stepx;
            rfy -= dt * dy;
        } else {
            const double dt = rfy / dy;
            t += dt;
            rfy = 1;
            cy += stepy;
            rfx -= dt * dx;
        }

        // index of tile to display
        int texture_index = 0;
        // coordinate on the wall tile where the ray hit (0 <= tx < 1)
        double tx = 0;
        // this column's wide-post classification: -1 = no post (pushwall
        // hit or door pass-through), else the side hit (1 NS / 0 EW / 2
        // door) and its face key (cell, tile, 6-bit texel column).
        int hit_side = -1;
        int hit_cell = 0;
        std::uint16_t hit_tile = 0;
        int hit_texcol = 0;

        while (true) {
            const std::uint16_t m0 = map0(cx, cy);
            if (m0 <= 63) {
                // hit a wall
                double wall_shift = 0;
                if (map1(cx, cy) == 98) {
                    // pushwall
                    const auto* timer = wall_lookup.at(cx, cy);
                    if (timer != nullptr) {
                        wall_shift = timer->t / 64.0;
                        if (timer->dx != 0) {
                            // wall moves horizontally
                            if (dx * rfy >= dy * wall_shift) {
                                // ray hits wall
                                const double dt = wall_shift / dx;
                                t += dt;
                                rfy -= dt * dy;
                                rfx -= wall_shift;
                            } else {
                                // ray moves to next cell
                                const double dt = rfy / dy;
                                t += dt;
                                rfy = 1;
                                cy += stepy;
                                rfx -= dt * dx;
                                continue;
                            }
                        } else {
                            // wall moves vertically
                            if (dy * rfx >= dx * wall_shift) {
                                // ray hits wall
                                const double dt = wall_shift / dy;
                                t += dt;
                                rfx -= dt * dx;
                                rfy -= wall_shift;
                            } else {
                                // ray moves to next cell
                                const double dt = rfx / dx;
                                t += dt;
                                rfx = 1;
                                cx += stepx;
                                rfy -= dt * dy;
                                continue;
                            }
                        }
                    }
                }
                if (rfx == 1 - wall_shift) {
                    // NS wall
                    texture_index = 2 * static_cast<int>(m0) - 1;
                    // 1992 door frame (HitVertWall, WL_DRAW.C:521-527): a
                    // wall face bordering a door cell is a door jamb — it
                    // draws the static door frame/recess texture (DOORWALL+3
                    // = 101) instead of the plain wall, so the opening keeps
                    // its visible frame once the panel slides away. The
                    // 1992 source marks the jamb in the wall tile's 0x40 bit;
                    // the shipped maps leave jamb walls plain, so the door
                    // cell on the face's far side is the discriminator
                    // (verified over all 81 shipped maps: it selects exactly
                    // the jamb faces of every door cell).
                    const std::uint16_t adj = map0(cx - stepx, cy);
                    if (adj >= 90 && adj <= 101)
                        texture_index = 101;  // DOORWALL+3
                    // fix texture orientation depending on ray direction
                    // (exactly the original's (yintercept>>4)&0xfc0 with
                    // the mirror for xtilestep < 0 — see the key below)
                    tx = stepx * stepy > 0 ? 1 - rfy : rfy;
                    hit_side = wall_shift == 0 ? 1 : -1;
                    hit_cell = cx;
                    hit_tile = m0;
                    // 6-bit texel-column key: the hit y in 16.16 fixed
                    // point, (x >> 10) & 63 — the original's
                    // (yintercept>>4) & 0xfc0.
                    const int64_t yhit =
                        (stepy > 0 ? cy + 1 : cy) * 65536 -
                        static_cast<int64_t>(std::llround(
                            (stepy > 0 ? rfy : -rfy) * 65536.0));
                    hit_texcol = static_cast<int>((yhit >> 10) & 63);
                    if (stepx < 0)
                        hit_texcol = 63 - hit_texcol;
                } else {
                    // EW wall
                    texture_index = 2 * static_cast<int>(m0) - 2;
                    // 1992 door frame (HitHorizWall, WL_DRAW.C:593-599):
                    // the EW jamb draws DOORWALL+2 = 100 (see the NS branch
                    // above for the mechanism).
                    const std::uint16_t adj = map0(cx, cy - stepy);
                    if (adj >= 90 && adj <= 101)
                        texture_index = 100;  // DOORWALL+2
                    // fix texture orientation depending on ray direction
                    tx = stepx * stepy < 0 ? 1 - rfx : rfx;
                    hit_side = wall_shift == 0 ? 0 : -1;
                    hit_cell = cy;
                    hit_tile = m0;
                    const int64_t xhit =
                        (stepx > 0 ? cx + 1 : cx) * 65536 -
                        static_cast<int64_t>(std::llround(
                            (stepx > 0 ? rfx : -rfx) * 65536.0));
                    hit_texcol = static_cast<int>((xhit >> 10) & 63);
                    if (stepy > 0)
                        hit_texcol = 63 - hit_texcol;
                }
                break;
            } else if (m0 <= 101) {
                // hit a door
                const double door_shift = f.door_shift[static_cast<std::size_t>(cy) * 64 + cx];
                // 1992 door model (WL_DR_A.ASM horizdoor/vertdoor +
                // HitHorizDoor/HitVertDoor, WL_DRAW.C): the door tile is
                // tested at the map-line crossing that ENTERS the door
                // cell (the door plane, coplanar with the adjacent wall
                // faces); the test and the draw both use the ray's
                // MIDPOINT — half a tile ahead of that crossing, i.e. at
                // the door cell's center (the original sets the hit
                // intercepts to (mid, tilecenter) and CalcHeight runs at
                // that point). The along-door coordinate of the midpoint
                // must (a) still lie inside the tile — the original's
                // high-word compare (mid outside the tile: the ray hit
                // the door cell's side first -> continue tracing) — and
                // (b) be past the panel's leading edge (mid >=
                // doorposition: the panel spans [doorposition, 65536)
                // of the tile, texture pinned to the leading edge).
                if (m0 % 2 == 0) {
                    // NS door (even m0, HitVertDoor): the door plane is
                    // the x entry edge of this door cell; the along-door
                    // coordinate is y. rfx == 1 marks that the last move
                    // crossed an x boundary into this cell.
                    if (rfx == 1) {
                        // along-door coordinate of the crossing, within
                        // the tile (0 <= yfrac < 1)
                        const double yfrac = stepy > 0 ? 1 - rfy : rfy;
                        // midpoint: yfrac + half the signed y drift per
                        // x tile (ystep = stepy*dy/dx in tile units)
                        const double mid = yfrac + stepy * dy / (2 * dx);
                        if (mid >= 0 && mid < 1 && mid >= door_shift) {
                            // the panel covers the midpoint: draw it at
                            // the midpoint (the cell center) — advance
                            // the DDA distance to the midpoint (half an
                            // x tile ahead along the ray).
                            t += 0.5 / dx;
                            hit_side = 2;
                            hit_tile = m0;
                            tx = mid - door_shift;
                            // key: (midpoint - doorposition) >> 10 — the
                            // original's (yintercept - doorposition) >> 4
                            // & 0xfc0, column-aligned.
                            hit_texcol =
                                static_cast<int>(std::floor(tx * 64.0)) & 63;
                            switch (m0) {
                            case 90: texture_index = 99; break;
                            case 92: texture_index = 105; break;
                            case 94: texture_index = 105; break;
                            case 100: texture_index = 103; break;
                            default: texture_index = 0; break;  // unreachable
                            }
                            break;
                        }
                    }
                    // Otherwise the ray passes through the door cell: the
                    // door is open at the midpoint, or the midpoint lies
                    // outside the tile (the original's continuevert side
                    // hit: the door cell's side wall is hit next, the
                    // DDA continues below). The shipped maps wall off
                    // every door cell along its door axis, so the cell
                    // is only ever entered through the door plane.
                } else {
                    // EW door (odd m0, HitHorizDoor): the door plane is
                    // the y entry edge of this door cell; the along-door
                    // coordinate is x. rfy == 1 marks the y crossing
                    // into this cell.
                    if (rfy == 1) {
                        const double xfrac = stepx > 0 ? 1 - rfx : rfx;
                        const double mid = xfrac + stepx * dx / (2 * dy);
                        if (mid >= 0 && mid < 1 && mid >= door_shift) {
                            t += 0.5 / dy;
                            hit_side = 2;
                            hit_tile = m0;
                            tx = mid - door_shift;
                            hit_texcol =
                                static_cast<int>(std::floor(tx * 64.0)) & 63;
                            switch (m0) {
                            case 91: texture_index = 98; break;
                            case 93: texture_index = 104; break;
                            case 95: texture_index = 104; break;
                            case 101: texture_index = 102; break;
                            default: texture_index = 0; break;  // unreachable
                            }
                            break;
                        }
                    }
                    // Otherwise pass through (the original's continuehoriz).
                }
            }
            // move to the next cell
            if (rfx * dy <= rfy * dx) {
                // move to next cell horizontally
                const double dt = rfx / dx;
                t += dt;
                rfx = 1;
                cx += stepx;
                rfy -= dt * dy;
            } else {
                // move to next cell vertically
                const double dt = rfy / dy;
                t += dt;
                rfy = 1;
                cy += stepy;
                rfx -= dt * dx;
            }
        }

        ColumnRecord& rec = f.columns[static_cast<std::size_t>(i)];
        // Perpendicular distance from the focal point (the original's
        // CalcHeight nx): the DDA parameter t (the DDA runs from the
        // focal point).
        rec.t = t - kFocal;  // player-frame (fog coordinate)
        rec.tx = tx;
        rec.tex = static_cast<std::uint32_t>(texture_index);

        // Height chain (original CalcHeight at the focal distance), then
        // the wide-post reuse: a column that hit the same face (side +
        // intercept cell + tile) at the same texel column as the post's
        // first column copies its height (wallheight[pixx] =
        // wallheight[pixx-1]) — the post's value drives both the draw and
        // the sprite z-test. Doors compare without the intercept cell
        // (the original's Hit*Door condition); pushwall hits and door
        // pass-throughs break the post.
        std::uint32_t rawh = static_cast<std::uint32_t>(wall_height_raw(t));
        double h = wall_half_height(t, scale);
        if (hit_side >= 0) {
            const bool reuse = post_side == hit_side &&
                               (hit_side == 2 || hit_cell == post_intercept) &&
                               hit_tile == post_tile &&
                               hit_texcol == post_texcol;
            if (reuse) {
                rawh = post_rawh;
                h = post_h;
            }
            post_side = hit_side;
            post_intercept = hit_cell;
            post_tile = hit_tile;
            post_texcol = hit_texcol;
            post_h = h;
            post_rawh = rawh;
        } else {
            post_side = -1;
        }
        rec.h = h;
        rec.rawh = rawh;
    }
}

// JS Math.round: round half up (floor(x + 0.5)).
inline double js_round(double x) { return std::floor(x + 0.5); }

void build_sprites(Frame& f, const Simulation& sim, std::uint32_t scale) {
    const auto& level = sim.level();
    // WS3: sprite screen geometry is authored in the internal pixel space
    // (W x H). P5.pre-WS7 bugfix #3/#4 + this session: the per-thing
    // projection is the ORIGINAL id thing code (TransformTile/
    // TransformActor, WL_DRAW.C): distance from the FOCAL point (the
    // original's viewx/viewy is the focal point) minus the object-size
    // fudge (ACTORSIZE 0x4000 for active objects, 0x2000 for static
    // things), x offset with the C integer arithmetic (ny*218/nx,
    // truncated), centerx = viewwidth/2 - 1, sprite height from the
    // original raw chain (drawn full = 2 * the shared scaler index,
    // stepbytwo at idx >= 80) with the ScaleShape culls (raw >> 3
    // outside [1, kMaxScaler]). The weapon stays a fixed screen-space
    // sprite (the original's weaponscale is a constant; the reference's
    // 192-px zoom-2 height is kept).
    const int W = kColumns * static_cast<int>(scale);
    const int H = kRows * static_cast<int>(scale);

    // Collect renderable things, then order them by the ORIGINAL fudged
    // focal distance (nearest-first). The original draws ascending
    // viewheight (the fudged raw height, so LARGEST = nearest last, on
    // top); the compute shader tests records in array order and stops at
    // the first covering one, so nearest-first is the same result. The
    // fudge differs by class (0x4000 actors / 0x2000 statics), so the key
    // is rx + fudge, not rx alone — a static at rx 5.0 sorts behind an
    // actor at rx 5.1 in the original (5.215 vs 5.19 fudged). Ties (equal
    // fudged distance): the original's vislist has statics first and
    // actors after, so actors win the tie (drawn later); a stable sort
    // with the active flag as secondary key reproduces that.
    struct Thing {
        double rx = 0, ry = 0;
        bool active = false;
        const game::Actor* a;
    };
    std::vector<Thing> things;
    things.reserve(level.actors.size());
    for (const auto& a : level.actors) {
        if (a.removed)
            continue;
        // The original uses ONE view (viewx/viewy/viewsin/viewcos, from
        // the current player) for both the walls and the things in the
        // same ThreeDRefresh: project from the LIVE pose.
        const bool active =
            a.def != nullptr &&
            (a.def->kind == game::ActorKind::kEnemy ||
             a.def->kind == game::ActorKind::kBoss ||
             a.def->kind == game::ActorKind::kGhost);
        const double rx0 = a.wx() - f.px;
        const double ry0 = a.wy() - f.py;
        const double rx = rx0 * f.pdx + ry0 * f.pdy;
        const double ry = -rx0 * f.pdy + ry0 * f.pdx;
        things.push_back({rx, ry, active, &a});
    }
    std::stable_sort(things.begin(), things.end(), [](const Thing& p,
                                                      const Thing& q) {
        // Ascending fudged focal distance (= descending raw height).
        const double kp = p.rx + (p.active ? 0x4000 : 0x2000) / 65536.0;
        const double kq = q.rx + (q.active ? 0x4000 : 0x2000) / 65536.0;
        if (kp != kq)
            return kp < kq;
        return p.active < q.active;  // statics first, actors after (ties)
    });

    // The weapon is drawn last by the reference (on top of everything, no
    // z test). In the nearest-first shader order it must therefore come
    // first.
    int out = 0;
    if (out < kMaxSprites) {
        SpriteRecord& w = f.sprites[out++];
        // reference drawWeapon at 320x200 (zoom 2): height 192, bottom center
        const double height = 192.0 * static_cast<double>(scale);
        w.x0 = W / 2.0 - height / 2.0;
        w.y0 = H - height;
        w.s = height / 64.0;
        w.scale = static_cast<std::uint32_t>(std::ceil(height / 64.0));
        w.sprite = f.weapon_sprite;
        w.dist = 0.0;  // always un-fogged (reference: no fog on the weapon)
        w.th = height;
        w.rawh = 0xFFFFFFFFu;  // passes the z test (reference: no z test)
    }

    // Things, nearest first. The original draws no cull but the fudged
    // focal distance below MINDIST (which also culls everything behind
    // the player) — the reference's rx < radius early return is not 1992
    // behavior, so it is dropped.
    for (const auto& th : things) {
        if (std::abs(th.ry) > th.rx + 1)
            continue;  // out of field of view (conservative; dead at 72 deg)
        // Original thing distance (TransformActor/TransformTile): from the
        // focal point, minus the object-size fudge — ACTORSIZE 0x4000 for
        // active objects (enemies/bosses/ghosts), 0x2000 for static things
        // (props/pickups/dead guards); below MINDIST the thing is not
        // drawn at all (the id's `return false` path).
        const double nxg = (th.rx + kFocal) * 65536.0 -
                           static_cast<double>(th.active ? 0x4000 : 0x2000);
        if (nxg < 0x5800)
            continue;
        if (out >= kMaxSprites)
            break;

        // Sprite height: the original chain's RAW value (idiv by the HIGH
        // WORD of nx, as in TransformTile/TransformActor) and the ScaleShape
        // culls: scale = raw >> 3 must fall in [1, kMaxScaler] ("too close
        // or far away"). Drawn full = 2 * the SHARED scaler index
        // (stepbytwo: at idx >= 80 three indices share one scaler,
        // WL_SCALE.C SetupScaling), then scaled by S.
        const std::uint64_t nx8 =
            static_cast<std::uint64_t>(std::floor(nxg)) >> 8;
        const std::uint64_t raw = kHeightNumerator / nx8;
        const std::uint64_t scl = raw >> 3;
        if (scl == 0u || scl > kMaxScaler)
            continue;
        const std::uint64_t hfull = 2 * scaler_height_index(scl);
        const double h =
            static_cast<double>(hfull) * static_cast<double>(scale);
        SpriteRecord& r = f.sprites[out];
        // Original x: dispx = centerx + ny*scale/nx in C INTEGER arithmetic
        // (fixed/long types: the product first, then a truncate-toward-zero
        // divide; scale = 218), minus half the (square) sprite. centerx =
        // viewwidth/2 - 1 (SetViewSize): the S=1-space center 160 with the
        // 1-px bias applied after scaling. Sub-terms are world quantities,
        // so they scale exactly by v*S.
        const std::int64_t ny =
            static_cast<std::int64_t>(std::llround(th.ry * 65536.0));
        const std::int64_t nx = static_cast<std::int64_t>(std::floor(nxg));
        const std::int64_t xoff = (ny * 218) / nx;
        const double v = 160.0 + static_cast<double>(xoff) -
                         static_cast<double>(hfull) / 2.0;
        r.x0 = js_trunc(v * static_cast<double>(scale)) - 1.0;
        r.y0 = js_trunc((H - h) / 2.0);
        r.s = h / 64.0;
        r.scale = static_cast<std::uint32_t>(std::ceil(h / 64.0));
        r.dist = th.rx;
        r.th = h;
        r.rawh = static_cast<std::uint32_t>(raw);

        std::uint32_t idx = th.a->sprite;
        if (th.a->def != nullptr && th.a->def->orientable) {
            // 8-way facing variant (reference drawThings): computed from the
            // LIVE player (draw() runs after player.update()), not the stale
            // sprite pose. Math.round is applied to (angle steps - direction)
            // as a whole.
            const double ang = std::atan2(th.a->wx() - f.px, th.a->wy() - f.py);
            const double face =
                js_round(4.0 * ang / std::numbers::pi_v<double> -
                         static_cast<double>(th.a->direction));
            idx += static_cast<std::uint32_t>((static_cast<long>(face) + 16) % 8);
        }
        r.sprite = idx;
        ++out;
    }
    f.sprite_count = out;
}

}  // namespace

std::uint32_t weapon_view_sprite(int weapon, int weaponframe) {
    // 1992 weapon view sprites (renderings verified, scratch w3d_ref):
    // knife 416..420, pistol 421..425, MG 426..430, chaingun 431..435 —
    // base 416 + 5*w plus the attackinfo frame (0 = ready). The 1992
    // derives the frame from attackinfo[weapon][attackframe] each tick
    // (T_Attack), so the sim's weaponframe IS the sprite frame.
    const int w = std::clamp(weapon, 0, 3);
    const int fr = std::clamp(weaponframe, 0, 4);
    return static_cast<std::uint32_t>(416 + 5 * w + fr);
}

void update_flash(Flash& fl, int event) {
    if (event == 1) {  // yellow: treasure / 1up
        fl = Flash{true, 0.5, 0.5, 0.0, 0};
    } else if (event == 2) {  // white: other collectible
        fl = Flash{true, 0.5, 0.5, 0.5, 0};
    } else if (event == 3) {  // red: shot hit
        fl = Flash{true, 0.5, 0.0, 0.0, 0};
    }
    if (fl.active) {
        fl.timer += 1;
        if (fl.timer > 6)
            fl.active = false;
    }
}

void effective_palette(const Flash& fl,
                       std::array<std::uint32_t, 256>& out) {
    double rf = 0.0, gf = 0.0, bf = 0.0;
    if (fl.active) {
        // Reference stages: timer 1-2 half, 3-4 full, 5-6 half.
        const double k = (fl.timer <= 2 || fl.timer >= 5) ? 0.5 : 1.0;
        rf = fl.red * k;
        gf = fl.green * k;
        bf = fl.blue * k;
    }
    for (std::size_t i = 0; i < 256; ++i) {
        const std::uint32_t v = kGamePalette[i];
        const std::uint32_t r0 = v & 0xFFu;
        const std::uint32_t g0 = (v >> 8) & 0xFFu;
        const std::uint32_t b0 = (v >> 16) & 0xFFu;
        std::uint32_t r = r0;
        std::uint32_t g = g0;
        std::uint32_t b = b0;
        if (rf)
            r += static_cast<std::uint32_t>(std::floor(rf * (255 - r0)));
        if (gf)
            g += static_cast<std::uint32_t>(std::floor(gf * (255 - g0)));
        if (bf)
            b += static_cast<std::uint32_t>(std::floor(bf * (255 - b0)));
        out[i] = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
}

void build_frame(Frame& f, const Simulation& sim,
                 const std::array<Frame::ActorSnap, kMaxSprites>& prev_snap,
                 int prev_snap_count, int weapon, int weaponframe,
                 int weapon_shift, std::uint32_t scale) {
    scale = std::clamp<std::uint32_t>(scale, 1, kMaxScale);
    f.scale = scale;
    const auto& level = sim.level();

    f.px = sim.x();
    f.py = sim.y();
    f.pdx = sim.dx();
    f.pdy = sim.dy();
    f.weapon_sprite = weapon_view_sprite(weapon, weaponframe) +
                      static_cast<std::uint32_t>(weapon_shift);

    for (std::size_t i = 0; i < 4096; ++i) {
        f.plane0[i] = level.plane0[i];
        f.plane1[i] = level.plane1[i];
        f.blocking[i] = level.blocking[i] ? 1 : 0;
        f.door_shift[i] = 0.0f;
        f.wall_shift[i] = 0.0f;
        f.wall_dx[i] = 0.0f;
        f.wall_dy[i] = 0.0f;
    }

    // Per-cell door openness (reference drawWalls doorShift): timer progress
    // while a timer runs, else the plane2 (blocking) flag. t/64 is exactly
    // representable in binary floats (power-of-two divisor).
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const std::uint16_t m0 = level.plane0[static_cast<std::size_t>(y) * 64 + x];
            if (m0 < 90 || m0 > 101)
                continue;
            double sh = 0.0;
            for (const auto& d : sim.doors()) {
                if (d.x == x && d.y == y) {
                    // 1992 doorposition: 0 = closed, 0xffff = fully open.
                    sh = std::min(1.0, d.position / 65536.0);
                    break;
                }
            }
            if (!level.blocking[static_cast<std::size_t>(y) * 64 + x])
                sh = 1.0;
            f.door_shift[static_cast<std::size_t>(y) * 64 + x] =
                static_cast<float>(sh);
        }
    }

    // Per-cell pushwall timer state.
    for (const auto& w : sim.pushwalls()) {
        const std::size_t i =
            static_cast<std::size_t>(w.y) * 64 + w.x;
        f.wall_shift[i] = static_cast<float>(w.t / 64.0);
        f.wall_dx[i] = static_cast<float>(w.dx);
        f.wall_dy[i] = static_cast<float>(w.dy);
    }

    build_columns(f, sim, scale);
    build_sprites(f, sim, scale);

    // Actor snapshot + flash event detection. The reference fires its
    // flashes from key/collect events; on the shipped maps the only events
    // that set a flash are pickups (player.collect) and shot kills
    // (player.shoot -> t.die()). A pickup wins over a same-frame kill
    // because the reference collects inside player.update(), after the
    // between-tick shoot event.
    f.flash_event = 0;
    const int n = static_cast<int>(level.actors.size());
    f.actor_snap_count = n < kMaxSprites ? n : kMaxSprites;
    int kill = 0;
    for (int i = 0; i < f.actor_snap_count; ++i) {
        const auto& a = level.actors[static_cast<std::size_t>(i)];
        auto& snap = f.actor_snap[static_cast<std::size_t>(i)];
        snap.removed = a.removed ? 1 : 0;
        snap.alive = a.alive ? 1 : 0;
        snap.sprite = a.sprite;
        if (i < prev_snap_count) {
            const auto& prev = prev_snap[static_cast<std::size_t>(i)];
            if (a.def != nullptr && !prev.removed && a.removed &&
                a.def->kind == game::ActorKind::kCollectible) {
                // Reference: treasure = sprite index 31..35 (all animation
                // frames of the treasure/1up sprites), else other pickup.
                f.flash_event = 31 <= a.sprite && a.sprite <= 35 ? 1 : 2;
            } else if (a.def != nullptr && a.def->killable && prev.alive &&
                       !a.alive) {
                kill = 1;
            }
        }
    }
    if (f.flash_event == 0 && kill)
        f.flash_event = 3;

    // WS7b: status bar state from the sim's 1992 gamestate. The app
    // fills hud.message / hud.enabled afterwards (app-level state).
    const auto& ps = sim.player();
    const auto& run = sim.run();
    f.hud.health = ps.health;
    f.hud.ammo = ps.ammo;
    f.hud.weapon = ps.weapon;
    f.hud.lives = run.lives;
    f.hud.score = run.score;
    f.hud.mapon = sim.mapon();
    f.hud.keys = ps.keys;
    f.hud.faceframe = ps.faceframe;
    f.hud.faceGatling = ps.faceGatling;
}

}  // namespace w3d::render
