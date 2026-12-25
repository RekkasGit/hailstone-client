#include "game/login_scene_camera.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

#include "game/view_distance.h"

namespace hailstone::game {

namespace {

constexpr float kYaw = std::numbers::pi_v<float>; // 180 degrees: looks along -x
constexpr float kPitch = -4.0f * std::numbers::pi_v<float> / 180.0f;
constexpr float kMaxFov = 160.0f;
constexpr double kMargin = 0.05; // of the free area, on each side
constexpr double kMinDepth = 1e-6;
constexpr int kBisectSteps = 80;
constexpr int kFovBisectSteps = 60;
constexpr double kSearchLimit = 1e7;

struct CameraBasis {
    glm::dvec3 forward, right, up;
};

struct BoxCorners {
    std::array<double, 8> x, y, z; // relative to the box centre, in camera axes (right, up, forward)
};

struct AreaBounds {
    double ndc_x_lo, ndc_x_hi, ndc_y_lo, ndc_y_hi;
};

struct OffsetBounds {
    double lx = 0.0, ux = 0.0, ly = 0.0, uy = 0.0;
    bool depth_ok = true;
};

CameraBasis camera_basis() {
    const glm::vec3 forward_f{std::cos(kPitch) * std::cos(kYaw), std::cos(kPitch) * std::sin(kYaw), std::sin(kPitch)};
    const glm::vec3 right_f = glm::normalize(glm::cross(forward_f, glm::vec3(0.0f, 0.0f, 1.0f)));
    const glm::vec3 up_f = glm::cross(right_f, forward_f);
    return {glm::dvec3{forward_f}, glm::dvec3{right_f}, glm::dvec3{up_f}};
}

BoxCorners box_corners(const LoginCameraInput& in, const CameraBasis& basis, const glm::dvec3& center) {
    BoxCorners corners;
    for (int i = 0; i < 8; ++i) {
        const glm::dvec3 p{(i & 1) ? in.hi.x : in.lo.x, (i & 2) ? in.hi.y : in.lo.y, (i & 4) ? in.hi.z : in.lo.z};
        const glm::dvec3 q = p - center;
        corners.x[static_cast<std::size_t>(i)] = glm::dot(q, basis.right);
        corners.y[static_cast<std::size_t>(i)] = glm::dot(q, basis.up);
        corners.z[static_cast<std::size_t>(i)] = glm::dot(q, basis.forward);
    }
    return corners;
}

AreaBounds area_bounds(const SceneArea& area) {
    const double inner_x0 = area.x0 + kMargin * (area.x1 - area.x0);
    const double inner_x1 = area.x1 - kMargin * (area.x1 - area.x0);
    const double inner_y0 = area.y0 + kMargin * (area.y1 - area.y0);
    const double inner_y1 = area.y1 - kMargin * (area.y1 - area.y0);
    return {2.0 * inner_x0 - 1.0, 2.0 * inner_x1 - 1.0, 1.0 - 2.0 * inner_y1, 1.0 - 2.0 * inner_y0};
}

OffsetBounds offset_bounds(const BoxCorners& corners, const AreaBounds& area, int width, int height, double d,
                           float fov) {
    OffsetBounds b;
    const CameraFov angles = camera_fov(fov, width, height);
    const double tan_x = angles.tan_half_x;
    const double tan_y = angles.tan_half_y;
    double lx = -std::numeric_limits<double>::infinity();
    double ux = std::numeric_limits<double>::infinity();
    double ly = -std::numeric_limits<double>::infinity();
    double uy = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < 8; ++i) {
        const double depth = corners.z[i] + d;
        if (!(depth > kMinDepth)) b.depth_ok = false;
        lx = std::max(lx, corners.x[i] - area.ndc_x_hi * tan_x * depth);
        ux = std::min(ux, corners.x[i] - area.ndc_x_lo * tan_x * depth);
        ly = std::max(ly, corners.y[i] - area.ndc_y_hi * tan_y * depth);
        uy = std::min(uy, corners.y[i] - area.ndc_y_lo * tan_y * depth);
    }
    b.lx = lx;
    b.ux = ux;
    b.ly = ly;
    b.uy = uy;
    return b;
}

bool fits(const OffsetBounds& b) { return b.depth_ok && b.lx <= b.ux && b.ly <= b.uy; }

double fitting_distance(const BoxCorners& corners, const AreaBounds& area, int width, int height, double max_distance,
                        double min_distance) {
    const auto fits_at = [&](double d) {
        return fits(offset_bounds(corners, area, width, height, d, kStockFovUnits));
    };
    double hi = std::max({1.0, max_distance, min_distance});
    while (!fits_at(hi) && hi < kSearchLimit) hi *= 2.0;
    if (fits_at(0.0)) return 0.0;
    double lo = 0.0;
    for (int i = 0; i < kBisectSteps; ++i) {
        const double mid = (lo + hi) * 0.5;
        if (fits_at(mid)) hi = mid;
        else lo = mid;
    }
    return hi;
}

float smallest_fitting_fov(const BoxCorners& corners, const AreaBounds& area, int width, int height, double distance) {
    const auto fits_at = [&](double fov) {
        return fits(offset_bounds(corners, area, width, height, distance, static_cast<float>(fov)));
    };
    if (!fits_at(kMaxFov)) return kMaxFov;
    double lo = static_cast<double>(kStockFovUnits);
    double hi = static_cast<double>(kMaxFov);
    for (int i = 0; i < kFovBisectSteps; ++i) {
        const double mid = (lo + hi) * 0.5;
        if (fits_at(mid)) hi = mid;
        else lo = mid;
    }
    return static_cast<float>(hi);
}

} // namespace

LoginCamera login_scene_camera(const LoginCameraInput& in) {
    const CameraBasis basis = camera_basis();
    const glm::dvec3 center{(static_cast<double>(in.lo.x) + static_cast<double>(in.hi.x)) * 0.5,
                            (static_cast<double>(in.lo.y) + static_cast<double>(in.hi.y)) * 0.5,
                            (static_cast<double>(in.lo.z) + static_cast<double>(in.hi.z)) * 0.5};
    const BoxCorners corners = box_corners(in, basis, center);
    const AreaBounds area = area_bounds(in.area);
    const double fitting =
        fitting_distance(corners, area, in.width, in.height, in.max_distance, in.min_distance);
    float fov = kStockFovUnits;
    double distance = 0.0;
    if (fitting > static_cast<double>(in.max_distance)) {
        distance = static_cast<double>(in.max_distance);
        fov = smallest_fitting_fov(corners, area, in.width, in.height, distance);
    } else {
        distance = std::max(fitting, static_cast<double>(std::min(in.min_distance, in.max_distance)));
    }
    const OffsetBounds final = offset_bounds(corners, area, in.width, in.height, distance, fov);
    double ox = 0.0;
    double oy = 0.0;
    if (final.depth_ok) {
        // Sideways: the middle of the body on 50% of the window width, as far as the free area lets it move.
        const double wanted = glm::dot(glm::dvec3(in.middle) - center, basis.right);
        ox = final.lx <= final.ux ? std::clamp(wanted, final.lx, final.ux) : (final.lx + final.ux) * 0.5;
        oy = (final.ly + final.uy) * 0.5;
    }
    const glm::dvec3 position = center + basis.right * ox + basis.up * oy - basis.forward * distance;
    LoginCamera out;
    out.position =
        glm::vec3(static_cast<float>(position.x), static_cast<float>(position.y), static_cast<float>(position.z));
    out.yaw = kYaw;
    out.pitch = kPitch;
    out.fov_units = fov;
    out.distance = static_cast<float>(distance);
    return out;
}

} // namespace hailstone::game
