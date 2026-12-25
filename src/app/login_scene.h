#pragma once

// The login screen's 3D scene: preparing its files on a thread of its own (LoginScenePrep) and deciding when the
// option, the selected character, the free area and the graphics device want it (LoginSceneGate). The scene's GPU
// objects are made on the main thread from what LoginScenePrep took; the archives are not touched on the preparing
// thread after they are handed over.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "assets/character.h"
#include "core/game_dir.h"
#include "game/spawn_heights.h"

namespace hailstone::app {

class LoginScenePrep {
public:
    ~LoginScenePrep();
    LoginScenePrep() = default;
    LoginScenePrep(const LoginScenePrep&) = delete;
    LoginScenePrep& operator=(const LoginScenePrep&) = delete;

    struct Result {
        std::optional<assets::CharacterArchiveCache> characters;
        std::shared_ptr<const game::HeightTables> heights;
    };

    // False, and nothing starts, while a dropped one is still ending. Copies GameDir for the thread; an error is
    // logged and leaves no characters in the result. The character archives are prepared for `zone`, the scene the
    // load will use.
    bool start(const GameDir& game, bool read_characters, bool luclin, std::uint32_t race, std::uint8_t gender,
               std::string_view zone);
    bool started() const;
    // The job has finished, with a result or with an error.
    bool ready() const;
    // Takes the result without waiting. Called before ready, it gives an empty result and leaves the job in place.
    Result take();
    // Lets the job go without waiting: the thread frees its result when its step in hand is done.
    void drop();
    // Drops what is left and joins the thread.
    void wait_ended();

private:
    struct Job;
    std::shared_ptr<Job> job_;
    std::shared_ptr<Job> running_;
    std::thread thread_;
};

// What the login screen asks for this frame. The script's free area (scene_area) sets `area`; `picked` says a row
// is selected (for the "log in once" note).
struct LoginSceneWish {
    bool on = false, idle = false, base_files = false, has_look = false, area = false, picked = false;
    // first_start or transient: the card stays in the middle for the setup steps and a test login.
    bool setup = false;
    std::string server;
    std::string scene; // display.select_scene's raw value
};
// What on the login screen keeps the scene away (LoginSceneWish::idle).
struct LoginSceneBusy {
    bool login = false;        // a login or a connection runs, or the view waits for one
    bool setup = false;        // the first-start setup or a test login
    bool box_launching = false; // boxes of a set start or run from this window: they need the GPU
    bool box = false;          // a box's own process, a box is shown, or the zone of the last one is kept
};
constexpr bool login_scene_idle(const LoginSceneBusy& b) {
    return !b.login && !b.setup && !b.box_launching && !b.box;
}
enum class LoginSceneStep { None, Prepare, Load, Drop };

class LoginSceneGate {
public:
    LoginSceneStep step(const LoginSceneWish& wish, bool ready, double now_seconds);
    void loaded(bool ok);
    // `retained`: the renderer puts its objects back itself (Display::retains_resources), so a standing scene stays
    // up through a restart and a first loss. True when nothing of the scene may stay: the caller unloads what is left.
    bool device_lost(bool restart_requested, bool while_loading, bool retained);
    void gone(); // gone: unloaded by someone else
    bool shown(const LoginSceneWish& wish) const;
    // The login card stands at the left: the option is on, a row is picked, not the first-start setup or a test
    // login, and either the character has no saved look yet (the note stays) or the scene may load for this
    // (server, scene). Busy or not does not matter, so the card does not jump while a login runs.
    bool side(const LoginSceneWish& wish) const;
    static bool note(const LoginSceneWish& wish);

private:
    enum class State { Off, Preparing, Loaded };
    State state_ = State::Off;
    std::string server_;
    std::string scene_;
    std::optional<std::pair<std::string, std::string>> failed_; // the (server, scene) that failed
    bool timer_armed_ = false;
    std::string timer_server_;
    std::string timer_scene_;
    double timer_since_ = 0.0;
    bool loading_ = false;
    int standing_losses_ = 0;
};

} // namespace hailstone::app
