#pragma once

// The project's own environment variables use HAILSTONE_<name>.

#include <cstdlib>
#include <string>
#include <string_view>

namespace hailstone::core {

// `get` is std::getenv but for the tests.
template <typename Get> const char* env(std::string_view name, Get&& get) {
    const std::string key = "HAILSTONE_" + std::string(name);
    return get(key.c_str());
}

inline const char* env(std::string_view name) {
    return env(name, [](const char* n) -> const char* { return std::getenv(n); });
}

} // namespace hailstone::core
