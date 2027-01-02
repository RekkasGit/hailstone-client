#include "app/item_preview_view.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "app/actor_emitters.h"
#include "app/spell_particles.h"
#include "assets/item_stand_in.h"
#include "core/log.h"
#include "game/view_distance.h"
#include "render/actor_renderer.h"
#include "render/portable_actors.h"
#include "render/portable_particle_frame.h"
#include "render/renderer.h"
#include "render/scene_services.h"
#include "render/vk_context.h"
#include "ui/scene_services.h"
#include "ui/ui_textures.h"

namespace hailstone::app {

// One set of pose, surface and particle records per window. The module borrows them until present.
struct ItemPreviewView::Portable {
    render::Renderer& renderer;
    render::PortableActors actors;
    render::PortableParticleFrame particles;
    std::optional<ui::PortableUiTexture> texture;
    int width = 0, height = 0;
    int resize_retry = 0;

    Portable(render::Renderer& r, std::shared_ptr<const assets::CharacterLibrary> library)
        : renderer(r), actors(r, std::move(library)) {}
};

ItemPreviewView::ItemPreviewView(render::Renderer& renderer, const GameDir& game,
                                 std::shared_ptr<const assets::CharacterLibrary> library,
                                 const std::filesystem::path& shader_dir)
    : portable_(std::make_unique<Portable>(renderer, library)), game_(game), shader_dir_(shader_dir),
      library_(std::move(library)) {
    emitters_ = std::make_unique<ActorEmitters>(renderer, game, false);
    emitters_->set_texture_reader([library = library_](const std::string& name) { return library->read_file(name); }, true);
}

ItemPreviewView::ItemPreviewView(render::VkContext& vk, const GameDir& game,
                                 std::shared_ptr<const assets::CharacterLibrary> library,
                                 const std::filesystem::path& shader_dir)
    : vk_(&vk), game_(game), shader_dir_(shader_dir), library_(std::move(library)) {
    // Its own targets, the colour alone (not the scene's motion and reactive mask).
    actors_ = render::make_scene_resource<render::ActorRenderer>(vk, library_, shader_dir, nullptr, false);
    emitters_ = std::make_unique<ActorEmitters>(vk, game, shader_dir, false);
    emitters_->set_texture_reader([library = library_](const std::string& name) { return library->read_file(name); }, true);
    targets_ = vk.services().ui().preview(vk, shader_dir);
}

ItemPreviewView::~ItemPreviewView() {
    targets_.reset(); // Wait for the preview frame before dropping its actors and effects.
}

void ItemPreviewView::reset_camera() {
    // 0x576120: the view fitted to the actor again.
    yaw_ = 0.0f;
    pitch_ = glm::radians(10.0f);
    zoom_ = 1.0f;
    pan_ = glm::vec2(0.0f);
    centre_ = glm::vec3(0.0f);
    radius_ = 1.0f;
    if (!model_) return;
    glm::vec3 lo, hi;
    framed_bounds(*model_, mesh_.get(), stand_in_, lo, hi);
    lo *= scale_;
    hi *= scale_;
    centre_ = (lo + hi) * 0.5f + glm::vec3(0.0f, 0.0f, z_offset_);
    radius_ = std::max(glm::length(hi - lo) * 0.5f, 0.5f);
}

const assets::AnimationClip& ItemPreviewView::shown_clip(const assets::CharacterModel& model) {
    return model.first_clip({"P01", "O01"});
}

void ItemPreviewView::framed_bounds(const assets::CharacterModel& model, const assets::CharacterMesh* mesh,
                                    bool stand_in, glm::vec3& lo, glm::vec3& hi) {
    lo = model.bounds_min;
    hi = model.bounds_max;
    // A body-less skeleton has empty bounds of its own: frame the items it holds where its idle (a borrowed one,
    // for IVM the wood elf's) puts them, not where its T-shaped rest pose would.
    if (!stand_in && mesh && assets::bodiless_skeleton(model)) {
        glm::vec3 dressed_lo, dressed_hi;
        if (assets::dressed_bounds(model, *mesh, dressed_lo, dressed_hi, &shown_clip(model))) {
            lo = dressed_lo;
            hi = dressed_hi;
        }
    }
}

void ItemPreviewView::set_subject(std::shared_ptr<const assets::CharacterModel> model,
                                  std::shared_ptr<const assets::CharacterMesh> mesh, float scale, float z_offset,
                                  bool stand_in, SubjectUpdate update) {
    const bool dye = update == SubjectUpdate::ArmorDye;
    const bool reframe = !dye || model != model_ || scale != scale_ || z_offset != z_offset_ || stand_in != stand_in_;
    if (model && !mesh) {
        auto rest = std::make_shared<assets::CharacterMesh>(model->default_mesh());
        assets::add_character_tangents(*model, *rest);
        mesh = std::move(rest);
    }
    // The renderer keys GPU geometry by address. Retire it before the last owner can release that address.
    if (mesh_ && mesh_ != mesh) forget_mesh(mesh != nullptr);
    model_ = std::move(model);
    stand_in_ = stand_in;
    mesh_ = std::move(mesh);
    scale_ = scale;
    z_offset_ = z_offset;
    emitters_->clear();
    effect_pending_ = 0;
    if (spell_effects_) spell_effects_->clear();
    if (reframe) {
        time_ = 0.0f;
        reset_camera();
    }
}

bool ItemPreviewView::set_item_subject(std::uint32_t number) {
    // A one-bone stand-in for the item (0x577440 shows the item's actor alone): its vertices on bone 0, at rest.
    auto stand_in = assets::item_stand_in(*library_, number);
    if (!stand_in) {
        clear_subject();
        return false;
    }
    set_subject(std::move(stand_in->model), std::move(stand_in->mesh), 1.0f, 0.0f, true);
    return true;
}

void ItemPreviewView::forget_mesh(bool replacing) {
    if (portable_) portable_->actors.forget_preview_mesh(*mesh_, replacing);
    else actors_->forget_preview_mesh(*mesh_);
}

void ItemPreviewView::clear_subject() {
    if (mesh_) forget_mesh(false);
    if (portable_ && !want_width_) {
        // The kept HUD has its own copy. Retire the colour and depth images when the window closes.
        portable_->texture.reset();
        portable_->width = portable_->height = portable_->resize_retry = 0;
    }
    model_.reset();
    mesh_.reset();
    emitters_->clear();
    effect_pending_ = 0;
    if (spell_effects_) spell_effects_->clear();
}

void ItemPreviewView::play_spell_effect(std::uint32_t id, float height) {
    effect_pending_ = id;
    effect_height_ = height;
}

void* ItemPreviewView::image(int width, int height) {
    using P = render::rhi::Preview;
    if (!model_ || width < static_cast<int>(P::kMinSize) || height < static_cast<int>(P::kMinSize)) return nullptr;
    // If two callers show the same view this frame the first one's texture is already on the draw list.
    if (portable_ && want_width_) return portable_->texture->id();
    width = std::min(width, static_cast<int>(P::kMaxSize));
    height = std::min(height, static_cast<int>(P::kMaxSize));
    if (portable_) {
        auto& p = *portable_;
        if (!p.texture) p.texture.emplace();
        if (p.resize_retry) --p.resize_retry;
        else if (width != p.width || height != p.height) {
            try {
                p.texture->make_preview(p.renderer, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height));
                p.width = width;
                p.height = height;
            } catch (const std::exception& e) {
                // Keep drawing the last usable target. The renderer handles a device loss at present.
                p.resize_retry = 60;
                log::warn("3D preview resize deferred: {}", e.what());
            }
        }
        want_width_ = p.width;
        want_height_ = p.height;
        return p.texture->id();
    }
    want_width_ = width;
    want_height_ = height;
    want_slot_ = vk_->next_frame_slot();
    return targets_->image(want_slot_, want_width_, want_height_);
}

void ItemPreviewView::control(std::string_view what, float x, float y) {
    // NaN passes std::clamp and would reach the camera's matrices (hs.ItemPreviewControl refuses it too). The yaw
    // stays within a turn and the pan within a few views, so repeated calls cannot grow them to an infinity either.
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    if (what == "reset") {
        reset_camera();
    } else if (what == "rotate") {
        yaw_ = std::remainder(yaw_ + x, glm::two_pi<float>());
        pitch_ = std::clamp(pitch_ + y, glm::radians(-85.0f), glm::radians(85.0f));
    } else if (what == "pan") {
        pan_ = glm::clamp(pan_ + glm::vec2(x, y), glm::vec2(-4.0f), glm::vec2(4.0f));
    } else if (what == "zoom") {
        zoom_ = std::clamp(zoom_ * x, 0.2f, 5.0f);
    }
}

render::ActorDraw ItemPreviewView::actor() const {
    render::ActorDraw draw;
    draw.model = model_.get();
    draw.mesh = mesh_.get();
    draw.position = glm::vec3(0.0f, 0.0f, z_offset_);
    draw.scale = scale_;
    draw.clip = &shown_clip(*model_);
    draw.time = time_;
    return draw;
}

void ItemPreviewView::prepare(float dt) {
    if (want_width_ == 0 || !model_) return;
    time_ += dt;
    if (actors_) actors_->set_time(time_);
    const auto draw = actor();
    if (effect_pending_ != 0) {
        try {
            if (!spell_effects_) {
                if (portable_)
                    spell_effects_ = std::make_unique<SpellParticles>(portable_->renderer, game_, shader_dir_, nullptr, false);
                else
                    spell_effects_ = std::make_unique<SpellParticles>(*vk_, game_, shader_dir_, nullptr, false);
            }
            spell_effects_->play_preview(effect_pending_, draw, effect_height_);
        } catch (const std::exception& e) {
            log::warn("preview effect unavailable: {}", e.what());
        }
        effect_pending_ = 0;
    }
    if (spell_effects_) spell_effects_->step_preview(draw, dt);
    ActorEmitters::Actor source{1, mesh_.get(), render::ActorRenderer::standing(draw)};
    emitters_->update(dt, std::span(&source, 1), [&](std::uint32_t id, int bone, glm::mat4& world) {
        return id == 1 && render::ActorRenderer::bone_world(draw, bone, world);
    }, camera().first, [&](std::uint32_t id, std::string_view code, float& time) {
        return id == 1 && render::ActorRenderer::playing(draw, code, time);
    });
}

std::pair<glm::vec3, glm::vec3> ItemPreviewView::camera() const {
    const float distance = radius_ * 2.4f * zoom_;
    const glm::vec3 dir(std::cos(pitch_) * std::cos(yaw_), std::cos(pitch_) * std::sin(yaw_), std::sin(pitch_));
    const glm::vec3 right = glm::normalize(glm::cross(-dir, glm::vec3(0, 0, 1)));
    const glm::vec3 up = glm::cross(right, -dir);
    const glm::vec3 target = centre_ + (right * pan_.x + up * pan_.y) * radius_ * 2.0f;
    return {target + dir * distance, target};
}

glm::mat4 ItemPreviewView::projection(int width, int height, bool reverse, float& far_plane) const {
    const float distance = radius_ * 2.4f * zoom_;
    const float n = std::max(distance - radius_ * 4.0f, 0.05f), f = distance + radius_ * 4.0f;
    far_plane = f;
    const float tan_half = std::tan(glm::radians(25.0f));
    glm::mat4 proj(0.0f); // reverse Z, as render::FlyCamera::projection
    proj[0][0] = 1.0f / (tan_half * static_cast<float>(width) / static_cast<float>(height));
    proj[1][1] = 1.0f / tan_half;
    proj[2][2] = n / (f - n);
    proj[2][3] = -1.0f;
    proj[3][2] = f * n / (f - n);
    if (!reverse) { // The portable modules use normal depth, as in scene_projection.
        proj[2][2] = proj[2][3] - proj[2][2];
        proj[3][2] = -proj[3][2];
    }
    return proj;
}

static game::ViewDistance preview_distance(float far_plane) {
    game::ViewDistance no_fog;
    no_fog.fog_enabled = false;
    no_fog.fog_start = 1e6f;
    no_fog.fog_end = 2e6f;
    no_fog.far_plane = far_plane;
    return no_fog;
}

bool ItemPreviewView::record(render::rhi::Preview& preview) {
    const int width = want_width_, height = want_height_;
    want_width_ = want_height_ = 0;
    if (!portable_ || !width || !model_) return false;
    auto& p = *portable_;
    const auto [eye, target] = camera();
    const auto view = glm::lookAtRH(eye, target, glm::vec3(0, 0, 1));
    float far_plane;
    const auto vp = projection(width, height, false, far_plane) * view;
    const auto draw = actor();
    p.actors.set_camera_view(view);
    p.actors.append_models(vp, eye, std::span(&draw, 1), time_);
    const auto light = render::classic_full_bright();
    render::ActorScene scene;
    scene.lighting = &light;
    scene.view = preview_distance(far_plane);
    preview = {};
    preview.target.id = p.texture->handle();
    preview.width = static_cast<std::uint32_t>(width);
    preview.height = static_cast<std::uint32_t>(height);
    preview.actors = p.actors.finish(scene);
    p.particles.clear();
    std::vector<render::rhi::Draw> draws; // All streams go after the preview actor, at draw zero.
    emitters_->append(draws, vp, view, false, &p.particles);
    if (spell_effects_) spell_effects_->append(draws, vp, view, false, &p.particles);
    if (!p.particles.empty()) {
        p.particles.prepare();
        preview.particles = p.particles.build(nullptr, 1.0f, nullptr, [](std::size_t) { return 0u; }, true);
    }
    return true;
}

void ItemPreviewView::record(const render::FrameInfo& frame) {
    int width = want_width_, height = want_height_;
    want_width_ = want_height_ = 0;
    if (width == 0 || !model_ || frame.frame_slot != want_slot_) return;
    if (!targets_->begin(frame, width, height)) return;

    const auto [eye, target] = camera();
    const auto view = glm::lookAtRH(eye, target, glm::vec3(0, 0, 1));
    float far_plane;
    const auto proj = projection(width, height, true, far_plane);
    const auto no_fog = preview_distance(far_plane);
    const auto a = actor();
    actors_->set_lighting(render::classic_full_bright());
    actors_->draw(frame, proj * view, eye, no_fog, std::span<const render::ActorDraw>(&a, 1));
    emitters_->draw(frame, proj * view, view);
    if (spell_effects_) spell_effects_->draw(frame, proj * view, view);
    targets_->resolve(frame);
}

} // namespace hailstone::app
