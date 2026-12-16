// w3d app/scene.hpp — scene state machine for the Phase 5 UI flow (WS2).
//
// Pure logic (no SDL / no Vulkan): the app translates SDL events into
// InputEvent and feeds them in, then asks which scene to render. The sim
// and the renderer live in the app; this machine only tracks where in the
// Title -> NewGame -> LevelIntro -> Game flow the player is.
//
// WS2 skeleton flow (the full screen set — score, death, episode end, high
// scores — lands in later workstreams); WS4 adds the settings flow:
//   Title (menu: New Game / Options / Quit)
//   Title -> NewGame (episode select) -> LevelIntro -> Game
//   Game: Esc -> Pause.  Pause: Esc/Enter -> Game (resume),
//     item Options -> Options, item Quit to Title -> Title.
//   Options (tabs Video/Audio/Controls/Gameplay, live-apply on change;
//     owned settings are persisted by the app when it sees cfg_dirty):
//     Esc -> back to the scene it was opened from (Title or Pause).
//   Title: Esc or the Quit item -> quit (app checks quit_requested()).
//
// Menu navigation: keyboard (arrows / W-S-A-D move, Enter confirms, Esc
// backs out) and mouse (hover selects, left click confirms) drive the
// same state. Key names arrive lower-cased from the app (SDL3 3.4.x
// reports them capitalized; the scene machine is case-locked to lower).
#pragma once

#include <cstdint>
#include <string>

#include "app/config.hpp"
#include "highscores.hpp"

namespace w3d::app {

enum class Scene {
    Title,
    NewGame,
    LevelIntro,
    Game,
    Pause,
    Options,
    Death,
    Score,  // WS8 slice 2: level-end intermission (stats -> next level)
    EpisodeEnd,  // WS8 slice 3: episode-total screen after the last level
    HighScore    // WS8 slice 3: persisted table + name entry
};

// One discrete input event.
struct InputEvent {
    enum Kind { None, KeyDown, MouseMove, MouseClick } kind = None;
    std::string key{};  // KeyDown: lower-cased key name
    int mx = 0, my = 0;  // MouseMove / MouseClick: logical window px
};

class SceneState {
  public:
    // The four original episodes (60 levels in the base game). Names are
    // the publicly documented ones; WS10 re-verifies them against the
    // original (transcription per the phase plan).
    struct Episode {
        const char* name;
        int first_level;  // 0-based level index
        int count;
    };
    static constexpr int kEpisodeCount = 4;
    static constexpr Episode kEpisodes[kEpisodeCount] = {
        {"EPISODE 1 - THE EARLY DAYS", 0, 16},
        {"EPISODE 2 - THE FORTRESS OF WOLFENSTEIN", 16, 16},
        {"EPISODE 3 - THE SECRET ARCHIVE", 32, 16},
        {"EPISODE 4 - THE SECRET MISSIONS", 48, 12},
    };

    [[nodiscard]] Scene scene() const { return scene_; }
    [[nodiscard]] int selection() const { return sel_; }
    [[nodiscard]] int hover() const { return hover_; }
    [[nodiscard]] int episode() const { return episode_; }
    [[nodiscard]] int level() const { return level_; }  // 0-based map index
    [[nodiscard]] bool quit_requested() const { return quit_; }

    // ---- Settings (WS4): the machine owns the Config the options screen
    // edits; the app loads it in once, diffs after take_config_dirty(),
    // live-applies the changed fields, and persists the file.
    [[nodiscard]] const Config& cfg() const { return cfg_; }
    [[nodiscard]] Config& cfg() { return cfg_; }
    void set_config(const Config& c) { cfg_ = c; }
    // True once after every user value change; reading it clears the flag.
    [[nodiscard]] bool take_config_dirty();
    // WS8 slice 1: death screen. The app calls notify_player_died() when the
    // Game-scene sim reports player_dead(); the Death scene then offers
    // restart (confirm -> Game plus a level-restart request the app fulfills
    // by reloading the level with a fresh player) or quit to Title (Esc).
    // Mirrors 1992 ex_died -> Died() -> restart-with-lives / game-over.
    void notify_player_died();
    // True once after the Death scene's restart is confirmed; reading clears.
    [[nodiscard]] bool take_level_restart();
    // App-driven game-over (the sim reports no lives left after a death):
    // 1992 goes to high scores/menu; slice 1 routes to Title. Not an input
    // transition, so the app calls it directly.
    void notify_game_over();
    // WS8 slice 2: the sim reported level_completed() -> the intermission.
    // The app also feeds the just-finished level's stats (set_level_stats)
    // for the Score screen to draw; confirm advances to the next level (the
    // app's ensure_sim reloads it) or, on the episode's last level, to Title
    // (the EpisodeEnd screen is WS8 slice 3).
    void notify_level_completed();
    void set_level_stats(int kills, int treasures, int secrets, int score);
    [[nodiscard]] int stat_kills() const { return stat_kills_; }
    [[nodiscard]] int stat_treasures() const { return stat_treasures_; }
    [[nodiscard]] int stat_secrets() const { return stat_secrets_; }
    [[nodiscard]] int stat_score() const { return stat_score_; }
    // WS8 slice 3: high-score flow. The table loads lazily on first entry
    // into the HighScore scene; set_highscores_path redirects it (tests).
    enum class HighScoreMode { View, EnterName };
    [[nodiscard]] HighScoreMode high_score_mode() const { return hs_mode_; }
    [[nodiscard]] const std::string& high_score_name() const { return hs_name_; }
    [[nodiscard]] const HighScores& high_scores() const { return scores_; }
    // Confirm the typed name (empty -> "PLAYER"): inserts into the table,
    // saves, and leaves the list in View mode.
    void confirm_high_score_name();
    // Test seam: redirect the persisted table.
    void set_highscores_path(std::string path) { hs_path_ = std::move(path); }
    // Enter the HighScore scene (loads the table lazily).
    void enter_high_score(HighScoreMode mode);
    // Set the current level directly (tests / harness hooks).
    void set_level(int l) { level_ = l; }
    // Options screen state (tab 0=Video 1=Audio 2=Controls 3=Gameplay).
    [[nodiscard]] int opt_tab() const { return opt_tab_; }
    [[nodiscard]] int opt_sel() const { return opt_sel_; }
    [[nodiscard]] int opt_hover() const { return opt_hover_; }
    [[nodiscard]] int opt_tab_hover() const { return opt_tab_hover_; }
    [[nodiscard]] Scene opt_return() const { return opt_return_; }
    // WS9 inc 2: the action index being captured on the Controls tab
    // (0..11 = kBindingActions), -1 = not capturing.
    [[nodiscard]] int rebind_action() const { return rebind_action_; }
    // Rows per options tab (must match menu.cpp's row composition).
    static constexpr int kOptTabRows[4] = {4, 5, 13, 2};

    // Navigate the episode list (wraps). `i` is clamped to range.
    void move_selection(int delta);
    void set_selection(int i);

    // Feed one input event; applies the menu semantics of the current
    // scene (see the file header for the transition table).
    void on_input(const InputEvent& ev);
    // The window's logical size (used for mouse hit-testing against the
    // same layout the menu render pass uses — see menu.hpp).
    void set_window(int w, int h);

    // Test/harness hook: a SceneState already sitting in `name`
    // ("title" / "newgame" / "levelintro" / "game"; anything else =
    // title). levelintro/game start from episode 1, level 1.
    [[nodiscard]] static SceneState from_name(const std::string& name);

  private:
    void confirm_episode();
    void switch_opt_tab(int t);
    void cycle_option(int dir);
    void open_options_from(Scene from);
    // WS9 inc 2: consume one captured key (escape cancels, modifier-only
    // is rejected, anything else binds unless it conflicts).
    void handle_rebind_key(const std::string& key);

    Scene scene_ = Scene::Title;
    int sel_ = 0;       // selected item (Title / NewGame / Pause menus)
    int hover_ = -1;    // hovered item under the mouse, -1 = none
    int episode_ = 0;   // confirmed episode
    int level_ = 0;     // level for LevelIntro / Game
    bool quit_ = false;
    bool level_restart_ = false;  // WS8: Death scene restart confirmed
    // WS8 slice 2: the finished level's stats for the Score screen.
    int stat_kills_ = 0;
    int stat_treasures_ = 0;
    int stat_secrets_ = 0;
    int stat_score_ = 0;
    // WS8 slice 3: high-score table + name-entry state. The table loads
    // lazily on first entry into the HighScore scene (hs_path_ empty =
    // default_highscores_path()).
    HighScores scores_;
    HighScoreMode hs_mode_ = HighScoreMode::View;
    std::string hs_name_;
    std::string hs_path_;
    bool hs_loaded_ = false;
    int win_w_ = 640, win_h_ = 400;

    // WS4 settings state.
    Config cfg_;
    bool cfg_dirty_ = false;
    int opt_tab_ = 0;
    int opt_sel_ = 0;
    int opt_hover_ = -1;
    int opt_tab_hover_ = -1;
    Scene opt_return_ = Scene::Title;
    // WS9 inc 2: Controls-tab capture state (action index, -1 = idle).
    int rebind_action_ = -1;
};

}  // namespace w3d::app
