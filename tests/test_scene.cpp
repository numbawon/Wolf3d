// tests/test_scene.cpp — Phase 5 WS2+WS4: scene state machine + menu model
// (headless; no SDL, no Vulkan, no game data).
//
// Covers the full flow Title (menu) -> NewGame -> LevelIntro -> Game ->
// Pause -> Options: keyboard navigation, mouse hover/click (against the
// same layout the render pass uses), transition table, quit semantics,
// option editing (value cycling, tabs, dirty flag, config diffing), and
// MenuDraw composition sanity (element counts, text bounds, centering).
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "app/config.hpp"
#include "app/menu.hpp"
#include "app/repeat.hpp"
#include "app/scene.hpp"

using namespace w3d::app;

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
            std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__,          \
                        g_current, #cond);                                     \
        }                                                                      \
    } while (0)

void keydown(SceneState& s, const char* k) {
    InputEvent e;
    e.kind = InputEvent::KeyDown;
    e.key = k;
    s.on_input(e);
}
void mouse_move(SceneState& s, int x, int y) {
    InputEvent e;
    e.kind = InputEvent::MouseMove;
    e.mx = x;
    e.my = y;
    s.on_input(e);
}
void mouse_click(SceneState& s, int x, int y) {
    InputEvent e;
    e.kind = InputEvent::MouseClick;
    e.mx = x;
    e.my = y;
    s.on_input(e);
}

void test_title_flow() {
    // The title is a menu (WS4, Decision 1; WS8 slice 3 adds HIGH
    // SCORES): NEW GAME / HIGH SCORES / OPTIONS / QUIT.
    SceneState s;
    CHECK(s.scene() == Scene::Title);
    keydown(s, "return");  // item 0 = NEW GAME
    CHECK(s.scene() == Scene::NewGame);
    CHECK(s.selection() == 0);

    // Options item (2).
    SceneState o;
    keydown(o, "down");
    keydown(o, "down");
    CHECK(o.selection() == 2);
    keydown(o, "return");
    CHECK(o.scene() == Scene::Options);
    CHECK(o.opt_return() == Scene::Title);
    CHECK(o.opt_tab() == 0);

    // Quit item (3) requests the quit; Esc on the title quits as well.
    SceneState q;
    keydown(q, "down");
    keydown(q, "down");
    keydown(q, "down");
    CHECK(q.selection() == 3);
    keydown(q, "return");
    CHECK(q.quit_requested());
    SceneState e;
    keydown(e, "escape");
    CHECK(e.quit_requested());
    CHECK(e.scene() == Scene::Title);

    // Wrap: up from item 0 lands on QUIT.
    SceneState w;
    keydown(w, "up");
    CHECK(w.selection() == 3);

    // Mouse: click item 1 -> Options; item 0 -> NewGame; empty space
    // does nothing.
    SceneState c;
    c.set_window(640, 400);
    std::array<MenuLayout, 4> lay;
    layout_v_items(640, 400, 4, 40, lay);
    mouse_click(c, lay[1].x + 5, lay[1].y + 5);
    CHECK(c.scene() == Scene::HighScore);  // item 1 = HIGH SCORES
    SceneState c1;
    c1.set_window(640, 400);
    mouse_click(c1, lay[2].x + 5, lay[2].y + 5);
    CHECK(c1.scene() == Scene::Options);
    SceneState c2;
    c2.set_window(640, 400);
    mouse_click(c2, lay[0].x + 5, lay[0].y + 5);
    CHECK(c2.scene() == Scene::NewGame);
    SceneState c3;
    c3.set_window(640, 400);
    mouse_click(c3, 5, 5);
    CHECK(c3.scene() == Scene::Title);
    CHECK(!c3.quit_requested());
}

void test_episode_navigation() {
    SceneState s = SceneState::from_name("newgame");
    keydown(s, "down");
    CHECK(s.selection() == 1);
    keydown(s, "s");
    CHECK(s.selection() == 2);
    keydown(s, "down");
    keydown(s, "down");
    keydown(s, "down");
    CHECK(s.selection() == 1);  // wraps 4 -> 0 -> 1
    keydown(s, "up");
    CHECK(s.selection() == 0);
    keydown(s, "w");
    CHECK(s.selection() == 3);  // wraps the other way
    keydown(s, "return");
    CHECK(s.scene() == Scene::LevelIntro);
    CHECK(s.episode() == 3);
    CHECK(s.level() == SceneState::kEpisodes[3].first_level);
    keydown(s, "return");
    CHECK(s.scene() == Scene::Game);
    // WS4: Esc leaves the Game scene to the PAUSE scene (not the title).
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Pause);
    CHECK(!s.quit_requested());
    CHECK(s.selection() == 0);
    // Esc on the pause resumes.
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Game);
    // Pause -> Quit to Title.
    keydown(s, "escape");
    keydown(s, "down");
    keydown(s, "down");
    keydown(s, "return");
    CHECK(s.scene() == Scene::Title);
}

void test_mouse_flow() {
    SceneState s = SceneState::from_name("newgame");
    s.set_window(640, 400);
    std::array<MenuLayout, SceneState::kEpisodeCount> lay;
    layout_episode_items(640, 400, lay);
    // Hover follows the mouse and drives the selection.
    mouse_move(s, lay[2].x + 5, lay[2].y + 5);
    CHECK(s.hover() == 2);
    CHECK(s.selection() == 2);
    mouse_move(s, 5, 5);
    CHECK(s.hover() == -1);
    // A click on an item confirms that episode.
    mouse_click(s, lay[1].x + 5, lay[1].y + 5);
    CHECK(s.scene() == Scene::LevelIntro);
    CHECK(s.episode() == 1);
    CHECK(s.level() == 16);
    // A click on empty space does nothing.
    SceneState s2 = SceneState::from_name("newgame");
    s2.set_window(640, 400);
    mouse_click(s2, 5, 5);
    CHECK(s2.scene() == Scene::NewGame);
    CHECK(s2.selection() == 0);
    // Esc backs out to the title.
    keydown(s2, "escape");
    CHECK(s2.scene() == Scene::Title);
}

// Every non-box text run sits exactly at (w - len*8*scale) / 2 — guards
// the hard-coded-width drift class (see add_centered in menu.cpp).
void check_centered(const MenuDraw& d, int w) {
    for (std::uint32_t i = 0; i < d.count; ++i) {
        if (d.els[i].flags & kMenuBox)
            continue;  // box text is left-padded, not centered
        const int len = static_cast<int>(d.els[i].len);
        const int sc = static_cast<int>(d.els[i].scale);
        CHECK(d.els[i].tx == (w - len * 8 * sc) / 2);
    }
}

// Text-run invariants for any scene: stored len == strlen, fits the POD.
void check_text_runs(const MenuDraw& d) {
    for (std::uint32_t i = 0; i < d.count; ++i) {
        CHECK(d.els[i].len <= kMenuTextLen - 1);
        CHECK(d.els[i].len == static_cast<float>(std::strlen(
                                  reinterpret_cast<const char*>(
                                      d.els[i].text))));
    }
}

void test_menu_layout() {
    std::array<MenuLayout, 4> lay;
    layout_episode_items(640, 400, lay);
    CHECK(lay[0].w == 420);
    CHECK(lay[0].h == 32);
    CHECK(lay[3].y > lay[2].y);
    CHECK(hit_episode_item(lay, lay[0].x, lay[0].y) == 0);
    CHECK(hit_episode_item(lay, 0, 0) == -1);
    CHECK(hit_episode_item(lay, 639, 399) == -1);
    // layout_v_items is the shared geometry: 4 items must be identical to
    // the episode layout (the NewGame flow relies on that).
    std::array<MenuLayout, 4> v4;
    layout_v_items(640, 400, 4, 28, v4);
    CHECK(v4 == lay);

    // MenuDraw composition: element counts per scene + text bounds.
    SceneState s;
    s.set_window(640, 400);
    MenuDraw d;
    build_menu(s, 640, 400, d);
    CHECK(d.width == 640);
    CHECK(d.height == 400);
    CHECK(d.count == 7);  // title: logo + subtitle + 4 items + footer
    check_text_runs(d);
    check_centered(d, 640);

    s = SceneState::from_name("newgame");
    build_menu(s, 640, 400, d);
    CHECK(d.count == 6);  // title + 4 episode items + hint
    // Exactly one selected item, and it carries the box flag.
    int selected = -1;
    for (std::uint32_t i = 0; i < d.count; ++i)
        if (d.els[i].flags & kMenuSelected)
            selected = static_cast<int>(i);
    CHECK(selected == 1);  // element 0 is the heading; items are 1..4

    s = SceneState::from_name("levelintro");
    build_menu(s, 640, 400, d);
    CHECK(d.count == 3);  // level intro
    check_centered(d, 640);

    s = SceneState::from_name("pause");
    build_menu(s, 640, 400, d);
    CHECK(d.count == 5);  // PAUSED + 3 items + footer
    check_text_runs(d);
    check_centered(d, 640);
}

void test_options_flow() {
    // Open from the title (item 2 = OPTIONS).
    SceneState s;
    keydown(s, "down");
    keydown(s, "down");
    keydown(s, "return");
    CHECK(s.scene() == Scene::Options);
    CHECK(s.opt_tab() == 0);
    CHECK(s.opt_sel() == 0);
    CHECK(s.take_config_dirty() == false);  // entering is not an edit

    // Video tab: res scale 1 -> 2 -> 3 -> 4 -> 1 (wraps).
    keydown(s, "right");
    CHECK(s.cfg().video.res_scale == 2);
    CHECK(s.take_config_dirty() == true);
    CHECK(s.take_config_dirty() == false);  // consumed
    keydown(s, "right");
    keydown(s, "right");
    CHECK(s.cfg().video.res_scale == 4);
    keydown(s, "right");
    CHECK(s.cfg().video.res_scale == 1);  // wraps

    // Filter: nearest (default) -> integer -> linear -> nearest (wraps).
    keydown(s, "down");
    CHECK(s.opt_sel() == 1);
    keydown(s, "right");
    CHECK(s.cfg().video.scale_filter == 2);
    keydown(s, "right");
    CHECK(s.cfg().video.scale_filter == 0);
    keydown(s, "right");
    CHECK(s.cfg().video.scale_filter == 1);

    // Display mode + show fps.
    keydown(s, "down");
    keydown(s, "right");
    CHECK(s.cfg().video.fullscreen_mode == 1);
    keydown(s, "down");
    keydown(s, "left");
    CHECK(s.cfg().video.show_fps == false);

    // Up wraps within the tab (4 rows).
    keydown(s, "up");
    keydown(s, "up");
    keydown(s, "up");
    CHECK(s.opt_sel() == 0);
    keydown(s, "up");
    CHECK(s.opt_sel() == 3);  // wraps

    // Audio tab: volumes step by 10 with wrap; device row is inert.
    keydown(s, "2");
    CHECK(s.opt_tab() == 1);
    CHECK(s.opt_sel() == 3);  // row index preserved (clamped) on tab switch
    keydown(s, "up");
    keydown(s, "up");
    keydown(s, "up");
    CHECK(s.opt_sel() == 0);
    keydown(s, "right");  // 100 wraps to 0
    CHECK(s.cfg().audio.master_volume == 0);
    keydown(s, "left");   // 0 wraps to 100
    CHECK(s.cfg().audio.master_volume == 100);
    keydown(s, "down");
    keydown(s, "right");
    CHECK(s.cfg().audio.music_volume == 0);  // 100 wraps to 0
    keydown(s, "down");
    keydown(s, "down");
    CHECK(s.opt_sel() == 3);
    keydown(s, "right");
    CHECK(s.cfg().audio.music_on == false);
    keydown(s, "down");
    CHECK(s.opt_sel() == 4);  // OUTPUT DEVICE
    const bool dirty_before = s.take_config_dirty();
    (void)dirty_before;
    keydown(s, "right");
    CHECK(s.take_config_dirty() == false);  // the device row edited nothing
    CHECK(s.cfg().audio.device_id.empty());

    // Controls tab: 13 rows (sensitivity + 11 rebind actions + reset); the
    // row index is preserved on switch; sensitivity cycles in 0.5 steps.
    keydown(s, "3");
    CHECK(s.opt_tab() == 2);
    CHECK(s.opt_sel() == 4);  // 13 rows: row 4 stays valid (no clamp)
    for (int i = 0; i < 4; ++i)
        keydown(s, "up");  // walk back to row 0 (sensitivity)
    CHECK(s.opt_sel() == 0);
    keydown(s, "right");
    CHECK(s.cfg().controls.mouse_sensitivity == 1.5);
    keydown(s, "left");
    keydown(s, "left");
    CHECK(s.cfg().controls.mouse_sensitivity == 0.5);
    keydown(s, "left");
    CHECK(s.cfg().controls.mouse_sensitivity == 5.0);  // wraps

    // Gameplay tab: difficulty wraps 0..2; fog toggles.
    keydown(s, "4");
    CHECK(s.opt_tab() == 3);
    keydown(s, "right");
    CHECK(s.cfg().gameplay.difficulty == 2);  // regular -> hardcore
    keydown(s, "right");
    CHECK(s.cfg().gameplay.difficulty == 0);  // wraps to recruit
    keydown(s, "down");
    keydown(s, "right");
    CHECK(s.cfg().gameplay.fog == false);

    // "tab" wraps the tab row 3 -> 0; "1" jumps back.
    keydown(s, "tab");
    CHECK(s.opt_tab() == 0);
    keydown(s, "1");
    CHECK(s.opt_tab() == 0);

    // Esc returns to the scene it was opened from.
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Title);
}

void test_options_via_pause() {
    SceneState s = SceneState::from_name("game");
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Pause);
    // Navigate to the OPTIONS item (index 1) and confirm.
    keydown(s, "down");
    keydown(s, "return");
    CHECK(s.scene() == Scene::Options);
    CHECK(s.opt_return() == Scene::Pause);
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Pause);  // back to the pause, not the title
    keydown(s, "return");  // RESUME (item 0)
    CHECK(s.scene() == Scene::Game);
}

void test_options_mouse() {
    SceneState s;
    s.set_window(640, 400);
    keydown(s, "down");
    keydown(s, "down");
    keydown(s, "return");
    OptionsLayout lay;
    layout_options(640, 400, 5, lay);
    // Hit-testing sanity: each tab and row picks itself, empty space -1.
    for (int i = 0; i < 4; ++i)
        CHECK(hit_options_tab(lay, lay.tabs[i].x + 1, lay.tabs[i].y + 1) == i);
    for (int i = 0; i < 5; ++i)
        CHECK(hit_options_row(lay, lay.rows[i].x + 1, lay.rows[i].y + 1) == i);
    CHECK(hit_options_tab(lay, 5, 5) == -1);
    CHECK(hit_options_row(lay, 5, 5) == -1);
    CHECK(hit_options_row(lay, lay.rows[4].x + 1, lay.rows[4].y + 1) == 4);

    // Hovering a tab highlights it but does not switch; clicking does.
    mouse_move(s, lay.tabs[2].x + 5, lay.tabs[2].y + 5);
    CHECK(s.opt_tab_hover() == 2);
    CHECK(s.opt_tab() == 0);
    mouse_click(s, lay.tabs[2].x + 5, lay.tabs[2].y + 5);
    CHECK(s.opt_tab() == 2);
    CHECK(s.opt_tab_hover() == -1);  // resets on switch

    // The controls tab has one row, selected after the switch: clicking
    // the already-selected row cycles its value.
    mouse_click(s, lay.rows[0].x + 5, lay.rows[0].y + 5);
    CHECK(s.cfg().controls.mouse_sensitivity == 1.5);
    CHECK(s.take_config_dirty() == true);

    // Back on video: a click on a DIFFERENT row selects it (no change);
    // a second click on the selected row cycles the value.
    mouse_click(s, lay.tabs[0].x + 5, lay.tabs[0].y + 5);
    mouse_click(s, lay.rows[1].x + 5, lay.rows[1].y + 5);
    CHECK(s.opt_sel() == 1);
    CHECK(s.cfg().video.scale_filter == 1);  // default (nearest), untouched
    CHECK(s.take_config_dirty() == false);
    mouse_click(s, lay.rows[1].x + 5, lay.rows[1].y + 5);
    CHECK(s.cfg().video.scale_filter == 2);
    CHECK(s.take_config_dirty() == true);

    // Row hover is reported.
    mouse_move(s, lay.rows[0].x + 5, lay.rows[0].y + 5);
    CHECK(s.opt_hover() == 0);
    mouse_move(s, 5, 5);
    CHECK(s.opt_hover() == -1);

    // Menu composition: the video tab (4 rows) draws 10 elements:
    // heading + 4 tabs + 4 rows + footer. The audio tab has 5 rows.
    MenuDraw d;
    build_menu(s, 640, 400, d);
    CHECK(d.count == 1 + 4 + 4 + 1);
    SceneState a = SceneState::from_name("options:1");
    a.set_window(640, 400);
    build_menu(a, 640, 400, d);
    CHECK(d.count == 1 + 4 + 5 + 1);
    check_text_runs(d);
    check_centered(d, 640);
    // WS5: the audio rows are live (volumes + music apply at once); only
    // OUTPUT DEVICE stays stored-only (no hot device switch) and carries
    // the single "(PENDING)" row marker on the tab (the footer also
    // contains the word "PENDING" — match the parenthesized marker).
    int pending_rows = 0;
    bool pending_on_device = false;
    for (std::uint32_t i = 0; i < d.count; ++i) {
        const char* t = reinterpret_cast<const char*>(d.els[i].text);
        if (std::strstr(t, "(PENDING)")) {
            ++pending_rows;
            if (std::strstr(t, "OUTPUT DEVICE"))
                pending_on_device = true;
        }
    }
    CHECK(pending_rows == 1);
    CHECK(pending_on_device);
    // The video tab has no stored-only rows at all.
    SceneState vid = SceneState::from_name("options");
    vid.set_window(640, 400);
    build_menu(vid, 640, 400, d);
    int vid_pending = 0;
    for (std::uint32_t i = 0; i < d.count; ++i)
        if (std::strstr(reinterpret_cast<const char*>(d.els[i].text),
                        "(PENDING)"))
            ++vid_pending;
    CHECK(vid_pending == 0);
    // The video tab rows carry live values.
    SceneState v2 = SceneState::from_name("options");
    v2.set_window(640, 400);
    v2.cfg().video.res_scale = 3;
    build_menu(v2, 640, 400, d);
    bool saw_3x = false;
    for (std::uint32_t i = 0; i < d.count; ++i) {
        const char* t = reinterpret_cast<const char*>(d.els[i].text);
        if (std::strstr(t, "INTERNAL RESOLUTION  3x"))
            saw_3x = true;
    }
    CHECK(saw_3x);
}

void test_game_stub_and_hooks() {
    SceneState s = SceneState::from_name("game");
    CHECK(s.scene() == Scene::Game);
    CHECK(s.episode() == 0);
    CHECK(s.level() == 0);
    keydown(s, "escape");
    CHECK(s.scene() == Scene::Pause);  // WS4: pause, not title
    CHECK(SceneState::from_name("newgame").scene() == Scene::NewGame);
    CHECK(SceneState::from_name("levelintro").scene() == Scene::LevelIntro);
    CHECK(SceneState::from_name("bogus").scene() == Scene::Title);
    CHECK(SceneState::from_name("pause").scene() == Scene::Pause);
    CHECK(SceneState::from_name("options").scene() == Scene::Options);
    CHECK(SceneState::from_name("options").opt_return() == Scene::Title);
    CHECK(SceneState::from_name("options:2").opt_tab() == 2);
    CHECK(SceneState::from_name("options:9").opt_tab() == 0);
    CHECK(SceneState::from_name("optionssss").scene() == Scene::Options);
    // LevelIntro: any key or click enters the Game scene.
    SceneState li = SceneState::from_name("levelintro");
    mouse_click(li, 0, 0);
    CHECK(li.scene() == Scene::Game);
    // A loaded config is what the options screen edits.
    SceneState cs;
    Config in;
    in.video.res_scale = 3;
    in.gameplay.fog = false;
    cs.set_config(in);
    CHECK(cs.cfg().video.res_scale == 3);
    CHECK(cs.cfg().gameplay.fog == false);
    keydown(cs, "down");  // Title -> (HIGH SCORES) -> options
    keydown(cs, "down");
    keydown(cs, "return");
    CHECK(cs.scene() == Scene::Options);
    keydown(cs, "4");  // gameplay tab
    keydown(cs, "down");  // row 1 = FOG
    CHECK(cs.opt_sel() == 1);
    keydown(cs, "right");  // fog was false -> true
    CHECK(cs.cfg().gameplay.fog == true);
    CHECK(cs.take_config_dirty() == true);
}

void test_death_flow() {
    // WS8 slice 1: death screen + restart (1992 ex_died -> Died()). The app
    // flips Game -> Death when the sim reports player_dead(); confirm
    // restarts the level, Esc quits to Title.
    SceneState s = SceneState::from_name("game");
    CHECK(s.scene() == Scene::Game);
    s.notify_player_died();
    CHECK(s.scene() == Scene::Death);
    // notify only fires from the Game scene (Title is untouched).
    SceneState t;
    t.notify_player_died();
    CHECK(t.scene() == Scene::Title);
    // The restart request is one-shot, raised by the confirm.
    CHECK(s.take_level_restart() == false);
    keydown(s, "return");
    CHECK(s.scene() == Scene::Game);
    CHECK(s.take_level_restart() == true);
    CHECK(s.take_level_restart() == false);  // consumed
    // Esc quits to Title (the game-over stand-in).
    SceneState d = SceneState::from_name("death");
    CHECK(d.scene() == Scene::Death);
    keydown(d, "escape");
    CHECK(d.scene() == Scene::Title);
    // A click also restarts.
    SceneState d2 = SceneState::from_name("death");
    d2.set_window(640, 400);
    mouse_click(d2, 5, 5);
    CHECK(d2.scene() == Scene::Game);
    CHECK(d2.take_level_restart() == true);
    // App-driven game-over routes to Title.
    SceneState g = SceneState::from_name("death");
    g.notify_game_over();
    CHECK(g.scene() == Scene::Title);
    // The death screen composes: heading + two prompts, all centered.
    MenuDraw md;
    SceneState dr = SceneState::from_name("death");
    dr.set_window(640, 400);
    build_menu(dr, 640, 400, md);
    CHECK(md.count == 3);
    check_text_runs(md);
    check_centered(md, 640);
}

void test_score_flow() {
    // WS8 slice 2: level exit -> intermission -> next level (1992
    // ex_completed -> LevelCompleted). The app feeds the finished level's
    // tally; confirm advances (the app reloads via ensure_sim).
    SceneState s = SceneState::from_name("game");
    CHECK(s.scene() == Scene::Game);
    CHECK(s.level() == 0);
    s.set_level_stats(12, 5, 2, 34500);
    s.notify_level_completed();
    CHECK(s.scene() == Scene::Score);
    CHECK(s.stat_kills() == 12);
    CHECK(s.stat_treasures() == 5);
    CHECK(s.stat_secrets() == 2);
    CHECK(s.stat_score() == 34500);
    // notify only fires from the Game scene.
    SceneState t;
    t.notify_level_completed();
    CHECK(t.scene() == Scene::Title);
    // Confirm advances to the next level.
    keydown(s, "return");
    CHECK(s.scene() == Scene::Game);
    CHECK(s.level() == 1);
    // A click confirms too (harness-scored scene starts at level 0).
    SceneState c = SceneState::from_name("score");
    CHECK(c.scene() == Scene::Score);
    c.set_window(640, 400);
    mouse_click(c, 5, 5);
    CHECK(c.scene() == Scene::Game);
    CHECK(c.level() == 1);
    // Episode boundary: episode 1's last level (15) has no next -> the
    // episode-total screen (WS8 slice 3).
    SceneState e = SceneState::from_name("game");
    for (int i = 0; i < 15; ++i) {
        e.notify_level_completed();
        CHECK(e.scene() == Scene::Score);
        keydown(e, "return");
        CHECK(e.scene() == Scene::Game);
    }
    CHECK(e.level() == 15);
    e.notify_level_completed();
    keydown(e, "return");
    CHECK(e.scene() == Scene::EpisodeEnd);
    // The intermission composes: heading + 4 stat rows + prompt, centered.
    MenuDraw md;
    SceneState dr = SceneState::from_name("score");
    dr.set_window(640, 400);
    build_menu(dr, 640, 400, md);
    CHECK(md.count == 6);
    check_text_runs(md);
    check_centered(md, 640);
}

}  // namespace

// ------------------------------------------------------------ registration
static void test_menu_repeat() {
    g_current = "menu_repeat";
    MenuRepeat r;
    CHECK(r.tick(0) == 0);
    // Press: fires immediately, repeats at frame 16, then every 8 frames.
    int fired[40] = {0};
    for (int i = 0; i < 40; ++i)
        fired[i] = r.tick(kDirUp);
    CHECK(fired[0] == kDirUp);
    for (int i = 1; i < 16; ++i)
        CHECK(fired[i] == kDirNone);
    CHECK(fired[16] == kDirUp);
    CHECK(fired[24] == kDirUp);
    CHECK(fired[32] == kDirUp);
    CHECK(fired[39] == kDirNone);
    // Release fires nothing; a re-press fires immediately again.
    CHECK(r.tick(kDirNone) == kDirNone);
    CHECK(r.tick(kDirDown) == kDirDown);
    // reset drops the held state.
    r.reset();
    CHECK(r.tick(kDirNone) == kDirNone);
    CHECK(r.tick(kDirLeft) == kDirLeft);
    // A mid-hold direction change fires immediately.
    MenuRepeat r2;
    CHECK(r2.tick(kDirUp) == kDirUp);
    for (int i = 0; i < 5; ++i)
        r2.tick(kDirUp);
    CHECK(r2.tick(kDirDown) == kDirDown);
    // The synthetic keys the repeat emits navigate a real menu.
    SceneState t = SceneState::from_name("title");
    t.set_window(640, 400);
    MenuRepeat mr;
    auto feed = [&t](int d) {
        if (d == kDirNone)
            return;
        InputEvent ie;
        ie.kind = InputEvent::KeyDown;
        ie.key = d == kDirDown ? "down" : "up";
        t.on_input(ie);
    };
    for (int i = 0; i < 16; ++i)
        feed(mr.tick(kDirDown));  // frames 0..15: only the press fires
    CHECK(t.selection() == 1);
    for (int i = 0; i < 8; ++i)
        feed(mr.tick(kDirDown));  // frame 16: the first repeat
    CHECK(t.selection() == 2);
    feed(mr.tick(kDirNone));
    CHECK(t.selection() == 2);
}

// WS8 slice 3: the title HIGH SCORES item, and the episode-end -> name
// entry -> persisted table flow (highscores.json beside the config).
static void test_highscores_flow() {
    g_current = "highscores_flow";
    SceneState s;
    CHECK(s.scene() == Scene::Title);
    keydown(s, "down");
    CHECK(s.selection() == 1);
    keydown(s, "return");
    CHECK(s.scene() == Scene::HighScore);
    CHECK(s.high_score_mode() == SceneState::HighScoreMode::View);
    keydown(s, "return");  // view mode: any key goes back
    CHECK(s.scene() == Scene::Title);

    const char* tmp = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "";
    std::filesystem::path dir =
        (tmp && *tmp) ? std::filesystem::path(tmp)
                      : std::filesystem::temp_directory_path();
    const std::filesystem::path path = dir / "w3d_hs_flow.json";
    std::filesystem::remove(path);

    // Episode's last level -> EpisodeEnd -> name entry -> saved table.
    SceneState e = SceneState::from_name("game");
    e.set_highscores_path(path.string());
    e.set_level(SceneState::kEpisodes[0].first_level +
                SceneState::kEpisodes[0].count - 1);
    e.set_level_stats(12, 5, 2, 34500);
    e.notify_level_completed();
    CHECK(e.scene() == Scene::Score);
    keydown(e, "return");
    CHECK(e.scene() == Scene::EpisodeEnd);
    keydown(e, "return");  // 34500 qualifies against an empty table
    CHECK(e.scene() == Scene::HighScore);
    CHECK(e.high_score_mode() == SceneState::HighScoreMode::EnterName);
    keydown(e, "a");
    keydown(e, "b");
    CHECK(e.high_score_name() == "ab");
    keydown(e, "return");  // confirm: insert + save
    CHECK(e.high_score_mode() == SceneState::HighScoreMode::View);
    CHECK(e.high_scores().entries[0].score == 34500);
    CHECK(e.high_scores().entries[0].name == "ab");
    CHECK(std::filesystem::exists(path));

    // A fresh scene reloads the persisted table on entry.
    SceneState r;
    r.set_highscores_path(path.string());
    keydown(r, "down");
    keydown(r, "return");
    CHECK(r.scene() == Scene::HighScore);
    CHECK(r.high_scores().entries[0].score == 34500);

    // A zero score does not qualify (the table keeps its order).
    SceneState l = SceneState::from_name("game");
    l.set_highscores_path(path.string());
    l.set_level(SceneState::kEpisodes[0].first_level +
                SceneState::kEpisodes[0].count - 1);
    l.set_level_stats(0, 0, 0, 0);
    l.notify_level_completed();
    keydown(l, "return");
    CHECK(l.scene() == Scene::EpisodeEnd);
    keydown(l, "return");
    CHECK(l.scene() == Scene::HighScore);
    CHECK(l.high_score_mode() == SceneState::HighScoreMode::View);
    std::filesystem::remove(path);
}

void test_rebind_capture() {
    // WS9 inc 2: the Controls-tab capture UI (plan 4.4): action list,
    // press-a-key capture, modifier-only reject, conflict keep-old, Esc
    // cancel, reset-to-defaults, dirty-on-change.
    SceneState s = SceneState::from_name("options:2");
    CHECK(s.scene() == Scene::Options);
    CHECK(s.opt_tab() == 2);
    CHECK(s.rebind_action() == -1);
    // Row 1 = FORWARD; activating it (right) begins capture.
    keydown(s, "down");
    CHECK(s.opt_sel() == 1);
    keydown(s, "right");
    CHECK(s.rebind_action() == 0);  // capturing FORWARD
    // A modifier-only press is rejected (stay capturing, nothing bound).
    keydown(s, "left shift");
    CHECK(s.rebind_action() == 0);
    CHECK(s.cfg().controls.bindings.forward.empty());
    // A plain key binds (display-cased) and marks the config dirty.
    keydown(s, "g");
    CHECK(s.rebind_action() == -1);
    CHECK(s.cfg().controls.bindings.forward == "G");
    CHECK(s.take_config_dirty() == true);
    // Conflict: binding BACK to the key now effective for FORWARD ("G") is
    // rejected and keeps the old (empty) binding.
    keydown(s, "down");   // sel 2 = BACK
    keydown(s, "right");  // begin capture on BACK
    CHECK(s.rebind_action() == 1);
    keydown(s, "g");      // conflicts with FORWARD's G
    CHECK(s.rebind_action() == -1);
    CHECK(s.cfg().controls.bindings.back.empty());
    // Escape cancels capture; a second Escape closes Options.
    SceneState e = SceneState::from_name("options:2");
    keydown(e, "down");
    keydown(e, "right");
    CHECK(e.rebind_action() == 0);
    keydown(e, "escape");
    CHECK(e.rebind_action() == -1);
    CHECK(e.cfg().controls.bindings.forward.empty());
    keydown(e, "escape");
    CHECK(e.scene() == Scene::Title);
    // Reset row (12) clears every override.
    SceneState r = SceneState::from_name("options:2");
    r.cfg().controls.bindings.forward = "G";
    for (int i = 0; i < 12; ++i)
        keydown(r, "down");  // sel 12 = RESET BINDINGS
    CHECK(r.opt_sel() == 12);
    keydown(r, "right");
    CHECK(r.cfg().controls.bindings.forward.empty());
    CHECK(r.take_config_dirty() == true);
    // The Controls tab composes heading + 4 tabs + 13 rows + prompt = 19,
    // in idle and capture state alike.
    MenuDraw md;
    SceneState c = SceneState::from_name("options:2");
    c.set_window(640, 400);
    build_menu(c, 640, 400, md);
    CHECK(md.count == 19);
    SceneState cr = SceneState::from_name("rebind");
    CHECK(cr.rebind_action() == 0);
    build_menu(cr, 640, 400, md);
    CHECK(md.count == 19);
}

static Register r_title("title_flow", test_title_flow);
static Register r_rebindcap("rebind_capture", test_rebind_capture);
static Register r_mrep("menu_repeat", test_menu_repeat);
static Register r_nav("episode_navigation", test_episode_navigation);
static Register r_mouse("mouse_flow", test_mouse_flow);
static Register r_layout("menu_layout", test_menu_layout);
static Register r_opt("options_flow", test_options_flow);
static Register r_opa("options_via_pause", test_options_via_pause);
static Register r_omp("options_mouse", test_options_mouse);
static Register r_stub("game_stub_and_hooks", test_game_stub_and_hooks);
static Register r_death("death_flow", test_death_flow);
static Register r_score("score_flow", test_score_flow);
static Register r_hs("highscores_flow", test_highscores_flow);

// --------------------------------------------------------------------- WS7b
// The status-bar compositor (src/render/hud.cpp): synthetic tiles for the
// layout / LatchNumber / face / message semantics, plus a real-VGAGRAPH
// check that make_hud_tiles resolves the 1992 pic table.
#ifdef W3D_SCENE_HUD
#include <filesystem>
#include "render/hud.hpp"
#include "w3d/vga.hpp"

namespace {

using w3d::render::HudState;
using w3d::render::HudTile;
using w3d::render::HudTiles;

std::filesystem::path scene_game_dir() {
    if (const char* env = std::getenv("W3D_GAME_DIR"))
        return env;
#ifdef W3D_GAME_DIR_DEFAULT
    return W3D_GAME_DIR_DEFAULT;
#else
    return "C:/Program Files (x86)/Steam/steamapps/common/Wolfenstein 3D";
#endif
}

// A solid-color tile (w x h); the pixel storage lives in the owning struct.
void make_solid(std::vector<std::uint8_t>& px, int w, int h, uint8_t r,
                uint8_t g, uint8_t b) {
    px.assign(static_cast<std::size_t>(w) * h * 4, 0);
    for (int i = 0; i < w * h; ++i) {
        px[static_cast<std::size_t>(i) * 4 + 0] = r;
        px[static_cast<std::size_t>(i) * 4 + 1] = g;
        px[static_cast<std::size_t>(i) * 4 + 2] = b;
        px[static_cast<std::size_t>(i) * 4 + 3] = 255;
    }
}

// The synthetic bar: the background is 0x11/0x22/0x33; every element tile
// is a UNIQUE color so the test can tell exactly which 1992 element landed
// where. Digits: color 0x44+d; blank 0x00; faces 0x70+f; keys/weapon
// distinct (see the checks below).
struct HudTestTiles {
    HudTiles t{};
    std::vector<std::uint8_t> px_bar;
    std::vector<std::vector<std::uint8_t>> px_small;  // 28 small 8x8 tiles
    std::vector<std::vector<std::uint8_t>> px_face;   // 23 face tiles

    HudTestTiles() {
        make_solid(px_bar, 320, 40, 0x11, 0x22, 0x33);
        t.bar = {px_bar.data(), 320, 40};
        // 28 small tiles: weapon[4], key_no, key_gold, key_silver,
        // num_blank, num[10].
        px_small.resize(28);
        auto bind_small = [&](int i, uint8_t r, uint8_t g, uint8_t b) {
            make_solid(px_small[i], 8, 8, r, g, b);
            return HudTile{px_small[i].data(), 8, 8};
        };
        t.weapon[0] = bind_small(0, 0x10, 0, 0);
        t.weapon[1] = bind_small(1, 0x11, 0, 0);
        t.weapon[2] = bind_small(2, 0x12, 0, 0);
        t.weapon[3] = bind_small(3, 0x13, 0, 0);
        t.key_no = bind_small(4, 0x20, 0, 0);
        t.key_gold = bind_small(5, 0x21, 0, 0);
        t.key_silver = bind_small(6, 0x22, 0, 0);
        t.num_blank = bind_small(7, 0x00, 0, 0);
        for (int d = 0; d < 10; ++d)
            t.num[d] = bind_small(8 + d, static_cast<uint8_t>(0x40 + d), 0, 0);
        px_face.resize(23);
        for (int f = 0; f < 23; ++f) {
            make_solid(px_face[f], 10, 10,
                       static_cast<uint8_t>(0x70 + f), 0, 0);
            t.face[f] = {px_face[f].data(), 10, 10};
        }
    }
};

std::uint8_t px(const std::vector<std::uint8_t>& img, int w, int x, int y,
                int ch) {
    return img[(static_cast<std::size_t>(y) * w + x) * 4 + ch];
}

static void test_hud_layout_s1() {
    g_current = "hud_layout_s1";
    HudTestTiles tt;
    HudState st;
    st.health = 100;
    st.ammo = 8;
    st.weapon = 3;
    st.lives = 3;
    st.score = 42;
    st.mapon = 0;
    st.keys = 1;  // gold only
    st.faceframe = 1;
    std::vector<std::uint8_t> bar;
    w3d::render::compose_status_bar(tt.t, st, 1, bar);
    CHECK(bar.size() == 320u * 40u * 4u);
    const int W = 320;
    // Bar background where no element sits.
    CHECK(px(bar, W, 5, 30, 0) == 0x11);
    CHECK(px(bar, W, 165, 35, 2) == 0x33);
    // Level "1" (mapon 0): blank pad at tile 2 (x 16..24), digit "1"
    // (0x41) right-justified at tile 3 (x 24..32), rows 16..24.
    CHECK(px(bar, W, 20, 20, 0) == 0x00);  // blank pad
    CHECK(px(bar, W, 28, 20, 0) == 0x41);  // digit "1"
    // Score "42" in width 6 (tiles 6..11, x 48..96): pads x 48..80,
    // "4" (0x44) x 80..88, "2" (0x42) x 88..96.
    CHECK(px(bar, W, 60, 20, 0) == 0x00);
    CHECK(px(bar, W, 84, 20, 0) == 0x44);
    CHECK(px(bar, W, 92, 20, 0) == 0x42);
    // Lives "3" (0x43) at tile 14 (x 112..120).
    CHECK(px(bar, W, 116, 20, 0) == 0x43);
    // Health "100" (no pad): "1" (0x41) x 168..176, "0" x 176..184,
    // "0" x 184..192.
    CHECK(px(bar, W, 172, 20, 0) == 0x41);
    CHECK(px(bar, W, 180, 20, 0) == 0x40);
    CHECK(px(bar, W, 188, 20, 0) == 0x40);
    // Ammo "8" (0x48): pad x 216..224, digit x 224..232.
    CHECK(px(bar, W, 220, 20, 0) == 0x00);
    CHECK(px(bar, W, 228, 20, 0) == 0x48);
    // Weapon 3 (0x13) 8x8 at (256, 8).
    CHECK(px(bar, W, 260, 12, 0) == 0x13);
    // Gold key (0x21) at (240, 4); silver slot = no-key (0x20) at (240, 20).
    CHECK(px(bar, W, 244, 8, 0) == 0x21);
    CHECK(px(bar, W, 244, 24, 0) == 0x20);
    // Face: health 100, frame 1 -> face[1] (0x71) 10x10 at (136, 4).
    CHECK(px(bar, W, 140, 8, 0) == 0x71);
    // Outside the face box: still bar background.
    CHECK(px(bar, W, 148, 8, 0) == 0x11);

    // Death: health 0 -> face[21] (0x85).
    st.health = 0;
    w3d::render::compose_status_bar(tt.t, st, 1, bar);
    CHECK(px(bar, W, 140, 8, 0) == 0x70 + 21);
    // The health counter "0" right-justified in 3: blanks at tiles 21,22,
    // digit "0" (0x40) only at tile 23 (x 184..192).
    CHECK(px(bar, W, 172, 20, 0) == 0x00);
    CHECK(px(bar, W, 188, 20, 0) == 0x40);

    // Got-gatling (over any live health frame, under death).
    st.health = 50;
    st.faceGatling = true;
    w3d::render::compose_status_bar(tt.t, st, 1, bar);
    CHECK(px(bar, W, 140, 8, 0) == 0x70 + 22);

    // Score overflow: 1234567 in width 6 left-clips to "234567" — the
    // rightmost tile must be "7" (0x47).
    st.faceGatling = false;
    st.score = 1234567;
    w3d::render::compose_status_bar(tt.t, st, 1, bar);
    CHECK(px(bar, W, 92, 20, 0) == 0x47);
}

static void test_hud_face_stages() {
    g_current = "hud_face_stages";
    // 1992 DrawFace: stage = (100 - health) / 16 (health > 0).
    const int cases_h[8] = {100, 84, 67, 51, 35, 19, 1, 5};
    for (int h : cases_h) {
        HudTestTiles tt;
        HudState st;
        st.health = h;
        st.faceframe = 0;
        std::vector<std::uint8_t> bar;
        w3d::render::compose_status_bar(tt.t, st, 1, bar);
        const int stage = (100 - h) / 16;
        CHECK(px(bar, 320, 140, 8, 0) ==
              static_cast<std::uint8_t>(0x70 + stage * 3));
    }
}

static void test_hud_scale_s2() {
    g_current = "hud_scale_s2";
    HudTestTiles tt;
    HudState st;
    st.health = 100;
    st.ammo = 8;
    st.weapon = 1;
    st.lives = 3;
    st.score = 0;
    st.mapon = 5;  // level 6
    std::vector<std::uint8_t> bar;
    w3d::render::compose_status_bar(tt.t, st, 2, bar);
    CHECK(bar.size() == 640u * 80u * 4u);
    // Nearest-upscale: every pixel of an S x S block equals the source.
    // Level "6" (mapon 5): pad tile 2 = src x 16..23 -> dst 32..47, digit
    // tile 3 = src x 24..31 -> dst 48..63; rows 16..24 -> dst 32..48.
    CHECK(px(bar, 640, 11, 61, 0) == 0x11);  // bar bg block (src 5,30)
    CHECK(px(bar, 640, 57, 39, 0) == 0x46);  // level "6" (dst 48..63)
    CHECK(px(bar, 640, 40, 41, 0) == 0x00);  // blank pad (dst 32..47)
    // Weapon 1 at src (256..264, 8..16) -> dst x 512..528, y 16..32;
    // check the G channel (the tile is 0x11/0/0 and the bar bg R is 0x11 —
    // the G channel is what separates them).
    CHECK(px(bar, 640, 513, 17, 1) == 0x00);
}

static void test_hud_message_s1() {
    g_current = "hud_message_s1";
    // A 2-glyph "font": 'H' = 2x10 with only row 0, cols 0..1 set to 1;
    // 'i' = 1x10 with only row 5 set to 2. (VgaFont height = 10, like the
    // real small font.)
    w3d::VgaFont font;
    font.height = 10;
    font.glyphs['H'].width = 2;
    font.glyphs['H'].px.assign(20, 0);
    font.glyphs['H'].px[0] = 1;
    font.glyphs['H'].px[1] = 1;
    font.glyphs['i'].width = 1;
    font.glyphs['i'].px.assign(10, 0);
    font.glyphs['i'].px[5] = 2;
    // Bar: solid 0x55 (distinct from every palette channel below).
    std::vector<std::uint8_t> bar(320u * 40u * 4u, 0x55);
    w3d::render::compose_message(font, "Hi", 1, bar);
    const int W = 320;
    // 'H' at x 8..9, row 0: palette index 1 (0xAABBGGRR 0xffaa0000:
    // R=0, G=0, B=0xaa).
    CHECK(px(bar, W, 8, 0, 0) == 0x00);
    CHECK(px(bar, W, 9, 0, 2) == 0xaa);
    // Row 1 of 'H' is transparent: bar shows through.
    CHECK(px(bar, W, 8, 1, 0) == 0x55);
    // 'i' at x 10 (advance = 'H' width 2), row 5: palette index 2
    // (0xff00aa00: R=0, G=0xaa, B=0).
    CHECK(px(bar, W, 10, 5, 1) == 0xaa);
    // Start offset: x 0..7 untouched.
    CHECK(px(bar, W, 0, 0, 0) == 0x55);
    // Empty text: no-op.
    std::vector<std::uint8_t> bar2 = bar;
    w3d::render::compose_message(font, "", 1, bar2);
    CHECK(bar2 == bar);
}

static void test_hud_real_vgagraph() {
    g_current = "hud_real_vgagraph";
    const auto g = scene_game_dir();
    auto res = w3d::VgaGraph::load(g / "base" / "VGAHEAD.WL6",
                                   g / "base" / "VGAGRAPH.WL6",
                                   g / "base" / "VGADICT.WL6");
    CHECK(res.has_value());
    if (!res) {
        std::printf("  (load error: %s)\n", res.error().message.c_str());
        return;
    }
    HudTiles t;
    CHECK(w3d::render::make_hud_tiles(*res, t));
    // The 1992 bar art in the GOG VGAGRAPH (natural sizes — the compositor
    // places each at its 1992 anchor): 320x40 bar, 8x16 digits/blanks/keys,
    // 48x24 weapon icons, 24x32 faces.
    CHECK(t.bar.w == 320 && t.bar.h == 40);
    CHECK(t.num[0].w == 8 && t.num[0].h == 16);
    CHECK(t.num_blank.w == 8 && t.num_blank.h == 16);
    CHECK(t.weapon[0].w == 48 && t.weapon[0].h == 24);
    CHECK(t.key_gold.w == 8 && t.key_gold.h == 16);
    CHECK(t.face[0].w == 24 && t.face[0].h == 32);
    // The small font is decoded (height 10, printable glyphs non-empty).
    CHECK(t.message_font != nullptr);
    CHECK(t.message_font->height == 10);
    CHECK(t.message_font->glyph('A').width > 0);
}

static Register r_h1("hud_layout_s1", test_hud_layout_s1);
static Register r_h2("hud_face_stages", test_hud_face_stages);
static Register r_h3("hud_scale_s2", test_hud_scale_s2);
static Register r_h4("hud_message_s1", test_hud_message_s1);
static Register r_h5("hud_real_vgagraph", test_hud_real_vgagraph);
}  // namespace
#endif  // W3D_SCENE_HUD

int main() {
    for (const auto& c : cases()) {
        g_current = c.name;
        std::printf("[%s]\n", c.name);
        c.fn();
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
