// src/main.cpp — Phase 3 application entry point (M3).
//
// Runs the headless simulation (1992 integer-angle movement model) at the
// original engine rate (~70 ticks/s; one sim tick = one original frame
// with tics = 1) and renders each frame with the Vulkan raycaster
// (frame.cpp + the compute passes). Input comes from the 1992 keymap
// (arrows = move/turn, q/d = strafe, Ctrl = run, held; f shoot, space
// activate) plus relative mouse turning, or, for deterministic runs,
// from an input script:
//
//   --script FILE   text lines:
//     - "START END KEY ...": movement keys (ArrowUp ArrowDown ArrowLeft
//       ArrowRight z s q d Ctrl) held on ticks START..END-1;
//     - "START shoot" / "START activate": one-shot event on tick START;
//     - "START END shoot" (WS7a): the trigger is HELD on START..END-1
//       (1992 bt_attack hold: MG/chaingun auto-fire) plus the down edge
//       at START;
//     - "START select W" (WS7a, W = 1..4): weapon select on tick START;
//     - lines starting with '#' are comments.
//
// Without a script the window accepts live keyboard + mouse input: left-
// click captures the mouse for turning (while captured, left click fires,
// as in the original), Esc or closing the window quits; a per-second fps
// line goes to stdout.
//
// Data:
//   --data-dir PATH  default: the Steam Wolfenstein 3D base directory
//   --sod            use the Shattered Oaths files (m1 subdirectory)
//   --level N        level index (base 0..59, SoD 0..20)
//   --frames N       render N frames then exit
//   --screenshot PATH  save the last frame (of N) as a BMP
//   --one-frame      hidden window, one frame (requires --screenshot)
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "app/menu.hpp"
#include "app/repeat.hpp"
#include "app/scene.hpp"
#include "game/input.hpp"
#include "game/level.hpp"
#include "game/sim.hpp"
#include "game/sndnames.hpp"
#include "render/frame.hpp"
#include "render/renderer.hpp"
#include "render/window.hpp"
#include "util/bmp.hpp"
#include "util/png.hpp"
#include "w3d/error.hpp"
#include "w3d/maps.hpp"
#include "w3d/vga.hpp"
#include "w3d/vswap.hpp"
#include "app/audio_device.hpp"
#include "audio/mixer.hpp"
#include "w3d/audio.hpp"
#include "w3d/imf.hpp"

namespace {

using w3d::game::kBwd;
using w3d::game::kFwd;
using w3d::game::kLeft;
using w3d::game::kRight;
using w3d::game::kRun;
using w3d::game::kStrafeL;
using w3d::game::kStrafeR;
using w3d::game::LiveInput;

// WS9 inc 3: map the persisted bindings overrides onto the input layer's
// eight gameplay actions (pause/screenshot/fullscreen stay app-level).
static w3d::game::KeyOverrides overrides_from(const w3d::app::Config& c) {
    w3d::game::KeyOverrides o;
    o.forward = c.controls.bindings.forward;
    o.back = c.controls.bindings.back;
    o.turn_left = c.controls.bindings.turn_left;
    o.turn_right = c.controls.bindings.turn_right;
    o.strafe_left = c.controls.bindings.strafe_left;
    o.strafe_right = c.controls.bindings.strafe_right;
    o.fire = c.controls.bindings.fire;
    o.activate = c.controls.bindings.activate;
    return o;
}
using w3d::game::SimInput;
using w3d::game::Simulation;
using w3d::render::Frame;
using w3d::render::Flash;
using w3d::render::Renderer;
using w3d::render::Window;

// WS3: F11 mode changes are logged to the console (user feedback).
const char* fullscreen_mode_name(w3d::render::FullscreenMode m) {
    switch (m) {
        case w3d::render::FullscreenMode::Windowed:
            return "windowed";
        case w3d::render::FullscreenMode::Borderless:
            return "borderless";
        case w3d::render::FullscreenMode::Exclusive:
            return "exclusive";
    }
    return "?";
}

// ---- WS7: 1992 sound routing (sim event -> SFX voice) ----
// The sim emits Event::SfxSound carrying a 1992 soundname (game/sndnames.
// hpp). Resolution mirrors the 1992 SD_PlaySound: the digitized form wins
// when the wolfdigimap has one (a VSWAP digi chunk, 7042 Hz); otherwise the
// FM effect from AUDIOT's ADLIB region (chunk 87 + soundname) is played.
// Until the sim switches over, the WS5 event types bridge to soundnames:
// SfxWeapon = ATKPISTOLSND, SfxDoor = OPENDOORSND, SfxPickup = SLURPIESND,
// SfxEnemyDie = AHHHGSND, SfxLevelExit = LEVELDONESND, SfxPushwall = HALTSND.
struct SfxResolver {
    const w3d::AudioBank* bank = nullptr;
    const w3d::Vswap* vswap = nullptr;
    bool sod = false;

    [[nodiscard]] std::optional<w3d::app::SfxPlay> resolve(int snd) const {
        if (snd < 0 || snd >= w3d::game::kNumSounds)
            return std::nullopt;
        const int d =
            sod ? w3d::game::digi_index_sod(snd) : w3d::game::digi_index(snd);
        if (d >= 0 && vswap && d < static_cast<int>(vswap->digi.size())) {
            w3d::app::SfxPlay sp;
            sp.bankIndex = d;
            sp.isDigi = true;
            return sp;
        }
        if (bank) {
            const auto chunk =
                87u + static_cast<std::size_t>(snd);  // ADLIB region
            if (chunk < bank->fm.size() && bank->fm[chunk]) {
                w3d::app::SfxPlay sp;
                sp.bankIndex = static_cast<int>(chunk);
                sp.isFm = true;
                return sp;
            }
        }
        return std::nullopt;
    }
};

// The WS5 event types (retired by the WS7a sim) bridged to 1992 soundnames.
inline int legacy_event_snd(w3d::game::Simulation::Event::Type t) {
    using T = w3d::game::Simulation::Event::Type;
    switch (t) {
        case T::SfxWeapon:
            return w3d::game::kAtkPistol;
        case T::SfxDoor:
            return w3d::game::kOpenDoor;
        case T::SfxPickup:
            return w3d::game::kSlurpie;
        case T::SfxEnemyDie:
            return w3d::game::kAhhhg;
        case T::SfxLevelExit:
            return w3d::game::kLevelDone;
        case T::SfxPushwall:
            return w3d::game::kHalt;
        default:
            return -1;
    }
}

// ---- WS5: level -> music track index ----
// Base game: 27 tracks; SOD: 24 tracks. Mapping is level -> track index,
// clamped to the track count. Values from the original game's music table;
// verify by ear.
static const int kMusicMapBase[] = {
    0,1,2,2,3,4,5,6,7,8,9,10,11,2,3,4,  // E1M1..E1M16
    5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20, // E2M1..E2M16
    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15, // E3M1..E3M16
    0,1,2,3,4,5,6,7,8,9,10,11, // E4M1..E4M12
};
static const int kMusicMapSod[] = {
    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20, // SOD levels
};

inline int music_for_level(int level, bool sod, int track_count) {
    const auto& map = sod ? kMusicMapSod : kMusicMapBase;
    const std::size_t n = sizeof(map) / sizeof(map[0]);
    if (level < 0 || level >= static_cast<int>(n))
        return level % track_count;
    return map[level] % track_count;
}

// ---- WS7: sim events -> mixer voices ----
// Resolves each event's 1992 soundname (digi bank first, FM fallback —
// see SfxResolver) and pans/attenuates it relative to the player.
inline void play_sim_events(w3d::app::AudioDevice& dev,
                            const w3d::AudioBank& bank,
                            const w3d::Vswap& vswap,
                            const w3d::game::Simulation& sim, bool sod,
                            SDL_Gamepad* pad = nullptr) {
    using Event = w3d::game::Simulation::Event;
    constexpr double kMaxDist = 1000.0;  // cells at which the gain reaches 0
    constexpr double kNearDist = 0.5;    // closer than this: no panning
    SfxResolver resolver;
    resolver.bank = &bank;
    resolver.vswap = &vswap;
    resolver.sod = sod;
    const double facing = std::atan2(sim.dy(), sim.dx());
    for (const Event& sev : sim.events()) {
        // WS6: rumble on the connected pad (damage only).
        if (sev.type == Event::Rumble) {
            if (pad)
                SDL_RumbleGamepad(
                    pad,
                    static_cast<std::uint16_t>(
                        0x8000u *
                        static_cast<unsigned>(sev.rumbleStrength)),
                    0xC000u,
                    sev.rumbleMs > 0
                        ? static_cast<std::uint32_t>(sev.rumbleMs)
                        : 100u);
            continue;
        }
        if (sev.type == Event::None)
            continue;
        const int snd = (sev.type == Event::SfxSound)
            ? sev.sfxIndex
            : legacy_event_snd(sev.type);
        if (snd < 0)
            continue;
        const auto sp_opt = resolver.resolve(snd);
        if (!sp_opt)
            continue;
        w3d::app::SfxPlay sp = *sp_opt;
        w3d::audio::Mixer::position(sev.wx, sev.wy, sim.x(), sim.y(), facing,
                                    kMaxDist, sp.pan, sp.gain);
        // A sound at the player's own position has no direction.
        if (std::hypot(sev.wx - sim.x(), sev.wy - sim.y()) < kNearDist)
            sp.pan = 0.0f;
        dev.playSfx(sp);
    }
}

// ---- WS7b: the status-bar message line (plan-approved) ----
// The 1992 base game has no in-game text; the Spear-era message line is a
// documented plan deviation (pickups, locked doors, out-of-ammo). The text
// holds for kHudMsgFrames frames (~2 s at the engine rate).
struct HudMsg {
    char text[48] = "";
    int frames_left = 0;
};
constexpr int kHudMsgFrames = 140;

inline void update_hud_msg(HudMsg& m, const w3d::game::Simulation& sim) {
    using Event = w3d::game::Simulation::Event;
    for (const Event& e : sim.events())
        if (e.type == Event::Message && !e.text.empty()) {
            std::snprintf(m.text, sizeof(m.text), "%s", e.text.c_str());
            m.frames_left = kHudMsgFrames;
        }
    if (m.frames_left > 0 && --m.frames_left == 0)
        m.text[0] = '\0';
}

struct Args {
    std::filesystem::path data_dir =
        std::filesystem::path("C:/Program Files (x86)/Steam/steamapps/common/") /
        "Wolfenstein 3D" / "base";
    bool sod = false;
    int level = 0;
    std::string screenshot;
    std::string script;
    uint32_t frames = 0;  // 0 = run until closed
    bool one_frame = false;
    bool no_fog = false;
    bool pose = false;
    // Scene mode (WS2): start in a given scene and capture the first menu
    // frame (hidden window, one frame) — test hooks for the menu pass.
    std::string scene_start;
    std::string menu_shot;
    uint32_t res_scale = 1;  // internal render scale 1..4 (WS3)
    bool res_scale_given = false;  // WS4: CLI override flag tracking
    std::string dump_atlas;  // WS3 debug: dump GPU buffers after the shot
    std::string win_size;    // WS3: initial window "WxH" (default 640x400)
    std::string blit_filter; // WS3: linear | nearest | integer (window blit)
    std::string window_shot; // WS3: save the presented window (bars incl.)
    bool no_hud = false;     // WS7b: skip the status bar (S=1 reference
                             // baseline runs; the JS reference has no bar)
};

Args parse_args(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            a.screenshot = argv[++i];
        } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            a.frames = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (std::strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
            a.level = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--sod") == 0) {
            a.sod = true;
        } else if (std::strcmp(argv[i], "--data-dir") == 0 && i + 1 < argc) {
            a.data_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--script") == 0 && i + 1 < argc) {
            a.script = argv[++i];
        } else if (std::strcmp(argv[i], "--one-frame") == 0) {
            a.one_frame = true;
        } else if (std::strcmp(argv[i], "--no-fog") == 0) {
            a.no_fog = true;
        } else if (std::strcmp(argv[i], "--pose") == 0) {
            a.pose = true;
        } else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc) {
            a.scene_start = argv[++i];
        } else if (std::strcmp(argv[i], "--menu-shot") == 0 && i + 1 < argc) {
            a.menu_shot = argv[++i];
        } else if (std::strcmp(argv[i], "--res-scale") == 0 && i + 1 < argc) {
            a.res_scale = static_cast<uint32_t>(std::stoul(argv[++i]));
            a.res_scale_given = true;
        } else if (std::strcmp(argv[i], "--dump-atlas") == 0 && i + 1 < argc) {
            a.dump_atlas = argv[++i];
        } else if (std::strcmp(argv[i], "--win") == 0 && i + 1 < argc) {
            a.win_size = argv[++i];
        } else if (std::strcmp(argv[i], "--blit-filter") == 0 && i + 1 < argc) {
            a.blit_filter = argv[++i];
        } else if (std::strcmp(argv[i], "--window-shot") == 0 && i + 1 < argc) {
            a.window_shot = argv[++i];
        } else if (std::strcmp(argv[i], "--no-hud") == 0) {
            a.no_hud = true;
        } else {
            std::fprintf(stderr,
                         "usage: w3d_app [--level N] [--sod] "
                         "[--data-dir PATH] [--script FILE] "
                         "[--screenshot PATH] [--frames N] [--one-frame] "
                         "[--scene NAME] [--menu-shot PATH] "
                         "[--res-scale N] [--win WxH] "
                         "[--blit-filter linear|nearest|integer] "
                         "[--window-shot PATH] [--dump-atlas PREFIX] "
                         "[--no-hud]\n");
            std::abort();
        }
    }
    if (a.one_frame && a.screenshot.empty()) {
        std::fprintf(stderr, "w3d: --one-frame requires --screenshot\n");
        std::abort();
    }
    if (!a.blit_filter.empty() && a.blit_filter != "linear" &&
        a.blit_filter != "nearest" && a.blit_filter != "integer") {
        std::fprintf(stderr,
                     "w3d: --blit-filter must be linear|nearest|integer\n");
        std::abort();
    }
    if (a.one_frame)
        a.frames = 1;
    if (!a.menu_shot.empty())
        a.frames = 1;
    return a;
}

// "960x400" -> (960, 400). Empty string -> (640, 400) default.
void parse_win_size(const std::string& s, uint32_t& w, uint32_t& h) {
    w = 640;
    h = 400;
    if (s.empty())
        return;
    const auto x = s.find('x');
    if (x == std::string::npos) {
        std::fprintf(stderr, "w3d: --win expects WxH, got '%s'\n", s.c_str());
        std::abort();
    }
    w = static_cast<uint32_t>(std::stoul(s.substr(0, x)));
    h = static_cast<uint32_t>(std::stoul(s.substr(x + 1)));
    if (w < 1 || h < 1) {
        std::fprintf(stderr, "w3d: --win dimensions must be >= 1\n");
        std::abort();
    }
}

// SDL3 3.4.x reports key names capitalized ("Up", "W"); the scene machine
// matches lower-cased names.
std::string lower_key(const char* k) {
    std::string s = k ? k : "";
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// Deterministic input script (see the file header). Movement keys are held
// ranges; "shoot"/"activate" are one-shot events. WS7a: "START END shoot"
// HOLDS the trigger (bt_attack hold: MG/chaingun auto-fire) over the
// range, and "START select W" (W = 1..4) selects weapon W-1.
struct Script {
    std::vector<bool> shoot{};
    std::vector<bool> activate{};
    std::vector<bool> shoot_hold{};  // WS7a: trigger held (auto-fire)
    std::vector<int> select{};  // WS7a: -1 = none; 0..3 = weapon
    std::vector<std::uint8_t> held{};  // bitmask of held movement keys
    std::size_t ticks = 0;

    // 1992 keymap (mirrors the live keymap in input.cpp): arrows turn,
    // z/s move, d turns right, q/e strafe; Ctrl run.
    static std::uint8_t key_mask(const std::string& k) {
        if (k == "ArrowUp" || k == "z")
            return kFwd;
        if (k == "ArrowDown" || k == "s")
            return kBwd;
        if (k == "ArrowLeft")
            return kLeft;
        if (k == "ArrowRight" || k == "d")
            return kRight;
        if (k == "q")
            return kStrafeL;
        if (k == "e")
            return kStrafeR;
        if (k == "Ctrl" || k == "ctrl" || k == "control")
            return kRun;
        return 0;
    }

    SimInput input_for(std::size_t tick) {
        SimInput in;
        if (tick >= ticks)
            return in;
        const auto h = held[tick];
        in.forward = h & kFwd;
        in.backward = h & kBwd;
        in.turn_left = h & kLeft;
        in.turn_right = h & kRight;
        in.strafe_left = h & kStrafeL;
        in.strafe_right = h & kStrafeR;
        in.run = h & kRun;
        in.shoot = shoot[tick];
        in.activate = activate[tick];
        in.shoot_held = shoot_hold[tick];  // WS7a
        in.selectweapon = select[tick];  // WS7a
        return in;
    }

    bool parse(const std::string& path, std::size_t ticks_) {
        std::ifstream f(path);
        if (!f) {
            std::fprintf(stderr, "w3d: cannot open script %s\n",
                         path.c_str());
            return false;
        }
        ticks = ticks_;
        shoot.assign(ticks, false);
        activate.assign(ticks, false);
        shoot_hold.assign(ticks, false);
        select.assign(ticks, -1);
        held.assign(ticks, 0);
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line[0] == '#')
                continue;  // comment
            std::istringstream is(line);
            std::string tok;
            if (!(is >> tok))
                continue;
            const long start = std::stol(tok);
            if (start < 0 || start >= static_cast<long>(ticks)) {
                std::fprintf(stderr, "w3d: script tick out of range: %ld\n",
                             start);
                return false;
            }
            // Second token: event name or range end.
            std::string second;
            is >> second;
            // "START END shoot" (the documented form): a numeric second
            // token followed by the shoot keyword holds the trigger over
            // START..END-1 with a down edge at START.
            {
                std::string third;
                bool second_numeric = !second.empty();
                for (char c : second)
                    if (c < '0' || c > '9')
                        second_numeric = false;
                if (second_numeric && (is >> third) && third == "shoot") {
                    long end = std::stol(second);
                    if (end > static_cast<long>(ticks))
                        end = static_cast<long>(ticks);
                    shoot[static_cast<std::size_t>(start)] = true;
                    for (long t = start; t < end; ++t)
                        shoot_hold[static_cast<std::size_t>(t)] = true;
                    continue;
                }
            }
            if (second == "shoot") {
                shoot[static_cast<std::size_t>(start)] = true;
                // WS7a: "START END shoot" — a third token (the range end)
                // makes the trigger HELD over START..END-1 (the 1992
                // bt_attack hold: MG/chaingun auto-fire).
                std::string third;
                if (is >> third) {
                    bool numeric = !third.empty();
                    for (char c : third)
                        if (c < '0' || c > '9')
                            numeric = false;
                    if (numeric) {
                        long end = std::stol(third);
                        if (end > static_cast<long>(ticks))
                            end = static_cast<long>(ticks);
                        for (long t = start; t < end; ++t)
                            shoot_hold[static_cast<std::size_t>(t)] = true;
                    }
                }
                continue;
            }
            if (second == "activate") {
                activate[static_cast<std::size_t>(start)] = true;
                continue;
            }
            // WS7a: "START select W" (W = 1..4) -> weapon W-1.
            if (second == "select") {
                std::string w;
                if (is >> w && w.size() == 1 && w[0] >= '1' && w[0] <= '4')
                    select[static_cast<std::size_t>(start)] = w[0] - '1';
                continue;
            }
            // START END KEY...: movement keys held on START..END-1.
            long end = start + 1;
            bool numeric = !second.empty();
            for (char c : second)
                if (c < '0' || c > '9')
                    numeric = false;
            if (numeric)
                end = std::stol(second);
            if (end <= start)
                continue;
            if (end > static_cast<long>(ticks))
                end = static_cast<long>(ticks);
            std::uint8_t mask = 0;
            std::string key;
            while (is >> key)
                mask |= key_mask(key);
            if (!mask)
                continue;
            for (long t = start; t < end; ++t)
                held[static_cast<std::size_t>(t)] |= mask;
        }
        return true;
    }
};

}  // namespace

int main(int argc, char** argv) {
    const Args args = parse_args(argc, argv);

    // ---- Game data
    const auto base_dir = args.sod ? args.data_dir / "m1" : args.data_dir;
    const auto maps_res = w3d::GameMaps::load(
        base_dir / (args.sod ? "GAMEMAPS.SOD" : "GAMEMAPS.WL6"),
        base_dir / (args.sod ? "MAPHEAD.SOD" : "MAPHEAD.WL6"));
    if (!maps_res.has_value()) {
        std::fprintf(stderr, "w3d: %s\n", maps_res.error().message.c_str());
        return 1;
    }
    const auto& maps = maps_res.value();
    if (args.level < 0 || args.level >= static_cast<int>(maps.maps.size())) {
        std::fprintf(stderr, "w3d: level %d out of range (0..%zu)\n",
                     args.level, maps.maps.size() - 1);
        return 1;
    }
    const auto vswap_res =
        w3d::Vswap::load(base_dir / (args.sod ? "VSWAP.SOD" : "VSWAP.WL6"));
    if (!vswap_res.has_value()) {
        std::fprintf(stderr, "w3d: %s\n",
                     vswap_res.error().message.c_str());
        return 1;
    }
    const auto& vswap = vswap_res.value();
    // WS7b: the VGAGRAPH holds the status-bar art + fonts (identical pic
    // table in base and SOD). Optional: a missing file degrades to no bar
    // with a warning, never a hard failure.
    std::optional<w3d::VgaGraph> vga;
    {
        const auto vga_res = w3d::VgaGraph::load(
            base_dir / "VGAHEAD.WL6", base_dir / "VGAGRAPH.WL6",
            base_dir / "VGADICT.WL6");
        if (vga_res) {
            vga.emplace(std::move(*vga_res));
        } else {
            std::fprintf(stderr,
                         "w3d: VGAGRAPH load failed: %s (status bar off)\n",
                         vga_res.error().message.c_str());
        }
    }

    // Deterministic run?
    Script script;
    const bool scripted = !args.script.empty();
    if (scripted) {
        const std::size_t ticks =
            args.frames ? args.frames : static_cast<std::size_t>(1);
        if (!script.parse(args.script, ticks))
            return 1;
    }

    // Legacy (deterministic harness) mode: fixed level, direct sim — the
    // Phase 3/4 pipeline, untouched. Scene mode (WS2 default): the scene
    // machine picks the level; the sim is created on Game-scene entry.
    const bool legacy = !args.script.empty() || !args.screenshot.empty();
    std::optional<w3d::game::Level> opt_level;
    if (legacy) {
        auto level = w3d::game::Level::from_map(
            maps.maps[static_cast<std::size_t>(args.level)]);
        if (!level.has_start) {
            std::fprintf(stderr, "w3d: level %d has no player start\n",
                         args.level);
            return 1;
        }
        opt_level.emplace(std::move(level));
    }

    // ---- Config (WS4): load once, CLI flags override for this run.
    // Flags NEVER write the file (the scripted harness stays
    // deterministic); the scene loop saves on change / on clean exit.
    const auto cfg_path = w3d::app::default_config_path();
    const auto load_res = w3d::app::load_config(cfg_path);
    w3d::app::Config cfg = load_res.cfg;
    if (!load_res.file_valid)
        std::fprintf(stderr, "w3d: %s\n", load_res.note.c_str());
    {
        w3d::app::CliOverrides cli;
        if (args.res_scale_given) {
            cli.has_res_scale = true;
            cli.res_scale = static_cast<int>(args.res_scale);
        }
        if (!args.blit_filter.empty()) {
            cli.has_scale_filter = true;
            cli.scale_filter = w3d::app::cfgname::scale_filter(
                args.blit_filter);
        }
        if (args.no_fog) {
            cli.has_fog = true;
            cli.fog = false;
        }
        w3d::app::apply_cli_overrides(cfg, cli);
    }
    // Interactive = the user drives the menus (not a harness run). Only
    // interactive scene-mode runs ever write the config file.
    const bool interactive =
        args.frames == 0 && args.scene_start.empty() &&
        args.menu_shot.empty() && args.script.empty();

    // ---- WS5: audio bank + output device ----
    const auto audiohed_path = args.sod
        ? base_dir / "AUDIOHED.SOD"
        : base_dir / "AUDIOHED.WL6";
    const auto audiot_path = args.sod
        ? base_dir / "AUDIOT.SOD"
        : base_dir / "AUDIOT.WL6";
    auto bank_res = w3d::AudioBank::load(audiohed_path, audiot_path);
    if (!bank_res) {
        std::fprintf(stderr, "w3d: audio bank load failed: %s\n",
                     bank_res.error().message.c_str());
        return 1;
    }
    const auto& bank = *bank_res;
    std::unique_ptr<w3d::app::AudioDevice> audio_dev =
        std::make_unique<w3d::app::AudioDevice>(cfg.audio.device_id);
    audio_dev->setBank(&bank);
    audio_dev->setDigiBank(&vswap);
    audio_dev->setMasterVolume(
        static_cast<float>(cfg.audio.master_volume) / 100.0f);
    audio_dev->setMusicVolume(
        static_cast<float>(cfg.audio.music_volume) / 100.0f);
    audio_dev->setSfxVolume(
        static_cast<float>(cfg.audio.sfx_volume) / 100.0f);
    audio_dev->setMusicOn(cfg.audio.music_on);

    // WS9: menu audio. The 1992 title/pre-game loop runs StartCPMusic
    // (INTROSONG); pick that track by its Muse-tag name (intro/title/theme),
    // falling back to the first track (verify by ear). Menu navigation plays
    // the 1992 MOVEGUN1SND tick so the menus aren't silent.
    int intro_track = -1;
    for (std::size_t i = 0; i < bank.music.size(); ++i) {
        std::string nm = bank.music[i].name;
        for (char& c : nm)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
        if (nm.find("INTRO") != std::string::npos ||
            nm.find("TITLE") != std::string::npos ||
            nm.find("THEME") != std::string::npos) {
            intro_track = static_cast<int>(i);
            break;
        }
    }
    if (intro_track < 0 && !bank.music.empty())
        intro_track = 0;
    SfxResolver menu_res;
    menu_res.bank = &bank;
    menu_res.vswap = &vswap;
    menu_res.sod = args.sod;

    // ---- Window + renderer
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "w3d: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    int rc = 0;
    VkInstance instance = Renderer::create_instance();
    {
        SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE;
        if (args.one_frame || !args.menu_shot.empty())
            flags |= SDL_WINDOW_HIDDEN;
        uint32_t win_w = 0, win_h = 0;
        parse_win_size(args.win_size, win_w, win_h);
        Window window(win_w, win_h, "wolf3d (phase 5)", instance, flags);
        Renderer renderer(window, instance);
        // Video settings: config (with CLI overrides) is the source of
        // truth for this run.
        renderer.set_res_scale(static_cast<uint32_t>(cfg.video.res_scale));
        if (cfg.video.scale_filter == 1)
            renderer.set_blit_filter(w3d::render::BlitFilter::Nearest);
        else if (cfg.video.scale_filter == 2)
            renderer.set_blit_filter(w3d::render::BlitFilter::Integer);
        else
            renderer.set_blit_filter(w3d::render::BlitFilter::Linear);
        if (cfg.video.fullscreen_mode != 0) {
            const auto m = window.set_fullscreen(
                static_cast<w3d::render::FullscreenMode>(
                    cfg.video.fullscreen_mode));
            std::fprintf(stderr, "w3d: display mode: %s\n",
                         fullscreen_mode_name(m));
            // A driver that can't do exclusive reports the degraded mode;
            // the run follows reality.
            cfg.video.fullscreen_mode = static_cast<int>(m);
        }

        // Static atlases from the VSWAP banks.
        {
            std::vector<const std::array<std::uint8_t, 4096>*> walls;
            walls.reserve(vswap.walls.size());
            for (auto& w : vswap.walls)
                walls.push_back(&w);
            std::vector<const std::array<std::uint8_t, 4096>*> sprites;
            sprites.reserve(vswap.sprites.size());
            for (auto& s : vswap.sprites)
                sprites.push_back(&s.idx);
            renderer.load_atlases(walls, sprites);
        }
        // WS7b: the CPU-composited status bar (skipped with --no-hud so the
        // S=1 pixel-diff reference baseline stays valid).
        if (vga && !args.no_hud)
            renderer.load_hud(*vga);

        Flash flash{};
        std::array<Frame::ActorSnap, w3d::render::kMaxSprites> prev_snap{};
        int prev_snap_count = 0;
        // The SOD VSWAP is re-packed: the weapon view frames (byte-identical
        // to the base bank's 416..435) live at 401..420.
        const int weapon_shift = args.sod ? -15 : 0;
        std::array<std::uint32_t, 256> palette{};
        w3d::render::effective_palette(flash, palette);

        Frame frame{};
        HudMsg hud_msg;  // WS7b: the message line (persists across frames)
        LiveInput live;
        uint32_t frame_idx = 0;
        std::uint64_t fps_last = SDL_GetTicks();
        uint32_t fps_frames = 0;
        bool quit = false;
        // WS4: the per-second fps line follows video.show_fps; fog follows
        // gameplay.fog (CLI --no-fog already folded into cfg above). The
        // scene loop may update both (live-apply); the legacy loop reads
        // them.
        bool show_fps = cfg.video.show_fps;
        bool fog_on = cfg.gameplay.fog;
        if (legacy) {
            // WS7a: 1992 run state — difficulty from the config (harness
            // runs honor the saved value like the scene loop), the level
            // index and SoD (map 9 / SoD 18-19 scream easter egg).
            w3d::game::SimContext ctx;
            ctx.difficulty =
                static_cast<w3d::game::Difficulty>(cfg.gameplay.difficulty);
            ctx.map_index = args.level;
            ctx.sod = args.sod;
            Simulation sim(std::move(*opt_level), ctx);
        while (!quit) {
            // SDL events (window close, Esc, live keys, relative mouse).
            bool window_open = true;
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_EVENT_QUIT) {
                    window_open = false;
                } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                    // F11: fullscreen cycle (WS3) — works in every mode.
                    if (ev.key.key == SDLK_F11) {
                        const auto m = window.cycle_fullscreen();
                        std::fprintf(stderr, "w3d: display mode: %s\n",
                                     fullscreen_mode_name(m));
                        break;
                    }
                    if (!scripted) {
                        if (ev.key.key == SDLK_ESCAPE)
                            window_open = false;
                        live.on_key(SDL_GetKeyName(ev.key.key), true);
                    }
                } else if (!scripted && ev.type == SDL_EVENT_KEY_UP) {
                    live.on_key(SDL_GetKeyName(ev.key.key), false);
                } else if (!scripted && ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    // Left click: first click captures the mouse for turning;
                    // while captured, button 1 fires (original behavior).
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (SDL_GetWindowRelativeMouseMode(window.window()))
                            live.shoot();
                        else
                            SDL_SetWindowRelativeMouseMode(window.window(), true);
                    }
                } else if (!scripted && ev.type == SDL_EVENT_MOUSE_MOTION) {
                    live.on_mouse(ev.motion.xrel);
                } else if (!scripted && ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                    // WS7a: releasing the trigger ends the bt_attack hold.
                    if (ev.button.button == SDL_BUTTON_LEFT &&
                        SDL_GetWindowRelativeMouseMode(window.window()))
                        live.release_shoot();
                }
            }
            if (!window_open)
                quit = true;
            if (args.frames != 0 && frame_idx >= args.frames)
                quit = true;

            // One simulation tick + one rendered frame. live.take() already
            // folds in this tick's relative-mouse turn.
            const SimInput in = scripted ? script.input_for(frame_idx)
                                         : live.take();
            sim.tick(in);
            // WS5: consume sim events and map them to mixer voices.
            if (audio_dev)
                play_sim_events(*audio_dev, bank, vswap, sim, args.sod);
            // WS7b: the message line rides on the Message events.
            if (!args.no_hud)
                update_hud_msg(hud_msg, sim);
            // The frame must be built at the renderer's live scale: the
            // config's res_scale (and its Options live-apply) drive the
            // renderer, and args.res_scale is only the CLI seed for the
            // config. Building at a stale scale leaves columns 320..320*S
            // unwritten (default h=0 -> flat ceiling/floor across most of
            // the frame).
            w3d::render::build_frame(frame, sim, prev_snap, prev_snap_count,
                                     sim.weapon(), sim.weaponframe(),
                                     weapon_shift, renderer.res_scale());
            // WS7b: bar enable + message line (app-level state; build_frame
            // leaves these for the app to set).
            frame.hud.enabled = vga.has_value() && !args.no_hud;
            if (hud_msg.frames_left > 0)
                std::snprintf(frame.hud.message.data(),
                              frame.hud.message.size(), "%s", hud_msg.text);
            else
                frame.hud.message[0] = '\0';
            prev_snap = frame.actor_snap;
            prev_snap_count = frame.actor_snap_count;
            w3d::render::update_flash(flash, frame.flash_event);
            w3d::render::effective_palette(flash, palette);

            const bool do_shot = !args.screenshot.empty() &&
                                 args.frames != 0 &&
                                 frame_idx == args.frames - 1;
            // WS3: capture the PRESENTED window (letterbox bars included).
            const bool do_win_shot = !args.window_shot.empty() &&
                                     args.frames != 0 &&
                                     frame_idx == args.frames - 1;
            if (renderer.begin_frame()) {
                renderer.render_frame(frame, palette, do_shot, fog_on,
                                      do_win_shot);
                renderer.present();
                if (do_shot) {
                    std::vector<uint8_t> px;
                    uint32_t iw = 0, ih = 0;
                    renderer.internal_size(iw, ih);
                    if (renderer.readback(px) &&
                        w3d::util::write_bmp(args.screenshot, iw, ih,
                                             px.data())) {
                        std::printf("w3d: saved %s\n",
                                    args.screenshot.c_str());
                    } else {
                        std::fprintf(stderr, "w3d: screenshot failed\n");
                        rc = 1;
                    }
                    if (!args.dump_atlas.empty()) {
                        renderer.dump_atlases(args.dump_atlas);
                        std::printf("w3d: dumped GPU buffers %s.*\n",
                                    args.dump_atlas.c_str());
                    }
                }
                if (do_win_shot) {
                    std::vector<uint8_t> wp;
                    uint32_t sw = 0, sh = 0;
                    renderer.swapchain_size(sw, sh);
                    if (renderer.readback_window(wp) &&
                        w3d::util::write_bmp(args.window_shot, sw, sh,
                                             wp.data())) {
                        std::printf("w3d: saved window %s\n",
                                    args.window_shot.c_str());
                    } else {
                        std::fprintf(stderr, "w3d: window shot failed\n");
                        rc = 1;
                    }
                }
            } else {
                rc = 1;
                quit = true;
            }
            frame_idx++;
            if (show_fps) {
                const std::uint64_t now = SDL_GetTicks();
                if (now - fps_last >= 1000) {
                    std::printf("w3d: %d fps\n",
                                static_cast<int>((frame_idx - fps_frames) *
                                                 1000 / (now - fps_last)));
                    fps_last = now;
                    fps_frames = frame_idx;
                }
            }
            if (!scripted)
                SDL_Delay(14);  // ~70 Hz (1992 engine rate; Windows timer
                                // granularity gives ~64 Hz — documented)
        }
        if (args.pose) {
            std::printf("pose x=%.17g y=%.17g dx=%.17g dy=%.17g ang=%d\n",
                        sim.x(), sim.y(), sim.dx(), sim.dy(), sim.angle());
        }
        } else {
            // ---- Scene mode (WS2): scene machine + full-res menus ----
            w3d::app::SceneState scene = args.scene_start.empty()
                ? w3d::app::SceneState()
                : w3d::app::SceneState::from_name(args.scene_start);
            // WS4: the machine owns the settings the options screen edits.
            scene.set_config(cfg);
            live.set_sensitivity(cfg.controls.mouse_sensitivity);
            live.set_overrides(overrides_from(cfg));
            std::unique_ptr<Simulation> scene_sim;
            int scene_sim_level = -1;
            // WS7a: the 1992 run/player state carried across level rebuilds
            // within one run. A NewGame selection resets it (fresh player).
            w3d::game::SimContext scene_ctx;
            bool scene_new_run = true;
            HudMsg scene_hud_msg;  // WS7b: message line (persists across frames)
            bool in_newgame = false;
            auto ensure_sim = [&]() {
                if (scene_sim && scene_sim_level == scene.level())
                    return;
                const int lvl =
                    std::min(scene.level(),
                             static_cast<int>(maps.maps.size()) - 1);
                if (!scene_new_run && scene_sim) {
                    scene_ctx.run = scene_sim->run();
                    scene_ctx.player = scene_sim->player();
                }
                scene_new_run = false;
                scene_ctx.difficulty = static_cast<w3d::game::Difficulty>(
                    scene.cfg().gameplay.difficulty);
                scene_ctx.map_index = lvl;
                scene_ctx.sod = args.sod;
                scene_sim = std::make_unique<Simulation>(
                    w3d::game::Level::from_map(maps.maps[static_cast<std::size_t>(lvl)]),
                    scene_ctx);
                scene_sim_level = lvl;
                flash = Flash{};
                w3d::render::effective_palette(flash, palette);
                prev_snap = {};
                prev_snap_count = 0;
                scene_hud_msg = {};  // WS7b: no stale message across levels
                // WS5: set the music track for the level (silenced if music_off).
                const int track =
                    music_for_level(lvl, args.sod,
                                    static_cast<int>(bank.music.size()));
                if (track >= 0 && track < static_cast<int>(bank.music.size()))
                    audio_dev->setMusic(&bank.music[track]);
            };
            bool was_in_game = false;
            // WS6: gamepad (standard mapping, digitalized). `pad` tracks
            // the connected device; `menu_rep` applies repeat to the
            // per-frame menu direction.
            SDL_Gamepad* pad = nullptr;
            w3d::app::MenuRepeat menu_rep;
            // WS4 live-apply state: what the renderer/window actually run
            // on. After the machine reports a change we diff against this
            // and touch only what moved.
            w3d::app::Config applied = cfg;
            bool cfg_touched = false;
            // WS9: menu-audio state + the input chokepoint that plays the
            // 1992 MOVEGUN1SND tick whenever menu navigation or a setting
            // value moves (the menus were silent before).
            bool menu_music_armed = false;
            // WS9 polish: F12 (or the rebound screenshot key) queues a PNG
            // capture of the internal frame, saved after the next present.
            bool want_png_shot = false;
            auto feed_menu = [&](const w3d::app::InputEvent& ie) {
                const int s0 = scene.selection();
                const int ot0 = scene.opt_tab();
                const int os0 = scene.opt_sel();
                const int rb0 = scene.rebind_action();
                const w3d::app::Config c0 = scene.cfg();
                scene.on_input(ie);
                const bool moved = scene.selection() != s0 ||
                                   scene.opt_tab() != ot0 ||
                                   scene.opt_sel() != os0 ||
                                   scene.rebind_action() != rb0 ||
                                   !(scene.cfg() == c0);
                if (moved) {
                    const auto sp =
                        menu_res.resolve(w3d::game::kMoveGun1);
                    if (sp) {
                        w3d::app::SfxPlay p = *sp;
                        p.pan = 0.0f;  // menu ticks are non-positional
                        p.gain = 1.0f;
                        audio_dev->playSfx(p);
                    }
                }
            };
            while (!quit) {
                // WS9: pre-game menu music (1992 StartCPMusic(INTROSONG));
                // the Game scene runs the per-level track set by ensure_sim.
                {
                    const bool want_menu_music =
                        scene.scene() == w3d::app::Scene::Title ||
                        scene.scene() == w3d::app::Scene::NewGame ||
                        scene.scene() == w3d::app::Scene::LevelIntro;
                    if (want_menu_music && !menu_music_armed &&
                        intro_track >= 0 &&
                        intro_track <
                            static_cast<int>(bank.music.size()))
                        audio_dev->setMusic(
                            &bank.music[static_cast<std::size_t>(
                                intro_track)]);
                    menu_music_armed = want_menu_music;
                }
                // SDL events: routed to the scene machine, or to live
                // input while in the Game scene.
                bool window_open = true;
                SDL_Event ev{};
                while (SDL_PollEvent(&ev)) {
                    if (ev.type == SDL_EVENT_QUIT ||
                        ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                        window_open = false;
                    } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                        // F11: fullscreen cycle (WS3) — before routing to
                        // the scene machine / live input.
                        if (ev.key.key == SDLK_F11) {
                            const auto m = window.cycle_fullscreen();
                            std::fprintf(stderr, "w3d: display mode: %s\n",
                                         fullscreen_mode_name(m));
                            // Keep the settings (and the options screen)
                            // in step with reality; not a user edit, so
                            // no save is triggered.
                            scene.cfg().video.fullscreen_mode =
                                static_cast<int>(m);
                            applied.video.fullscreen_mode =
                                static_cast<int>(m);
                            continue;
                        }
                        const char* raw = SDL_GetKeyName(ev.key.key);
                        // F12 (or the rebound screenshot key): queue a PNG
                        // capture; handled after the next present. App-level,
                        // so it works in menus and in the Game scene alike.
                        {
                            const std::string shot =
                                cfg.controls.bindings.screenshot.empty()
                                    ? std::string("F12")
                                    : cfg.controls.bindings.screenshot;
                            if (ev.key.key == SDLK_F12 ||
                                lower_key(raw) == lower_key(shot.c_str())) {
                                want_png_shot = true;
                                continue;
                            }
                        }
                        if (scene.scene() == w3d::app::Scene::Game) {
                            // Esc routes to the scene machine (Esc ->
                            // Pause); everything else feeds live input.
                            if (ev.key.key == SDLK_ESCAPE) {
                                w3d::app::InputEvent ie;
                                ie.kind = w3d::app::InputEvent::KeyDown;
                                ie.key = "escape";
                                feed_menu(ie);
                            } else {
                                live.on_key(raw, true);
                            }
                        } else {
                            w3d::app::InputEvent ie;
                            ie.kind = w3d::app::InputEvent::KeyDown;
                            ie.key = lower_key(raw);
                            feed_menu(ie);
                        }
                    } else if (ev.type == SDL_EVENT_KEY_UP) {
                        if (scene.scene() == w3d::app::Scene::Game)
                            live.on_key(SDL_GetKeyName(ev.key.key), false);
                    } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                        if (ev.button.button == SDL_BUTTON_LEFT) {
                            if (scene.scene() == w3d::app::Scene::Game) {
                                // Left click: first click captures the
                                // mouse for turning; while captured, button
                                // 1 fires (original behavior).
                                if (SDL_GetWindowRelativeMouseMode(
                                        window.window()))
                                    live.shoot();
                                else
                                    SDL_SetWindowRelativeMouseMode(
                                        window.window(), true);
                            } else {
                                w3d::app::InputEvent ie;
                                ie.kind = w3d::app::InputEvent::MouseClick;
                                ie.mx = static_cast<int>(ev.button.x);
                                ie.my = static_cast<int>(ev.button.y);
                                feed_menu(ie);
                            }
                        }
                    } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                        if (scene.scene() == w3d::app::Scene::Game) {
                            live.on_mouse(ev.motion.xrel);
                        } else {
                            w3d::app::InputEvent ie;
                            ie.kind = w3d::app::InputEvent::MouseMove;
                            ie.mx = static_cast<int>(ev.motion.x);
                            ie.my = static_cast<int>(ev.motion.y);
                            feed_menu(ie);
                        }
                    } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                        // WS7a: releasing the trigger ends the bt_attack
                        // hold (only meaningful while captured in Game).
                        if (ev.button.button == SDL_BUTTON_LEFT &&
                            scene.scene() == w3d::app::Scene::Game)
                            live.release_shoot();
                    } else if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
                        pad = SDL_OpenGamepad(ev.gdevice.which);
                        if (pad)
                            std::fprintf(stderr, "w3d: gamepad: %s\n",
                                         SDL_GetGamepadName(pad));
                        else
                            std::fprintf(stderr,
                                         "w3d: gamepad: open failed: %s\n",
                                         SDL_GetError());
                    } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
                        if (pad) {
                            SDL_CloseGamepad(pad);
                            pad = nullptr;
                        }
                        live.clear_gamepad();
                        menu_rep.reset();
                        std::fprintf(stderr, "w3d: gamepad: removed\n");
                    } else if (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                        // Tracked in both contexts: in the Game scene the
                        // stick folds into the sim input (take()); out of
                        // it the same state feeds the menu direction.
                        // SDL3.4 axis values are Sint16 +-32767.
                        live.on_gamepad_axis(
                            ev.gaxis.axis,
                            static_cast<float>(ev.gaxis.value) / 32768.0f);
                    } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                        const int b = ev.gbutton.button;
                        if (scene.scene() == w3d::app::Scene::Game) {
                            if (b == w3d::game::gamepad::kStart) {
                                // Start = the Esc equivalent: pause.
                                w3d::app::InputEvent ie;
                                ie.kind = w3d::app::InputEvent::KeyDown;
                                ie.key = "escape";
                                feed_menu(ie);
                            } else {
                                live.on_gamepad_button(b, true);
                            }
                        } else if (b == w3d::game::gamepad::kSouth) {
                            // Menus: A = confirm (Enter).
                            w3d::app::InputEvent ie;
                            ie.kind = w3d::app::InputEvent::KeyDown;
                            ie.key = "return";
                            feed_menu(ie);
                        } else if (b == w3d::game::gamepad::kEast ||
                                   b == w3d::game::gamepad::kStart) {
                            // Menus: B / Start = back (Esc).
                            w3d::app::InputEvent ie;
                            ie.kind = w3d::app::InputEvent::KeyDown;
                            ie.key = "escape";
                            feed_menu(ie);
                        } else if (b >= w3d::game::gamepad::kDpadUp &&
                                   b <= w3d::game::gamepad::kDpadRight) {
                            // D-pad: tracked for the per-frame menu
                            // direction (live gamepad state).
                            live.on_gamepad_button(b, true);
                        }
                    } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
                        live.on_gamepad_button(ev.gbutton.button, false);
                    }
                }
                if (!window_open || scene.quit_requested())
                    quit = true;
                if (args.frames != 0 && frame_idx >= args.frames)
                    quit = true;

                // WS8 slice 1: fulfill the Death scene's restart (1992 Died():
                // decrement lives; fresh player — health/weapon/ammo/keys —
                // on the same level, carrying the run's score). No lives left
                // -> game over -> Title (high scores land with the score
                // scene). Placed before in_game so the scene is final.
                if (scene.take_level_restart()) {
                    if (scene_sim) {
                        scene_ctx.run = scene_sim->run();
                        scene_ctx.run.lives -= 1;
                    }
                    if (scene_ctx.run.lives > -1) {
                        scene_ctx.player = w3d::game::PlayerState{};
                        scene_sim.reset();
                        scene_sim_level = -1;
                        ensure_sim();
                    } else {
                        scene.notify_game_over();
                    }
                }

                const bool in_game = scene.scene() == w3d::app::Scene::Game;
                if (in_game && !was_in_game)
                    ensure_sim();
                if (!in_game && was_in_game) {
                    // Leaving the Game scene: release the captured mouse
                    // and any held fire (1992 bt_attack hold).
                    SDL_SetWindowRelativeMouseMode(window.window(), false);
                    live.release_shoot();
                }
                was_in_game = in_game;
                // WS7a: entering the NewGame scene starts a new 1992 run —
                // the next Game-scene sim gets fresh run/player state.
                if (scene.scene() == w3d::app::Scene::NewGame && !in_newgame)
                    scene_new_run = true;
                in_newgame = scene.scene() == w3d::app::Scene::NewGame;

                // WS6: gamepad menu navigation (out of the Game scene):
                // the digitalized direction with repeat becomes synthetic
                // key events for the scene machine.
                if (!in_game) {
                    const int dir = menu_rep.tick(live.gamepad_direction());
                    if (dir != w3d::game::gamepad::kDirNone) {
                        w3d::app::InputEvent ie;
                        ie.kind = w3d::app::InputEvent::KeyDown;
                        ie.key = dir == w3d::game::gamepad::kDirUp
                                     ? "up"
                                     : dir == w3d::game::gamepad::kDirDown
                                           ? "down"
                                           : dir ==
                                                 w3d::game::gamepad::kDirLeft
                                                 ? "left"
                                                 : "right";
                        feed_menu(ie);
                    }
                }

                // WS4 live-apply: the options screen changed a value.
                if (scene.take_config_dirty()) {
                    cfg_touched = true;
                    const auto& nc = scene.cfg();
                    if (nc.video.res_scale != applied.video.res_scale)
                        renderer.set_res_scale(nc.video.res_scale);
                    if (nc.video.scale_filter !=
                        applied.video.scale_filter) {
                        if (nc.video.scale_filter == 1)
                            renderer.set_blit_filter(
                                w3d::render::BlitFilter::Nearest);
                        else if (nc.video.scale_filter == 2)
                            renderer.set_blit_filter(
                                w3d::render::BlitFilter::Integer);
                        else
                            renderer.set_blit_filter(
                                w3d::render::BlitFilter::Linear);
                    }
                    if (nc.video.fullscreen_mode !=
                        applied.video.fullscreen_mode) {
                        const auto m = window.set_fullscreen(
                            static_cast<w3d::render::FullscreenMode>(
                                nc.video.fullscreen_mode));
                        std::fprintf(stderr, "w3d: display mode: %s\n",
                                     fullscreen_mode_name(m));
                        if (m != static_cast<w3d::render::FullscreenMode>(
                                     nc.video.fullscreen_mode)) {
                            // The driver degraded the request (e.g. no
                            // exclusive): the screen follows reality; the
                            // correction rides the next save.
                            scene.cfg().video.fullscreen_mode =
                                static_cast<int>(m);
                        }
                    }
                    if (nc.video.show_fps != applied.video.show_fps)
                        show_fps = nc.video.show_fps;
                    if (nc.controls.mouse_sensitivity !=
                        applied.controls.mouse_sensitivity)
                        live.set_sensitivity(nc.controls.mouse_sensitivity);
                    // WS9 inc 3: bindings overrides apply on any config
                    // change (not gated on the sensitivity diff).
                    live.set_overrides(overrides_from(nc));
                    if (nc.gameplay.fog != applied.gameplay.fog)
                        fog_on = nc.gameplay.fog;
                    // WS5: audio settings apply live (the device setters are
                    // thread-safe under the mixer mutex). device_id has no
                    // hot-switch; it applies on the next launch.
                    if (nc.audio.master_volume != applied.audio.master_volume)
                        audio_dev->setMasterVolume(
                            static_cast<float>(nc.audio.master_volume) / 100.0f);
                    if (nc.audio.music_volume != applied.audio.music_volume)
                        audio_dev->setMusicVolume(
                            static_cast<float>(nc.audio.music_volume) / 100.0f);
                    if (nc.audio.sfx_volume != applied.audio.sfx_volume)
                        audio_dev->setSfxVolume(
                            static_cast<float>(nc.audio.sfx_volume) / 100.0f);
                    if (nc.audio.music_on != applied.audio.music_on)
                        audio_dev->setMusicOn(nc.audio.music_on);
                    // WS7a: difficulty applies when the level sim is
                    // (re)built — a mid-run change takes effect on the next
                    // level (the 1992 reads starthitpoints at spawn).
                    if (interactive) {
                        std::string serr;
                        if (!w3d::app::save_config(cfg_path, scene.cfg(),
                                                   serr))
                            std::fprintf(stderr,
                                         "w3d: config save failed: %s\n",
                                         serr.c_str());
                    }
                    applied = scene.cfg();
                }

                if (renderer.begin_frame()) {
                    if (in_game) {
                        // The Phase 3 pipeline, driven by the scene's sim.
                        const SimInput in = live.take();
                        scene_sim->tick(in);
                        // WS8 slice 1: death -> death screen (1992 ex_died).
                        // The sim froze the play loop; the app flips scenes.
                        if (scene_sim->player_dead() &&
                            scene.scene() == w3d::app::Scene::Game)
                            scene.notify_player_died();
                        // WS8 slice 2: level exit -> intermission (1992
                        // ex_completed). Feed the finished level's tally to
                        // the Score screen; the confirm's level advance reloads
                        // via ensure_sim (scene_sim_level != scene.level()).
                        if (scene_sim->level_completed() &&
                            scene.scene() == w3d::app::Scene::Game) {
                            scene.set_level_stats(scene_sim->score().kills,
                                                  scene_sim->score().treasures,
                                                  scene_sim->score().secrets,
                                                  scene_sim->run().score);
                            scene.notify_level_completed();
                        }
                        // WS5: consume sim events and map them to audio.
                        // WS6: Rumble events also reach the gamepad.
                        if (audio_dev)
                            play_sim_events(*audio_dev, bank, vswap, *scene_sim,
                                            args.sod, pad);
                        // WS7b: the message line rides on the Message events.
                        if (!args.no_hud)
                            update_hud_msg(scene_hud_msg, *scene_sim);
                        // Same live-scale rule as the legacy loop above.
                        w3d::render::build_frame(frame, *scene_sim, prev_snap,
                                                 prev_snap_count,
                                                 scene_sim->weapon(),
                                                 scene_sim->weaponframe(),
                                                 weapon_shift,
                                                 renderer.res_scale());
                        // WS7b: bar enable + message line.
                        frame.hud.enabled = vga.has_value() && !args.no_hud;
                        if (scene_hud_msg.frames_left > 0)
                            std::snprintf(frame.hud.message.data(),
                                          frame.hud.message.size(), "%s",
                                          scene_hud_msg.text);
                        else
                            frame.hud.message[0] = '\0';
                        prev_snap = frame.actor_snap;
                        prev_snap_count = frame.actor_snap_count;
                        w3d::render::update_flash(flash, frame.flash_event);
                        w3d::render::effective_palette(flash, palette);
                        renderer.render_frame(frame, palette, false, fog_on);
                    } else {
                        uint32_t mw = 0, mh = 0;
                        renderer.swapchain_size(mw, mh);
                        scene.set_window(static_cast<int>(mw),
                                         static_cast<int>(mh));
                        w3d::app::MenuDraw md;
                        w3d::app::build_menu(scene, static_cast<int>(mw),
                                             static_cast<int>(mh), md);
                        renderer.render_menu(md);
                    }
                    renderer.present();
                    if (!args.menu_shot.empty() && frame_idx == 0) {
                        std::vector<uint8_t> px;
                        uint32_t mw = 0, mh = 0;
                        if (renderer.readback_menu(px, mw, mh) &&
                            w3d::util::write_bmp(args.menu_shot, mw, mh,
                                                 px.data())) {
                            std::printf("w3d: saved %s\n",
                                        args.menu_shot.c_str());
                        } else {
                            std::fprintf(stderr,
                                         "w3d: menu screenshot failed\n");
                            rc = 1;
                        }
                    }
                    // WS9 polish: F12 PNG capture (game frame in Game, the
                    // presented menu elsewhere) to %APPDATA%\Wolf3DRemake.
                    if (want_png_shot) {
                        want_png_shot = false;
                        std::vector<uint8_t> px;
                        uint32_t iw = 0, ih = 0;
                        const bool ok =
                            scene.scene() == w3d::app::Scene::Game
                                ? (renderer.internal_size(iw, ih),
                                   renderer.readback(px))
                                : renderer.readback_menu(px, iw, ih);
                        if (ok) {
                            const char* appdata = std::getenv("APPDATA");
                            std::filesystem::path dir =
                                appdata
                                    ? std::filesystem::path(appdata) /
                                          "Wolf3DRemake" / "screenshots"
                                    : std::filesystem::path("screenshots");
                            std::error_code ec;
                            std::filesystem::create_directories(dir, ec);
                            const auto path = dir / ("w3d_" +
                                                     std::to_string(
                                                         SDL_GetTicks()) +
                                                     ".png");
                            if (w3d::util::write_png(path, iw, ih,
                                                     px.data()))
                                std::printf("w3d: saved screenshot %s\n",
                                            path.string().c_str());
                            else
                                std::fprintf(stderr,
                                             "w3d: screenshot write failed\n");
                        }
                    }
                } else {
                    rc = 1;
                    quit = true;
                }
                frame_idx++;
                if (show_fps) {
                    const std::uint64_t now = SDL_GetTicks();
                    if (now - fps_last >= 1000) {
                        std::printf("w3d: %d fps\n",
                                    static_cast<int>(
                                        (frame_idx - fps_frames) * 1000 /
                                        (now - fps_last)));
                        fps_last = now;
                        fps_frames = frame_idx;
                    }
                }
                SDL_Delay(14);  // ~70 Hz (1992 engine rate; Windows timer
                                // granularity gives ~64 Hz — documented)
            }
            // WS4: clean-exit save — covers the first run (missing or
            // corrupt file: rewrite the effective defaults) and any change
            // the per-change save could not flush. Harness runs never
            // write the file.
            if (interactive && (cfg_touched || !load_res.file_valid)) {
                std::string serr;
                if (!w3d::app::save_config(cfg_path, scene.cfg(), serr))
                    std::fprintf(stderr, "w3d: config save failed: %s\n",
                                 serr.c_str());
            }
        }
    }
    if (audio_dev) {
        const auto st = audio_dev->stats();
        std::fprintf(stderr,
                     "w3d: audio: device %s, %llu frames pulled, peak %.3f\n",
                     audio_dev->ok() ? "ok" : "FAILED",
                     static_cast<unsigned long long>(st.frames),
                     static_cast<double>(st.peak));
    }
    vkDestroyInstance(instance, nullptr);
    SDL_Quit();
    return rc;
}
