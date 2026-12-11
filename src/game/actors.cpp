// w3d game/actors.cpp — plane1 actor table (data only; see actors.hpp).
#include "game/actors.hpp"

#include <algorithm>

#include "game/sim.hpp"      // Difficulty, kWpMachinegun (data fns)
#include "game/sndnames.hpp"  // 1992 soundnames (death screams)

namespace w3d::game {
namespace {

// Regular-enemy bands: (base, type). Eight values per band: 0-3 standing
// (any difficulty), 4-7 patrolling. The reference spawns standing and
// patrolling identically (enemies are static; there is no AI in it).
// Note the reference's zombie quirk: the 216-223 band computes direction as
// (m1 - 116) % 4, not (m1 - 216) % 4 (game.js line ~771). Mirrored here so
// facing stays byte-identical to the reference.
const std::pair<std::uint16_t, EnemyType> kEnemyBands[] = {
    {108, EnemyType::kGuard},   // easy/any
    {116, EnemyType::kOfficer},
    {126, EnemyType::kSS},
    {134, EnemyType::kDog},
    {144, EnemyType::kGuard},   // medium
    {152, EnemyType::kOfficer},
    {162, EnemyType::kSS},
    {170, EnemyType::kDog},
    {216, EnemyType::kZombie},  // easy/any (reference dir quirk, see below)
    {234, EnemyType::kZombie},  // medium
};

// Blocking prop values (reference game.js BLOCKING list).
const std::uint16_t kBlockingProps[] = {
    24, 25, 26, 28, 30, 31, 33, 34, 35, 36, 39, 40, 41, 45, 58, 59, 60, 62,
    63, 68, 69};

// Collectible prop values (1992 idsrc id_WL_ACT1.C statinfo: the bo_
// items at map values 29, 43, 44, 47-57, 61 — WS7a added 57/61, both
// gibs).
const std::uint16_t kCollectibleProps[] = {
    29, 43, 44, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 61};

// 1992 statinfo (idsrc id_WL_ACT1.C): map value -> bo_ item. The statinfo
// index is (map value - 23) and each entry's picnum is the SPR_STAT_N
// sprite; only the bo_ entries matter here.
Bonus bonus_for(std::uint16_t m1) {
    switch (m1) {
        case 29: return Bonus::kAlpo;        // bad food (+4 hp)
        case 43: return Bonus::kKey1;        // gold key
        case 44: return Bonus::kKey2;        // silver key
        case 47: return Bonus::kFood;        // good food (+10 hp)
        case 48: return Bonus::kFirstAid;    // first aid (+25 hp)
        case 49: return Bonus::kClip;        // clip (+8 ammo)
        case 50: return Bonus::kMachinegun;
        case 51: return Bonus::kChaingun;
        case 52: return Bonus::kCross;       // treasure (+100)
        case 53: return Bonus::kChalice;     // treasure (+500)
        case 54: return Bonus::kBible;       // treasure (+1000)
        case 55: return Bonus::kCrown;       // treasure (+5000)
        case 56: return Bonus::kFullHeal;    // full heal (+ extra man)
        case 57:
        case 61: return Bonus::kGibs;        // gibs (+1 hp, only when hp <= 10)
        default: return Bonus::kNone;
    }
}

struct BossDef {
    std::uint16_t m1;
    std::uint16_t sprite;
    EnemyType type;
    std::array<std::uint16_t, 8> death;
    std::uint8_t death_frames;
};

// Boss sprites (reference Enemy subclasses, game.js ~587-666).
const BossDef kBosses[] = {
    {160, 321, EnemyType::kFakeHitler, {328, 329, 330, 331, 332, 333}, 6},
    {178, 349, EnemyType::kHitler, {353, 354, 355, 356, 357, 358, 359, 352}, 8},
    {179, 400, EnemyType::kFettgesicht, {404, 405, 406, 407}, 4},
    {196, 312, EnemyType::kSchabbs, {313, 314, 315, 316}, 4},
    {197, 389, EnemyType::kGretel, {393, 394, 395, 392}, 4},
    {214, 300, EnemyType::kHans, {304, 305, 306, 303}, 4},
    {215, 364, EnemyType::kOtto, {366, 367, 368, 369}, 4},
};

ActorDef make_none() { return {}; }

ActorDef make_prop(std::uint16_t m1) {
    ActorDef d;
    d.kind = ActorKind::kProp;
    d.sprite = static_cast<std::uint16_t>(m1 - 21);
    d.blocking = std::any_of(std::begin(kBlockingProps), std::end(kBlockingProps),
                             [&](std::uint16_t b) { return b == m1; });
    d.collectible = std::any_of(std::begin(kCollectibleProps),
                                std::end(kCollectibleProps),
                                [&](std::uint16_t c) { return c == m1; });
    d.treasure = 52 <= m1 && m1 <= 56;  // m1 52-56 -> sprites 31-35
    d.bonus = bonus_for(m1);            // 1992 bo_ item (WS7a)
    return d;
}

ActorDef make_enemy(EnemyType type, std::uint16_t sprite,
                    std::array<std::uint16_t, 8> death, std::uint8_t n) {
    ActorDef d;
    d.kind = ActorKind::kEnemy;
    d.sprite = sprite;
    d.killable = true;
    d.orientable = true;
    d.enemy = type;
    d.death = death;
    d.death_frames = n;
    return d;
}

// The full table, one entry per plane1 value 0..511.
std::array<ActorDef, 512>& table() {
    static std::array<ActorDef, 512> t = [] {
        std::array<ActorDef, 512> tbl;
        for (auto& d : tbl)
            d = make_none();

        for (std::uint16_t m1 = 19; m1 <= 22; ++m1) {
            tbl[m1].kind = ActorKind::kStart;
        }
        for (std::uint16_t m1 = 23; m1 <= 70; ++m1) {
            tbl[m1] = make_prop(m1);
        }
        tbl[98].kind = ActorKind::kPushwall;
        tbl[124].kind = ActorKind::kDeadGuard;
        tbl[124].sprite = 95;  // last guard-death frame

        // Regular enemies (only the bands the reference spawns).
        for (const auto& [base, type] : kEnemyBands) {
            ActorDef d;
            switch (type) {
                case EnemyType::kGuard:
                    d = make_enemy(type, 50, {90, 91, 92, 93, 95}, 5);
                    break;
                case EnemyType::kOfficer:
                    d = make_enemy(type, 238, {279, 280, 281, 283, 284}, 5);
                    break;
                case EnemyType::kSS:
                    d = make_enemy(type, 138, {179, 180, 181, 183}, 4);
                    break;
                case EnemyType::kDog:
                    d = make_enemy(type, 99, {131, 132, 133, 134}, 4);
                    break;
                default:  // zombies: dir quirk handled in actor_direction
                    d = make_enemy(type, 187, {228, 229, 230, 232, 233}, 5);
                    break;
            }
            for (std::uint16_t v = base; v < base + 8; ++v)
                tbl[v] = d;
        }

        for (const auto& b : kBosses) {
            ActorDef d;
            d.kind = ActorKind::kBoss;
            d.sprite = b.sprite;
            d.killable = true;
            d.enemy = b.type;
            d.death = b.death;
            d.death_frames = b.death_frames;
            tbl[b.m1] = d;
        }

        for (std::uint16_t m1 = 224; m1 <= 227; ++m1) {
            ActorDef d;
            d.kind = ActorKind::kGhost;
            d.sprite = static_cast<std::uint16_t>(288 + 2 * (m1 - 224));
            d.sprite_frames = 2;
            d.ghost_loop = true;
            tbl[m1] = d;
        }

        // Values present in the shipped data but unhandled by the reference
        // (see the header comment): inert, kind kUnknown. The kNone guard
        // keeps already-classified values (bosses 196/197 sit inside the
        // 180-213 hard band).
        auto mark_unknown = [&tbl](int lo, int hi) {
            for (int v = lo; v <= hi; ++v)
                if (tbl[static_cast<std::size_t>(v)].kind == ActorKind::kNone)
                    tbl[static_cast<std::size_t>(v)].kind = ActorKind::kUnknown;
        };
        mark_unknown(71, 74);    // SoD static objects (XWolf)
        mark_unknown(90, 97);    // undocumented in every public spec
        mark_unknown(99, 99);    // "
        mark_unknown(106, 107);  // SoD enemies (no reference classes)
        mark_unknown(125, 125);  // SoD Trans
        mark_unknown(142, 143);  // SoD Uber/Will
        mark_unknown(161, 161);  // SoD Death
        mark_unknown(180, 213);  // hard-difficulty regulars (not spawned)
        mark_unknown(252, 259);  // hard-difficulty mutants (not spawned)
        return tbl;
    }();
    return t;
}

} // namespace

const ActorDef& classify_actor(std::uint16_t m1) {
    static const ActorDef none{};
    if (m1 >= table().size())
        return none;
    return table()[m1];
}

std::uint8_t actor_direction(std::uint16_t m1) {
    for (const auto& [base, type] : kEnemyBands) {
        if (base <= m1 && m1 < base + 8) {
            if (type == EnemyType::kZombie && base == 216)
                // reference quirk: (m1 - 116) % 4 for the 216-223 band
                return static_cast<std::uint8_t>((m1 - 116) % 4);
            return static_cast<std::uint8_t>((m1 - base) % 4);
        }
    }
    return 0;
}

bool actor_is_spawnable_enemy(std::uint16_t m1) {
    const auto& d = classify_actor(m1);
    return d.kind == ActorKind::kEnemy || d.kind == ActorKind::kBoss;
}

// ------------------------------------------------------------------ 1992

// Starting hit points (idsrc id_WL_ACT2.C starthitpoints, rows =
// difficulty gd_recruit/gd_medium/gd_hard). Rows verified against the
// 1992 id source; our EnemyType order differs from the 1992 obclass
// order, hence the switch.
int enemy_hitpoints(EnemyType t, Difficulty d) {
    struct Row { int r, n, h; };  // recruit / normal(medium) / hard
    const Row rows[12] = {
        //          recruit  normal  hard
        {25,    25,    50},   // kGuard
        {50,    50,   100},   // kOfficer
        {100,  100,   200},   // kSS
        {1,      1,     1},   // kDog
        {45,    55,    55},   // kZombie
        {200,  300,   400},   // kFakeHitler
        {800,  950,  1050},   // kHitler
        {850,  950,  1050},   // kFettgesicht (1992 fatobj)
        {850,  950,  1550},   // kSchabbs
        {850,  950,  1050},   // kGretel
        {850,  950,  1050},   // kHans (1992 bossobj)
        {850,  950,  1050},   // kOtto (1992 giftobj)
    };
    const int i = static_cast<int>(t);
    if (i < 0 || i >= 12)
        return 0;
    switch (d) {
        case Difficulty::kRecruit: return rows[i].r;
        case Difficulty::kHard: return rows[i].h;
        default: return rows[i].n;
    }
}

// Points on kill (idsrc id_WL_STATE.C KillActor GivePoints).
int enemy_kill_points(EnemyType t) {
    switch (t) {
        case EnemyType::kGuard: return 100;
        case EnemyType::kOfficer: return 400;
        case EnemyType::kSS: return 500;
        case EnemyType::kDog: return 200;
        case EnemyType::kZombie: return 700;
        case EnemyType::kFakeHitler: return 2000;
        default: return 5000;  // all bosses
    }
}

// Item dropped on kill (idsrc id_WL_STATE.C KillActor PlaceItemType).
// Note the 1992 obclass names: kHans is the 1992 bossobj (m1 214, the
// level 8-10 boss — drops the key), kOtto is giftobj (m1 215 — no drop),
// kFettgesicht is fatobj (m1 179 — no drop).
Bonus enemy_drop(EnemyType t, int bestweapon) {
    switch (t) {
        case EnemyType::kGuard:
        case EnemyType::kOfficer:
        case EnemyType::kZombie:
            return Bonus::kClip2;  // +4 ammo (clip sprite)
        case EnemyType::kSS:
            return bestweapon < kWpMachinegun ? Bonus::kMachinegun
                                              : Bonus::kClip2;
        case EnemyType::kHans:   // 1992 bossobj
        case EnemyType::kGretel:
            return Bonus::kKey1;
        default:
            return Bonus::kNone;
    }
}

// 1992 die1 state tictime (idsrc id_WL_ACT2.C statetype defs): the
// death scream is the die1 state's EXIT action, so it fires this many
// ticks after the kill (DoActor: ticcount -= tics until <= 0).
int enemy_scream_ticks(EnemyType t) {
    switch (t) {
        case EnemyType::kGuard: return 15;
        case EnemyType::kOfficer: return 11;
        case EnemyType::kZombie: return 7;
        case EnemyType::kSS: return 15;
        case EnemyType::kDog: return 15;
        case EnemyType::kHans:   // s_bossdie1
        case EnemyType::kGretel: // s_greteldie1
            return 15;
        case EnemyType::kOtto:   // s_giftdie1
        case EnemyType::kFettgesicht:  // s_fatdie1
        case EnemyType::kHitler:       // s_hitlerdie1
            return 1;
        case EnemyType::kSchabbs:      // s_schabbdie1
        case EnemyType::kFakeHitler:   // s_fakedie1
            return 10;
        default:
            return 0;
    }
}

// Death scream (idsrc id_WL_ACT2.C A_DeathScream, base non-SPEAR).
// `guard_rnd` indexes the guard's 8-scream table {DS1,DS2,DS3,DS4,DS5,
// DS7,DS8,DS9} (no DS6). The easter-egg draw (mapon 9 / SoD 18-19:
// 75 for the five regular classes) is handled by the caller, which
// performs the draws in 1992 call order.
int enemy_death_sound(EnemyType t, int guard_rnd) {
    switch (t) {
        case EnemyType::kGuard: {
            static const int snds[8] = {
                kDeathScream1,  // 29
                kDeathScream2,  // 22
                kDeathScream3,  // 25
                kDeathScream4,  // 73
                kDeathScream5,  // 74
                kDeathScream7,  // 76
                kDeathScream8,  // 77
                kDeathScream9   // 78
            };
            return snds[guard_rnd % 8];
        }
        case EnemyType::kOfficer: return kNeinSoVas;    // 67
        case EnemyType::kSS: return kLeben;             // 56
        case EnemyType::kDog: return kDogDeath;         // 10
        case EnemyType::kZombie: return kAhhhg;         // 52
        case EnemyType::kHans: return kMutti;           // 50 (local)
        case EnemyType::kSchabbs: return kMeingott;    // 63 (local)
        case EnemyType::kFakeHitler: return kHitlerha;  // 65 (local)
        case EnemyType::kHitler: return kEva;           // 54 (local; the
                                                        // 1992 realHitler
                                                        // says EVA — 57
                                                        // SCHEIST is the
                                                        // MECHA's line)
        case EnemyType::kGretel: return kMein;          // 83 (local)
        case EnemyType::kOtto: return kDonner;          // 79 (local)
        case EnemyType::kFettgesicht: return kRose;     // 84 (local)
        default: return 0;
    }
}

} // namespace w3d::game
