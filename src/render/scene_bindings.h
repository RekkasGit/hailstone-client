#pragma once

// Private bridge for scene resource constructors. The client creates
// resources through Display. Only the recording adapter needs the context.
#include "render/display.h"
#include "render/scene_services.h"

namespace hailstone::render {

class SceneBindings {
public:
    static VkContext& context(Display& display);
};

template<class T, class... Args>
std::unique_ptr<T> Display::make_scene(Args&&... args) {
    return std::make_unique<T>(SceneBindings::context(*this), std::forward<Args>(args)...);
}
template<class T, class... Args>
std::unique_ptr<T> Display::make_resource(Args&&... args) {
    return make_scene_resource<T>(SceneBindings::context(*this), std::forward<Args>(args)...);
}

} // namespace hailstone::render
