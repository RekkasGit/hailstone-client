#include "app/login_scene.h"

#include <atomic>
#include <chrono>
#include <exception>
#include <mutex>
#include <utility>

#include "core/log.h"
#include "game/spawn_heights.h"
#include "platform/crash_log.h"
#include "platform/thread_name.h"

namespace hailstone::app {

namespace {
using Clock = std::chrono::steady_clock;
long long ms(Clock::duration d) { return std::chrono::duration_cast<std::chrono::milliseconds>(d).count(); }
constexpr double kPrepareDelay = 0.25; // the option must stay wanted this long before preparing
} // namespace

struct LoginScenePrep::Job {
    GameDir game; // a copy: the files as they were when the login screen asked
    std::string zone; // the scene whose character archives are prepared
    bool read_characters = false;
    bool luclin = false;
    std::uint32_t race = 0;
    std::uint8_t gender = 0;
    const Clock::time_point began = Clock::now();
    std::atomic<bool> dropped{false}; // set under the mutex
    std::atomic<bool> idle{false};    // the thread is about to end, with nothing left to free
    std::mutex mutex; // guards everything below
    Result result;
    bool done = false;
    Clock::time_point ended;
};

LoginScenePrep::~LoginScenePrep() { wait_ended(); }

bool LoginScenePrep::start(const GameDir& game, bool read_characters, bool luclin, std::uint32_t race,
                           std::uint8_t gender, std::string_view zone) {
    drop();
    if (thread_.joinable()) {
        if (!running_->idle) return false;
        thread_.join();
    }
    auto job = std::make_shared<Job>();
    job->game = game;
    job->zone = std::string(zone);
    job->read_characters = read_characters;
    job->luclin = luclin;
    job->race = race;
    job->gender = gender;
    log::info("login scene: preparation begun (characters for {})", job->zone);
    thread_ = std::thread([job] {
        const platform::CrashStack crash_stack; // a report even when the stack runs out
        platform::name_thread("login scene");
        Result result;
        bool ok = true;
        try {
            auto text = [&](std::string_view file) {
                auto bytes = job->game.read(file);
                return bytes ? std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size())
                             : std::string();
            };
            result.heights = std::make_shared<const game::HeightTables>(
                game::parse_height_tables(text("racedata.txt"), text("Resources/moddat.ini")));
        } catch (const std::exception& e) {
            log::error("login scene: heights failed: {}", e.what());
            ok = false;
        } catch (...) {
            log::error("login scene: heights failed");
            ok = false;
        }
        if (ok && job->read_characters) {
            try {
                assets::CharacterArchiveCache cache(job->luclin);
                const auto library = cache.prepare(job->game, job->zone);
                if (library)
                    library->build_ahead(game::height_model_code(static_cast<std::int32_t>(job->race), job->gender));
                result.characters = std::move(cache);
            } catch (const std::exception& e) {
                log::error("login scene: characters failed: {}", e.what());
                result.characters.reset();
            } catch (...) {
                log::error("login scene: characters failed");
                result.characters.reset();
            }
        }
        Result leftover;
        {
            std::lock_guard lock(job->mutex);
            job->ended = Clock::now();
            if (job->dropped) leftover = std::move(result);
            else job->result = std::move(result);
            job->done = true;
        }
        leftover = {};
        log::info("login scene: preparation done in {} ms", ms(job->ended - job->began));
        job->idle = true;
    });
    running_ = job;
    job_ = std::move(job);
    return true;
}

bool LoginScenePrep::started() const { return job_ != nullptr; }

bool LoginScenePrep::ready() const {
    if (!job_) return false;
    std::lock_guard lock(job_->mutex);
    return job_->done;
}

LoginScenePrep::Result LoginScenePrep::take() {
    if (!job_) return {};
    Result result;
    {
        std::lock_guard lock(job_->mutex);
        if (!job_->done) return {};
        result = std::move(job_->result);
    }
    job_.reset();
    return result;
}

void LoginScenePrep::drop() {
    const auto job = std::exchange(job_, nullptr);
    if (!job) return;
    log::info("login scene: dropped after {} ms", ms(Clock::now() - job->began));
    Result built;
    std::lock_guard lock(job->mutex);
    job->dropped = true;
    if (job->done) built = std::move(job->result);
}

void LoginScenePrep::wait_ended() {
    drop();
    if (thread_.joinable()) thread_.join();
}

LoginSceneStep LoginSceneGate::step(const LoginSceneWish& wish, bool ready, double now_seconds) {
    if (!wish.on) {
        failed_.reset();
        standing_losses_ = 0;
        timer_armed_ = false;
        loading_ = false;
        if (state_ == State::Off) return LoginSceneStep::None;
        state_ = State::Off;
        return LoginSceneStep::Drop;
    }
    const auto failed_key = std::make_pair(wish.server, wish.scene);
    if (failed_ && failed_key != *failed_) {
        failed_.reset();
        standing_losses_ = 0;
    }
    const bool same = wish.server == server_ && wish.scene == scene_;
    const bool want = wish.on && wish.idle && wish.base_files && wish.has_look && wish.area &&
                      !(failed_ && failed_key == *failed_);
    switch (state_) {
    case State::Off:
        if (!want) {
            timer_armed_ = false;
            return LoginSceneStep::None;
        }
        if (!timer_armed_ || timer_server_ != wish.server || timer_scene_ != wish.scene) {
            timer_armed_ = true;
            timer_server_ = wish.server;
            timer_scene_ = wish.scene;
            timer_since_ = now_seconds;
            return LoginSceneStep::None;
        }
        if (now_seconds - timer_since_ < kPrepareDelay) return LoginSceneStep::None;
        if (!same) standing_losses_ = 0;
        state_ = State::Preparing;
        server_ = wish.server;
        scene_ = wish.scene;
        timer_armed_ = false;
        loading_ = false;
        return LoginSceneStep::Prepare;
    case State::Preparing:
        if (!wish.idle || !same) {
            if (!same) standing_losses_ = 0;
            state_ = State::Off;
            loading_ = false;
            timer_armed_ = false;
            return LoginSceneStep::Drop;
        }
        if (loading_) return LoginSceneStep::None;
        if (ready && want) {
            loading_ = true;
            return LoginSceneStep::Load;
        }
        return LoginSceneStep::None;
    case State::Loaded:
        if (!wish.idle || !same) {
            if (!same) standing_losses_ = 0;
            state_ = State::Off;
            loading_ = false;
            timer_armed_ = false;
            return LoginSceneStep::Drop;
        }
        return LoginSceneStep::None;
    }
    return LoginSceneStep::None;
}

void LoginSceneGate::loaded(bool ok) {
    loading_ = false;
    if (ok) {
        if (state_ != State::Off) state_ = State::Loaded;
        return;
    }
    if (state_ == State::Preparing || state_ == State::Loaded) failed_ = std::make_pair(server_, scene_);
    state_ = State::Off;
    timer_armed_ = false;
}

bool LoginSceneGate::device_lost(bool restart_requested, bool while_loading, bool retained) {
    if (state_ == State::Off) return true;
    const bool stands = retained && state_ == State::Loaded && !while_loading;
    loading_ = false;
    timer_armed_ = false;
    if (restart_requested) {
        if (stands) return false;
        state_ = State::Off;
        return true;
    }
    if (while_loading) {
        failed_ = std::make_pair(server_, scene_);
        standing_losses_ = 0;
        state_ = State::Off;
        return true;
    }
    if (state_ == State::Preparing) {
        state_ = State::Off;
        return true;
    }
    ++standing_losses_;
    if (standing_losses_ >= 2) failed_ = std::make_pair(server_, scene_);
    else if (stands) return false;
    state_ = State::Off;
    return true;
}

void LoginSceneGate::gone() {
    state_ = State::Off;
    loading_ = false;
    timer_armed_ = false;
}

bool LoginSceneGate::shown(const LoginSceneWish& wish) const {
    return state_ == State::Loaded && wish.on && wish.idle && wish.has_look && wish.area;
}

bool LoginSceneGate::side(const LoginSceneWish& wish) const {
    if (!wish.on || !wish.picked || wish.setup) return false;
    if (!wish.has_look) return true;
    if (!wish.base_files) return false;
    return !(failed_ && failed_->first == wish.server && failed_->second == wish.scene);
}

bool LoginSceneGate::note(const LoginSceneWish& wish) {
    return wish.on && wish.idle && wish.picked && !wish.has_look;
}

} // namespace hailstone::app
