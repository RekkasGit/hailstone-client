#include "assets/m2/m2_particles.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

// How an emitter runs: checked against a reconstruction of the 3.3.5a client (docs/formats/m2.md "Particles",
// THIRD_PARTY.md), as reference only. Knowledge only; none of its code is copied.

namespace hailstone::assets {

namespace {

using namespace M2ParticleFlags;

// A small, fast generator (xorshift32): only the scatter of the particles depends on it.
std::uint32_t next(std::uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

// The n-th number of the series a particle's seed starts: its fixed variations (size, spin, cell) are the same each
// time it is looked at, as the client's CRndSeed of the particle's seed gives.
std::uint32_t seeded(std::uint32_t seed, std::uint32_t n) {
    std::uint32_t s = seed * 0x9e3779b9u + n * 0x85ebca6bu + 0x27d4eb2fu;
    if (s == 0) s = 1;
    next(s);
    return next(s);
}
float seeded_unit(std::uint32_t seed, std::uint32_t n) {
    return static_cast<float>(seeded(seed, n) >> 8) / static_cast<float>(1u << 24);
}
float seeded_signed(std::uint32_t seed, std::uint32_t n) { return seeded_unit(seed, n) * 2.0f - 1.0f; }

} // namespace

glm::mat4 m2_emitter_matrix(const M2ParticleEmitter& e, const std::vector<glm::mat4>& bones) {
    const glm::mat4 bone = e.bone < bones.size() ? bones[e.bone] : glm::mat4(1.0f);
    // The client's fixed turn (rows (0, 1, 0) and (-1, 0, 0) on the left): the emitter's x is the bone's y, its y the
    // bone's -x.
    const glm::mat4 quarter = glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0, 0, 1));
    return bone * glm::translate(glm::mat4(1.0f), e.position) * quarter;
}

M2EmitterRun::M2EmitterRun(const M2Model& model, std::size_t index, std::uint32_t seed)
    : model_(&model), emitter_(&model.particle_emitters.at(index)), random_(seed ? seed : 1) {
    // The emitter starts from each track's first value (CM2Model's emitter setup).
    const M2ParticleEmitter& e = *emitter_;
    auto first = [](const M2Track<float>& t) {
        const float v = m2_first_value(t, 0.0f);
        return std::isfinite(v) ? v : 0.0f;
    };
    speed_ = first(e.speed);
    variation_ = first(e.variation);
    latitude_ = first(e.latitude);
    longitude_ = first(e.longitude);
    gravity_ = first(e.gravity);
    life_ = first(e.life);
    rate_ = first(e.emission_rate);
    width_ = first(e.width);
    length_ = first(e.length);
    zsource_ = first(e.zsource);
}

float M2EmitterRun::random_unit() { return static_cast<float>(next(random_) >> 8) / static_cast<float>(1u << 24); }
float M2EmitterRun::random_signed() { return random_unit() * 2.0f - 1.0f; }

float M2EmitterRun::life_of(const M2Particle& p) const {
    // At least a millisecond (CParticleEmitter2::StepUpdate @0x0097DD20).
    return std::max(0.001f, life_ + p.life_seed * emitter_->life_variation);
}

void M2EmitterRun::create(M2Particle& p, float dt) {
    const M2ParticleEmitter& e = *emitter_;
    p.age = random_unit() * dt; // born somewhere in the frame
    p.seed = next(random_);
    // The plane and sphere emitters leave the life seed as the reused slot had it; here every particle gets its own.
    p.life_seed = random_signed();
    const float speed = (random_signed() * variation_ + 1.0f) * speed_; // CalcVelocity @0x009792D0
    glm::vec3 position(0.0f), velocity(0.0f);
    if (e.emitter_type == 1) {
        position = {random_signed() * width_ * 0.5f, random_signed() * length_ * 0.5f, 0.0f};
        if (zsource_ == 0.0f) {
            // latitude from straight up, longitude about it
            const float lat = random_signed() * latitude_, lon = random_signed() * longitude_;
            velocity = glm::vec3(std::cos(lon) * std::sin(lat), std::sin(lat) * std::sin(lon), std::cos(lat)) * speed;
        } else {
            const glm::vec3 d = position - glm::vec3(0.0f, 0.0f, zsource_);
            const float len = glm::length(d);
            velocity = len > 0.0f ? d * (speed / len) : glm::vec3(0.0f, 0.0f, speed);
        }
    } else if (e.emitter_type == 2) {
        // A shell from width (the inner radius) to length (the outer); latitude up from the xy plane
        const float radius = random_unit() * (length_ - width_) + width_;
        const float lat = random_signed() * latitude_, lon = random_signed() * longitude_;
        const glm::vec3 dir(std::cos(lon) * std::cos(lat), std::cos(lat) * std::sin(lon), std::sin(lat));
        position = dir * radius;
        if (zsource_ != 0.0f) {
            const glm::vec3 d = position - glm::vec3(0.0f, 0.0f, zsource_);
            const float len2 = glm::dot(d, d);
            velocity = len2 > 0.00000023841858f ? d / std::sqrt(len2) : d;
        } else if (e.flags & kStraightUp) {
            velocity = {0.0f, 0.0f, 1.0f};
        } else {
            velocity = dir;
        }
        velocity *= speed;
    } else {
        // From a point, any way
        const float z = random_signed(), a = random_unit() * 6.2831853f, r = std::sqrt(std::max(0.0f, 1.0f - z * z));
        velocity = glm::vec3(r * std::cos(a), r * std::sin(a), z) * speed;
    }
    if (!(e.flags & kInEmitterFrame)) {
        position = glm::vec3(to_world_ * glm::vec4(position, 1.0f));
        if (e.emitter_type == 1 || e.emitter_type == 2) velocity = glm::mat3(to_world_) * velocity;
    }
    if (e.flags & kInheritVelocity) {
        const float scale = (e.emitter_type == 1 || e.emitter_type == 2) ? random_signed() * variation_ + 1.0f : 1.0f;
        velocity += velocity_ * scale;
    }
    p.position = position;
    p.velocity = velocity;
}

void M2EmitterRun::emit(float dt, const glm::mat4& to_world, const glm::vec3& from) {
    const M2ParticleEmitter& e = *emitter_;
    if (e.emitter_type == 3) return; // splines: not done yet
    // EmitNewParticles @0x0097D8C0: the rate varies each frame.
    const float rate = (visible_ ? rate_ : 0.0f) + random_signed() * e.emission_rate_variation;
    auto one = [&](float in_frame) {
        if (particles_.size() >= kMaxParticles) return false;
        M2Particle p;
        create(p, in_frame);
        particles_.push_back(p);
        return true;
    };
    if (e.flags & kBurst) {
        // The rate at once, when it turns on (CM2Model::AnimateParticleST): not again until it turns off.
        const bool on = visible_ && rate_ > 0.0f;
        if (on && !burst_fired_)
            for (int n = static_cast<int>(rate); n > 0 && one(0.0f); --n) {
            }
        burst_fired_ = on;
        return;
    }
    if (!visible_) return;
    accumulated_ += rate * dt;
    int count = static_cast<int>(accumulated_ + 0.5f);
    int emitted = 0;
    const glm::vec3 to(to_world[3]);
    const bool along = (e.flags & kAlongPath) && !(e.flags & kInEmitterFrame);
    for (; count > 0; --count) {
        if (along) {
            // Somewhere on the path the emitter moved this frame.
            glm::mat4 m = to_world;
            m[3] = glm::vec4(glm::mix(from, to, random_unit()), 1.0f);
            to_world_ = m;
        }
        if (!one(dt)) break;
        ++emitted;
    }
    to_world_ = to_world;
    accumulated_ -= static_cast<float>(emitted);
}

void M2EmitterRun::update(float dt, std::size_t sequence, std::uint32_t time, std::uint32_t global_time,
                          const glm::mat4& emitter_to_world) {
    if (dt <= 0.0f) return;
    const M2ParticleEmitter& e = *emitter_;
    const M2Model& m = *model_;
    // This frame's values (CM2Model::AnimateParticleST): a track with no keys keeps the value it had, and so does one
    // whose value is not a finite number (some converted models store NaN), where the client would place its
    // particles nowhere.
    auto take = [&](const M2Track<float>& t, float& value) {
        const float v = m2_sample(t, m, sequence, time, global_time, value);
        if (std::isfinite(v)) value = v;
    };
    visible_ = emitting_ && m2_sample(e.visibility, m, sequence, time, global_time, 1.0f) != 0.0f;
    take(e.emission_rate, rate_);
    take(e.speed, speed_);
    take(e.variation, variation_);
    take(e.latitude, latitude_);
    take(e.longitude, longitude_);
    take(e.gravity, gravity_);
    take(e.life, life_);
    take(e.width, width_);
    take(e.length, length_);
    take(e.zsource, zsource_);
    if (std::fabs(zsource_) < 0.001f) zsource_ = 0.0f; // SetZsource @0x00978DA0

    const glm::vec3 origin(emitter_to_world[3]);
    velocity_ = placed_ ? (origin - last_origin_) / dt : glm::vec3(0.0f);
    const glm::vec3 from = placed_ ? last_origin_ : origin;
    to_world_ = emitter_to_world;
    emit(dt, emitter_to_world, from);
    last_origin_ = origin;
    placed_ = true;

    // Age and move each (StepUpdate @0x0097DD20, MoveParticle @0x00979BB0): the dead are dropped.
    const bool local = (e.flags & kInEmitterFrame) != 0;
    const bool die_behind = e.emitter_type == 2 && (e.flags & kDieBehind);
    std::size_t kept = 0;
    for (M2Particle& p : particles_) {
        p.age += dt;
        if (p.age >= life_of(p)) continue;
        if (e.wind_time > p.age) p.velocity += e.wind * dt;
        const glm::vec3 move = p.velocity * dt;
        p.position += move;
        p.position.z -= gravity_ * dt * dt * 0.5f;
        p.velocity.z -= gravity_ * dt;
        if (e.drag != 0.0f) p.velocity -= std::min(1.0f, dt * e.drag) * p.velocity;
        if (die_behind && glm::dot(local ? p.position : p.position - origin, move) > 0.0f) continue;
        particles_[kept++] = p;
    }
    particles_.resize(kept);
}

std::optional<M2ParticleLook> M2EmitterRun::look(const M2Particle& p) const {
    const M2ParticleEmitter& e = *emitter_;
    // Twinkling (BuildVertex @0x0097BE80): a random number for the particle at this moment hides it when over the
    // on-off share, and scales it from the least twinkle scale up to the most.
    const float twinkle_span = e.twinkle_scale_max - e.twinkle_scale_min;
    float twinkle = 0.0f;
    if (e.twinkle_on_off < 1.0f || twinkle_span != 0.0f) {
        const auto step = static_cast<std::uint32_t>(std::max(0.0f, e.twinkle_fps * p.age));
        twinkle = seeded_unit(p.seed, 1000 + (step & 127));
    }
    if (e.twinkle_on_off < 1.0f && e.twinkle_on_off < twinkle) return std::nullopt;

    // The life tracks (InterpolateAllTracks @0x00979E90).
    const float t = p.age / life_of(p);
    M2ParticleLook out;
    const glm::vec3 rgb = m2_life_sample(e.color, t, glm::vec3(255.0f)) / 255.0f;
    out.color = glm::vec4(glm::clamp(rgb, 0.0f, 1.0f), std::clamp(m2_life_sample(e.alpha, t, 1.0f), 0.0f, 1.0f));
    glm::vec2 scale = m2_life_sample(e.scale, t, glm::vec2(1.0f));
    if (e.flags & kScaleXYApart) {
        const float vy = seeded_signed(p.seed, 1);
        const float sx = seeded_signed(p.seed, 2) * e.scale_variation.x + 1.0f;
        const float sy = std::max(0.0001f, e.scale_variation.y * vy + 1.0f);
        scale.x *= sx <= 0.0001f ? 0.0001f : sx;
        scale.y *= sy;
    } else {
        scale *= std::max(0.0001f, seeded_signed(p.seed, 1) * e.scale_variation.x + 1.0f);
    }
    scale *= twinkle * twinkle_span + e.twinkle_scale_min;
    if (e.flags & kScaleWithModel) scale *= glm::length(glm::vec3(to_world_[0]));
    out.half_size = scale;

    const std::uint32_t cells = std::max<std::uint32_t>(1, std::uint32_t{e.rows} * e.cols);
    if (!e.head_cell.times.empty())
        out.head_cell = static_cast<std::uint32_t>(std::lround(std::max(0.0f, m2_life_sample(e.head_cell, t, 0.0f))));
    else if ((e.flags & kRandomCell) && cells > 1)
        out.head_cell = seeded(p.seed, 3) % cells;
    if (!e.tail_cell.times.empty())
        out.tail_cell = static_cast<std::uint32_t>(std::lround(std::max(0.0f, m2_life_sample(e.tail_cell, t, 0.0f))));
    out.head_cell %= cells;
    out.tail_cell %= cells;

    // The spin (RandomizeSpin @0x0097A130): the particle's own start and rate, by its seed.
    const float start = e.initial_spin + (e.initial_spin_variation != 0.0f
                                              ? seeded_signed(p.seed, 4) * e.initial_spin_variation
                                              : 0.0f);
    const float rate = e.spin + (e.spin_variation != 0.0f ? seeded_signed(p.seed, 5) * e.spin_variation : 0.0f);
    out.spin = p.age * rate + start;

    if (e.flags & kTail) {
        out.tail_length = e.tail_length;
        if ((e.flags & kClampTail) && out.tail_length > p.age) out.tail_length = p.age;
    }
    if (e.flags & kInEmitterFrame) {
        out.position = glm::vec3(to_world_ * glm::vec4(p.position, 1.0f));
        out.velocity = glm::mat3(to_world_) * p.velocity;
    } else {
        out.position = p.position;
        out.velocity = p.velocity;
    }
    return out;
}

} // namespace hailstone::assets
