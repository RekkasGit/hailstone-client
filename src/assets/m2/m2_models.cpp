#include "assets/m2/m2_models.h"

#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <system_error>
#include <unordered_map>

#include <glm/gtc/matrix_transform.hpp>

#include "assets/gltf_mesh.h"
#include "assets/m2/m2.h"
#include "assets/m2/override_text.h"
#include "assets/mpq/mpq_archive_set.h"
#include "assets/texture_overrides.h"
#include "assets/zone_hooks.h"
#include "core/float_chars.h"
#include "core/game_dir.h"
#include "core/log.h"
#include "core/path_utf8.h"

namespace hailstone::assets {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// The lines of `text` without comments, numbered from 1, the empty ones left out.
std::vector<std::pair<std::size_t, std::string_view>> lines_of(std::string_view text) {
    std::vector<std::pair<std::size_t, std::string_view>> out;
    std::size_t number = 0;
    while (!text.empty()) {
        ++number;
        const auto end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (const auto hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        line = trim(line);
        if (!line.empty()) out.emplace_back(number, line);
    }
    return out;
}

std::string_view as_text(const std::vector<std::byte>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// The file of `dir` named `name` in any case, or nullopt.
std::optional<std::filesystem::path> file_in(const std::filesystem::path& dir, std::string_view name) {
    std::error_code ec;
    const std::string want = lower(name);
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && lower(path_utf8(it->path().filename())) == want) return it->path();
    return std::nullopt;
}

std::optional<std::filesystem::path> folder_in(const std::filesystem::path& dir, std::string_view name) {
    std::error_code ec;
    const std::string want = lower(name);
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && lower(path_utf8(it->path().filename())) == want) return it->path();
    return std::nullopt;
}

std::string base_name(std::string_view name) {
    if (const auto slash = name.find_last_of("\\/"); slash != std::string_view::npos) name.remove_prefix(slash + 1);
    return std::string(name);
}

// An M2 and its skin, as bytes, to the static mesh; `where` names it in errors. `replaceable`, when set, is the file
// drawn in every replaceable texture slot.
std::optional<Mesh> mesh_of(const std::vector<std::byte>& m2, const std::optional<std::vector<std::byte>>& skin,
                            const std::string& where, std::string* error, const std::string& replaceable = {}) {
    std::string why;
    auto model = read_m2(m2, &why);
    if (model && !replaceable.empty())
        for (M2Texture& t : model->textures)
            if (t.type != 0 || t.file.empty()) {
                t.type = 0;
                t.file = replaceable;
            }
    if (!model) {
        if (error) *error = why;
        return std::nullopt;
    }
    if (!skin) {
        if (error) *error = "no skin file (" + m2_skin_name(base_name(where)) + ")";
        return std::nullopt;
    }
    const auto s = read_m2_skin(*skin, &why);
    if (!s) {
        if (error) *error = why;
        return std::nullopt;
    }
    std::vector<std::string> skipped;
    auto mesh = m2_static_mesh(*model, *s, &skipped, &why);
    if (!mesh) {
        if (error) *error = why;
        return std::nullopt;
    }
    for (const std::string& reason : skipped) log::info("M2 {}: left out {}", where, reason);
    if (mesh->indices.empty()) {
        if (error) *error = "nothing of it is drawn";
        return std::nullopt;
    }
    return mesh;
}

std::optional<Mesh> load_m2_mesh(const std::filesystem::path& path, std::string* error,
                                 const std::string& replaceable = {}) {
    const auto bytes = read_file(path);
    if (!bytes) {
        if (error) *error = "cannot be read";
        return std::nullopt;
    }
    std::optional<std::vector<std::byte>> skin;
    if (auto skin_path = file_in(path.parent_path(), m2_skin_name(path_utf8(path.filename()))))
        skin = read_file(*skin_path);
    return mesh_of(*bytes, skin, path_utf8(path.filename()), error, replaceable);
}

std::optional<Mesh> load_m2ref_mesh(const std::filesystem::path& path, std::string* error) {
    const auto bytes = read_file(path);
    if (!bytes) {
        if (error) *error = "cannot be read";
        return std::nullopt;
    }
    std::string why;
    const auto ref = parse_m2ref(as_text(*bytes), &why);
    if (!ref) {
        if (error) *error = why;
        return std::nullopt;
    }
    std::optional<Mesh> mesh;
    if (!ref->model.empty()) {
        const auto archives = mpq_archives();
        if (!archives) {
            if (error) *error = "names a model in the archive folder, and assets.mpq is not set or does not open";
            return std::nullopt;
        }
        const auto m2 = archives->read(ref->model);
        if (!m2) {
            if (error) *error = "the archive folder has no " + ref->model;
            return std::nullopt;
        }
        mesh = mesh_of(*m2, archives->read(m2_skin_name(ref->model)), ref->model, error, ref->texture);
    } else {
        mesh = load_m2_mesh(path.parent_path() / ref->file, error, ref->texture);
    }
    if (mesh) place_by_ref(*mesh, *ref);
    return mesh;
}

// The pack's m2/eq_item_model_overrides.txt, read: its blocks by number, and each model once it is asked for.
struct ItemIndex {
    std::uint64_t generation = 0; // the pack's (TextureOverrides::generation) it was made for
    std::optional<std::filesystem::path> folder;
    std::map<std::uint32_t, EqItemModelOverride> entries;

    // The models read so far for this pack: each number's mesh, or null when it could not be read (logged once).
    mutable std::mutex meshes_mutex;
    mutable std::map<std::uint32_t, std::shared_ptr<const Mesh>> meshes;
};

std::mutex item_index_mutex;
std::shared_ptr<const ItemIndex> item_index_now;

// The index for the pack in use, made again each time the pack is set (TextureOverrides::generation).
std::shared_ptr<const ItemIndex> item_index() {
    const std::uint64_t generation = texture_overrides().generation();
    std::lock_guard lock(item_index_mutex);
    if (item_index_now && item_index_now->generation == generation) return item_index_now;
    const std::filesystem::path pack = texture_overrides().folder();
    auto index = std::make_shared<ItemIndex>();
    index->generation = generation;

    if (!pack.empty()) {
        index->folder = folder_in(pack, "m2");
        // The folder of before, with its IT<n>.m2ref files: no longer read.
        if (folder_in(pack, "items"))
            log::warn("the texture pack's items/ folder is not read; item models are [model <n>] blocks of "
                      "m2/eq_item_model_overrides.txt (docs/m2wmo.md \"Item models\")");
    }
    if (index->folder) {
        if (const auto list = file_in(*index->folder, "eq_item_model_overrides.txt")) {
            if (const auto bytes = read_file(*list)) {
                std::vector<std::string> problems;
                for (EqItemModelOverride& o : parse_eq_item_model_overrides(as_text(*bytes), &problems))
                    index->entries[static_cast<std::uint32_t>(o.number)] = std::move(o);
                for (const std::string& p : problems) log::warn("m2/eq_item_model_overrides.txt: {}", p);
            } else {
                log::warn("m2/eq_item_model_overrides.txt cannot be read");
            }
        }
        log::info("m2/eq_item_model_overrides.txt: {} item models", index->entries.size());
    }
    item_index_now = index;
    return index;
}

// The mesh of `o`, placed, its texture in the replaceable slots; nullopt with `error` set when it cannot be read.
std::optional<Mesh> override_mesh(const EqItemModelOverride& o, const std::optional<std::filesystem::path>& folder,
                                  std::string* error) {
    // A name in the archive folder, else a file in m2/: by its name in any case, else as a path under it.
    if (const auto archives = mpq_archives()) {
        std::optional<std::vector<std::byte>> m2;
        try {
            m2 = archives->read(o.m2model);
        } catch (const std::exception& e) {
            log::warn("m2/eq_item_model_overrides.txt: {}: {}", o.m2model, e.what());
        }
        if (m2) return mesh_of(*m2, archives->read(m2_skin_name(o.m2model)), o.m2model, error, o.m2texture);
    }
    std::optional<std::filesystem::path> path;
    if (folder) {
        path = file_in(*folder, o.m2model);
        if (!path) {
            const std::u8string utf8(o.m2model.begin(), o.m2model.end());
            std::filesystem::path relative(utf8);
            if (!relative.is_absolute() && !relative.has_root_name()) {
                std::error_code ec;
                if (std::filesystem::is_regular_file(*folder / relative, ec)) path = *folder / relative;
            }
        }
    }
    if (!path) {
        if (error) *error = "neither the archive folder nor m2/ has " + o.m2model;
        return std::nullopt;
    }
    return load_m2_mesh(*path, error, o.m2texture);
}

// The mesh of IT<number>, read once for the pack; null when the pack has none for it or it does not read.
std::shared_ptr<const Mesh> item_mesh_of(std::uint32_t number) {
    const auto index = item_index();
    const auto it = index->entries.find(number);
    if (it == index->entries.end() || it->second.m2model.empty()) return nullptr;
    {
        std::lock_guard lock(index->meshes_mutex);
        if (const auto m = index->meshes.find(number); m != index->meshes.end()) return m->second;
    }
    // Read outside the lock: two threads may both read it, and the first one kept is used.
    std::string why;
    std::shared_ptr<const Mesh> made;
    if (auto mesh = override_mesh(it->second, index->folder, &why)) {
        M2Ref place;
        place.scale = it->second.scale;
        place.turn = it->second.turn;
        place.roll = it->second.roll;
        place.tilt = it->second.tilt;
        place.offset = it->second.offset;
        place_by_ref(*mesh, place);
        mesh->name = "IT" + std::to_string(number);
        made = std::make_shared<const Mesh>(std::move(*mesh));
    }
    std::lock_guard lock(index->meshes_mutex);
    const auto [slot, fresh] = index->meshes.try_emplace(number, made);
    if (fresh && !made) log::warn("m2/eq_item_model_overrides.txt: [model {}]: {}", number, why);
    return slot->second;
}

} // namespace

std::optional<M2Ref> parse_m2ref(std::string_view text, std::string* error) {
    M2Ref ref;
    auto fail = [&](std::size_t line, const std::string& why) -> std::optional<M2Ref> {
        if (error) *error = "line " + std::to_string(line) + ": " + why;
        return std::nullopt;
    };
    for (const auto& [number, line] : lines_of(text)) {
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) return fail(number, "not key = value");
        const std::string key = lower(trim(line.substr(0, eq)));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key == "model") {
            ref.model = std::string(value);
        } else if (key == "file") {
            const std::u8string utf8(value.begin(), value.end());
            ref.file = std::filesystem::path(utf8);
            if (ref.file.is_absolute() || ref.file.has_root_name())
                return fail(number, "file must be relative to the .m2ref");
        } else if (key == "scale") {
            const auto v = finite_float_from_text<float>(value);
            if (!v || *v <= 0.0f) return fail(number, "scale is not a positive number");
            ref.scale = *v;
        } else if (key == "texture") {
            ref.texture = std::string(value);
        } else if (key == "turn" || key == "roll" || key == "tilt") {
            const auto v = finite_float_from_text<float>(value);
            if (!v) return fail(number, key + " is not a number");
            (key == "turn" ? ref.turn : key == "roll" ? ref.roll : ref.tilt) = *v;
        } else if (key == "offset") {
            std::string_view rest = value;
            for (int i = 0; i < 3; ++i) {
                rest = trim(rest);
                const auto end = std::min(rest.find_first_of(" \t"), rest.size());
                const auto v = finite_float_from_text<float>(rest.substr(0, end));
                if (!v) return fail(number, "offset is not three numbers");
                ref.offset[i] = *v;
                rest.remove_prefix(end);
            }
            if (!trim(rest).empty()) return fail(number, "offset is not three numbers");
        } else if (key == "kind") {
            const std::string k = lower(value);
            if (k == "other") ref.kind = HeldKind::Other;
            else if (k == "blade") ref.kind = HeldKind::Blade;
            else if (k == "shield") ref.kind = HeldKind::Shield;
            else if (k == "whip") ref.kind = HeldKind::Whip;
            else return fail(number, "kind is not other, blade, shield or whip");
        } else {
            return fail(number, "unknown key " + key);
        }
    }
    if (ref.model.empty() == ref.file.empty()) {
        if (error) *error = "needs one of model = (a name in the archive folder) or file = (an .m2 beside it)";
        return std::nullopt;
    }
    return ref;
}

std::vector<EqItemModelOverride> parse_eq_item_model_overrides(std::string_view text, std::vector<std::string>* problems) {
    std::vector<EqItemModelOverride> out;
    auto problem = [&](std::size_t line, const std::string& why) {
        if (problems) problems->push_back("line " + std::to_string(line) + ": " + why);
    };
    for (const OverrideBlock& block : parse_override_blocks(text, problems)) {
        const std::string name = "[" + block.kind + " " + std::to_string(block.number) + "]";
        if (block.kind != "model") {
            problem(block.line, name + " is not a [model <n>] block; skipped");
            continue;
        }
        EqItemModelOverride o;
        o.number = block.number;
        bool ok = true;
        auto bad = [&](const OverrideKey& k, const std::string& why) {
            problem(k.line, name + " " + k.key + ": " + why + "; the block is left out");
            ok = false;
        };
        for (const OverrideKey& k : block.keys) {
            const std::string& key = k.key;
            if (key == "m2model") {
                o.m2model = k.value;
            } else if (key == "m2texture") {
                o.m2texture = k.value;
            } else if (key == "scale") {
                const auto v = override_float(k.value);
                if (!v || *v <= 0.0f) bad(k, "not a positive number");
                else o.scale = *v;
            } else if (key == "turn" || key == "roll" || key == "tilt") {
                const auto v = override_float(k.value);
                if (!v) bad(k, "not a number");
                else (key == "turn" ? o.turn : key == "roll" ? o.roll : o.tilt) = *v;
            } else if (key == "offset") {
                const auto v = override_vec3(k.value);
                if (!v) bad(k, "not three numbers (x y z)");
                else o.offset = *v;
            } else if (key == "kind") {
                const std::string v = lower(k.value);
                if (v == "other") o.kind = HeldKind::Other;
                else if (v == "blade") o.kind = HeldKind::Blade;
                else if (v == "shield") o.kind = HeldKind::Shield;
                else if (v == "whip") o.kind = HeldKind::Whip;
                else bad(k, "not other, blade, shield or whip");
            } else if (key == "item_visual") {
                const auto v = override_number(k.value);
                if (!v) bad(k, "not a number from 1 to 2147483647");
                else o.item_visual = *v;
            } else if (key.size() == 7 + 8 && key.starts_with("effect") && key[6] >= '0' && key[6] <= '4' &&
                       key.substr(7) == "_m2model") {
                if (k.value.empty()) bad(k, "no model (a name, or none)");
                else o.effects[static_cast<std::size_t>(key[6] - '0')].m2model = k.value;
            } else if (key.size() == 7 + 6 && key.starts_with("effect") && key[6] >= '0' && key[6] <= '4' &&
                       key.substr(7) == "_scale") {
                const auto v = override_float(k.value);
                if (!v || *v <= 0.0f) bad(k, "not a positive number");
                else o.effects[static_cast<std::size_t>(key[6] - '0')].scale = *v;
            } else {
                problem(k.line, name + ": unknown key " + key + "; skipped");
            }
        }
        if (!ok) continue;
        if (o.m2model.empty() && static_cast<std::uint32_t>(o.number) >= kFirstExtraItemModel) {
            problem(block.line, name + ": from " + std::to_string(kFirstExtraItemModel) +
                                    " up a model needs m2model; the block is left out");
            continue;
        }
        out.push_back(std::move(o));
    }
    return out;
}

std::vector<AddedObject> parse_placements(std::string_view text, std::vector<std::string>* problems) {
    std::vector<AddedObject> out;
    for (const auto& [number, line] : lines_of(text)) {
        std::vector<std::string_view> words;
        for (std::size_t at = 0; at < line.size();) {
            while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) ++at;
            std::size_t end = at;
            while (end < line.size() && line[end] != ' ' && line[end] != '\t') ++end;
            if (end > at) words.push_back(line.substr(at, end - at));
            at = end;
        }
        auto problem = [&, n = number](const std::string& why) {
            if (problems) problems->push_back("line " + std::to_string(n) + ": " + why);
        };
        if (words.size() < 4 || words.size() > 6) {
            problem("expected <model file> <x> <y> <z> [turn [scale]]");
            continue;
        }
        AddedObject o;
        o.file = std::string(words[0]);
        bool ok = true;
        float values[5] = {0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
        for (std::size_t i = 1; i < words.size(); ++i) {
            const auto v = finite_float_from_text<float>(words[i]);
            if (!v) {
                problem("'" + std::string(words[i]) + "' is not a number");
                ok = false;
                break;
            }
            values[i - 1] = *v;
        }
        if (!ok) continue;
        if (values[4] <= 0.0f) {
            problem("scale is not a positive number");
            continue;
        }
        o.position = {values[0], values[1], values[2]};
        o.turn = values[3];
        o.scale = values[4];
        out.push_back(o);
    }
    return out;
}

void scale_and_turn(Mesh& mesh, float scale, float turn_degrees) {
    if (scale == 1.0f && turn_degrees == 0.0f) return;
    const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(turn_degrees), glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat3 normals(turn);
    for (Vertex& v : mesh.vertices) {
        v.position = glm::vec3(turn * glm::vec4(v.position * scale, 1.0f));
        v.normal = normals * v.normal;
    }
}

void place_by_ref(Mesh& mesh, const M2Ref& ref) {
    if (ref.scale == 1.0f && ref.roll == 0.0f && ref.tilt == 0.0f && ref.turn == 0.0f && ref.offset == glm::vec3(0.0f))
        return;
    const glm::mat4 turns = glm::rotate(glm::mat4(1.0f), glm::radians(ref.turn), glm::vec3(0.0f, 0.0f, 1.0f)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(ref.tilt), glm::vec3(0.0f, 1.0f, 0.0f)) *
                            glm::rotate(glm::mat4(1.0f), glm::radians(ref.roll), glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::mat3 normals(turns);
    for (Vertex& v : mesh.vertices) {
        v.position = glm::vec3(turns * glm::vec4(v.position * ref.scale, 1.0f)) + ref.offset;
        v.normal = normals * v.normal;
    }
}

std::optional<ExtraItemModel> m2_item_model(std::uint32_t number) {
    const auto mesh = item_mesh_of(number);
    if (!mesh) return std::nullopt;
    return ExtraItemModel{*mesh};
}

bool m2_has_item_model(std::uint32_t number) { return item_mesh_of(number) != nullptr; }

std::optional<std::vector<std::byte>> m2_item_file(std::string_view name) {
    if (!lower(name).ends_with(".blp")) return std::nullopt;
    const auto index = item_index();
    if (index->entries.empty()) return std::nullopt;
    if (const auto archives = mpq_archives()) {
        try {
            if (auto bytes = archives->read(name)) return bytes;
        } catch (const std::exception& e) {
            log::warn("item texture {}: {}", name, e.what());
        }
    }
    if (index->folder)
        if (auto path = file_in(*index->folder, base_name(name))) return read_file(*path);
    return std::nullopt;
}

HeldKind m2_held_kind(std::uint32_t number) {
    if (number < 1) return HeldKind::Default;
    const auto index = item_index();
    const auto it = index->entries.find(number);
    return it == index->entries.end() ? HeldKind::Default : it->second.kind;
}

std::optional<LoadedModel> load_m2_file(const std::filesystem::path& path, std::string* error) {
    auto mesh = load_m2_mesh(path, error);
    if (!mesh) return std::nullopt;
    return LoadedModel{std::move(*mesh), 0};
}

std::optional<LoadedModel> load_m2ref_file(const std::filesystem::path& path, std::string* error) {
    auto mesh = load_m2ref_mesh(path, error);
    if (!mesh) return std::nullopt;
    return LoadedModel{std::move(*mesh), 0};
}

void m2_zone_hook(Zone& zone) {
    const std::filesystem::path pack = texture_overrides().folder();
    std::optional<std::filesystem::path> folder;
    if (!pack.empty())
        if (auto models = folder_in(pack, "models")) folder = folder_in(*models, zone.name);

    // placements.txt: each model file once, drawn at each of its places.
    std::size_t added = 0;
    if (folder)
        if (auto list = file_in(*folder, "placements.txt"))
            if (const auto bytes = read_file(*list)) {
                std::vector<std::string> problems;
                const auto objects = parse_placements(as_text(*bytes), &problems);
                std::map<std::string, std::string> keys; // model file (lower case) -> actor name, or empty: not loaded
                for (const AddedObject& o : objects) {
                    const std::string file = lower(o.file);
                    auto [slot, fresh] = keys.try_emplace(file);
                    if (fresh) {
                        std::string why = "not in the folder";
                        std::optional<Mesh> mesh;
                        if (auto path = file_in(*folder, o.file)) {
                            if (file.ends_with(".m2")) {
                                mesh = load_m2_mesh(*path, &why);
                            } else if (file.ends_with(".m2ref")) {
                                mesh = load_m2ref_mesh(*path, &why);
                            } else if (file.ends_with(".glb")) {
                                if (const auto glb_bytes = read_file(*path))
                                    if (auto glb = read_glb(*glb_bytes, &why)) mesh = std::move(glb->mesh);
                            } else {
                                why = "not an .m2, .m2ref or .glb file";
                            }
                        }
                        if (!mesh) {
                            problems.push_back(o.file + ": " + why);
                            continue;
                        }
                        // Drawn only: the zone's mesh of this name is empty, so nothing collides with it.
                        slot->second = "HAILSTONE_ADDED:" + file;
                        mesh->name = slot->second;
                        zone.objects[slot->second] = Mesh{};
                        zone.draw_objects[slot->second] = std::move(*mesh);
                    }
                    if (slot->second.empty()) continue;
                    Placement p;
                    p.actor = slot->second;
                    p.transform = glm::translate(glm::mat4(1.0f), o.position) *
                                  glm::rotate(glm::mat4(1.0f), glm::radians(o.turn), glm::vec3(0.0f, 0.0f, 1.0f)) *
                                  glm::scale(glm::mat4(1.0f), glm::vec3(o.scale));
                    zone.placements.push_back(std::move(p));
                    ++added;
                }
                for (const std::string& p : problems) log::warn("{}: placements.txt: {}", zone.name, p);
            }

    // The BLP textures the drawn objects name, from the archive folder, else beside the models.
    std::size_t given = 0, missing = 0;
    std::shared_ptr<const MpqArchiveSet> archives;
    bool asked = false;
    std::set<std::string> looked; // each name once
    for (const auto& [actor, mesh] : zone.draw_objects)
        for (const Material& m : mesh.materials)
            for (const std::string& frame : m.frames) {
                const std::string key = lower(frame);
                if (!key.ends_with(".blp") || zone.generated_files.contains(key) || !looked.insert(key).second)
                    continue;
                if (!asked) {
                    archives = mpq_archives();
                    asked = true;
                }
                std::optional<std::vector<std::byte>> bytes;
                if (archives) {
                    try {
                        bytes = archives->read(frame);
                    } catch (const std::exception& e) {
                        log::warn("{}: texture {}: {}", zone.name, frame, e.what());
                    }
                }
                if (!bytes && folder)
                    if (auto path = file_in(*folder, base_name(frame))) bytes = read_file(*path);
                if (!bytes) {
                    ++missing; // the renderer looks in the zone's archives and the pack, as for any texture
                    continue;
                }
                zone.generated_files[key] = std::move(*bytes);
                ++given;
            }
    if (added || given || missing)
        log::info("{}: {} objects added from placements.txt; {} M2 textures given, {} not found", zone.name, added,
                  given, missing);
}

bool register_m2_models() {
    static const bool registered =
        register_model_loader(".m2", load_m2_file) && register_model_loader(".m2ref", load_m2ref_file) &&
        register_zone_hook(m2_zone_hook) &&
        register_item_model_source(
            ItemModelSource{m2_item_model, m2_item_file, m2_held_kind, m2_has_item_model});

    return registered;
}

} // namespace hailstone::assets
