// Add-on dependencies (core/addon_dependency.h, docs/addons.md "Dependencies"): the records' words, what is unmet,
// and which add-ons may start in what order. The manifest's requires and wants records are in
// tests/addon_manifest_test.cpp, installed.txt's in tests/addon_install_test.cpp.

#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "core/addon_dependency.h"

using namespace hailstone;

namespace {

AddonDependency dep(const std::string& text, bool required = true) {
    auto d = parse_addon_dependency(text, required);
    REQUIRE(d);
    return *d;
}

AddonNode node(const std::string& name, const char* version, std::vector<AddonDependency> deps = {},
               bool runnable = true) {
    AddonNode n;
    n.name = name;
    if (version) n.version = parse_version(version);
    n.runnable = runnable;
    n.dependencies = std::move(deps);
    return n;
}

const AddonUnmet* blocked(const AddonStartPlan& plan, const std::string& name) {
    for (const auto& [n, why] : plan.blocked)
        if (n == name) return &why;
    return nullptr;
}

} // namespace

TEST_CASE("addon_dependency: the record's words") {
    auto d = dep("buffcore");
    CHECK(d.name == "buffcore");
    CHECK_FALSE(d.min_version);
    CHECK(d.source.empty());

    d = dep("buffcore v1.2.0 github.com/owner/buffcore/tree/dev");
    CHECK(d.min_version_text == "v1.2.0");
    CHECK(d.source == "owner/buffcore#dev");
    CHECK(addon_dependency_text(d) == "buffcore v1.2.0 owner/buffcore#dev");
    CHECK(addon_dependency_text(dep(addon_dependency_text(d))) == addon_dependency_text(d));

    CHECK_FALSE(dep("x", false).required);
    for (const char* bad : {"", "  ", "-x", "x 1.0.0 owner/x more", "x owner/x 1.0.0", "x notalink", "x 1.0"})
        CHECK_FALSE(parse_addon_dependency(bad, true));
}

TEST_CASE("addon_dependency: unmet against what is installed") {
    const std::vector<AddonNode> present{node("BuffCore", "1.2.0"), node("byhand", nullptr)};
    CHECK_FALSE(addon_dependency_unmet(dep("buffcore"), present));
    CHECK_FALSE(addon_dependency_unmet(dep("buffcore 1.2.0"), present));
    CHECK_FALSE(addon_dependency_unmet(dep("buffcore 1.2.0-beta"), present));
    CHECK(addon_dependency_unmet(dep("buffcore 1.3.0"), present) == AddonDependencyProblem::TooOld);
    CHECK(addon_dependency_unmet(dep("other"), present) == AddonDependencyProblem::Missing);
    // One put in by hand has no version: it meets a record that asks for none.
    CHECK_FALSE(addon_dependency_unmet(dep("byhand"), present));
    CHECK(addon_dependency_unmet(dep("byhand 0.0.1"), present) == AddonDependencyProblem::TooOld);

    CHECK(addon_unmet_text(dep("buffcore 1.3.0"), AddonDependencyProblem::TooOld) == "needs buffcore 1.3.0 or later");
    CHECK(addon_unmet_text(dep("other"), AddonDependencyProblem::Missing) == "needs other, which is not installed");
}

TEST_CASE("addon_dependency: dependencies start first, ties by name") {
    const auto plan = plan_addon_start({node("zeta", "1.0.0"), node("app", "1.0.0", {dep("lib"), dep("zeta")}),
                                        node("LIB", "1.0.0", {dep("base")}), node("base", "1.0.0"),
                                        node("solo", "1.0.0")});
    CHECK(plan.blocked.empty());
    CHECK(plan.order == std::vector<std::string>{"base", "LIB", "zeta", "app", "solo"});
}

TEST_CASE("addon_dependency: a missing, old, switched-off or blocked dependency blocks what needs it") {
    const auto plan = plan_addon_start({
        node("a", "1.0.0", {dep("gone")}),
        node("b", "1.0.0", {dep("old 2.0.0")}),
        node("old", "1.0.0"),
        node("c", "1.0.0", {dep("off")}),
        node("off", "1.0.0", {}, false),
        node("d", "1.0.0", {dep("a")}),
        node("e", "1.0.0", {dep("gone", false), dep("off", false)}), // wanted only: still starts
        node("f", "1.0.0", {dep("a")}, false),                        // not runnable itself: not reported
    });
    CHECK(plan.order == std::vector<std::string>{"e", "old"});
    REQUIRE(blocked(plan, "a"));
    CHECK(blocked(plan, "a")->problem == AddonDependencyProblem::Missing);
    CHECK(blocked(plan, "b")->problem == AddonDependencyProblem::TooOld);
    CHECK(blocked(plan, "c")->problem == AddonDependencyProblem::NotRunning);
    REQUIRE(blocked(plan, "d"));
    CHECK(blocked(plan, "d")->problem == AddonDependencyProblem::NotRunning);
    CHECK(blocked(plan, "d")->dependency.name == "a");
    CHECK_FALSE(blocked(plan, "e"));
    CHECK_FALSE(blocked(plan, "f"));
    CHECK_FALSE(blocked(plan, "off"));
}

TEST_CASE("addon_dependency: a loop of requires blocks the loop; one outside it is not running") {
    const auto plan = plan_addon_start({node("a", "1.0.0", {dep("b")}), node("b", "1.0.0", {dep("c")}),
                                        node("c", "1.0.0", {dep("a")}), node("outside", "1.0.0", {dep("b")}),
                                        node("self", "1.0.0", {dep("self")}), node("fine", "1.0.0")});
    CHECK(plan.order == std::vector<std::string>{"fine"});
    for (const char* n : {"a", "b", "c", "self"}) {
        REQUIRE(blocked(plan, n));
        CHECK(blocked(plan, n)->problem == AddonDependencyProblem::Cycle);
    }
    REQUIRE(blocked(plan, "outside"));
    CHECK(blocked(plan, "outside")->problem == AddonDependencyProblem::NotRunning);
}

TEST_CASE("addon_dependency: a loop through wants only orders, and both start") {
    const auto plan = plan_addon_start({node("a", "1.0.0", {dep("b", false)}), node("b", "1.0.0", {dep("a", false)})});
    CHECK(plan.blocked.empty());
    CHECK(plan.order.size() == 2);
}
