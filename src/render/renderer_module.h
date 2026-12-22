#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "render/scene_abi.h"

namespace hailstone::render {

// Loads hailstone_<name> from `directory` (the installation's renderers folder) and nothing else, and checks its
// table. Throws std::runtime_error saying what is wrong with it.
// An accepted module stays loaded until the process ends: an exception it threw, or an object it made, may outlive
// everything that could own the library.
const SceneApi& load_renderer(const std::filesystem::path& directory, std::string_view name);

// What is wrong with a module's table; empty when it can be used. load_renderer's check, apart from the files.
std::string renderer_problem(const SceneApi* api, std::string_view name);

} // namespace hailstone::render
