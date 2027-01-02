#pragma once

// The camera of each box a window showed, kept while the box is off the screen (docs/research/headless-boxes.md
// "Commands": the camera is the window's). The window has one camera for all its boxes, and a switch enters the zone
// again, which clears a part of it. In memory only: nothing of it is saved.

#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "game/cameras.h"
#include "game/iso_camera.h"

namespace hailstone::app {

struct BoxCamera {
    game::CameraSelection selection; // which camera, and its zoom
    float pitch = 0.0f;              // the view's tilt (radians)
    float orbit_pitch = 0.0f;        // the camera behind the player: its own tilt, and its turn about the player
    float orbit = 0.0f;
    float look = 0.0f;               // the mouse's turn from the box's heading
    std::array<game::GameCamera, 6> cameras{};
    game::IsoCamera iso;
};

// The selection to come back to. A knocked out character's view is overhead for as long as that lasts
// (`before_knockout`: the camera it had), and its box may be awake again by the time it is shown: kept as waking
// would put it back, its zoom too (the overhead view's own is 0, first person's in the camera behind the player).
inline game::CameraSelection selection_to_keep(game::CameraSelection s, std::optional<int> before_knockout,
                                               float max_distance) {
    if (before_knockout) game::select_camera(s, *before_knockout, max_distance);
    return s;
}

class BoxCameras {
public:
    // `box`'s camera as it leaves the screen.
    void keep(const std::string& box, const BoxCamera& camera) {
        last_ = box;
        cameras_.insert_or_assign(box, camera);
    }
    bool knows(const std::string& box) const { return cameras_.contains(box); }
    // The camera `box` is shown with: its own, or for one not shown before the last one's (the window's camera stays
    // as it was). None before any was kept.
    std::optional<BoxCamera> enter(const std::string& box) const {
        auto it = cameras_.find(box);
        if (it == cameras_.end()) it = cameras_.find(last_);
        return it == cameras_.end() ? std::nullopt : std::optional(it->second);
    }

private:
    std::map<std::string, BoxCamera> cameras_;
    std::string last_;
};

} // namespace hailstone::app
