#pragma once

// The login screen scene's camera: looks along -x, pitch -4 degrees, stock field of view, and frames the model's
// box inside the free area the script leaves for it. The area is x0, y0, x1, y1 in 0..1 of the window (y down).

#include <glm/glm.hpp>

namespace hailstone::game {

struct SceneArea {
    float x0, y0, x1, y1;
};
struct LoginCameraInput {
    glm::vec3 lo, hi;   // the model's box in the world
    glm::vec3 middle;   // the body's middle: the model root in x/y, the box's middle in z
    SceneArea area;
    int width, height;
    float min_distance, max_distance;
};
struct LoginCamera {
    glm::vec3 position;
    float yaw, pitch, fov_units, distance;
};

LoginCamera login_scene_camera(const LoginCameraInput& in);

} // namespace hailstone::game
