// w3d/game/sndnames.hpp — the 1992 soundname enum and the digitized map.
//
// The 1992 engine has one soundname table (AUDIOWL6.H, NUMSOUNDS = 87) used
// by SD_PlaySound. Each sound exists in up to two data forms:
//   * digitized — a VSWAP sound chunk (8-bit mono @ 7042 Hz), addressed by
//     the "digi index" in the 1992 wolfdigimap (idsrc/WL_MAIN.C);
//   * FM — an OPL2 effect in AUDIOT region 87..173, chunk = 87 + soundname
//     (the ADLIB region of the 1992 layout, preserved by the GOG files).
// SD_PlaySound plays the digitized form when one exists, else the FM form.
//
// The digimap below is the registered (non-SPEAR) WL6 branch of the 1992
// wolfdigimap verbatim. -1 = no digitized form (FM only).
#pragma once

#include <cstddef>

namespace w3d::game {

// 1992 soundnames (AUDIOWL6.H), 0-based.
enum SndName : int {
    kHitWall = 0,
    kSelectWpn = 1,
    kSelectItem = 2,
    kHeartBeat = 3,
    kMoveGun2 = 4,
    kMoveGun1 = 5,
    kNoWay = 6,
    kNaziHitPlayer = 7,
    kSchabbThrow = 8,
    kPlayerDeath = 9,
    kDogDeath = 10,
    kAtkGatling = 11,
    kGetKey = 12,
    kNoItem = 13,
    kWalk1 = 14,
    kWalk2 = 15,
    kTakeDamage = 16,
    kGameOver = 17,
    kOpenDoor = 18,
    kCloseDoor = 19,
    kDoNothing = 20,
    kHalt = 21,
    kDeathScream2 = 22,
    kAtkKnife = 23,
    kAtkPistol = 24,
    kDeathScream3 = 25,
    kAtkMachineGun = 26,
    kHitEnemy = 27,
    kShootDoor = 28,
    kDeathScream1 = 29,
    kGetMachine = 30,
    kGetAmmo = 31,
    kShoot = 32,
    kHealth1 = 33,
    kHealth2 = 34,
    kBonus1 = 35,
    kBonus2 = 36,
    kBonus3 = 37,
    kGetGatling = 38,
    kEscPressed = 39,
    kLevelDone = 40,
    kDogBark = 41,
    kEndBonus1 = 42,
    kEndBonus2 = 43,
    kBonus1Up = 44,
    kBonus4 = 45,
    kPushWall = 46,
    kNoBonus = 47,
    kPercent100 = 48,
    kBossActive = 49,
    kMutti = 50,
    kSchutzad = 51,
    kAhhhg = 52,
    kDie = 53,
    kEva = 54,
    kGutentag = 55,
    kLeben = 56,
    kScheist = 57,
    kNaziFire = 58,
    kBossFire = 59,
    kSsFire = 60,
    kSlurpie = 61,
    kTotHund = 62,
    kMeingott = 63,
    kSchabbshah = 64,
    kHitlerha = 65,
    kSpion = 66,
    kNeinSoVas = 67,
    kDogAttack = 68,
    kFlamethrower = 69,
    kMechStep = 70,
    kGoo = 71,
    kYeah = 72,
    kDeathScream4 = 73,
    kDeathScream5 = 74,
    kDeathScream6 = 75,
    kDeathScream7 = 76,
    kDeathScream8 = 77,
    kDeathScream9 = 78,
    kDonner = 79,
    kEine = 80,
    kErlauben = 81,
    kKein = 82,
    kMein = 83,
    kRose = 84,
    kMissileFire = 85,
    kLastSound = 86,
};
inline constexpr int kNumSounds = 87;

// Display names for the enum (debug output, the play-all-SFX tool, logs);
// index 86 (kLastSound, the sentinel) has no sound and returns "".
[[nodiscard]] inline const char* snd_name(int i) {
    static constexpr const char* kNames[] = {
        "HitWall",    "SelectWpn",  "SelectItem", "HeartBeat",
        "MoveGun2",   "MoveGun1",   "NoWay",      "NaziHitPlayer",
        "SchabbThrow", "PlayerDeath", "DogDeath",  "AtkGatling",
        "GetKey",     "NoItem",     "Walk1",      "Walk2",
        "TakeDamage", "GameOver",   "OpenDoor",   "CloseDoor",
        "DoNothing",  "Halt",       "DeathScream2", "AtkKnife",
        "AtkPistol",  "DeathScream3", "AtkMachineGun", "HitEnemy",
        "ShootDoor",  "DeathScream1", "GetMachine", "GetAmmo",
        "Shoot",      "Health1",    "Health2",    "Bonus1",
        "Bonus2",     "Bonus3",     "GetGatling", "EscPressed",
        "LevelDone",  "DogBark",    "EndBonus1",  "EndBonus2",
        "Bonus1Up",   "Bonus4",     "PushWall",   "NoBonus",
        "Percent100", "BossActive", "Mutti",      "Schutzad",
        "Ahhhg",      "Die",        "Eva",        "Gutentag",
        "Leben",      "Scheist",    "NaziFire",   "BossFire",
        "SsFire",     "Slurpie",    "TotHund",    "Meingott",
        "Schabbshah", "Hitlerha",   "Spion",      "NeinSoVas",
        "DogAttack",  "Flamethrower", "MechStep", "Goo",
        "Yeah",       "DeathScream4", "DeathScream5", "DeathScream6",
        "DeathScream7", "DeathScream8", "DeathScream9", "Donner",
        "Eine",       "Erlauben",   "Kein",       "Mein",
        "Rose",       "MissileFire"};
    if (i < 0 || i >= static_cast<int>(sizeof(kNames) / sizeof(kNames[0])))
        return "";
    return kNames[i];
}

// wolfdigimap (registered WL6): soundname -> VSWAP digi index, -1 = FM only.
inline constexpr int kDigiMap[kNumSounds] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,   // 0..9
    16, 6, -1, -1, -1, -1, 14, -1, 3, 2,      // 10..19
    -1, 0, 13, -1, 5, 13, 4, -1, -1, 12,     // 20..29
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,   // 30..39
    30, 1, -1, -1, -1, -1, 15, -1, -1, -1,   // 40..49
    9, 7, 17, 18, 19, 8, 20, 33, 21, 10,     // 50..59
    11, 22, 23, 24, 25, 26, 27, 28, 29, -1, // 60..69
    31, -1, 32, 34, 35, 39, 40, 41, 42, 36, // 70..79
    37, 38, 43, 44, 45, -1, -1,             // 80..86
};

// wolfdigimap (SPEAR / SoD branch): the SoD digi bank reorders the slots
// from index 8 on; SOD-only sounds (spear, boss taunts) have no base
// soundname and are not addressable here.
inline constexpr int kDigiMapSod[kNumSounds] = {
    -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,   // 0..9
    14, 6, -1, -1, -1, -1, 12, -1, 3, 2,      // 10..19
    -1, 0, 11, -1, 5, 23, 4, -1, -1, 10,     // 20..29
    -1, -1, -1, -1, -1, -1, -1, -1, 38, -1,  // 30..39
    22, 1, -1, -1, -1, -1, 13, -1, -1, -1,   // 40..49
    -1, 7, 15, -1, -1, -1, 16, -1, 17, 8,   // 50..59
    9, 18, -1, -1, -1, -1, 19, 20, 21, -1,  // 60..69
    -1, -1, -1, 23, 24, 25, 26, 27, 28, -1, // 70..79
    -1, -1, -1, -1, -1, -1, -1,             // 80..86
};

[[nodiscard]] constexpr int digi_index(int snd) noexcept {
    if (snd < 0 || snd >= kNumSounds)
        return -1;
    return kDigiMap[snd];
}

[[nodiscard]] constexpr int digi_index_sod(int snd) noexcept {
    if (snd < 0 || snd >= kNumSounds)
        return -1;
    return kDigiMapSod[snd];
}

}  // namespace w3d::game
