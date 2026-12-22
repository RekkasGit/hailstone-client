#include "render/renderer_choice.h"

#include <format>
#include <stdexcept>

#include "core/log.h"
#include "platform/paths.h"

namespace hailstone::render {

RendererChoice::RendererChoice(std::string_view name) : RendererChoice(name, platform::install_dir()) {}

RendererChoice::RendererChoice(std::string_view name, const std::filesystem::path& install) {
    const auto directory = install / "renderers";
    if (name.empty()) name = kDefaultRenderer;
    if (name != kDefaultRenderer) {
        try {
            scene_ = &load_renderer(directory, name);
        } catch (const std::runtime_error& e) {
            log::warn("Renderer \"{}\": {}; using {}", name, e.what(), kDefaultRenderer);
            notice_ = std::format("The renderer \"{}\" cannot be used, so Hailstone is drawing with Vulkan. To stop this "
                                  "message, set display.renderer=vulkan in hailstone.ini.", name);
        }
    }
    if (!scene_) scene_ = &load_renderer(directory, kDefaultRenderer);
    log::info("Renderer: {}", scene_->name);
}

} // namespace hailstone::render
