#pragma once

#include <filesystem>
#include <string_view>

#include "render/renderer_module.h"

namespace hailstone::render {

inline constexpr std::string_view kDefaultRenderer = "vulkan";

// The renderer module of this run (display.renderer or --renderer), loaded before the window is opened. Throws when it
// cannot be used.
class RendererChoice {
public:
    explicit RendererChoice(std::string_view name); // from the installation's folder
    RendererChoice(std::string_view name, const std::filesystem::path& install);

    const SceneApi& scene() const { return *scene_; }
    std::string_view name() const { return scene_->name; }

private:
    const SceneApi* scene_ = nullptr;
};

} // namespace hailstone::render
