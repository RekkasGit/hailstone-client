#include "game/m2_effects.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <system_error>

#include <glm/gtc/matrix_transform.hpp>

#include "assets/m2/m2_models.h"
#include "assets/m2/m2_particles.h"
#include "assets/mpq/mpq_archive_set.h"
#include "assets/texture_overrides.h"
#include "core/float_chars.h"
#include "core/game_dir.h"
#include "core/log.h"
#include "core/path_utf8.h"

namespace hailstone::game {

namespace {

using assets::M2Model;
namespace Flags = assets::M2ParticleFlags;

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

std::string base_name(std::string_view name) {
    if (const auto slash = name.find_last_of("\\/"); slash != std::string_view::npos) name.remove_prefix(slash + 1);
    return std::string(name);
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

class M2EffectRun final : public EffectRun {
public:
    M2EffectRun(std::shared_ptr<const M2Model> model, std::shared_ptr<const assets::M2Skin> skin, float scale,
                float seconds, bool item_parts)
        : model_(std::move(model)), skin_(std::move(skin)), scale_(scale > 0.0f ? scale : 1.0f),
          item_parts_(item_parts) {
        const std::uint32_t length = model_->sequences.empty() ? 0 : model_->sequences[0].duration;
        seconds_ = seconds < 0.0f   ? std::numeric_limits<double>::infinity()
                   : seconds > 0.0f ? seconds
                                    : std::max(1.0, static_cast<double>(length) / 1000.0);
        runs_.reserve(model_->particle_emitters.size());
        for (std::size_t i = 0; i < model_->particle_emitters.size(); ++i)
            runs_.emplace_back(*model_, i, static_cast<std::uint32_t>(i * 2654435761u + 1));
        ribbons_.reserve(model_->ribbons.size());
        for (std::size_t i = 0; i < model_->ribbons.size(); ++i) ribbons_.emplace_back(*model_, i);
    }

    bool update(float dt, const glm::mat4& world) override {
        if (dt <= 0.0f) return true;
        age_ += dt;
        // The clock in ms wraps past 32 bits (49 days), as the client's does.
        const auto t = static_cast<std::uint32_t>(std::fmod(age_ * 1000.0, 4294967296.0));
        const std::uint32_t length = model_->sequences.empty() ? 0 : model_->sequences[0].duration;
        const std::uint32_t in_sequence = length ? t % length : 0;
        const glm::mat4 placed = world * glm::scale(glm::mat4(1.0f), glm::vec3(scale_));
        // Its billboard bones face the camera (glow sprites, flames' cards).
        std::optional<glm::mat3> facing;
        if (view_) facing = assets::m2_camera_frame(*view_, placed);
        const auto pose = assets::m2_pose(*model_, 0, in_sequence, t, facing ? &*facing : nullptr);
        time_ = t;
        in_sequence_ = in_sequence;
        // Its mesh, posed into the world while it emits (CM2Model's skinning).
        posed_.clear();
        if (skin_ && age_ < seconds_) {
            posed_.reserve(model_->vertices.size());
            for (const assets::M2Vertex& v : model_->vertices)
                posed_.push_back(glm::vec3(placed * glm::vec4(assets::m2_skin_vertex(v, pose).position, 1.0f)));
        }
        bool live = false;
        for (auto& run : runs_) {
            run.set_emitting(age_ < seconds_);
            run.update(dt, 0, in_sequence, t, placed * assets::m2_emitter_matrix(run.emitter(), pose));
            live = live || !run.particles().empty();
        }
        for (auto& ribbon : ribbons_) {
            ribbon.set_emitting(age_ < seconds_);
            ribbon.update(dt, 0, in_sequence, t, placed * assets::m2_ribbon_matrix(ribbon.ribbon(), pose));
            live = live || !ribbon.strip().empty();
        }
        // Done once it no longer emits and its last particle is gone (or long after, whatever lives on).
        return age_ < seconds_ || (live && age_ < seconds_ + 30.0);
    }

    void set_view(const glm::mat4& view) override { view_ = view; }

    void layers(std::vector<EffectLayer>& out) const override {
        mesh_layers(out);
        ribbon_layers(out);
        // The layer's index in `out` (not a reference: adding another moves them).
        auto layer_for = [&](const std::string& texture, glm::uvec2 grid, bool additive, bool streak) {
            for (std::size_t i = 0; i < out.size(); ++i) {
                const EffectLayer& l = out[i];
                if (l.triangles.empty() && l.texture == texture && l.grid == grid && l.additive == additive &&
                    l.streak == streak)
                    return i;
            }
            EffectLayer& l = out.emplace_back();
            l.texture = texture;
            l.grid = grid;
            l.additive = additive;
            l.streak = streak;
            return out.size() - 1;
        };
        constexpr std::size_t kNone = static_cast<std::size_t>(-1);
        for (const auto& run : runs_) {
            const assets::M2ParticleEmitter& e = run.emitter();
            if (run.particles().empty() || e.blend >= 5) continue; // modulating blends: not drawn yet
            if (e.texture >= model_->textures.size() || model_->textures[e.texture].file.empty()) continue;
            const bool head = (e.flags & Flags::kHead) != 0, tail = (e.flags & Flags::kTail) != 0;
            if (!head && !tail) continue; // the client draws neither (SetParticleStyle @0x00978D00)
            const std::string texture = lower(model_->textures[e.texture].file);
            const glm::uvec2 grid(std::max<std::uint16_t>(e.cols, 1), std::max<std::uint16_t>(e.rows, 1));
            const bool additive = e.blend == 3 || e.blend == 4;
            // Sizes are the model's units, as the effect's places: scaled with it (already, with flag 0x20).
            const float size_scale = (e.flags & Flags::kScaleWithModel) ? 1.0f : scale_;
            const std::size_t heads = head ? layer_for(texture, grid, additive, false) : kNone;
            const std::size_t tails = tail ? layer_for(texture, grid, additive, true) : kNone;
            for (const assets::M2Particle& p : run.particles()) {
                const auto look = run.look(p);
                if (!look) continue;
                if (heads != kNone) {
                    EffectQuad q;
                    q.position = look->position;
                    q.size = look->half_size * (2.0f * size_scale);
                    q.color = look->color;
                    q.cell = look->head_cell;
                    q.spin = look->spin;
                    out[heads].quads.push_back(q);
                }
                if (tails != kNone) {
                    // Back along its velocity for the tail's length (BuildVertex @0x0097BE80).
                    const glm::vec3 along = -look->velocity * look->tail_length;
                    // A tail under 1/36 of the model's unit long is drawn as a quad facing the camera, its size the
                    // particle's, with the tail's cell (the client measures it across the screen; here its whole
                    // length).
                    if (glm::length(along) < scale_ / 36.0f) {
                        EffectQuad q;
                        q.position = look->position;
                        q.size = look->half_size * (2.0f * size_scale);
                        q.color = look->color;
                        q.cell = look->tail_cell;
                        out[layer_for(texture, grid, additive, false)].quads.push_back(q);
                        continue;
                    }
                    EffectQuad q;
                    q.position = look->position + along * 0.5f;
                    q.along = along;
                    q.size = glm::vec2(look->half_size.x * 2.0f * size_scale, glm::length(along));
                    q.color = look->color;
                    q.cell = look->tail_cell;
                    out[tails].quads.push_back(q);
                }
            }
        }
        std::erase_if(out, [](const EffectLayer& l) { return l.quads.empty() && l.triangles.empty(); });
    }

private:
    // The ribbons as triangles, two an edge to the next (the client's strip, CRibbonEmitter::Render @0x00980B70),
    // drawn once for each of its textures with its material's blend; a texture that is not a file, or a modulating
    // blend (5 and 6, not drawn yet), is left out. Each triangle takes the colour of the older edge it starts at (the
    // client blends the two edges' colours across it).
    void ribbon_layers(std::vector<EffectLayer>& out) const {
        const M2Model& m = *model_;
        for (const assets::M2RibbonRun& run : ribbons_) {
            const std::vector<assets::M2RibbonEdge> strip = run.strip();
            if (strip.size() < 2) continue;
            const assets::M2Ribbon& r = run.ribbon();
            for (std::size_t j = 0; j < r.textures.size(); ++j) {
                const std::uint16_t texture = r.textures[j];
                if (texture >= m.textures.size() || m.textures[texture].type != 0 || m.textures[texture].file.empty())
                    continue;
                const std::uint16_t material = j < r.materials.size() ? r.materials[j] : 0;
                const std::uint16_t blend = material < m.materials.size() ? m.materials[material].blend : 0;
                if (blend >= 5) continue;
                const std::string name = lower(m.textures[texture].file);
                const bool additive = blend == 3 || blend == 4;
                EffectLayer* layer = nullptr;
                for (EffectLayer& l : out)
                    if (!l.triangles.empty() && l.texture == name && l.additive == additive && l.wrap == 0) layer = &l;
                if (!layer) {
                    layer = &out.emplace_back();
                    layer->texture = name;
                    layer->additive = additive;
                }
                // u from the cell's start at the point on over the edge lifetime; v across, below to above.
                const float per_second = run.u_span() / run.edge_lifetime();
                auto corner = [&](const assets::M2RibbonEdge& e, bool above, const glm::vec4& color) {
                    EffectVertex v;
                    v.position = above ? e.above : e.below;
                    v.uv = glm::vec2(run.u0() + e.age * per_second, run.v0() + (above ? run.v_span() : 0.0f));
                    v.color = color;
                    return v;
                };
                for (std::size_t i = 0; i + 1 < strip.size(); ++i) {
                    const assets::M2RibbonEdge& a = strip[i];
                    const assets::M2RibbonEdge& b = strip[i + 1];
                    if (a.color.a < 0.0001f) continue;
                    const EffectVertex quad[6] = {corner(a, false, a.color), corner(a, true, a.color),
                                                  corner(b, false, a.color), corner(a, true, a.color),
                                                  corner(b, true, a.color),  corner(b, false, a.color)};
                    layer->triangles.insert(layer->triangles.end(), quad, quad + 6);
                }
            }
        }
    }

    // The model's batches as triangles: each drawn batch's texture (its first), blend, colour and alpha
    // (m2_batch_color) and texture coordinates (m2_batch_uv_transform) as the sequence stands now. A batch whose
    // texture is not a file, or that modulates (blends 5 and 6, not drawn yet), is left out.
    void mesh_layers(std::vector<EffectLayer>& out) const {
        if (posed_.empty()) return;
        const M2Model& m = *model_;
        const assets::M2Skin& s = *skin_;
        for (const assets::M2Skin::Batch& b : s.batches) {
            if (b.texture_count == 0 || b.texture_combo >= m.texture_lookup.size() || b.section >= s.sections.size())
                continue;
            // A held item's own: only the batches its unposed still mesh leaves out (assets::m2_posed_batch).
            if (item_parts_ && !assets::m2_posed_batch(m, s, b)) continue;
            const std::uint16_t texture = m.texture_lookup[b.texture_combo];
            if (texture >= m.textures.size() || m.textures[texture].file.empty()) continue;
            if (item_parts_ && m.textures[texture].type != 0) continue; // the item's texture: the still mesh's
            const std::uint16_t blend = b.material < m.materials.size() ? m.materials[b.material].blend : 0;
            if (blend >= 5) continue;
            const glm::vec4 color = assets::m2_batch_color(m, b, 0, in_sequence_, time_);
            if (color.a < 0.0001f) continue; // CM2Model draws nothing below this alpha
            const glm::mat3 uv_transform = assets::m2_batch_uv_transform(m, b, 0, in_sequence_, time_);
            const std::size_t uv_set = assets::m2_batch_uv_set(m, b);
            const std::string name = lower(m.textures[texture].file);
            const bool additive = blend == 3 || blend == 4;
            // The texture's wrap flags (0x1 across, 0x2 up and down): a scrolled one repeats.
            const auto wrap = static_cast<std::uint8_t>(m.textures[texture].flags & 0x3);
            EffectLayer* layer = nullptr;
            for (EffectLayer& l : out)
                if (!l.triangles.empty() && l.texture == name && l.additive == additive && l.wrap == wrap) layer = &l;
            if (!layer) {
                layer = &out.emplace_back();
                layer->texture = name;
                layer->additive = additive;
                layer->wrap = wrap;
            }
            const auto& section = s.sections[b.section];
            const std::size_t end = std::min<std::size_t>(std::size_t{section.first_index} + section.index_count,
                                                          s.indices.size());
            for (std::size_t i = section.first_index; i + 2 < end; i += 3) {
                EffectVertex corner[3];
                bool fits = true;
                for (std::size_t c = 0; c < 3 && fits; ++c) {
                    const std::uint16_t local = s.indices[i + c];
                    fits = local < s.vertices.size() && s.vertices[local] < posed_.size();
                    if (!fits) break;
                    const std::uint16_t v = s.vertices[local];
                    corner[c].position = posed_[v];
                    corner[c].uv = glm::vec2(uv_transform * glm::vec3(m.vertices[v].uv[uv_set], 1.0f));
                    corner[c].color = color;
                }
                if (fits) layer->triangles.insert(layer->triangles.end(), corner, corner + 3);
            }
        }
    }

    std::shared_ptr<const M2Model> model_;
    std::shared_ptr<const assets::M2Skin> skin_; // null: no mesh drawn
    float scale_ = 1.0f;
    bool item_parts_ = false; // a held item's own model: its emitters and its effect batches only
    std::optional<glm::mat4> view_; // the camera's view matrix, for the billboard bones
    double seconds_ = 1.0, age_ = 0.0; // seconds_ infinite: for ever
    std::uint32_t time_ = 0, in_sequence_ = 0;
    std::vector<glm::vec3> posed_; // the model's vertices in the world, this frame
    std::vector<assets::M2EmitterRun> runs_;
    std::vector<assets::M2RibbonRun> ribbons_;
};

// The pack's m2/ folder and spells.txt, and the models read, made again each time the pack is set.
struct Index {
    std::uint64_t generation = 0;
    std::optional<std::filesystem::path> folder;
    std::vector<M2EffectEntry> entries;
    struct Loaded {
        std::shared_ptr<const M2Model> model; // null: it does not read
        std::shared_ptr<const assets::M2Skin> skin; // null: none (its particles alone are drawn)
    };
    std::map<std::string, Loaded> models; // by lower-case name
};

std::mutex index_mutex;
std::shared_ptr<Index> index_now;

std::shared_ptr<Index> index() {
    const std::uint64_t generation = assets::texture_overrides().generation();
    std::lock_guard lock(index_mutex);
    if (index_now && index_now->generation == generation) return index_now;
    auto index = std::make_shared<Index>();
    index->generation = generation;
    const std::filesystem::path pack = assets::texture_overrides().folder();
    if (!pack.empty()) {
        index->folder = folder_in(pack, "m2");
        // The folder of before: no longer read.
        if (folder_in(pack, "effects"))
            log::warn("the texture pack's effects/ folder is not read; M2 spell effects are in its m2/ folder "
                      "(docs/m2-models.md \"Spell effects\")");
    }
    if (index->folder)
        if (auto list = file_in(*index->folder, "spells.txt"))
            if (const auto bytes = read_file(*list)) {
                std::vector<std::string> problems;
                index->entries = parse_m2_effects(
                    std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()), &problems);
                for (const auto& p : problems) log::warn("m2/spells.txt: {}", p);
                log::info("m2/spells.txt: {} M2 spell effect stages", index->entries.size());
            }
    index_now = index;
    return index;
}

// The model `name`, read once for the pack (with its first sequence's .anim when it keeps one, and its skin).
Index::Loaded model_of(Index& index, const std::string& name) {
    const std::string key = lower(name);
    {
        std::lock_guard lock(index_mutex);
        if (auto it = index.models.find(key); it != index.models.end()) return it->second;
    }
    Index::Loaded out;
    const auto archives = assets::pack_archives();
    std::optional<std::vector<std::byte>> bytes;
    std::optional<std::filesystem::path> loose;
    if (archives) bytes = archives->read(name);
    if (!bytes && index.folder && (loose = file_in(*index.folder, base_name(name)))) bytes = read_file(*loose);
    std::string why = "not in the archive folder or m2/";
    if (bytes) {
        if (auto m = assets::read_m2(*bytes, &why)) {
            if (!m->sequences.empty() && !m->sequences[0].in_model()) {
                const std::string anim = assets::m2_anim_name(name, m->sequences[0]);
                std::optional<std::vector<std::byte>> anim_bytes;
                if (archives && !loose) anim_bytes = archives->read(anim);
                if (!anim_bytes && index.folder)
                    if (auto p = file_in(*index.folder, base_name(anim))) anim_bytes = read_file(*p);
                if (anim_bytes) assets::read_m2_anim(*m, 0, *anim_bytes);
            }
            if (!m->particle_error.empty()) log::warn("M2 effect {}: its emitters: {}", name, m->particle_error);
            const std::string skin_name = assets::m2_skin_name(name);
            std::optional<std::vector<std::byte>> skin_bytes;
            if (archives && !loose) skin_bytes = archives->read(skin_name);
            if (!skin_bytes && index.folder)
                if (auto p = file_in(*index.folder, base_name(skin_name))) skin_bytes = read_file(*p);
            std::string skin_why = "no skin file";
            if (skin_bytes)
                if (auto s = assets::read_m2_skin(*skin_bytes, &skin_why)) {
                    out.skin = std::make_shared<const assets::M2Skin>(std::move(*s));
                    skin_why.clear();
                }
            if (!skin_why.empty()) log::info("M2 effect {}: its mesh is not drawn: {}", name, skin_why);
            out.model = std::make_shared<const M2Model>(std::move(*m));
            log::info("M2 effect {}: {} emitters, {} ribbons, {} batches", name, out.model->particle_emitters.size(),
                      out.model->ribbons.size(), out.skin ? out.skin->batches.size() : 0);
        }
    }
    if (!out.model) log::warn("M2 effect {}: {}", name, why);
    std::lock_guard lock(index_mutex);
    index.models.emplace(key, out);
    return out;
}

} // namespace

std::vector<M2EffectEntry> parse_m2_effects(std::string_view text, std::vector<std::string>* problems) {
    std::vector<M2EffectEntry> out;
    std::size_t number = 0;
    while (!text.empty()) {
        ++number;
        const auto end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (const auto hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;
        std::vector<std::string_view> words;
        while (!line.empty()) {
            const auto space = std::min(line.find_first_of(" \t"), line.size());
            words.push_back(line.substr(0, space));
            line = trim(line.substr(space));
        }
        auto bad = [&](const std::string& why) {
            if (problems) problems->push_back("line " + std::to_string(number) + ": " + why);
        };
        if (words.size() < 3 || words.size() > 6) {
            bad("not <effect> <stage> <model> [scale [seconds [keep]]]");
            continue;
        }
        M2EffectEntry e;
        const auto [p, ec] = std::from_chars(words[0].data(), words[0].data() + words[0].size(), e.effect);
        if (ec != std::errc{} || p != words[0].data() + words[0].size() || e.effect == 0) {
            bad("the effect is not a number above 0");
            continue;
        }
        const std::string stage = lower(words[1]);
        if (stage == "cast" || stage == "0") e.stage = EffectStage::Cast;
        else if (stage == "impact" || stage == "2") e.stage = EffectStage::Impact;
        else {
            bad("the stage is not cast or impact");
            continue;
        }
        e.model = std::string(words[2]);
        if (words.size() > 3) {
            const auto v = finite_float_from_text<float>(words[3]);
            if (!v || *v <= 0.0f) {
                bad("the scale is not a positive number");
                continue;
            }
            e.scale = *v;
        }
        if (words.size() > 4) {
            const auto v = finite_float_from_text<float>(words[4]);
            if (!v || *v < 0.0f) {
                bad("the seconds are not a number of 0 or more");
                continue;
            }
            e.seconds = *v;
        }
        if (words.size() > 5) {
            if (lower(words[5]) != "keep") {
                bad("the last word is not keep");
                continue;
            }
            e.keep = true;
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::unique_ptr<EffectRun> make_m2_effect(std::shared_ptr<const assets::M2Model> model,
                                          std::shared_ptr<const assets::M2Skin> skin, float scale, float seconds,
                                          bool item_parts) {
    const bool runs = !model || !model->particle_emitters.empty() || !model->ribbons.empty();
    if (!model || (!runs && (!skin || skin->batches.empty()))) return nullptr;
    if (item_parts && !(skin ? assets::m2_has_item_effects(*model, *skin) : runs)) return nullptr;
    return std::make_unique<M2EffectRun>(std::move(model), std::move(skin), scale, seconds, item_parts);
}

std::unique_ptr<EffectRun> m2_spell_effect(std::uint32_t effect, EffectStage stage, bool& replaces) {
    const auto idx = index();
    for (const M2EffectEntry& e : idx->entries) {
        if (e.effect != effect || e.stage != stage) continue;
        const Index::Loaded loaded = model_of(*idx, e.model);
        auto run = make_m2_effect(loaded.model, loaded.skin, e.scale, e.seconds);
        if (!run) return nullptr;
        replaces = !e.keep;
        return run;
    }
    return nullptr;
}

std::unique_ptr<EffectRun> m2_model_effect(std::string_view model, float scale, bool item_parts) {
    const auto idx = index();
    const Index::Loaded loaded = model_of(*idx, assets::m2_file_name(model));
    return make_m2_effect(loaded.model, loaded.skin, scale, -1.0f, item_parts);
}

std::optional<std::vector<std::byte>> m2_effect_texture(std::string_view name) {
    // Any BLP: a spell stage's model or a held item's glow may name it.
    if (!lower(name).ends_with(".blp")) return std::nullopt;
    const auto idx = index();
    if (const auto archives = assets::pack_archives())
        if (auto bytes = archives->read(name)) return bytes;
    if (idx->folder)
        if (auto path = file_in(*idx->folder, base_name(name))) return read_file(*path);
    return std::nullopt;
}

bool register_m2_effects() {
    static const bool registered = register_effect_source(EffectSource{m2_spell_effect, m2_effect_texture, m2_model_effect});
    return registered;
}

} // namespace hailstone::game
