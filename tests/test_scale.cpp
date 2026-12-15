// tests/test_scale.cpp — WS3 scale-math unit tests + P5.pre-WS7 bugfix #3
// camera constants.
//
// The internal render scale S (1..4) parameterizes the CPU frame build
// (frame.cpp): W = 320*S columns, pixel space (320*S, 200*S). These tests
// pin the cross-scale invariants:
//   - clamp: scale 0 -> 1, 99 -> 4 (kMaxScale);
//   - even-column identity: at S=2, internal column 2i casts exactly the
//     same ray as S=1 column i — the S>1 geometry is a tangent-space
//     supersample of the S=1 (original table) projection (even columns
//     bit-identical, odd columns tan-midpoints), so t, tx, tex are
//     bit-identical and h is exactly doubled (the wall chain's output is
//     an integer px value scaled by S: (hfull/2)*2 == 2*(hfull/2) exactly);
//     the same identity extends to S=3/S=4 (the 1/s-th column, bugfix #5);
//   - sprite geometry: th, s double exactly (IEEE scaling by 2); a thing's
//     x0 = trunc(S*v) with v a world quantity lands on {2*x0, 2*x0+1} by
//     the trunc parity, and y0/dist/sprite index scale the same way;
//   - the weapon record (no truncation ambiguity) doubles exactly.
//   - camera (bugfix #3): the original id 1992 projection constants
//     (FOCALLENGTH/MINDIST in cells, the 72-deg edge angle of the
//     pixelangle table, the heightnumerator chain value) are pinned here;
//     the S=1 full-frame pixel-diff harness (scratch w3d_ref workflow)
//     verifies the geometry end-to-end against an independent model of the
//     ORIGINAL camera (the old JS-reference pixel baseline is superseded —
//     the reference's fov=1 90-degree camera was a simplification).

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numbers>
#include <vector>

#include "game/level.hpp"
#include "game/sim.hpp"
#include "render/frame.hpp"

using namespace w3d;
using namespace w3d::game;
using w3d::render::Frame;
using w3d::render::Pose;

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
            std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__,         \
                        g_current, #cond);                                     \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                         \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!((a) == (b))) {                                                   \
            ++g_failures;                                                      \
            std::printf("  FAIL %s:%d [%s] %s != %s\n", __FILE__, __LINE__,   \
                        g_current, #a, #b);                                    \
        }                                                                      \
    } while (0)

// A 17x17 room (x 4..20, y 4..20) in a wall box, player at (6.5, 12.5)
// facing east, with a guard 6.0 cells ahead and two ammo clips off-axis.
Simulation make_sim() {
    Map m;
    m.name = "scale-synthetic";
    for (auto& v : m.plane0)
        v = 1;
    for (int y = 4; y <= 20; ++y)
        for (int x = 4; x <= 20; ++x)
            m.plane0[static_cast<std::size_t>(y) * 64 + x] = 106;
    m.plane1[static_cast<std::size_t>(12) * 64 + 6] = 20;    // start, east
    m.plane1[static_cast<std::size_t>(12) * 64 + 12] = 108;  // guard (50)
    m.plane1[static_cast<std::size_t>(11) * 64 + 10] = 49;   // ammo (28)
    m.plane1[static_cast<std::size_t>(13) * 64 + 14] = 49;   // ammo (28)
    return Simulation(Level::from_map(m));
}

Frame build(const Simulation& sim, std::uint32_t scale) {
    Frame f{};
    std::array<Frame::ActorSnap, w3d::render::kMaxSprites> snap{};
    // WS7a: build_frame takes the weapon + attack frame (0 knife ready)
    // instead of the retired cooldown counter.
    w3d::render::build_frame(f, sim, snap, 0, 0, 0, 0, scale);
    return f;
}

void test_scale_constants() {
    g_current = "scale_constants";
    CHECK_EQ(w3d::render::kMaxScale, 4);
    CHECK_EQ(w3d::render::kColumns * w3d::render::kMaxScale, 1280);
    CHECK_EQ(w3d::render::kRows * w3d::render::kMaxScale, 800);
    CHECK_EQ(w3d::render::kMaxScaler, 239u);  // SetupScaling(320*1.5)
}

void test_camera_original() {
    g_current = "camera_original";
    // Original id constants in cells (1 tile = 65536 global units).
    CHECK(w3d::render::kFocal == 22272.0 / 65536.0);
    CHECK(w3d::render::kMinDistCells == 22528.0 / 65536.0);
    CHECK_EQ(w3d::render::kHeightNumerator, 223232u);
    // The pixelangle table: the central PAIR is both 0; the edges land on
    // exactly 36.0 deg (360 fine units) -> 72 deg horizontal FOV.
    CHECK(w3d::render::ray_tangent(159, 320) == 0.0);
    CHECK(w3d::render::ray_tangent(160, 320) == 0.0);
    const double edge = w3d::render::ray_tangent(319, 320);
    CHECK(edge > 0.0);
    CHECK(std::abs(std::atan(edge) * 180.0 / 3.14159265358979323846 - 36.0) <
          0.0001);
    // Fine-angle quantization: the edge is 36.0 deg, not the unquantized
    // 36.005... deg of the raw atan(j*204.8/44800) ratio.
    const double unquantized = std::atan(32563.0 / 44800.0);
    CHECK(std::abs(std::atan(edge) - unquantized) > 1e-5);
    // Wall chain: a 1-tile wall 1 tile ahead of the player (d = 1 + focal
    // from the focal point) reads raw = 650 (223232 // (d>>8)) -> idx 81,
    // which at S=1 is drawn with the SHARED stepbytwo scaler (SetupScaling:
    // at idx >= 80 the group leaders 80, 83, 86, ... are built and each
    // leads a group of three), so 81 renders the height-160 scaler: 160 px
    // full = 80 px half in the 160-px view.
    CHECK_EQ(w3d::render::wall_height_raw(1.0 + w3d::render::kFocal),
             650u);
    CHECK(w3d::render::wall_half_height(1.0 + w3d::render::kFocal, 1) ==
          80.0);
    // 2 tiles ahead: raw 372 -> (372 & ~7) >> 3 = 46 px half (the old
    // non-quantized chain gave 46.5 — the mask is load-bearing).
    CHECK_EQ(w3d::render::wall_height_raw(2.0 + w3d::render::kFocal),
             372u);
    CHECK(w3d::render::wall_half_height(2.0 + w3d::render::kFocal, 1) ==
          46.0);
    CHECK(w3d::render::wall_half_height(2.0 + w3d::render::kFocal, 4) ==
          184.0);
    // The S=2 even-column identity of the ray table.
    for (int i = 0; i < 320; ++i)
        CHECK(w3d::render::ray_tangent(2 * i, 640) ==
              w3d::render::ray_tangent(i, 320));
}

// P5.pre-WS7 bugfix #5: the S=3/S=4 ray table. The pre-fix code indexed
// the 320-entry base table with the s == 2 index (i >> 1) for every even
// column, reading out of bounds for i >= 640 at s = 3/4 — the right part
// of an S=3/S=4 frame cast garbage rays. Pin: the 1/s-th columns take the
// S=1 value exactly, sub-pixel columns blend within their neighbors, and
// the table is non-decreasing across the full width (an OOB garbage read
// breaks monotonicity immediately).
void test_ray_table_s3_s4() {
    g_current = "ray_table_s3_s4";
    const auto& tb = w3d::render::base_ray_tangents();
    for (int i = 0; i < 320; ++i) {
        CHECK(w3d::render::ray_tangent(3 * i, 960) ==
              tb[static_cast<std::size_t>(i)]);
        CHECK(w3d::render::ray_tangent(4 * i, 1280) ==
              tb[static_cast<std::size_t>(i)]);
        if (i + 1 < 320) {
            const double mid = w3d::render::ray_tangent(4 * i + 2, 1280);
            CHECK(mid >= tb[static_cast<std::size_t>(i)]);
            CHECK(mid <= tb[static_cast<std::size_t>(i + 1)]);
        }
    }
    // Edge columns clamp to the S=1 edge tangent (as the s == 2 code did).
    CHECK(w3d::render::ray_tangent(959, 960) ==
          tb[static_cast<std::size_t>(319)]);
    CHECK(w3d::render::ray_tangent(1279, 1280) ==
          tb[static_cast<std::size_t>(319)]);
    for (int W : {960, 1280}) {
        double prev = w3d::render::ray_tangent(0, W);
        for (int i = 1; i < W; ++i) {
            const double v = w3d::render::ray_tangent(i, W);
            CHECK(v >= prev);
            prev = v;
        }
    }
}

// Focal-origin DDA (bugfix #3): rays are cast from the focal point
// (viewx = px - FOCALLENGTH*dx, the original's WallRefresh origin), not
// the player. On the synthetic map (room open at x,y 4..20, player at
// (6.5, 12.5) facing east) the closed-form hits are:
//   center column 159: east wall face x=21. All quantities are dyadic
//     (exact): t = 21 - focx = 14.83984375, rec.t = t - kFocal = 14.5,
//     rawh = 223232 // ((rec.t + kFocal)*65536 >> 8) = 223232 // 3799 = 58,
//     h = (58 & ~7) >> 3 = 7 (half);
//   edge column 0 (ray at -36 deg, the pixelangle edge angle): the ray
//     hits the north wall face y=4 at x = focx + 8.5/tan(36 deg). The DDA
//     enters the wall cell through the y boundary (EW wall, stepx*stepy <
//     0) so tx = 1 - rfx = frac(x_hit). THIS IS THE DISCRIMINATOR: a
//     player-origin DDA would give frac(6.5 + 8.5/tan36) ~ 0.1993 instead
//     of frac(x_hit) ~ 0.8594 — same wall, same distance, different
//     texture offset, exactly the original's pinhole behavior;
//   edge column 319: mirror image across the center (frac -> 1 - frac).
void test_camera_dda() {
    g_current = "camera_dda";
    const double tan36 = std::tan(360.0 * std::numbers::pi / 1800.0);
    const double focx = 6.5 - w3d::render::kFocal;
    const Simulation sim = make_sim();
    const Frame f = build(sim, 1);

    const auto& c = f.columns[159];
    CHECK(c.t == 14.5);  // exact (dyadic)
    CHECK_EQ(c.rawh, 58u);
    CHECK(c.h == 7.0);  // (58 & ~7) >> 3 half

    const double t_edge = 8.5 / tan36;  // x displacement to the y=4 face
    const double x_hit = focx + t_edge;
    const double tx_l = x_hit - std::floor(x_hit);
    const auto& l = f.columns[0];
    CHECK(std::abs(l.t - (t_edge - w3d::render::kFocal)) < 1e-9);
    CHECK(std::abs(l.tx - tx_l) < 1e-9);
    CHECK_EQ(l.rawh, 74u);

    const auto& r = f.columns[319];
    CHECK(std::abs(r.t - (t_edge - w3d::render::kFocal)) < 1e-9);
    CHECK(std::abs(r.tx - (1.0 - tx_l)) < 1e-9);
    CHECK_EQ(r.rawh, 74u);

    // Guard 6.0 cells straight ahead (cell 12.5 vs player 6.5; active
    // actor: 0x4000 fudge): the fudged focal distance runs through the
    // raw chain; hfull = (raw & ~7) >> 2, x0 carries the centerx =
    // viewwidth/2 - 1 bias applied after scaling.
    const double nx = (6.0 + w3d::render::kFocal) * 65536.0 - 0x4000;
    const std::uint64_t nx8 =
        static_cast<std::uint64_t>(std::floor(nx)) >> 8;
    const std::uint64_t raw = w3d::render::kHeightNumerator / nx8;
    const std::uint64_t hfull = (raw & ~7u) >> 2;
    bool found = false;
    for (int j = 1; j < f.sprite_count; ++j) {
        const auto& s = f.sprites[static_cast<std::size_t>(j)];
        if (s.dist < 5.9 || s.dist > 6.1)
            continue;
        found = true;
        CHECK_EQ(s.rawh, static_cast<std::uint32_t>(raw));
        CHECK(s.th == static_cast<double>(hfull));
        CHECK(s.x0 == 160.0 - static_cast<double>(hfull) / 2.0 - 1.0);
        CHECK(s.y0 == std::trunc((200.0 - static_cast<double>(hfull)) /
                                 2.0));
    }
    CHECK(found);
}

void test_scale_clamp() {
    g_current = "scale_clamp";
    const Simulation sim = make_sim();
    const Frame f0 = build(sim, 0);
    CHECK_EQ(f0.scale, 1u);
    const Frame f99 = build(sim, 99);
    CHECK_EQ(f99.scale, 4u);
    const Frame f2 = build(sim, 2);
    CHECK_EQ(f2.scale, 2u);
    const Frame f4 = build(sim, 4);
    CHECK_EQ(f4.scale, 4u);
}

void test_columns_even_columns() {
    g_current = "columns_even_columns";
    const Simulation sim = make_sim();
    const Frame f1 = build(sim, 1);
    const Frame f2 = build(sim, 2);
    for (int i = 0; i < w3d::render::kColumns; ++i) {
        const auto& a = f1.columns[static_cast<std::size_t>(i)];
        const auto& b =
            f2.columns[static_cast<std::size_t>(2 * i)];
        CHECK(b.t == a.t);
        CHECK(b.h == 2.0 * a.h);  // wall_height scales by S (exact IEEE x2)
        CHECK(b.tx == a.tx);
        CHECK_EQ(b.tex, a.tex);
        CHECK_EQ(b.rawh, a.rawh);  // focal distance: scale independent
    }
}

void test_sprites_scale() {
    g_current = "sprites_scale";
    const Simulation sim = make_sim();
    const Frame f1 = build(sim, 1);
    const Frame f2 = build(sim, 2);
    CHECK_EQ(f2.sprite_count, f1.sprite_count);
    CHECK(f1.sprite_count >= 3);  // weapon + the two in-view clips
    for (int j = 0; j < f1.sprite_count; ++j) {
        const auto& a = f1.sprites[static_cast<std::size_t>(j)];
        const auto& b = f2.sprites[static_cast<std::size_t>(j)];
        CHECK(b.dist == a.dist);  // world distance: scale independent
        CHECK_EQ(b.sprite, a.sprite);
        CHECK_EQ(b.rawh, a.rawh);  // focal distance: scale independent
        CHECK(b.th == 2.0 * a.th);
        CHECK(b.s == 2.0 * a.s);
        if (j == 0) {
            CHECK(b.y0 == 2.0 * a.y0);  // weapon: exact (H - h) form
            CHECK(b.x0 == 2.0 * a.x0);  // weapon: exact (integers only)
        } else {
            // x0 = trunc(v*S) - 1 (centerx = viewwidth/2 - 1 bias applied
            // after scaling) with v world-quantity: trunc(2v) is 2*trunc(v)
            // or one more (trunc parity of the fractional part), so the
            // doubled x0 is +1 or +2 over twice the S=1 x0.
            CHECK(b.x0 == 2.0 * a.x0 + 1.0 || b.x0 == 2.0 * a.x0 + 2.0);
            // trunc((H - h)/2) with (H, h) both doubled: the result is the
            // exact double or one row up (the +1 is the trunc parity).
            CHECK(b.y0 == 2.0 * a.y0 || b.y0 == 2.0 * a.y0 + 1.0);
        }
    }
}

// The renderer dispatches S workgroups x 320 invocations and uploads the
// first 320*S column records, so build_frame must fill every one of them
// for the requested scale. An unwritten record keeps the default
// ColumnRecord (h = 0), which the wall pass draws as a flat ceiling/floor
// column — a scale mismatch between the frame build and the dispatch used
// to render most of the frame blank (WS7 regression test). The map is
// wall-bounded, so every written column hits a wall/door with finite t > 0
// and h = wall_height / (2*t) > 0: h > 0 is a clean written marker.
void test_columns_all_written() {
    g_current = "columns_all_written";
    const Simulation sim = make_sim();
    for (std::uint32_t s = 1; s <= w3d::render::kMaxScale; ++s) {
        const Frame f = build(sim, s);
        const int W = w3d::render::kColumns * static_cast<int>(s);
        for (int i = 0; i < W; ++i) {
            CHECK(f.columns[static_cast<std::size_t>(i)].h > 0.0);
        }
    }
}

void test_columns_s3_s4_identity() {
    g_current = "columns_s3_s4_identity";
    // End-to-end pin for bugfix #5: the 1/s-th internal column of an
    // S=3/S=4 frame casts bit-identical rays to the S=1 column (same DDA
    // inputs -> same t/tx/tex) and its wall height is the exact IEEE
    // multiple of the S=1 half-height. The pre-fix build failed this at
    // i >= 214 (S=3) / i >= 160 (S=4): columns 640+ of the wide frame
    // used out-of-bounds tangents.
    //
    // rawh (and, across an 8-raw bin boundary, h) follow the ORIGINAL
    // per-column wide-post rule (bugfix #4b): each rendered column is
    // either its own chain value or a copy of the previous rendered
    // column's value — and the post chain runs at the frame's native
    // density, so at S>1 a copy can come from a column whose ray has no
    // S=1 counterpart (the S=1 chain's copy decision can differ). The
    // disjunction below pins exactly that rule; the ray identity (t/tx/
    // tex, strict) is what the tangent fix guarantees.
    const Simulation sim = make_sim();
    const Frame f1 = build(sim, 1);
    const Frame f3 = build(sim, 3);
    const Frame f4 = build(sim, 4);
    for (int i = 0; i < w3d::render::kColumns; ++i) {
        const auto& a = f1.columns[static_cast<std::size_t>(i)];
        const auto& b = f3.columns[static_cast<std::size_t>(3 * i)];
        CHECK(b.t == a.t);
        CHECK(b.h == 3.0 * a.h);  // integer px * 3: exact IEEE
        CHECK(b.tx == a.tx);
        CHECK_EQ(b.tex, a.tex);
        if (i == 0)
            CHECK_EQ(b.rawh, a.rawh);  // no predecessor column: own chain
        else
            CHECK(b.rawh == a.rawh ||
                  b.rawh ==
                      f3.columns[static_cast<std::size_t>(3 * i - 1)].rawh);
        const auto& c = f4.columns[static_cast<std::size_t>(4 * i)];
        CHECK(c.t == a.t);
        CHECK(c.h == 4.0 * a.h);  // integer px * 4: exact IEEE
        CHECK(c.tx == a.tx);
        CHECK_EQ(c.tex, a.tex);
        if (i == 0)
            CHECK_EQ(c.rawh, a.rawh);  // no predecessor column: own chain
        else
            CHECK(c.rawh == a.rawh ||
                  c.rawh ==
                      f4.columns[static_cast<std::size_t>(4 * i - 1)].rawh);
    }
}

Register r_constants("scale_constants", test_scale_constants);
Register r_camera("camera_original", test_camera_original);
Register r_dda("camera_dda", test_camera_dda);
Register r_clamp("scale_clamp", test_scale_clamp);
Register r_columns("columns_even_columns", test_columns_even_columns);
Register r_s3s4_table("ray_table_s3_s4", test_ray_table_s3_s4);
Register r_s3s4_columns("columns_s3_s4_identity",
                        test_columns_s3_s4_identity);
Register r_allwritten("columns_all_written", test_columns_all_written);
Register r_sprites("sprites_scale", test_sprites_scale);

}  // namespace

int main() {
    for (const auto& c : cases())
        c.fn();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
