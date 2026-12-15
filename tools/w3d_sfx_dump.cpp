// tools/w3d_sfx_dump.cpp — render every 1992 SFX to WAV files and generate
// a soundboard website (index.html) over them: the audible-evidence sibling
// of w3d_tool_sfx_all, for listening outside the game.
//
// Sources follow the game's resolver precedence: digitized VSWAP sounds
// (8-bit unsigned mono @ 7042 Hz) first, then the ADLIB FM region rendered
// offline at the chip's native rate (Opl2::kRate = 49716 Hz). FM effects with
// no sustain on either operator are silent by 1992 definition: listed but
// not dumped (the site shows them disabled).
//
// Usage: w3d_tool_sfx_dump [gamedir] [outdir]
//   gamedir  root of the Steam/GOG install (default baked in or $W3D_GAME_DIR)
//   outdir   where the .wav files + index.html are written (default ".")

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "game/sndnames.hpp"
#include "w3d/audio.hpp"
#include "w3d/imf.hpp"
#include "w3d/opl2.hpp"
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

void put16(std::uint8_t* p, std::uint16_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFF);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}
void put32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFF);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
}

// Mono 16-bit PCM WAV at `rate`.
bool write_wav(const std::filesystem::path& path, int rate,
               const std::vector<std::int16_t>& s) {
    std::array<std::uint8_t, 44> hdr{};
    std::memcpy(hdr.data(), "RIFF", 4);
    put32(hdr.data() + 4, 36 + static_cast<std::uint32_t>(s.size()) * 2);
    std::memcpy(hdr.data() + 8, "WAVEfmt ", 8);
    put32(hdr.data() + 16, 16);
    put16(hdr.data() + 20, 1);   // PCM
    put16(hdr.data() + 22, 1);   // mono
    put32(hdr.data() + 24, static_cast<std::uint32_t>(rate));
    put32(hdr.data() + 28, static_cast<std::uint32_t>(rate) * 2);
    put16(hdr.data() + 32, 2);   // block align
    put16(hdr.data() + 34, 16);  // bits
    std::memcpy(hdr.data() + 36, "data", 4);
    put32(hdr.data() + 40, static_cast<std::uint32_t>(s.size()) * 2);
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;
    f.write(reinterpret_cast<const char*>(hdr.data()), hdr.size());
    for (const std::int16_t v : s) {
        f.put(static_cast<char>(v & 0xFF));
        f.put(static_cast<char>((v >> 8) & 0xFF));
    }
    return static_cast<bool>(f);
}

std::int16_t clamp16(float v) {
    const float c = std::clamp(v * 32767.0f, -32768.0f, 32767.0f);
    return static_cast<std::int16_t>(c);
}

struct Entry {
    int index = 0;
    std::string name;
    std::string source;  // "digi" | "fm" | "silent"
    std::string file;    // "" when silent
};

}  // namespace

int main(int argc, char** argv) {
    const std::filesystem::path dir =
        argc > 1 ? std::filesystem::path(argv[1]) : game_dir();
    const std::filesystem::path outdir = argc > 2 ? std::filesystem::path(argv[2]) : ".";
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
    std::filesystem::create_directories(outdir);

    std::vector<Entry> entries;
    for (int snd = 0; snd < w3d::game::kLastSound; ++snd) {
        Entry e;
        e.index = snd;
        e.name = w3d::game::snd_name(snd);
        const int d = w3d::game::digi_index(snd);
        if (d >= 0 && d < static_cast<int>(vswap.digi.size())) {
            e.source = "digi";
            const std::vector<std::uint8_t>& chunk = vswap.digi[static_cast<std::size_t>(d)];
            std::vector<std::int16_t> s;
            s.reserve(chunk.size());
            for (const std::uint8_t b : chunk)
                s.push_back(static_cast<std::int16_t>(
                    (static_cast<int>(b) - 128) * 256));
            char fname[64];
            std::snprintf(fname, sizeof(fname), "s%02d_%s.wav", snd, e.name.c_str());
            e.file = fname;
            if (!write_wav(outdir / fname, 7042, s)) {
                std::fprintf(stderr, "w3d: write failed: %s\n", fname);
                return 1;
            }
        } else {
            const auto chunk = 87u + static_cast<std::size_t>(snd);
            if (chunk < bank.fm.size() && bank.fm[chunk]) {
                const auto& fx = *bank.fm[chunk];
                if (fx.badInstrument()) {
                    e.source = "silent";  // 1992: no sustain = silence
                } else {
                    e.source = "fm";
                    auto samples = w3d::imf::renderFx(fx);
                    std::vector<std::int16_t> s;
                    s.reserve(samples.size());
                    for (const float v : samples)
                        s.push_back(clamp16(v));
                    char fname[64];
                    std::snprintf(fname, sizeof(fname), "s%02d_%s.wav", snd, e.name.c_str());
                    e.file = fname;
                    if (!write_wav(outdir / fname, w3d::Opl2::kRate, s)) {
                        std::fprintf(stderr, "w3d: write failed: %s\n", fname);
                        return 1;
                    }
                }
            } else {
                e.source = "silent";
            }
        }
        entries.push_back(e);
    }

    // The site: one button per sound, dark theme, filter box, sequential
    // play-all. The manifest is embedded (file:// has no fetch).
    std::string manifest = "[";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const Entry& e = entries[i];
        if (i)
            manifest += ",";
        manifest += "{\"i\":" + std::to_string(e.index) + ",\"n\":\"" +
                    e.name + "\",\"s\":\"" + e.source + "\",\"f\":\"" +
                    e.file + "\"}";
    }
    manifest += "]";
    const std::string html = R"HTML(<!doctype html>
<html lang="en">
<meta charset="utf-8">
<title>Wolfenstein 3D — SFX soundboard</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
 body{background:#181410;color:#e8dcc8;font:14px/1.45 system-ui,sans-serif;margin:0;padding:24px}
 h1{font-size:20px;letter-spacing:2px;margin:0 0 4px;color:#d8b060}
 p.sub{margin:0 0 16px;color:#9a8c74;font-size:12px}
 #filter{background:#241d16;border:1px solid #4a3c2c;color:#e8dcc8;padding:6px 10px;
        border-radius:4px;width:240px;margin-bottom:16px}
 #all{background:#3a2f1d;border:1px solid #d8b060;color:#d8b060;padding:6px 14px;
      border-radius:4px;cursor:pointer;margin-left:8px}
 #all:hover{background:#4a3c26}
 .grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px}
 button.sfx{background:#241d16;border:1px solid #4a3c2c;color:#e8dcc8;border-radius:4px;
      padding:8px 10px;cursor:pointer;text-align:left;font:13px system-ui,sans-serif}
 button.sfx:hover{border-color:#d8b060;color:#ffe9b0}
 button.sfx:disabled{opacity:.4;cursor:default}
 button.sfx .idx{color:#9a8c74;font-size:11px;margin-right:6px}
 button.sfx .src{float:right;color:#6a5c48;font-size:10px;text-transform:uppercase}
 button.sfx.playing{border-color:#7fd07f;color:#c8ffc8}
</style>
<h1>WOLFENSTEIN 3D — SFX SOUNDBOARD</h1>
<p class="sub">Every 1992 soundname in enum order, rendered from the game's own
audio pipeline (digitized VSWAP sounds at 7042 Hz, OPL2 FM effects at 49716 Hz).
Click a button to play; sounds overlap.</p>
<input id="filter" placeholder="filter by name...">
<button id="all">PLAY ALL IN ORDER</button>
<div class="grid" id="grid"></div>
<script>
const SFX = )HTML" + manifest + R"HTML(;
const grid = document.getElementById('grid');
const audios = {};
function audioFor(e) {
  if (!audios[e.i]) {
    const a = new Audio(e.f);
    audios[e.i] = a;
  }
  return audios[e.i];
}
function play(e, btn) {
  const a = audioFor(e);
  a.currentTime = 0;
  a.play();
  btn.classList.add('playing');
  a.onended = () => btn.classList.remove('playing');
}
let allRunning = false;
document.getElementById('all').onclick = async () => {
  if (allRunning) return;
  allRunning = true;
  for (const e of SFX) {
    if (!e.f) continue;
    const btn = document.getElementById('b' + e.i);
    play(e, btn);
    await new Promise(res => {
      const a = audios[e.i];
      a.onended = () => { btn.classList.remove('playing'); res(); };
      a.onerror = res;
      setTimeout(res, 4000);  // safety net
    });
  }
  allRunning = false;
};
for (const e of SFX) {
  const b = document.createElement('button');
  b.className = 'sfx';
  b.id = 'b' + e.i;
  b.innerHTML = '<span class="idx">' + String(e.i).padStart(2, '0') +
    '</span>' + (e.n || '(unnamed)') +
    '<span class="src">' + (e.f ? e.s : 'silent') + '</span>';
  if (!e.f) b.disabled = true;
  else b.onclick = () => play(e, b);
  b.dataset.name = (e.n || '').toLowerCase();
  grid.appendChild(b);
}
document.getElementById('filter').oninput = (ev) => {
  const q = ev.target.value.toLowerCase();
  for (const b of grid.children)
    b.style.display = b.dataset.name.includes(q) ? '' : 'none';
};
</script>
</html>
)HTML";
    {
        std::ofstream f(outdir / "index.html", std::ios::trunc);
        f << html;
    }
    int dumped = 0, silent = 0;
    for (const auto& e : entries)
        e.file.empty() ? ++silent : ++dumped;
    std::printf("w3d: dumped %d sounds, %d silent; site at %s\n", dumped,
                silent, (outdir / "index.html").string().c_str());
    return 0;
}