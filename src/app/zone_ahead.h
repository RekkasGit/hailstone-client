#pragma once

// The next zone prepared (app/zone_prepare.h) on a thread of its own while the server still moves the player there:
// started when the server names the zone, taken by the load once OP_NewZone is here. It holds copies of all it reads
// and owns no GPU object, so nothing that happens meanwhile (a lost device, a camp, a refused zone) has to wait for it.

#include <functional>
#include <memory>
#include <string_view>
#include <thread>

#include "app/zone_prepare.h"

namespace hailstone::app {

class ZoneAhead {
public:
    ZoneAhead() = default;
    // Drops what is left and waits for the thread, at most for the step in hand. The pool and the renderer's module
    // must outlive this.
    ~ZoneAhead();
    ZoneAhead(const ZoneAhead&) = delete;
    ZoneAhead& operator=(const ZoneAhead&) = delete;

    // Replaces an earlier zone nobody took. False, and nothing starts, while a dropped one is still ending: two at once
    // would need the memory of both.
    bool start(ZoneInputs inputs, const GameDir& game, render::ZoneRenderer::Prepare build, core::WorkerPool* pool);
    // Whether a zone was started and neither taken nor dropped.
    bool started() const { return job_ != nullptr; }
    // The zone, waited for, when it is the one `now` would give; else it is dropped and this is null: the caller
    // prepares it itself. `land_ready` as ZonePrepareHooks's, but on this thread. Rethrows what preparing it threw.
    std::unique_ptr<PreparedZone> take(const ZoneInputs& now, const std::function<void(PreparedZone&)>& land_ready);
    // Lets the zone go without waiting: the thread frees it when its step in hand is done. Nothing without one.
    void drop(std::string_view why);

private:
    struct Job;
    std::shared_ptr<Job> job_;     // shared with the thread
    std::shared_ptr<Job> running_; // the thread's, also once taken or dropped
    std::thread thread_;
};

} // namespace hailstone::app
