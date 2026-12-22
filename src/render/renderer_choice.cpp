#include "render/renderer_choice.h"

#include "core/log.h"
#include "platform/paths.h"

namespace hailstone::render {

RendererChoice::RendererChoice(std::string_view name) : RendererChoice(name, platform::install_dir()) {}

RendererChoice::RendererChoice(std::string_view name, const std::filesystem::path& install) {
    const auto directory = install / "renderers";
    if (name.empty()) name = kDefaultRenderer;
    scene_ = &load_renderer(directory, name);
    log::info("Renderer: {}", scene_->name);
}

} // namespace hailstone::render
