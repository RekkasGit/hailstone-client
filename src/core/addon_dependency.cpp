#include "core/addon_dependency.h"

#include <algorithm>

#include "core/addon_manifest.h"
#include "core/addon_source.h"
#include "core/ascii_case.h"

namespace hailstone {

namespace {

std::vector<std::string_view> words(std::string_view text) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
        std::size_t j = i;
        while (j < text.size() && text[j] != ' ' && text[j] != '\t') ++j;
        if (j > i) out.push_back(text.substr(i, j - i));
        i = j;
    }
    return out;
}

const AddonNode* find_node(const std::vector<AddonNode>& nodes, std::string_view name) {
    for (const auto& n : nodes)
        if (iequals(n.name, name)) return &n;
    return nullptr;
}

bool name_less(const AddonNode* a, const AddonNode* b) { return icompare(a->name, b->name) < 0; }

} // namespace

std::optional<AddonDependency> parse_addon_dependency(std::string_view text, bool required) {
    const auto w = words(text);
    if (w.empty() || w.size() > 3 || !addon_name_ok(w[0])) return std::nullopt;
    AddonDependency dep;
    dep.name = std::string(w[0]);
    dep.required = required;
    std::size_t i = 1;
    if (i < w.size()) {
        if (auto v = parse_version(w[i])) {
            dep.min_version = std::move(*v);
            dep.min_version_text = std::string(w[i]);
            ++i;
        }
    }
    if (i < w.size()) {
        // Only GitHub sources are taken, as for a pasted link; the manifest's own form is owner/repo[@tag|#branch].
        auto source = parse_addon_link(w[i]);
        if (!source) return std::nullopt;
        dep.source = addon_source_text(*source);
        ++i;
    }
    if (i != w.size()) return std::nullopt;
    return dep;
}

std::string addon_dependency_text(const AddonDependency& dep) {
    std::string text = dep.name;
    if (dep.min_version) text += " " + dep.min_version_text;
    if (!dep.source.empty()) text += " " + dep.source;
    return text;
}

std::optional<AddonDependencyProblem> addon_dependency_unmet(const AddonDependency& dep,
                                                             const std::vector<AddonNode>& present) {
    const AddonNode* n = find_node(present, dep.name);
    if (!n) return AddonDependencyProblem::Missing;
    if (dep.min_version && (!n->version || compare_versions(*n->version, *dep.min_version) < 0))
        return AddonDependencyProblem::TooOld;
    return std::nullopt;
}

AddonStartPlan plan_addon_start(const std::vector<AddonNode>& nodes) {
    std::vector<const AddonNode*> sorted;
    sorted.reserve(nodes.size());
    for (const auto& n : nodes) sorted.push_back(&n);
    std::stable_sort(sorted.begin(), sorted.end(), name_less);

    // Whether each add-on may start, by a depth-first walk over required dependencies. A required edge back into the
    // walk is a cycle, which blocks every add-on on it that the walk has not yet settled.
    enum class Mark { None, Walking, Startable, Blocked };
    std::vector<Mark> mark(nodes.size(), Mark::None);
    std::vector<std::optional<AddonUnmet>> why(nodes.size());
    const auto index_of = [&](const AddonNode* n) { return static_cast<std::size_t>(n - nodes.data()); };

    struct Frame {
        std::size_t index;
        const AddonDependency* via;
    };
    std::vector<Frame> stack;
    const auto settle = [&](const AddonNode* n, auto&& self) -> bool {
        const std::size_t i = index_of(n);
        if (mark[i] == Mark::Startable) return true;
        if (mark[i] == Mark::Blocked || mark[i] == Mark::Walking) return false;
        if (!n->runnable) {
            mark[i] = Mark::Blocked;
            return false;
        }
        mark[i] = Mark::Walking;
        stack.push_back({i, nullptr});
        for (const auto& dep : n->dependencies) {
            if (!dep.required) continue;
            if (auto problem = addon_dependency_unmet(dep, nodes)) {
                why[i] = AddonUnmet{dep, *problem};
                break;
            }
            const std::size_t di = index_of(find_node(nodes, dep.name));
            stack.back().via = &dep;
            if (mark[di] == Mark::Walking) {
                // Every add-on on the loop, from the dependency round to this one, needs itself.
                auto at = std::find_if(stack.begin(), stack.end(), [&](const Frame& f) { return f.index == di; });
                for (; at != stack.end(); ++at)
                    if (!why[at->index]) why[at->index] = AddonUnmet{*at->via, AddonDependencyProblem::Cycle};
                break;
            }
            if (!self(&nodes[di], self)) {
                if (!why[i]) why[i] = AddonUnmet{dep, AddonDependencyProblem::NotRunning};
                break;
            }
        }
        stack.pop_back();
        mark[i] = why[i] ? Mark::Blocked : Mark::Startable;
        return !why[i];
    };
    for (const AddonNode* n : sorted) settle(n, settle);

    // The order: a post-order walk over required and wanted dependencies that may start, names in order. A wanted
    // edge back into the walk (only wanted ones can still form a loop) is passed over.
    AddonStartPlan plan;
    std::vector<int> placed(nodes.size(), 0); // 0 not yet, 1 walking, 2 placed
    const auto place = [&](const AddonNode* n, auto&& self) -> void {
        const std::size_t i = index_of(n);
        if (placed[i] != 0 || mark[i] != Mark::Startable) return;
        placed[i] = 1;
        std::vector<const AddonNode*> deps;
        for (const auto& dep : n->dependencies)
            if (const AddonNode* d = find_node(nodes, dep.name)) deps.push_back(d);
        std::stable_sort(deps.begin(), deps.end(), name_less);
        for (const AddonNode* d : deps) self(d, self);
        placed[i] = 2;
        plan.order.push_back(n->name);
    };
    for (const AddonNode* n : sorted) place(n, place);
    for (const AddonNode* n : sorted) {
        const std::size_t i = index_of(n);
        if (why[i]) plan.blocked.emplace_back(n->name, *why[i]);
    }
    return plan;
}

std::string addon_unmet_text(const AddonDependency& dep, AddonDependencyProblem problem) {
    const std::string wanted = dep.min_version ? dep.name + " " + dep.min_version_text + " or later" : dep.name;
    switch (problem) {
    case AddonDependencyProblem::Missing: return "needs " + wanted + ", which is not installed";
    case AddonDependencyProblem::TooOld: return "needs " + wanted;
    case AddonDependencyProblem::NotRunning: return "needs " + dep.name + ", which is not running";
    case AddonDependencyProblem::Cycle: return "needs itself through " + dep.name;
    }
    return "needs " + wanted;
}

} // namespace hailstone
