#pragma once

#include "core/env.h"
#include <string_view>
#include <glm/mat4x4.hpp>

namespace hailstone::render {

inline glm::mat4 water_reflection(float height) {
    glm::mat4 mirror(1.0f);
    mirror[2][2] = -1.0f;
    mirror[3][2] = 2.0f * height;
    return mirror;
}

inline bool lighting_plus() {
    static const bool enabled = [] {
        const char* setting = core::env("LIGHTING_PLUS");
        return setting && std::string_view(setting) == "1";
    }();
    return enabled;
}

} // namespace hailstone::render
