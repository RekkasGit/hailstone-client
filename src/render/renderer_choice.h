#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "render/renderer_module.h"

namespace hailstone::render {

inline constexpr std::string_view kDefaultRenderer = "vulkan";

// The renderer module of this run, loaded before the window is opened: the one asked for (display.renderer or
// --renderer), else Vulkan when that one is missing or does not belong to this build. Without that a saved name whose
// module has gone would stop every later start. Throws when Vulkan itself cannot be used.
class RendererChoice {
public:
    explicit RendererChoice(std::string_view name); // from the installation's folder
    RendererChoice(std::string_view name, const std::filesystem::path& install);

    const SceneApi& scene() const { return *scene_; }
    std::string_view name() const { return scene_->name; }
    // A sentence for the player when Vulkan took another renderer's place, else empty.
    const std::string& notice() const { return notice_; }

private:
    const SceneApi* scene_ = nullptr;
    std::string notice_;
};

} // namespace hailstone::render
