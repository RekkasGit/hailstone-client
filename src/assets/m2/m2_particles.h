#pragma once

// M2 particle emitters run over time (docs/formats/m2.md "Particles"): each frame an emitter takes its tracks' values
// in the playing sequence, emits, and moves and ages its particles; then each live particle's look (place, size,
// colour, texture cell, spin) is found from its life tracks. As the 3.3.5a client's CParticleEmitter2 and its plane
// and sphere emitters do (functions and addresses in the code's comments), with its own random numbers: the same
// emitter scatters its particles differently here.
//
// Not done yet: spline emitters (type 3) emit nothing; particles drawn as models, child emitters, ground projection,
// the burst offset, follow scaling and fewer particles with distance are left out; ribbons are read only.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "assets/m2/m2.h"

namespace hailstone::assets {

struct M2Particle {
    glm::vec3 position{0.0f}; // in the world, or in the emitter's frame (M2ParticleFlags::kInEmitterFrame)
    glm::vec3 velocity{0.0f};
    float age = 0.0f;       // s
    float life_seed = 0.0f; // -1..1: its life is the life track's plus this times the life variation
    std::uint32_t seed = 0; // its size, spin and texture cell variations
};

// How a particle looks now. Position and velocity in the world.
struct M2ParticleLook {
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};
    glm::vec2 half_size{0.0f};
    glm::vec4 color{1.0f}; // 0..1
    std::uint32_t head_cell = 0, tail_cell = 0; // into the texture's rows x cols, row by row
    float spin = 0.0f;                          // radians, turning the quad on the screen
    float tail_length = 0.0f;                   // s of its velocity the tail reaches back
};

// The matrix of emitter `e` of `model`: its bone's (from m2_pose) times its place, turned a quarter about z, as the
// client places an emitter (CM2Model::AnimateParticleST @0x008309C0). Model space; times the model's place in the
// world for the world.
glm::mat4 m2_emitter_matrix(const M2ParticleEmitter& e, const std::vector<glm::mat4>& bones);

class M2EmitterRun {
public:
    // Particles one emitter keeps live at most: more are not emitted until some die.
    static constexpr std::size_t kMaxParticles = 2048;

    // Emitter `index` of `model`, which must outlive the run; `seed` starts its random numbers.
    M2EmitterRun(const M2Model& model, std::size_t index, std::uint32_t seed = 1);

    // Advances `dt` s: the emitter's tracks at `time` ms into sequence `sequence` (global sequences at
    // `global_time`), `emitter_to_world` its matrix in the world now (m2_emitter_matrix times the model's place).
    void update(float dt, std::size_t sequence, std::uint32_t time, std::uint32_t global_time,
                const glm::mat4& emitter_to_world);

    // Off: it emits nothing more (its particles live on), as when the effect it belongs to ends. On by default.
    void set_emitting(bool on) { emitting_ = on; }

    std::span<const M2Particle> particles() const { return particles_; }
    // How `p` looks now; nullopt while it twinkles off.
    std::optional<M2ParticleLook> look(const M2Particle& p) const;
    const M2ParticleEmitter& emitter() const { return *emitter_; }

private:
    float random_unit();   // 0..1
    float random_signed(); // -1..1
    float life_of(const M2Particle& p) const;
    void emit(float dt, const glm::mat4& to_world, const glm::vec3& from);
    // The particle's velocity and place at birth, in the emitter's frame (CPlaneParticleEmitter::CreateParticle
    // @0x009815C0, CSphereParticleEmitter::CreateParticle @0x00981950, CParticleEmitter2::CreateParticle
    // @0x00979870).
    void create(M2Particle& p, float dt);

    const M2Model* model_;
    const M2ParticleEmitter* emitter_;
    std::uint32_t random_;
    std::vector<M2Particle> particles_;
    // This frame's values of the emitter's tracks (starting from their first values).
    float speed_ = 0.0f, variation_ = 0.0f, latitude_ = 0.0f, longitude_ = 0.0f, gravity_ = 0.0f, life_ = 0.0f;
    float rate_ = 0.0f, width_ = 0.0f, length_ = 0.0f, zsource_ = 0.0f;
    bool visible_ = true;
    bool emitting_ = true;
    float accumulated_ = 0.0f; // particles owed, a fraction of one carried to the next frame
    bool burst_fired_ = false;
    glm::mat4 to_world_{1.0f};
    glm::vec3 last_origin_{0.0f}, velocity_{0.0f}; // the emitter's place last frame and its velocity
    bool placed_ = false;
};

} // namespace hailstone::assets
