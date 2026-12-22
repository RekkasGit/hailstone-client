#include "render/renderer_module.h"

#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

#include "core/path_utf8.h"
#include "platform/shared_library.h"

namespace hailstone::render {
namespace {

// Never destroyed: see load_renderer.
std::vector<platform::SharedLibrary>& kept_modules() {
    static auto* kept = new std::vector<platform::SharedLibrary>;
    return *kept;
}

} // namespace

std::string renderer_problem(const SceneApi* api, std::string_view name) {
    if (!api) return "it has no scene interface";
    // Only the version may be read until it is known to be this one.
    if (api->version != kSceneVersion)
        return std::format("it has scene interface {}, the client needs {}", api->version, kSceneVersion);
    if (!api->name || api->name != name)
        return std::format("it is the renderer \"{}\"", api->name ? api->name : "");
    if (!api->prepare || !api->record || !api->services) return "its scene interface is incomplete";
    return {};
}

const SceneApi& load_renderer(const std::filesystem::path& directory, std::string_view name) {
    // A name, never a path: hailstone.ini and the command line give it.
    if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos)
        throw std::runtime_error("renderer module: invalid name (lowercase letters, digits and underscores only)");
    if (directory.empty()) throw std::runtime_error("renderer module: no renderers folder");
    const auto path = std::filesystem::absolute(
        directory / ("hailstone_" + std::string(name) + std::string(platform::shared_library_suffix())));
    platform::SharedLibrary library(path);
    if (!library.loaded())
        throw std::runtime_error(std::format("renderer module {} cannot be loaded: {}", path_utf8(path), library.error()));
    const auto entry = reinterpret_cast<SceneEntry>(library.symbol(kSceneSymbol));
    const SceneApi* api = entry ? entry() : nullptr;
    if (const auto problem = renderer_problem(api, name); !problem.empty())
        throw std::runtime_error(std::format("renderer module {} cannot be used: {}", path_utf8(path), problem));
    kept_modules().push_back(std::move(library));
    return *api;
}

} // namespace hailstone::render
