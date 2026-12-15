// tools/w3d_sfx_all.cpp — play every 1992 SFX in order through the real
// output device (the play-all-SFX aid / audible evidence): one line per
// sound (index, name, source digi/fm/no-source), digi sounds get a longer
// gap so the list stays sequential, and the device stats close the run.
//
// Usage: w3d_tool_sfx_all [gamedir]
//   gamedir  root of the Steam/GOG install (default baked in or $W3D_GAME_DIR)

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

#include "app/audio_device.hpp"
#include "game/sndnames.hpp"
#include "w3d/audio.hpp"
#include "w3d/vswap.hpp"

namespace {

std::filesystem::path game_dir() {
#pragma warning(push)
#pragma warning(disable : 4996)  // getenv (repo convention: config.cpp)
    if (const char* env = std::getenv("W3D_GAME_DIR"))
        return std::filesystem::path(env);
#pragma warning(pop)
    return W3D_GAME_DIR_DEFAULT;
}

// Same precedence as the app's resolver: the digitized VSWAP sound first,
// then the ADLIB FM region (chunk 87 + soundname).
std::optional<w3d::app::SfxPlay> resolve(int snd, const w3d::AudioBank& bank,
                                         const w3d::Vswap& vswap) {
    if (snd < 0 || snd >= w3d::game::kNumSounds)
        return std::nullopt;
    const int d = w3d::game::digi_index(snd);
    if (d >= 0 && d < static_cast<int>(vswap.digi.size())) {
        w3d::app::SfxPlay sp;
        sp.bankIndex = d;
        sp.isDigi = true;
        return sp;
    }
    const auto chunk = 87u + static_cast<std::size_t>(snd);
    if (chunk < bank.fm.size() && bank.fm[chunk]) {
        w3d::app::SfxPlay sp;
        sp.bankIndex = static_cast<int>(chunk);
        sp.isFm = true;
        return sp;
    }
    return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dir =
        argc > 1 ? std::filesystem::path(argv[1]) : game_dir();
    const std::filesystem::path base = dir / "base";
    auto bank_res =
        w3d::AudioBank::load(base / "AUDIOHED.WL6", base / "AUDIOT.WL6");
    if (!bank_res.has_value()) {
        std::fprintf(stderr, "w3d: audio bank: %s\n",
                     bank_res.error().message.c_str());
        return 1;
    }
    auto vs_res = w3d::Vswap::load(base / "VSWAP.WL6");
    if (!vs_res.has_value()) {
        std::fprintf(stderr, "w3d: vswap: %s\n",
                     vs_res.error().message.c_str());
        return 1;
    }
    const w3d::AudioBank& bank = bank_res.value();
    const w3d::Vswap& vswap = vs_res.value();

    w3d::app::AudioDevice dev;
    if (!dev.ok()) {
        std::fprintf(stderr, "w3d: audio device failed to open\n");
        return 1;
    }
    dev.setBank(&bank);
    dev.setDigiBank(&vswap);

    int played = 0, skipped = 0;
    // 0..kLastSound-1: kLastSound (86) is the enum sentinel, not a sound.
    for (int snd = 0; snd < w3d::game::kLastSound; ++snd) {
        const auto sp = resolve(snd, bank, vswap);
        if (!sp) {
            ++skipped;
            std::printf("%2d  %-14s  (no source)\n", snd,
                        w3d::game::snd_name(snd));
            continue;
        }
        std::printf("%2d  %-14s  %s\n", snd, w3d::game::snd_name(snd),
                    sp->isDigi ? "digi" : "fm");
        dev.playSfx(*sp);
        ++played;
        // Digi sounds run up to ~2 s (screams, voice lines); FM blips are
        // short. Fixed gaps keep the list sequential without overlap.
        std::this_thread::sleep_for(
            std::chrono::milliseconds(sp->isDigi ? 1800 : 600));
    }
    const auto st = dev.stats();
    std::printf("\nw3d: played %d, skipped %d; device frames %llu peak %.3f\n",
                played, skipped, static_cast<unsigned long long>(st.frames),
                st.peak);
    return 0;
}