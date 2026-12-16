// w3d app/scene.cpp — scene state machine (WS2 + WS4 settings flow).
#include "app/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "app/menu.hpp"

namespace w3d::app {

namespace {
bool same(const std::string& a, const char* b) { return a == b; }

// Title / Pause menu items (WS4: the title is a proper modern menu, per
// Decision 1 — the original "press any key" is retired).
constexpr int kTitleItems = 4;  // New Game / High Scores / Options / Quit
constexpr int kPauseItems = 3;  // Resume / Options / Quit to Title

// WS9 inc 2 (rebind capture): modifier-only presses are rejected (plan
// 4.4); SDL3 reports them capitalized, the machine locks to lower.
bool is_modifier_key(const std::string& lower) {
    return lower == "shift" || lower == "right shift" ||
           lower == "left shift" || lower == "ctrl" || lower == "left ctrl" ||
           lower == "right ctrl" || lower == "alt" || lower == "left alt" ||
           lower == "right alt" || lower == "super" || lower == "left super" ||
           lower == "right super" || lower == "meta" || lower == "left meta" ||
           lower == "right meta" || lower == "gui" || lower == "left gui" ||
           lower == "right gui";
}
// Title-case each word back to the SDL3 report form ("f" -> "F",
// "left ctrl" -> "Left Ctrl") so stored keys match kDefaultBindingKeys.
std::string display_key(const std::string& lower) {
    std::string r = lower;
    bool word_start = true;
    for (char& c : r) {
        if (word_start && c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
        word_start = (c == ' ');
    }
    return r;
}
std::string lower_copy(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}
// The 11 binding fields in kBindingActions order (config.hpp schema).
std::string Bindings::* const kBindingSlots[11] = {
    &Bindings::forward,       &Bindings::back,     &Bindings::turn_left,
    &Bindings::turn_right,    &Bindings::strafe_left, &Bindings::strafe_right,
    &Bindings::fire,          &Bindings::activate, &Bindings::pause,
    &Bindings::screenshot,    &Bindings::fullscreen};
std::string& binding_slot(Bindings& b, int a) { return b.*kBindingSlots[a]; }
}  // namespace

void SceneState::set_window(int w, int h) {
    if (w > 0)
        win_w_ = w;
    if (h > 0)
        win_h_ = h;
}

void SceneState::move_selection(int delta) {
    // The item count depends on the scene (3 for Title/Pause, 4 episodes).
    const int n = scene_ == Scene::NewGame
                      ? kEpisodeCount
                      : (scene_ == Scene::Pause ? kPauseItems : kTitleItems);
    sel_ = ((sel_ + delta) % n + n) % n;
}

void SceneState::set_selection(int i) {
    if (i < 0 || i >= kEpisodeCount)
        return;
    sel_ = i;
}

void SceneState::confirm_episode() {
    episode_ = sel_;
    level_ = kEpisodes[sel_].first_level;
    scene_ = Scene::LevelIntro;
}

bool SceneState::take_config_dirty() {
    const bool d = cfg_dirty_;
    cfg_dirty_ = false;
    return d;
}

void SceneState::notify_player_died() {
    // 1992 ex_died: the play loop froze on death; the app flips to the death
    // screen. Only the Game scene can die into it.
    if (scene_ != Scene::Game)
        return;
    sel_ = 0;
    hover_ = -1;
    scene_ = Scene::Death;
}

bool SceneState::take_level_restart() {
    const bool r = level_restart_;
    level_restart_ = false;
    return r;
}

void SceneState::notify_game_over() {
    // App-driven (sim state, not menu input): no lives left after a death.
    sel_ = 0;
    hover_ = -1;
    scene_ = Scene::Title;
}

void SceneState::notify_level_completed() {
    // 1992 ex_completed: the play loop ends on the elevator; the app flips
    // to the intermission. Only the Game scene can complete into it.
    if (scene_ != Scene::Game)
        return;
    sel_ = 0;
    hover_ = -1;
    scene_ = Scene::Score;
}

void SceneState::set_level_stats(int kills, int treasures, int secrets,
                                 int score) {
    stat_kills_ = kills;
    stat_treasures_ = treasures;
    stat_secrets_ = secrets;
    stat_score_ = score;
}

// WS8 slice 3: high-score flow. The table loads lazily on first entry;
// hs_path_ empty = the default location beside the config file.
void SceneState::enter_high_score(HighScoreMode mode) {
    if (!hs_loaded_) {
        scores_.load(hs_path_.empty() ? default_highscores_path() : hs_path_);
        hs_loaded_ = true;
    }
    hs_mode_ = mode;
    hs_name_.clear();
    sel_ = 0;
    hover_ = -1;
    scene_ = Scene::HighScore;
}

void SceneState::confirm_high_score_name() {
    if (!hs_loaded_) {
        scores_.load(hs_path_.empty() ? default_highscores_path() : hs_path_);
        hs_loaded_ = true;
    }
    scores_.insert(hs_name_.empty() ? std::string("PLAYER") : hs_name_,
                   stat_score_);
    scores_.save(hs_path_.empty() ? default_highscores_path() : hs_path_);
    hs_mode_ = HighScoreMode::View;
}

void SceneState::handle_rebind_key(const std::string& key) {
    if (same(key, "escape")) {
        rebind_action_ = -1;  // cancel; the old binding stays
        return;
    }
    if (is_modifier_key(key))
        return;  // modifier-only press: rejected, stay in capture
    const std::string nk = display_key(key);
    const std::string nkl = lower_copy(nk);
    // Conflict: the key already occupies another action's EFFECTIVE key
    // (override if set, else the built-in primary) -> keep the old binding
    // and leave capture (plan 4.4 conflict rejection).
    for (int a = 0; a < 11; ++a) {
        if (a == rebind_action_)
            continue;
        const std::string& ov = binding_slot(cfg_.controls.bindings, a);
        const std::string eff =
            ov.empty() ? std::string(kDefaultBindingKeys[a]) : ov;
        if (lower_copy(eff) == nkl) {
            rebind_action_ = -1;
            return;
        }
    }
    binding_slot(cfg_.controls.bindings, rebind_action_) = nk;
    cfg_dirty_ = true;
    rebind_action_ = -1;
}

void SceneState::open_options_from(Scene from) {
    opt_return_ = from;
    opt_tab_ = 0;
    opt_sel_ = 0;
    opt_hover_ = -1;
    opt_tab_hover_ = -1;
    rebind_action_ = -1;
    scene_ = Scene::Options;
}

void SceneState::switch_opt_tab(int t) {
    if (t < 0 || t > 3)
        return;
    if (t == opt_tab_)
        return;
    opt_tab_ = t;
    opt_sel_ = std::min(opt_sel_, kOptTabRows[t] - 1);
    opt_hover_ = -1;
    opt_tab_hover_ = -1;
    rebind_action_ = -1;  // a tab switch abandons any capture
}

// Cycle the value of the selected options row (wraps at the ends). The
// device row (Audio row 4) is not adjustable until the WS5 device list.
void SceneState::cycle_option(int dir) {
    auto adj = [this, dir](int& v, int lo, int hi, int step) {
        v += dir * step;
        if (v > hi)
            v = lo;
        if (v < lo)
            v = hi;
        cfg_dirty_ = true;
    };
    auto adjb = [this](bool& v) {
        v = !v;
        cfg_dirty_ = true;
    };
    switch (opt_tab_) {
        case 0:  // Video (all live)
            switch (opt_sel_) {
                case 0:
                    adj(cfg_.video.res_scale, kResScaleMin, kResScaleMax, 1);
                    break;
                case 1:
                    adj(cfg_.video.scale_filter, 0, 2, 1);
                    break;
                case 2:
                    adj(cfg_.video.fullscreen_mode, 0, 2, 1);
                    break;
                case 3:
                    adjb(cfg_.video.show_fps);
                    break;
            }
            break;
        case 1:  // Audio (stored-only until WS5)
            switch (opt_sel_) {
                case 0:
                    adj(cfg_.audio.master_volume, kVolumeMin, kVolumeMax, 10);
                    break;
                case 1:
                    adj(cfg_.audio.music_volume, kVolumeMin, kVolumeMax, 10);
                    break;
                case 2:
                    adj(cfg_.audio.sfx_volume, kVolumeMin, kVolumeMax, 10);
                    break;
                case 3:
                    adjb(cfg_.audio.music_on);
                    break;
                case 4:
                    break;  // OUTPUT DEVICE: single entry until WS5
            }
            break;
        case 2:  // Controls: sensitivity; action rows begin capture; reset
            if (opt_sel_ == 0) {
                // 10 UI steps: 0.5 .. 5.0 (the config range itself is
                // 0.1 .. 10.0, so a hand-edited value keeps working).
                int idx = static_cast<int>(std::lround(
                    cfg_.controls.mouse_sensitivity / 0.5));
                idx = std::clamp(idx, 1, 10);
                idx += dir;
                if (idx > 10)
                    idx = 1;
                if (idx < 1)
                    idx = 10;
                cfg_.controls.mouse_sensitivity = 0.5 * idx;
                cfg_dirty_ = true;
            } else if (opt_sel_ >= 1 && opt_sel_ <= 11) {
                // WS9 inc 2: activating an action row begins key capture.
                rebind_action_ = opt_sel_ - 1;
            } else {
                // RESET BINDINGS: drop every override (back to built-in).
                cfg_.controls.bindings = Bindings{};
                cfg_dirty_ = true;
            }
            break;
        case 3:  // Gameplay: difficulty pending (WS7), fog live
            switch (opt_sel_) {
                case 0:
                    adj(cfg_.gameplay.difficulty, kDifficultyMin,
                        kDifficultyMax, 1);
                    break;
                case 1:
                    adjb(cfg_.gameplay.fog);
                    break;
            }
            break;
    }
}

void SceneState::on_input(const InputEvent& ev) {
    switch (scene_) {
        case Scene::Title:
            // Modern title menu (WS4): New Game / Options / Quit.
            if (ev.kind == InputEvent::KeyDown) {
                if (same(ev.key, "escape")) {
                    quit_ = true;
                    return;
                }
                if (same(ev.key, "up") || same(ev.key, "w") ||
                    same(ev.key, "left") || same(ev.key, "a")) {
                    move_selection(-1);
                } else if (same(ev.key, "down") || same(ev.key, "s") ||
                           same(ev.key, "right") || same(ev.key, "d")) {
                    move_selection(1);
                } else if (same(ev.key, "return")) {
                    if (sel_ == 0) {
                        sel_ = 0;
                        hover_ = -1;
                        scene_ = Scene::NewGame;
                    } else if (sel_ == 1) {
                        enter_high_score(HighScoreMode::View);
                    } else if (sel_ == 2) {
                        open_options_from(Scene::Title);
                    } else {
                        quit_ = true;
                    }
                }
            } else if (ev.kind == InputEvent::MouseMove) {
                std::array<MenuLayout, 4> lay;
                layout_v_items(win_w_, win_h_, kTitleItems, 40, lay);
                const int hit = hit_v_items(lay, kTitleItems, ev.mx, ev.my);
                hover_ = hit;
                if (hit >= 0)
                    sel_ = hit;
            } else if (ev.kind == InputEvent::MouseClick) {
                std::array<MenuLayout, 4> lay;
                layout_v_items(win_w_, win_h_, kTitleItems, 40, lay);
                const int hit = hit_v_items(lay, kTitleItems, ev.mx, ev.my);
                if (hit >= 0) {
                    sel_ = hit;
                    if (hit == 0) {
                        hover_ = -1;
                        scene_ = Scene::NewGame;
                    } else if (hit == 1) {
                        enter_high_score(HighScoreMode::View);
                    } else if (hit == 2) {
                        open_options_from(Scene::Title);
                    } else {
                        quit_ = true;
                    }
                }
            }
            break;

        case Scene::NewGame:
            if (ev.kind == InputEvent::KeyDown) {
                if (same(ev.key, "up") || same(ev.key, "w")) {
                    move_selection(-1);
                } else if (same(ev.key, "down") || same(ev.key, "s")) {
                    move_selection(1);
                } else if (same(ev.key, "left") || same(ev.key, "a")) {
                    move_selection(-1);
                } else if (same(ev.key, "right") || same(ev.key, "d")) {
                    move_selection(1);
                } else if (same(ev.key, "return")) {
                    confirm_episode();
                } else if (same(ev.key, "escape")) {
                    hover_ = -1;
                    scene_ = Scene::Title;
                }
            } else if (ev.kind == InputEvent::MouseMove) {
                std::array<MenuLayout, kEpisodeCount> lay;
                layout_episode_items(win_w_, win_h_, lay);
                hover_ = hit_episode_item(lay, ev.mx, ev.my);
                if (hover_ >= 0)
                    sel_ = hover_;
            } else if (ev.kind == InputEvent::MouseClick) {
                std::array<MenuLayout, kEpisodeCount> lay;
                layout_episode_items(win_w_, win_h_, lay);
                const int hit = hit_episode_item(lay, ev.mx, ev.my);
                if (hit >= 0) {
                    // A click confirms the item under the cursor, even if
                    // the keyboard selection pointed elsewhere.
                    sel_ = hit;
                    confirm_episode();
                }
            }
            break;

        case Scene::LevelIntro:
            // Any key or click starts the level (stub intro; WS8 makes it
            // the authentic screen).
            if (ev.kind == InputEvent::KeyDown ||
                ev.kind == InputEvent::MouseClick)
                scene_ = Scene::Game;
            break;

        case Scene::EpisodeEnd:
            // WS8 slice 3: episode-total screen; a qualifying run enters
            // name entry, otherwise the table is shown as-is.
            if (ev.kind == InputEvent::KeyDown ||
                ev.kind == InputEvent::MouseClick) {
                if (!hs_loaded_) {
                    scores_.load(
                        hs_path_.empty() ? default_highscores_path() : hs_path_);
                    hs_loaded_ = true;
                }
                enter_high_score(scores_.qualifies(stat_score_)
                                     ? HighScoreMode::EnterName
                                     : HighScoreMode::View);
            }
            break;

        case Scene::HighScore:
            if (hs_mode_ == HighScoreMode::EnterName &&
                ev.kind == InputEvent::KeyDown) {
                // Name entry: type (keys arrive lower-cased), backspace,
                // Enter confirms; 8 characters max.
                if (same(ev.key, "return")) {
                    confirm_high_score_name();
                } else if (same(ev.key, "backspace")) {
                    if (!hs_name_.empty())
                        hs_name_.pop_back();
                } else if (ev.key.size() == 1 && hs_name_.size() < 8) {
                    hs_name_ += ev.key;
                }
            } else if (hs_mode_ == HighScoreMode::View &&
                       (ev.kind == InputEvent::KeyDown ||
                        ev.kind == InputEvent::MouseClick)) {
                scene_ = Scene::Title;
            }
            break;

        case Scene::Game:
            // Esc pauses (WS4).
            if (ev.kind == InputEvent::KeyDown && same(ev.key, "escape")) {
                sel_ = 0;
                hover_ = -1;
                scene_ = Scene::Pause;
            }
            break;

        case Scene::Pause:
            if (ev.kind == InputEvent::KeyDown) {
                if (same(ev.key, "escape")) {
                    // Esc resumes (standard pause behavior).
                    scene_ = Scene::Game;
                } else if (same(ev.key, "up") || same(ev.key, "w")) {
                    move_selection(-1);
                } else if (same(ev.key, "down") || same(ev.key, "s")) {
                    move_selection(1);
                } else if (same(ev.key, "left") || same(ev.key, "a")) {
                    move_selection(-1);
                } else if (same(ev.key, "right") || same(ev.key, "d")) {
                    move_selection(1);
                } else if (same(ev.key, "return")) {
                    if (sel_ == 0) {
                        scene_ = Scene::Game;
                    } else if (sel_ == 1) {
                        open_options_from(Scene::Pause);
                    } else {
                        scene_ = Scene::Title;
                    }
                }
            } else if (ev.kind == InputEvent::MouseMove) {
                std::array<MenuLayout, 4> lay;
                layout_v_items(win_w_, win_h_, kPauseItems, 28, lay);
                const int hit = hit_v_items(lay, kPauseItems, ev.mx, ev.my);
                hover_ = hit;
                if (hit >= 0)
                    sel_ = hit;
            } else if (ev.kind == InputEvent::MouseClick) {
                std::array<MenuLayout, 4> lay;
                layout_v_items(win_w_, win_h_, kPauseItems, 28, lay);
                const int hit = hit_v_items(lay, kPauseItems, ev.mx, ev.my);
                if (hit >= 0) {
                    sel_ = hit;
                    if (hit == 0) {
                        scene_ = Scene::Game;
                    } else if (hit == 1) {
                        open_options_from(Scene::Pause);
                    } else {
                        scene_ = Scene::Title;
                    }
                }
            }
            break;

        case Scene::Options:
            if (ev.kind == InputEvent::KeyDown) {
                if (rebind_action_ >= 0) {
                    // WS9 inc 2: capture state consumes every key.
                    handle_rebind_key(ev.key);
                    break;
                }
                if (same(ev.key, "escape")) {
                    scene_ = opt_return_;
                    sel_ = 0;  // both return scenes restart at the top item
                    hover_ = -1;
                } else if (same(ev.key, "1")) {
                    switch_opt_tab(0);
                } else if (same(ev.key, "2")) {
                    switch_opt_tab(1);
                } else if (same(ev.key, "3")) {
                    switch_opt_tab(2);
                } else if (same(ev.key, "4")) {
                    switch_opt_tab(3);
                } else if (same(ev.key, "tab") || same(ev.key, "pageup") ||
                           same(ev.key, "pagedown")) {
                    switch_opt_tab((opt_tab_ + 1) % 4);
                } else if (same(ev.key, "up") || same(ev.key, "w")) {
                    const int n = kOptTabRows[opt_tab_];
                    opt_sel_ = (opt_sel_ - 1 + n) % n;
                } else if (same(ev.key, "down") || same(ev.key, "s")) {
                    const int n = kOptTabRows[opt_tab_];
                    opt_sel_ = (opt_sel_ + 1) % n;
                } else if (same(ev.key, "left") || same(ev.key, "a")) {
                    cycle_option(-1);
                } else if (same(ev.key, "right") || same(ev.key, "d")) {
                    cycle_option(1);
                }
            } else if (ev.kind == InputEvent::MouseMove) {
                OptionsLayout lay;
                layout_options(win_w_, win_h_, kOptTabRows[opt_tab_], lay);
                opt_tab_hover_ = hit_options_tab(lay, ev.mx, ev.my);
                opt_hover_ = hit_options_row(lay, ev.mx, ev.my);
            } else if (ev.kind == InputEvent::MouseClick) {
                if (rebind_action_ >= 0)
                    break;  // clicks are ignored while capturing
                OptionsLayout lay;
                layout_options(win_w_, win_h_, kOptTabRows[opt_tab_], lay);
                const int tab = hit_options_tab(lay, ev.mx, ev.my);
                if (tab >= 0) {
                    switch_opt_tab(tab);
                    break;
                }
                const int row = hit_options_row(lay, ev.mx, ev.my);
                if (row >= 0) {
                    if (row == opt_sel_)
                        cycle_option(1);  // click again to change the value
                    else
                        opt_sel_ = row;
                }
            }
            break;

        case Scene::Death:
            // WS8 slice 1: death screen. Confirm (Enter / click / gamepad A)
            // restarts the level (1992 Died() -> restart while lives remain);
            // Esc (gamepad B/Start) quits to Title — the game-over path (high
            // scores land with the score scene, WS8 slice 3).
            if (ev.kind == InputEvent::KeyDown) {
                if (same(ev.key, "return")) {
                    level_restart_ = true;
                    scene_ = Scene::Game;
                } else if (same(ev.key, "escape")) {
                    scene_ = Scene::Title;
                }
            } else if (ev.kind == InputEvent::MouseClick) {
                level_restart_ = true;
                scene_ = Scene::Game;
            }
            break;

        case Scene::Score: {
            // WS8 slice 2: level-end intermission. Confirm advances to the
            // next level — level_ changes, so the app's ensure_sim reloads the
            // sim for it (carrying run+player). On the episode's last level
            // there is no next level: route to Title (the EpisodeEnd screen is
            // WS8 slice 3). 1992's intermission is keyboard/click driven too.
            const bool confirm = ev.kind == InputEvent::MouseClick ||
                                 (ev.kind == InputEvent::KeyDown &&
                                  same(ev.key, "return"));
            if (confirm) {
                const Episode& ep = kEpisodes[episode_];
                const int next = level_ + 1;
                if (next < ep.first_level + ep.count) {
                    level_ = next;
                    scene_ = Scene::Game;
                } else {
                    // WS8 slice 3: the episode's last level ends on the
                    // episode-total screen, not straight back to Title.
                    scene_ = Scene::EpisodeEnd;
                }
            }
            break;
        }
    }
}

SceneState SceneState::from_name(const std::string& name) {
    SceneState s;
    if (name == "newgame") {
        s.scene_ = Scene::NewGame;
    } else if (name == "levelintro") {
        s.scene_ = Scene::LevelIntro;
        s.episode_ = 0;
        s.level_ = kEpisodes[0].first_level;
    } else if (name == "game") {
        s.scene_ = Scene::Game;
        s.episode_ = 0;
        s.level_ = kEpisodes[0].first_level;
    } else if (name == "pause") {
        s.scene_ = Scene::Pause;
    } else if (name == "death") {
        // WS8 slice 1: death-screen menu-shot evidence.
        s.scene_ = Scene::Death;
    } else if (name == "score") {
        // WS8 slice 2: intermission menu-shot evidence (sample stats).
        s.scene_ = Scene::Score;
        s.episode_ = 0;
        s.level_ = kEpisodes[0].first_level;
        s.set_level_stats(12, 5, 2, 34500);
    } else if (name == "episodeend") {
        // WS8 slice 3: episode-total screen menu-shot evidence.
        s.scene_ = Scene::EpisodeEnd;
        s.set_level_stats(12, 5, 2, 34500);
    } else if (name == "highscore") {
        // WS8 slice 3: the table view (loads from the default path).
        s.scene_ = Scene::HighScore;
        s.enter_high_score(SceneState::HighScoreMode::View);
    } else if (name == "rebind") {
        // WS9 inc 2: Controls-tab capture-state menu-shot evidence
        // (capturing the first action, FORWARD).
        s.scene_ = Scene::Options;
        s.opt_return_ = Scene::Title;
        s.opt_tab_ = 2;
        s.opt_sel_ = 1;
        s.rebind_action_ = 0;
    } else if (name.rfind("options", 0) == 0) {
        // Harness hook: "options" or "options:<tab 0-3>" (menu-shot
        // evidence per tab).
        s.scene_ = Scene::Options;
        s.opt_return_ = Scene::Title;
        if (name.size() >= 9 && name[7] == ':') {
            const char t = name[8];
            if (t >= '0' && t <= '3')
                s.opt_tab_ = t - '0';
        }
    }
    return s;
}

}  // namespace w3d::app
