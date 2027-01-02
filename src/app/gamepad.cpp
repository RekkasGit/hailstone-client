#include "app/gamepad.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

#include "core/config.h"

namespace hailstone::app {

const char* pad_mode_name(PadMode m) {
    switch (m) {
    case PadMode::Menu: return "menu";
    case PadMode::Cursor: return "cursor";
    default: return "game";
    }
}

std::optional<PadMode> pad_mode_by_name(std::string_view name) {
    if (name == "game") return PadMode::Game;
    if (name == "menu") return PadMode::Menu;
    if (name == "cursor") return PadMode::Cursor;
    return std::nullopt;
}

Gamepad::Gamepad(Config& config, std::filesystem::path path) : config_(config), path_(std::move(path)) { reload(); }

void Gamepad::reload() {
    reset_alerts();
    settings_.load(config_);
    bindings_.load(config_);
}

int Gamepad::cross_set() const { return active() && mode_ == PadMode::Game ? game::cross_set(*state_) : 0; }

bool Gamepad::set_setting(std::string_view name, float value) {
    if (name.starts_with("gamepad.")) name.remove_prefix(8);
    const auto previous = settings_.alerts.preset;
    if (!settings_.set(name, value)) return false;
    if (name == "enabled" || name.starts_with("rumble")) reset_alerts();
    // A slider can change every frame. Only switching to Custom or resetting can change several rows at once.
    if (name == "rumble_reset" || (previous != settings_.alerts.preset &&
                                   settings_.alerts.preset == game::PadPreset::Custom))
        settings_.save(config_);
    else if (auto v = settings_.get(name))
        config_.set(std::format("gamepad.{}", name), std::format("{}", *v));
    if (save_soon_) save_soon_();
    else if (!path_.empty()) config_.save(path_);
    return true;
}

std::optional<std::string> Gamepad::binding_text(std::string_view input) const {
    auto in = game::parse_pad_input(input);
    if (!in) return std::nullopt;
    if (auto a = bindings_.binding(*in)) return game::pad_action_text(*a);
    if (in->chord & (game::kChordLT | game::kChordRT)) return std::string();
    return game::pad_action_text(game::default_pad_action(*in));
}

bool Gamepad::set_binding_text(std::string_view input, std::string_view action) {
    auto in = game::parse_pad_input(input);
    if (!in) return false;
    if (action.empty()) {
        bindings_.set_binding(*in, std::nullopt);
    } else {
        auto a = game::parse_pad_action(action);
        if (!a) return false;
        bindings_.set_binding(*in, *a);
    }
    save_bindings();
    return true;
}

bool Gamepad::set_cross_slot(int set, int slot, int bar, int button) {
    if (!bindings_.set_cross(set, slot, {bar, button})) return false;
    save_bindings();
    return true;
}

void Gamepad::request_focus(std::string window) {
    mode_ = PadMode::Menu;
    std::erase(focus_requests_, window);
    focus_requests_.push_back(std::move(window));
}

std::vector<std::string> Gamepad::take_focus_requests() { return std::exchange(focus_requests_, {}); }

bool Gamepad::rumble(float low, float high, int ms) {
    if (!rumble_ || !std::isfinite(low) || !std::isfinite(high)) return false;
    if (ms <= 0 || (low <= 0 && high <= 0)) {
        alerts_.cancel_pattern();
        if (!rumble_(0, 0, 0)) return false;
        rumbling_ = false;
        return true;
    }
    if (!active() || !settings_.rumble || !settings_.alerts.intensity) return false;
    const float scale = static_cast<float>(settings_.alerts.intensity) / 100.0f;
    if (!rumble_(std::clamp(low, 0.0f, 1.0f) * scale, std::clamp(high, 0.0f, 1.0f) * scale,
                 std::min(ms, kMaxRumbleMs))) return false;
    rumbling_ = true;
    return true;
}

void Gamepad::reset_alerts() {
    alerts_ = {};
    if (rumbling_) rumble(0, 0, 0);
}

bool Gamepad::alerts_enabled() const {
    return active() && state_->rumble_supported && settings_.rumble && settings_.alerts.intensity > 0 &&
           settings_.alerts.preset != game::PadPreset::Disabled;
}

void Gamepad::update_alerts(const game::PadAlertSnapshot& frame, bool focused, std::uint64_t now_ms) {
    if (pad_generation_ != state_->generation) {
        // The window stopped the old device. Never send its remaining pulses (or its stop) to the new one.
        pad_generation_ = state_->generation;
        rumbling_ = false;
        alerts_ = {};
    }
    const bool playing = frame.ready && focused && active() && state_->rumble_supported;
    if ((in_play_ && !playing) || (rumbling_ && !focused)) reset_alerts();
    in_play_ = playing;
    if (!playing || !alerts_enabled()) return;
    if (auto pulse = alerts_.update(frame, settings_.alerts, now_ms))
        if (!rumble(pulse->low, pulse->high, pulse->ms)) alerts_.cancel_pattern();
}

void Gamepad::save_bindings() {
    bindings_.save(config_);
    if (!path_.empty()) config_.save(path_);
}

} // namespace hailstone::app
