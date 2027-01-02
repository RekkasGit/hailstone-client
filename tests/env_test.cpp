#include <doctest/doctest.h>

#include <map>
#include <string>

#include "core/env.h"

using namespace hailstone;

TEST_CASE("core::env reads only HAILSTONE_<name>, even when the old variable is set") {
    std::map<std::string, std::string> vars;
    auto get = [&](const char* n) -> const char* {
        auto it = vars.find(n);
        return it == vars.end() ? nullptr : it->second.c_str();
    };
    CHECK(core::env("VECTORS_DIR", get) == nullptr);
    vars["NMSC_VECTORS_DIR"] = "/old";
    CHECK(core::env("VECTORS_DIR", get) == nullptr);
    vars["HAILSTONE_VECTORS_DIR"] = "/new";
    REQUIRE(core::env("VECTORS_DIR", get) != nullptr);
    CHECK(std::string(core::env("VECTORS_DIR", get)) == "/new");
    vars["HAILSTONE_VECTORS_DIR"] = "";
    REQUIRE(core::env("VECTORS_DIR", get) != nullptr); // set but empty is still set, as getenv says
    CHECK(std::string(core::env("VECTORS_DIR", get)).empty());
}
