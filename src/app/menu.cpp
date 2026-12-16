// w3d app/menu.cpp — full-res menu composition (WS2).
#include "app/menu.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "app/scene.hpp"

namespace w3d::app {

namespace {

void add_text(MenuDraw& d, float x, float y, float scale, const char* text,
              std::uint32_t flags) {
    if (d.count >= kMaxMenuElements)
        return;
    MenuElement& e = d.els[d.count++];
    std::memset(&e, 0, sizeof(e));
    const int len = static_cast<int>(std::strlen(text));
    // len = characters actually stored, never the full (possibly longer)
    // string: the shader walks text[0..len-1].
    const int n = std::min(len, kMenuTextLen - 1);
    e.x = e.tx = x;
    e.y = e.ty = y;
    e.scale = scale;
    e.len = static_cast<float>(n);
    e.flags = flags;
    std::memcpy(e.text, text, static_cast<std::size_t>(n));
}

void add_box_text(MenuDraw& d, int x, int y, int w, int h, const char* text,
                  std::uint32_t flags) {
    if (d.count >= kMaxMenuElements)
        return;
    MenuElement& e = d.els[d.count++];
    std::memset(&e, 0, sizeof(e));
    e.x = static_cast<float>(x);
    e.y = static_cast<float>(y);
    e.w = static_cast<float>(w);
    e.h = static_cast<float>(h);
    // Text vertically centered in the box, 12 px left padding.
    e.tx = static_cast<float>(x + 12);
    e.ty = static_cast<float>(y + (h - 16) / 2);
    e.scale = 1.0f;
    e.flags = flags | kMenuBox;
    const int n = std::min<int>(static_cast<int>(std::strlen(text)),
                                kMenuTextLen - 1);
    // Same stored-count rule as add_text.
    e.len = static_cast<float>(n);
    std::memcpy(e.text, text, static_cast<std::size_t>(n));
}

void set_palette(MenuDraw& d) {
    auto put = [&d](int slot, uint8_t r, uint8_t g, uint8_t b) {
        uint8_t* p = d.palette + 4 * slot;
        p[0] = r;
        p[1] = g;
        p[2] = b;
        p[3] = 255;
    };
    // Dark, modern; gold for selection (the game's accent).
    put(kPalBg, 12, 12, 20);
    put(kPalItem, 34, 34, 46);
    put(kPalSel, 122, 92, 34);
    put(kPalText, 216, 216, 216);
    put(kPalTextSel, 255, 240, 200);
    put(kPalAccent, 214, 178, 94);
}

int center_x(int w, int len, int scale) {
    return (w - len * 8 * scale) / 2;
}

// Centered text: the width is derived from the string itself, so a
// changed or longer string can never drift off-center (hard-coded widths
// did — e.g. the 25-char episode 1 name centered on a 36-char guess).
void add_centered(MenuDraw& d, int w, float y, float scale, const char* text,
                  std::uint32_t flags) {
    add_text(d,
             static_cast<float>(center_x(
                 w, static_cast<int>(std::strlen(text)),
                 static_cast<int>(scale))),
             y, scale, text, flags);
}

}  // namespace

// Shared vertical-list geometry (420x32 boxes, 12 px apart, centered).
// `count` items (1..4), top offset `top` below the vertical center.
void layout_v_items(int w, int h, int count, int top,
                    std::array<MenuLayout, 4>& out) {
    constexpr int kBoxW = 420;
    constexpr int kBoxH = 32;
    constexpr int kGap = 12;
    const int n = std::clamp(count, 1, 4);
    const int total = n * kBoxH + (n - 1) * kGap;
    const int y0 = (h - total) / 2 + top;
    const int x = (w - kBoxW) / 2;
    for (int i = 0; i < n; ++i)
        out[i] = {x, y0 + i * (kBoxH + kGap), kBoxW, kBoxH};
    for (int i = n; i < 4; ++i)
        out[i] = {0, 0, 0, 0};
}

void layout_episode_items(int w, int h, std::array<MenuLayout, 4>& out) {
    layout_v_items(w, h, 4, 28, out);
}

int hit_v_items(const std::array<MenuLayout, 4>& lay, int count, int mx,
                int my) {
    const int n = std::clamp(count, 1, 4);
    for (int i = 0; i < n; ++i) {
        if (mx >= lay[i].x && mx < lay[i].x + lay[i].w && my >= lay[i].y &&
            my < lay[i].y + lay[i].h)
            return i;
    }
    return -1;
}

int hit_episode_item(const std::array<MenuLayout, 4>& lay, int mx, int my) {
    return hit_v_items(lay, 4, mx, my);
}

// ---- Options screen layout (WS4) ----
void layout_options(int w, int h, int rows, OptionsLayout& out) {
    // Tab label row: four 120x24 boxes, 12 px apart, centered.
    constexpr int kTabW = 120, kTabH = 24, kTabGap = 12;
    const int tab_total = 4 * kTabW + 3 * kTabGap;
    const int tab_x0 = (w - tab_total) / 2;
    // Option rows: compact uniform boxes so the 13-row Controls tab fits a
    // 400px window; `rows` of them laid top-down. Slots beyond `rows` stay
    // zero-sized so the hit test never picks an undrawn row.
    constexpr int kRowW = 420, kRowH = 19, kRowGap = 3, kRowCap = 13;
    if (rows < 1)
        rows = 1;
    if (rows > kRowCap)
        rows = kRowCap;
    constexpr int kTabRowGap = 24;  // tabs -> first row
    // Fixed vertical block (the largest tab, 13 rows) so the tab row never
    // jumps when switching tabs; rows lay out top-down within it and the
    // smaller tabs simply leave the lower area empty.
    const int block = kTabH + kTabRowGap +
                      (kRowCap * kRowH + (kRowCap - 1) * kRowGap);
    const int tab_y = (h - block) / 2 + 12;
    const int row_x = (w - kRowW) / 2;
    for (int i = 0; i < 4; ++i)
        out.tabs[i] = {tab_x0 + i * (kTabW + kTabGap), tab_y, kTabW, kTabH};
    for (int i = 0; i < kRowCap; ++i)
        out.rows[i] = i < rows
                          ? MenuLayout{row_x,
                                       tab_y + kTabH + kTabRowGap +
                                           i * (kRowH + kRowGap),
                                       kRowW, kRowH}
                          : MenuLayout{0, 0, 0, 0};
}

int hit_options_tab(const OptionsLayout& lay, int mx, int my) {
    for (int i = 0; i < 4; ++i) {
        if (mx >= lay.tabs[i].x && mx < lay.tabs[i].x + lay.tabs[i].w &&
            my >= lay.tabs[i].y && my < lay.tabs[i].y + lay.tabs[i].h)
            return i;
    }
    return -1;
}

int hit_options_row(const OptionsLayout& lay, int mx, int my) {
    // Zero-sized slots (rows beyond the laid-out count) never match.
    for (int i = 0; i < 13; ++i) {
        if (mx >= lay.rows[i].x && mx < lay.rows[i].x + lay.rows[i].w &&
            my >= lay.rows[i].y && my < lay.rows[i].y + lay.rows[i].h)
            return i;
    }
    return -1;
}

// One options row as a single monospace string: the label padded to 20
// cells, a space, the value, and "  (PENDING)" for stored-only settings
// (WS5: only the output device — there is no hot device switch, so it
// applies on the next launch; the difficulty semantics land in WS7).
std::string option_row_text(const SceneState& s, int tab, int row) {
    const Config& c = s.cfg();
    std::string label;
    std::string value;
    bool pending = false;
    switch (tab) {
        case 0:  // Video (all live)
            switch (row) {
                case 0:
                    label = "INTERNAL RESOLUTION";
                    value = std::to_string(c.video.res_scale) + "x";
                    break;
                case 1:
                    label = "UPSCALE FILTER";
                    value = cfgname::scale_filter(c.video.scale_filter);
                    break;
                case 2:
                    label = "DISPLAY MODE";
                    value = cfgname::fullscreen_mode(c.video.fullscreen_mode);
                    break;
                case 3:
                    label = "SHOW FPS";
                    value = c.video.show_fps ? "ON" : "OFF";
                    break;
            }
            break;
        case 1:  // Audio (WS5: live; only the device is stored-only)
            switch (row) {
                case 0:
                    label = "MASTER VOLUME";
                    value = std::to_string(c.audio.master_volume);
                    break;
                case 1:
                    label = "MUSIC VOLUME";
                    value = std::to_string(c.audio.music_volume);
                    break;
                case 2:
                    label = "SFX VOLUME";
                    value = std::to_string(c.audio.sfx_volume);
                    break;
                case 3:
                    label = "MUSIC";
                    value = c.audio.music_on ? "ON" : "OFF";
                    break;
                case 4:
                    label = "OUTPUT DEVICE";
                    value = c.audio.device_id.empty() ? "DEFAULT"
                                                      : c.audio.device_id;
                    pending = true;  // no hot device switch; next launch
                    break;
            }
            break;
        case 2:  // Controls: sensitivity + the 11 rebind actions + reset
            if (row == 0) {
                label = "MOUSE SENSITIVITY";
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%.1f",
                              c.controls.mouse_sensitivity);
                value = buf;
            } else if (row >= 1 && row <= 11) {
                // WS9 inc 2: the rebind action list; value = the current
                // effective key (override if set, else the built-in primary).
                static const std::string Bindings::* kF[11] = {
                    &Bindings::forward,       &Bindings::back,
                    &Bindings::turn_left,     &Bindings::turn_right,
                    &Bindings::strafe_left,   &Bindings::strafe_right,
                    &Bindings::fire,          &Bindings::activate,
                    &Bindings::pause,         &Bindings::screenshot,
                    &Bindings::fullscreen};
                const int a = row - 1;
                const std::string& ov = c.controls.bindings.*kF[a];
                label = kBindingActions[a];
                for (char& ch : label)
                    if (ch >= 'a' && ch <= 'z')
                        ch = static_cast<char>(ch - 'a' + 'A');
                value = ov.empty() ? std::string(kDefaultBindingKeys[a]) : ov;
            } else {
                label = "RESET BINDINGS";
                value = "-";
            }
            break;
        case 3:  // Gameplay
            switch (row) {
                case 0:
                    label = "DIFFICULTY";
                    value = cfgname::difficulty(c.gameplay.difficulty);
                    pending = true;  // applies in WS7
                    break;
                case 1:
                    label = "FOG";
                    value = c.gameplay.fog ? "ON" : "OFF";
                    break;
            }
            break;
    }
    std::string t = label;
    t += std::string(20 - t.size(), ' ');
    t += " ";
    t += value;
    if (pending)
        t += "  (PENDING)";
    return t;
}

void build_menu(const SceneState& s, int w, int h, MenuDraw& out) {
    std::memset(&out, 0, sizeof(out));
    out.width = static_cast<std::uint32_t>(w);
    out.height = static_cast<std::uint32_t>(h);
    set_palette(out);
    switch (s.scene()) {
    case Scene::Title: {
        // Modern title menu (WS4, Decision 1): logo + three items.
        add_centered(out, w, static_cast<float>(h / 2 - 120), 3.0f,
                     "WOLFENSTEIN 3D", kMenuAccent);
        add_centered(out, w, static_cast<float>(h / 2 - 56), 1.0f,
                     "A MODERN REMAKE", 0u);
        const char* items[4] = {"NEW GAME", "HIGH SCORES", "OPTIONS", "QUIT"};
        std::array<MenuLayout, 4> lay;
        layout_v_items(w, h, 4, 40, lay);
        for (int i = 0; i < 4; ++i) {
            std::uint32_t flags = 0;
            if (i == s.selection())
                flags |= kMenuSelected;
            if (i == s.hover())
                flags |= kMenuHovered;
            add_box_text(out, lay[i].x, lay[i].y, lay[i].w, lay[i].h,
                         items[i], flags);
        }
        add_centered(out, w, static_cast<float>(h - 40), 1.0f,
                     "ARROWS = MOVE   ENTER = OK", 0u);
        break;
    }
    case Scene::NewGame: {
        add_centered(out, w,
                     static_cast<float>((h - 4 * 32 - 3 * 12) / 2 - 52),
                     2.0f, "SELECT EPISODE", kMenuAccent);
        std::array<MenuLayout, 4> lay;
        layout_episode_items(w, h, lay);
        for (int i = 0; i < SceneState::kEpisodeCount; ++i) {
            std::uint32_t flags = 0;
            if (i == s.selection())
                flags |= kMenuSelected;
            if (i == s.hover())
                flags |= kMenuHovered;
            add_box_text(out, lay[i].x, lay[i].y, lay[i].w, lay[i].h,
                         SceneState::kEpisodes[i].name, flags);
        }
        add_centered(out, w, static_cast<float>(h - 40), 1.0f,
                     "ENTER = START   ESC = BACK", 0u);
        break;
    }
    case Scene::LevelIntro: {
        char title[32];
        std::snprintf(title, sizeof(title), "LEVEL %d", s.level() + 1);
        add_centered(out, w, static_cast<float>(h / 2 - 56), 3.0f, title,
                     kMenuAccent);
        add_centered(out, w, static_cast<float>(h / 2 + 8), 1.0f,
                     SceneState::kEpisodes[s.episode()].name, 0u);
        add_centered(out, w, static_cast<float>(h / 2 + 44), 1.0f,
                     "PRESS ANY KEY TO BEGIN", 0u);
        break;
    }
    case Scene::EpisodeEnd: {
        // WS8 slice 3: episode-total screen (plan: "episode-end screen
        // (total score)"; the 1992 original shows its episode end card in
        // the internal resolution — full-res modern per Decision 1).
        add_centered(out, w, static_cast<float>(h / 2 - 88), 3.0f,
                     "EPISODE COMPLETE", kMenuAccent);
        add_centered(out, w, static_cast<float>(h / 2 - 40), 1.0f,
                     SceneState::kEpisodes[s.episode()].name, 0u);
        char stats[64];
        std::snprintf(stats, sizeof(stats), "KILLS %d   TREASURES %d   SECRETS %d",
                      s.stat_kills(), s.stat_treasures(), s.stat_secrets());
        add_centered(out, w, static_cast<float>(h / 2 + 8), 1.0f, stats, 0u);
        std::snprintf(stats, sizeof(stats), "TOTAL SCORE %d", s.stat_score());
        add_centered(out, w, static_cast<float>(h / 2 + 44), 2.0f, stats,
                      kMenuAccent);
        add_centered(out, w, static_cast<float>(h - 40), 1.0f,
                     "PRESS ANY KEY FOR THE HIGH SCORE TABLE", 0u);
        break;
    }
    case Scene::HighScore: {
        add_centered(out, w, static_cast<float>(h / 2 - 152), 2.0f,
                     "HIGH SCORES", kMenuAccent);
        const auto& hs = s.high_scores();
        float y = static_cast<float>(h / 2 - 112);
        for (int i = 0; i < 10; ++i) {
            const auto& e = hs.entries[static_cast<std::size_t>(i)];
            char row[48];
            std::snprintf(row, sizeof(row), "%2d.  %-8s %8d", i + 1,
                          e.name.empty() ? "---" : e.name.c_str(), e.score);
            add_centered(out, w, y, 1.0f, row, 0u);
            y += 22.0f;
        }
        if (s.high_score_mode() == SceneState::HighScoreMode::EnterName) {
            char prompt[32];
            std::snprintf(prompt, sizeof(prompt), "ENTER NAME: %s_",
                          s.high_score_name().c_str());
            add_centered(out, w, y + 12.0f, 1.0f, prompt, kMenuAccent);
            add_centered(out, w, y + 36.0f, 1.0f, "TYPE, ENTER = OK", 0u);
        } else {
            add_centered(out, w, y + 12.0f, 1.0f, "PRESS ANY KEY", 0u);
        }
        break;
    }
    case Scene::Pause: {
        add_centered(out, w,
                     static_cast<float>((h - (3 * 32 + 2 * 12)) / 2 - 52),
                     2.0f, "PAUSED", kMenuAccent);
        const char* items[3] = {"RESUME", "OPTIONS", "QUIT TO TITLE"};
        std::array<MenuLayout, 4> lay;
        layout_v_items(w, h, 3, 28, lay);
        for (int i = 0; i < 3; ++i) {
            std::uint32_t flags = 0;
            if (i == s.selection())
                flags |= kMenuSelected;
            if (i == s.hover())
                flags |= kMenuHovered;
            add_box_text(out, lay[i].x, lay[i].y, lay[i].w, lay[i].h,
                         items[i], flags);
        }
        add_centered(out, w, static_cast<float>(h - 40), 1.0f,
                     "ESC = RESUME", 0u);
        break;
    }
    case Scene::Options: {
        const char* tab_names[4] = {"VIDEO", "AUDIO", "CONTROLS",
                                    "GAMEPLAY"};
        OptionsLayout lay;
        layout_options(w, h, SceneState::kOptTabRows[s.opt_tab()], lay);
        // Heading above the tab row.
        add_centered(out, w,
                     static_cast<float>(lay.tabs[0].y - 40), 2.0f,
                     "OPTIONS", kMenuAccent);
        for (int i = 0; i < 4; ++i) {
            std::uint32_t flags = 0;
            if (i == s.opt_tab())
                flags |= kMenuSelected;
            if (i == s.opt_tab_hover())
                flags |= kMenuHovered;
            add_box_text(out, lay.tabs[i].x, lay.tabs[i].y, lay.tabs[i].w,
                         lay.tabs[i].h, tab_names[i], flags);
        }
        const int rows = SceneState::kOptTabRows[s.opt_tab()];
        for (int i = 0; i < rows; ++i) {
            std::uint32_t flags = 0;
            if (i == s.opt_sel())
                flags |= kMenuSelected;
            if (i == s.opt_hover())
                flags |= kMenuHovered;
            add_box_text(out, lay.rows[i].x, lay.rows[i].y, lay.rows[i].w,
                         lay.rows[i].h,
                         option_row_text(s, s.opt_tab(), i).c_str(), flags);
        }
        const char* prompt = "1-4 = TABS   ESC = CLOSE";
        if (s.rebind_action() >= 0)
            prompt = "PRESS A KEY TO BIND   ESC = CANCEL";
        else if (s.opt_tab() == 2)
            prompt = "SELECT AN ACTION TO REBIND   1-4 = TABS";
        else if (s.opt_tab() == 1 || s.opt_tab() == 3)
            prompt = "PENDING = SAVED, APPLIES LATER";
        add_centered(out, w, static_cast<float>(h - 16), 1.0f, prompt, 0u);
        break;
    }
    case Scene::Death: {
        // WS8 slice 1: death screen. 1992's Died() is a rotate-to-face-the-
        // killer + fade-to-red animation that auto-restarts while lives
        // remain (game-over -> high scores when they run out); this text
        // screen + prompt is the port's interactive stand-in. The animation,
        // red palette, and lives/game-over are fidelity follow-ups.
        add_centered(out, w, static_cast<float>(h / 2 - 56), 3.0f,
                     "YOU DIED", kMenuAccent);
        add_centered(out, w, static_cast<float>(h / 2 + 8), 1.0f,
                     "PRESS ENTER TO RESTART", 0u);
        add_centered(out, w, static_cast<float>(h / 2 + 44), 1.0f,
                     "ESC = QUIT TO TITLE", 0u);
        break;
    }
    case Scene::Score: {
        // WS8 slice 2: level-end intermission. 1992's intermission (WL_INTER.C,
        // not in the idsrc mirror) tallies the level; the plan's score screen
        // is "time, gold, secrets, score" — the port tracks no time, so this
        // shows the tracked tally (kills/treasure/secrets) + the run score.
        char buf[64];
        add_centered(out, w, static_cast<float>(h / 2 - 100), 2.0f,
                     "LEVEL COMPLETE", kMenuAccent);
        std::snprintf(buf, sizeof(buf), "KILLS    %d", s.stat_kills());
        add_centered(out, w, static_cast<float>(h / 2 - 40), 1.0f, buf, 0u);
        std::snprintf(buf, sizeof(buf), "TREASURE %d", s.stat_treasures());
        add_centered(out, w, static_cast<float>(h / 2 - 16), 1.0f, buf, 0u);
        std::snprintf(buf, sizeof(buf), "SECRETS  %d", s.stat_secrets());
        add_centered(out, w, static_cast<float>(h / 2 + 8), 1.0f, buf, 0u);
        std::snprintf(buf, sizeof(buf), "SCORE    %d", s.stat_score());
        add_centered(out, w, static_cast<float>(h / 2 + 32), 1.0f, buf, 0u);
        add_centered(out, w, static_cast<float>(h - 40), 1.0f,
                     "PRESS ENTER TO CONTINUE", 0u);
        break;
    }
    case Scene::Game:
        // No 2D elements: the app renders the 3D frame.
        break;
    }
}

}  // namespace w3d::app
