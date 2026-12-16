// w3d game/input.cpp — reference keymap implementation (M5).
#include "game/input.hpp"

#include <string>

namespace w3d::game {

namespace {
// SDL key names are matched case-insensitively: SDL3 3.4.x reports
// "Up"/"W"/"Left Ctrl" (capitalized), SDL2/X11 report "up"/"ArrowUp".
std::string lower(const char* s) {
    std::string r(s);
    for (char& c : r)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return r;
}
}  // namespace

std::uint8_t movement_key_mask(const char* key, const KeyOverrides* ov) {
    const std::string k = lower(key);
    // WS9 inc 3: installed overrides win (plan 4.4 layering).
    if (ov) {
        if (!ov->forward.empty() && k == lower(ov->forward.c_str()))
            return kFwd;
        if (!ov->back.empty() && k == lower(ov->back.c_str()))
            return kBwd;
        if (!ov->turn_left.empty() && k == lower(ov->turn_left.c_str()))
            return kLeft;
        if (!ov->turn_right.empty() && k == lower(ov->turn_right.c_str()))
            return kRight;
        if (!ov->strafe_left.empty() && k == lower(ov->strafe_left.c_str()))
            return kStrafeL;
        if (!ov->strafe_right.empty() && k == lower(ov->strafe_right.c_str()))
            return kStrafeR;
    }
    // Built-in table: an overridden action's PRIMARY stops working (the
    // override replaces it) while its secondaries stay active.
    if ((!ov || ov->forward.empty()) && (k == "arrowup" || k == "up"))
        return kFwd;
    if (k == "w" || k == "z")
        return kFwd;
    if ((!ov || ov->back.empty()) && (k == "arrowdown" || k == "down"))
        return kBwd;
    if (k == "s")
        return kBwd;
    if ((!ov || ov->turn_left.empty()) && (k == "arrowleft" || k == "left"))
        return kLeft;
    if (k == "a")
        return kLeft;
    if ((!ov || ov->turn_right.empty()) && (k == "arrowright" || k == "right"))
        return kRight;
    if (k == "d")
        return kRight;
    if ((!ov || ov->strafe_left.empty()) && k == "q")
        return kStrafeL;
    if ((!ov || ov->strafe_right.empty()) && k == "e")
        return kStrafeR;
    if (k == "control" || k == "ctrl" || k == "left ctrl" ||
        k == "right ctrl")
        return kRun;  // 1992 bt_run: held Ctrl doubles the move scale
    return 0;
}

int one_shot_event(const char* key, const KeyOverrides* ov) {
    const std::string k = lower(key);
    if (ov) {
        if (!ov->fire.empty() && k == lower(ov->fire.c_str()))
            return 1;
        if (!ov->activate.empty() && k == lower(ov->activate.c_str()))
            return 2;
    }
    if ((!ov || ov->fire.empty()) && k == "f")
        return 1;
    if ((!ov || ov->activate.empty()) && (k == "space" || k == " "))
        return 2;
    // 1992 keys 1..4 select weapon 0..3 (SimInput.selectweapon).
    if (k.size() == 1 && k[0] >= '1' && k[0] <= '4')
        return (k[0] - '1') + 3;
    return 0;
}

void LiveInput::set_overrides(const KeyOverrides& o) {
    ov_ = o;
    has_ov_ = true;
}

void LiveInput::clear_overrides() {
    ov_ = KeyOverrides{};
    has_ov_ = false;
}

void LiveInput::on_key(const char* key, bool down) {
    const KeyOverrides* ov = has_ov_ ? &ov_ : nullptr;
    const std::uint8_t m = movement_key_mask(key, ov);
    if (m) {
        if (down)
            held_ |= m;
        else
            held_ &= ~m;
        return;
    }
    if (down) {
        const int ev = one_shot_event(key, ov);
        if (ev == 1) {
            // 1992 bt_attack: down edge fires once; the HELD state drives
            // MG/chaingun auto-repeat (shoot_held) — both set here.
            shoot_ = true;
            fire_held_ = true;
        } else if (ev == 2) {
            activate_ = true;
        } else if (ev >= 3) {
            select_ = ev - 3;  // 1992 keys 1..4 -> weapon 0..3
        }
    } else if (one_shot_event(key, ov) == 1) {
        fire_held_ = false;
    }
}

void LiveInput::release_shoot() { fire_held_ = false; }

void LiveInput::set_sensitivity(double s) {
    sensitivity_ = s > 0.0 ? s : 1.0;
}

void LiveInput::on_mouse(double xrel) { dx_ += xrel * sensitivity_; }

void LiveInput::shoot() {
    // 1992 bt_attack: the down edge is the fire edge AND starts the hold
    // (release comes via release_shoot() on the mouse-up event).
    shoot_ = true;
    fire_held_ = true;
}

void LiveInput::on_gamepad_button(int button, bool down) {
    if (button < 0 || button > 15)
        return;
    const std::uint16_t bit = static_cast<std::uint16_t>(1u << button);
    if (down) {
        if (gpad_btn_ & bit)
            return;  // already held: no re-fire
        gpad_btn_ |= bit;
        if (button == gamepad::kSouth) {
            shoot_ = true;
            fire_held_ = true;  // WS7a: A held drives MG/chaingun auto-fire
        } else if (button == gamepad::kEast) {
            activate_ = true;
        }
    } else {
        gpad_btn_ &= ~bit;
        if (button == gamepad::kSouth)
            fire_held_ = false;
    }
}

void LiveInput::on_gamepad_axis(int axis, float value) {
    const float dz = gamepad::kDeadzone;
    if (axis == gamepad::kLeftX) {
        std::uint8_t bits = 0;
        if (value < -dz)
            bits = kLeft;
        else if (value > dz)
            bits = kRight;
        gpad_mov_ =
            static_cast<std::uint8_t>((gpad_mov_ & ~(kLeft | kRight)) | bits);
    } else if (axis == gamepad::kLeftY) {
        std::uint8_t bits = 0;
        if (value < -dz)
            bits = kFwd;  // pushed up
        else if (value > dz)
            bits = kBwd;  // pushed down
        gpad_mov_ =
            static_cast<std::uint8_t>((gpad_mov_ & ~(kFwd | kBwd)) | bits);
    }
}

void LiveInput::clear_gamepad() {
    gpad_btn_ = 0;
    gpad_mov_ = 0;
    fire_held_ = false;  // a disconnect is a release of the fire button
}

int LiveInput::gamepad_direction() const {
    // Stick takes precedence over the D-pad (finer control).
    if (gpad_mov_ & kFwd)
        return gamepad::kDirUp;
    if (gpad_mov_ & kBwd)
        return gamepad::kDirDown;
    if (gpad_mov_ & kLeft)
        return gamepad::kDirLeft;
    if (gpad_mov_ & kRight)
        return gamepad::kDirRight;
    if (gpad_btn_ & (1u << gamepad::kDpadUp))
        return gamepad::kDirUp;
    if (gpad_btn_ & (1u << gamepad::kDpadDown))
        return gamepad::kDirDown;
    if (gpad_btn_ & (1u << gamepad::kDpadLeft))
        return gamepad::kDirLeft;
    if (gpad_btn_ & (1u << gamepad::kDpadRight))
        return gamepad::kDirRight;
    return gamepad::kDirNone;
}

SimInput LiveInput::take() {
    SimInput in;
    // Keyboard and gamepad (WS6) share the movement mask.
    const std::uint8_t held =
        static_cast<std::uint8_t>(held_ | gpad_mov_);
    in.forward = held & kFwd;
    in.backward = held & kBwd;
    in.turn_left = held & kLeft;
    in.turn_right = held & kRight;
    in.strafe_left = held & kStrafeL;
    in.strafe_right = held & kStrafeR;
    in.run = held & kRun;
    // Mouse: the accumulated (sensitivity-scaled) relative x of this tick
    // is the 1992 controlx contribution, truncated to an int (C cast).
    in.mouse_turn = static_cast<std::int16_t>(dx_);
    dx_ = 0.0;
    in.shoot = shoot_;
    in.activate = activate_;
    // WS7a: the 1992 bt_attack hold (MG/chaingun auto-fire) and the
    // 1..4 weapon-select one-shots.
    in.shoot_held = fire_held_;
    in.selectweapon = select_;
    shoot_ = false;
    activate_ = false;
    select_ = -1;
    return in;
}

}  // namespace w3d::game
