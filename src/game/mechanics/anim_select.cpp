// Movement animation choice and playback rate (game/mechanics/anim_select.h).
// Follows the original's PlayerAnimation_SelectMovementAnim @0x5888a0,
// 0x58af10, 0x4afc90 and 0x4afe60. The float steps follow the original's x87 instruction order;
// comments give the addresses.
#include "game/mechanics/anim_select.h"

#include "assets/race_models.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace hailstone::game::mechanics {

namespace {

// The exe's float constants, bit for bit.
float constant(std::uint32_t bits) { return std::bit_cast<float>(bits); }
const float kStrideScale = constant(0x3f44ec4f); // 0x9d70ec: 1/1.3
const float kSwimFactor = constant(0x4031c71c);  // 0x9d70e8: 1/0.36
const float kWalkFactor = constant(0x3fb981db);  // 0x9d70e4: 1/0.69
const float kRunFactor = constant(0x3f2bcfe4);   // 0x9d70e0: 1/1.49
const float kNewStyleWalk = constant(0x3fb33333); // 0x9c8350: 1.4
const float kStillLimit = constant(0x3c23d70a);  // 0x9c4be4: 0.01
const float kThreeQuarters = constant(0x3f400000); // 0x9c59f8

// Rounds to 24 significant bits keeping the x87's exponent range (a value
// with a 24-bit significand: the double square root of it rounds once).
double round24_wide(double v) {
    if (!std::isfinite(v) || v == 0) return v;
    int e = 0;
    std::frexp(v, &e);
    double scale = std::ldexp(1.0, 1 - e);
    return static_cast<double>(static_cast<float>(v * scale)) / scale;
}

// The square root at the FPU's precision. The operand always has at most the
// precision's bits (a float or an earlier result), so the double square root
// rounded again to 24 bits is the correctly rounded result.
double x87_sqrt(const Fpu& fpu, double v) {
    if (std::isnan(v)) return v;
    if (v < 0) return -std::numeric_limits<double>::quiet_NaN(); // the x87's indefinite
    double r = std::sqrt(v);
    return fpu.precision() == FpuPrecision::Double53 ? r : round24_wide(r);
}

// Stored as a float.
float store(double v) { return static_cast<float>(v); }

// The loaded value below the operand, ordered (NaN: false).
bool below(double st0, double operand) { return st0 < operand; }

// sqrt((y*y + x*x) + z*z) as 0x588a9a / 0x588c2b form it: loads x, y, z;
// y*y into the y slot, x*x into the x slot, x*x + y*y, z*z, sum + z*z.
double length3(const Fpu& f, float y, float x, float z) {
    double yy = x87_mul(f, X87(y), X87(y));
    double xx = x87_mul(f, X87(x), X87(x));
    double s = x87_add(f, X87(xx), X87(yy));
    double zz = x87_mul(f, X87(z), X87(z));
    return x87_sqrt(f, x87_add(f, X87(s), X87(zz)));
}

// 0x588a26: CMath sqrt (EQGraphicsDX9 CMath::vf4: the square root at the precision) of y*y + x*x
// stored as a float, * 0.5 + 1, stored. (x*x first; y*y into y's slot; the
// sum's destination is y*y.)
float ground_rate(const Fpu& f, float y, float x) {
    double xx = x87_mul(f, X87(x), X87(x));
    double yy = x87_mul(f, X87(y), X87(y));
    float sum = store(x87_add(f, X87(yy), X87(xx)));
    double r = x87_sqrt(f, X87(sum).v);
    r = x87_mul(f, X87(r), X87(0.5f));
    return store(x87_add(f, X87(r), X87(1.0f)));
}

// The stride's unrounded value (0x588a72): scale * animScale, then * 1/1.3 when shrink.
double stride_value(const Fpu& f, const MovementAnimInput& in, bool shrink) {
    double s = x87_mul(f, X87(in.model_scale), X87(in.anim_scale));
    if (shrink) s = x87_mul(f, X87(s), X87(kStrideScale));
    return s;
}

// 0x4afc90's decision: 0 keep, 1 double, 2 * 0.75.
int old_speed_rule(std::int32_t anim, std::int32_t race, std::int32_t gender, bool styled, bool display_129) {
    bool late = false;
    if (race != 0x14a) {
        if (anim == 0x14) return 1;
        if (anim == 0x13) {
            if (race != 8 || gender != 0) return 1;
            late = true;
        }
    }
    if (!late) {
        if (anim == 0x10 && styled) return 1;
        if (race == 0xd8) return 1;
    }
    if (display_129 && (race == 0xd2 || race == 0xd1 || race == 0xd3 || race == 0xd4)) return 1;
    if (styled && gender == 1 && (anim == 2 || anim == 4 || (race == 2 && anim == 5))) return 1;
    if (anim == 0x14 && race == 0x14a) return 2;
    return 0;
}

} // namespace

bool is_jump_animation(std::uint8_t anim, bool new_style) {
    if (new_style) return anim == kAnimJumpRun || anim == kAnimJumpStand;
    return anim == static_cast<std::uint8_t>(AnimationType::JumpRun) ||
           anim == static_cast<std::uint8_t>(AnimationType::JumpStand);
}

bool movement_still(float y, float x, float z, const Fpu& f) {
    // 0x58af17: loads x, y, z; y*y, x*x, x*x + y*y, z*z, sum + z*z; compared with 0.01.
    double yy = x87_mul(f, X87(y), X87(y));
    double xx = x87_mul(f, X87(x), X87(x));
    double s = x87_add(f, X87(xx), X87(yy));
    double zz = x87_mul(f, X87(z), X87(z));
    return below(x87_add(f, X87(s), X87(zz)), kStillLimit);
}

bool new_style_can_idle(std::int32_t a) { return a == 0x6e || a == 0x70 || a == 0x76; }

IdleAnimResult choose_idle_animation(const IdleAnimInput& in) {
    // The original's order; the start is the low byte of 0xa1e344 (0xfe).
    IdleAnimResult res;
    std::uint8_t anim = kNoAnimation;
    float speed = 1.0f;
    bool replay = false, play_once = true, reverse = false;
    constexpr std::uint32_t kStunned = 0x20; // 0x9d77b0
    if (in.state_1198 == 1) {
        play_once = false;
        anim = kAnimStand;
    } else if (in.player_state & kStunned) {
        play_once = false;
        anim = 0x81; // STUN
    } else {
        const std::uint32_t time = in.display_time, last = in.still_since;
        bool not_standing = false;
        if (time == last) {
            if (in.stand_state == 0x6f) {
                speed = 2.0f;
                anim = 0x7a; // CRCH
                replay = true;
            } else if (in.body_wet >= 5) {
                not_standing = true;
            } else if (in.animation == 0x80 || in.animation == 0x7f) {
                not_standing = true;
            } else {
                anim = kAnimStand;
                replay = true;
                play_once = false;
            }
        } else if (in.body_wet >= 5) {
            not_standing = true;
        } else if (in.turning) {
            const float v = in.speed_heading;
            if (0.0f < v) {
                replay = true;
                if (in.stand_state != 0x6f) {
                    anim = 0x6c; // LTRN
                } else {
                    anim = kAnimDuckWalk;
                    reverse = true;
                }
            } else if (0.0f > v) {
                replay = true;
                anim = in.stand_state == 0x6f ? kAnimDuckWalk : 0x6b; // TURN
            }
        } else if (time - last > 5000 && in.stand_state != 0x6f) {
            const std::int32_t roll = in.random_percent ? in.random_percent() : 1;
            res.set_still_since = true; // +0x360 = the display time
            if (new_style_can_idle(in.animation) && !in.attacking) {
                const std::int32_t threshold = in.owner_38c != 0 ? 0x63 : 0x4b;
                if (roll <= threshold || in.byte_1229 != 0) {
                    anim = kAnimStand;
                    play_once = false;
                } else {
                    anim = kAnimIdle;
                }
            }
        } else if (in.stand_state == 0x6f) {
            if (in.animation != 0x7a) {
                speed = 2.0f;
                anim = 0x7a;
                replay = true;
            }
        } else if (in.animation != 0x80 && in.animation != 0x7f) {
            anim = kAnimStand;
            play_once = false;
        }
        if (not_standing) {
            anim = kAnimTread;
            play_once = false;
        }
    }
    if (anim == kNoAnimation) return res; // equals 0xa1e344
    if (in.stand_state == 0x6e) {
        if (anim == kAnimStand || anim == kAnimIdle) {
            anim = anim == kAnimStand ? kAnimSit : kAnimSitIdle;
            if (in.local_first_person) return res;
        } else if (anim >= 0x82 && anim <= 0x84) {
            return res;
        }
    }
    res.start = {true, anim, play_once, reverse, speed, replay};
    return res;
}

MovementAnimResult select_movement_anim(const MovementAnimInput& in, const Fpu& f) {
    MovementAnimResult res;
    AnimStart& out = res.start;
    std::uint8_t anim = kNoAnimation;
    float speed = 1.0f;
    bool play_once = true, reverse = false, replay = false;
    auto play = [&] {
        out.played = anim != kNoAnimation;
        if (!out.played) return;
        out.anim = anim;
        out.play_once = play_once;
        out.reverse = reverse;
        out.speed = speed;
        out.replay = replay;
    };

    if (in.colliding_type == 6) { // climbing
        if (0.0f < in.speed_z) {
            anim = kAnimClimb;
            replay = true;
        } else if (0.0f > in.speed_z) {
            anim = kAnimClimb;
            reverse = true;
            replay = true;
        }
        play();
        return res;
    }
    const float y = in.speed_y, x = in.speed_x;
    if (0.001f > y && -0.001f < y && 0.001f > x && -0.001f < x) { // horizontally still
        if (in.body_wet >= 5) {
            anim = kAnimTread;
        } else if (in.feet_wet < 5) {
            anim = kAnimStand;
            play_once = false;
            replay = true;
            if (static_cast<double>(in.jump_strength) * 0.5 <= in.speed_z) {
                anim = kAnimJumpStand;
            } else if (-2.25f > in.speed_z) {
                anim = kAnimFall;
            }
        }
        play();
        return res;
    }
    if (in.local_player) {
        res.asked_spell_book = true;
        res.spell_book_slot_0x94 = in.spell_book_active;
    }
    speed = ground_rate(f, y, x);
    play_once = false;
    replay = true;
    reverse = false;
    const bool shrink = !in.old_model_scale;
    const float stride = store(stride_value(f, in, shrink));
    if (in.body_wet >= 5) { // swimming (0x588a9a)
        double rate = x87_div(f, X87(x87_mul(f, X87(length3(f, y, x, in.speed_z)), X87(kSwimFactor))),
                              X87(stride_value(f, in, shrink)));
        speed = 2.0 < rate ? 2.0f : store(rate);
        anim = kAnimSwim;
        play();
        return res;
    }
    // Whether the run threshold is below the forward speed.
    enum class Threshold { Walk, MountMean, NewStyleNpc };
    auto threshold_below = [&](Threshold kind) {
        double t = in.walk_speed;
        if (kind == Threshold::MountMean) {
            t = x87_sub(f, X87(in.run_speed), X87(in.walk_speed));
            t = x87_mul(f, X87(t), X87(0.5f));
            t = x87_add(f, X87(t), X87(in.walk_speed));
        } else if (kind == Threshold::NewStyleNpc) {
            t = x87_mul(f, X87(in.walk_speed), X87(kNewStyleWalk));
        }
        return below(t, in.speed_run);
    };
    if (in.feet_wet >= 5) { // wading
        if (in.animation != kAnimTread && in.animation != kAnimSwim) {
            res.asked_mount_race = true;
            anim = threshold_below(in.mount_race ? Threshold::MountMean : Threshold::Walk) ? kAnimRun : kAnimWalk;
        }
    } else {
        res.asked_mount_race = true;
        Threshold kind = Threshold::Walk;
        if (in.mount_race) {
            kind = Threshold::MountMean;
        } else if (in.spawn_type == 1) {
            res.asked_new_style_race = true;
            if (in.new_style_race) kind = Threshold::NewStyleNpc;
        }
        anim = in.stand_state == 0x6f ? kAnimDuckWalk : kAnimWalk;
        const float z = in.speed_z;
        if (in.jump_strength <= z) {
            anim = kAnimJumpRun;
            play_once = true;
            speed = 1.0f;
        } else if (-3.2f > z) {
            anim = kAnimFall;
            replay = true;
        } else if (threshold_below(kind)) {
            anim = kAnimRun;
        } else if (!(z == 0.0f)) {
            replay = false;
        }
    }
    if (0.0f > in.speed_run) { // backward
        if (anim == kAnimWalk) {
            anim = kAnimBackWalk;
        } else if (in.animation != kAnimSwim && in.animation != kAnimTread) {
            reverse = true;
        }
    }
    auto stride_rate = [&](float factor) { // 0x588c2b / 0x588c86
        double r = x87_mul(f, X87(length3(f, y, x, in.speed_z)), X87(factor));
        return store(x87_div(f, X87(r), X87(stride)));
    };
    if (anim == kAnimWalk || anim == kAnimBackWalk) speed = stride_rate(kWalkFactor);
    else if (anim == kAnimRun) speed = stride_rate(kRunFactor);
    play();
    return res;
}

OldStyleAnimResult select_old_style_anim(const OldStyleAnimInput& in, const Fpu& f) {
    OldStyleAnimResult res;
    auto animate = [&](AnimationType anim, bool a, bool b, float speed, bool c) {
        res.start = {true, static_cast<std::uint8_t>(anim), a, b, speed, c};
    };
    auto race_is = [&](std::int32_t r) { return in.race == r; };
    const bool still = movement_still(in.speed_y, in.speed_x, in.speed_z, f) && !in.has_mount;
    if (in.has_mount && !(0.001f > in.mount_speed_y && -0.001f < in.mount_speed_y && 0.001f > in.mount_speed_x &&
                          -0.001f < in.mount_speed_x)) {
        if (in.local_player && in.spell_book_active) res.spell_book_slot_0x94 = true;
    }
    if (still) {
        if (in.state_1198 == 1) {
            animate(AnimationType::Stand, false, false, 1.0f, false);
            return res;
        }
        res.idle_sounds = true;
        if (in.display_time == in.still_since) {
            if (in.stand_state == 0x6f) {
                animate(AnimationType::Duck, true, false, 10000.0f, true);
            } else if (in.body_wet < 5 && in.animation != 0x25 && in.animation != 0x19) {
                animate(AnimationType::Stand, false, false, 1.0f, true);
            } else {
                animate(AnimationType::Tread, false, false, 1.0f, false);
            }
            return res;
        }
        if (in.body_wet >= 5 && !race_is(0x18) && !race_is(0x3d) && !race_is(0x4a)) {
            animate(AnimationType::Tread, false, false, 1.0f, false);
            return res;
        }
        if (in.flag) {
            if (race_is(0x31)) {
                animate(AnimationType::JumpRun, true, false, 1.5f, true);
            } else if (in.state_1198 == 1) {
                animate(AnimationType::Stand, false, false, 1.0f, false);
            } else if (0.0f < in.speed_heading) {
                animate(in.stand_state == 0x6f ? AnimationType::DuckWalk : AnimationType::Turn, true, true, 1.0f, true);
            } else if (0.0f > in.speed_heading) {
                animate(in.stand_state == 0x6f ? AnimationType::DuckWalk : AnimationType::Turn, true, false, 1.0f,
                        true);
            }
            return res;
        }
        if (in.display_time - in.still_since > 5000) {
            if (in.stand_state == 0x6f) return res;
            std::int32_t roll = in.random_percent ? in.random_percent() : 100;
            res.set_still_since = true;
            res.still_since = in.display_time;
            if (!(in.can_idle && in.can_idle(in.animation)) || in.attacking) return res;
            std::int32_t chance = in.owner_38c != 0 ? 0x63 : 0x4b;
            if (roll <= chance || in.byte_1229 != 0) {
                animate(AnimationType::Stand, false, false, 1.0f, false);
            } else if (in.spawn_type == 1 && (race_is(0x31) || race_is(0x9e) || race_is(0xc4))) {
                animate(AnimationType::Idle, true, false, 1.5f, false);
            } else {
                animate(AnimationType::Idle, true, false, 1.0f, false);
            }
            return res;
        }
        if (in.stand_state == 0x6f) return res;
        if (in.animation == 0x25 || in.animation == 0x19) return res;
        animate(AnimationType::Stand, false, false, 1.0f, in.animation == 0x11 || in.animation == 0x12);
        return res;
    }

    res.set_still_since = true;
    res.still_since = 0;
    if (in.byte_163 != 0) {
        animate(AnimationType::Fall, false, false, 1.0f, true);
        return res;
    }
    bool a = true, b = false, c = false;
    if (in.state_1198 == 1) {
        AnimationType anim;
        float speed = 1.0f;
        if (in.zone_id == 0x54 && -4800.0f < in.y) {
            anim = AnimationType::Stand;
        } else {
            anim = AnimationType::Run;
            a = false;
            if (in.animation != 0x11 && !(in.animation == 0x12 && !(0.0f >= in.speed_run))) {
                if (in.animation == 0x12) {
                    b = true;
                    speed = 0.5f;
                }
                a = true;
                anim = AnimationType::Walk;
            }
        }
        animate(anim, a, b, speed, false);
        return res;
    }
    if (in.colliding_type == 6) {
        if (0.0f < in.speed_z) animate(AnimationType::Climb, true, false, 1.0f, true);
        else if (0.0f > in.speed_z) animate(AnimationType::Climb, true, true, 1.0f, true);
        res.idle_sounds = true;
        return res;
    }
    const float y = in.speed_y, x = in.speed_x;
    if (0.001f > y && -0.001f < y && 0.001f > x && -0.001f < x) {
        res.idle_sounds = true;
        if (in.body_wet >= 5) {
            animate(race_is(0x31) && in.flag ? AnimationType::JumpRun : AnimationType::Tread, true, false, 1.0f, false);
            return res;
        }
        if (in.feet_wet >= 5) return res;
        AnimationType anim;
        const float fall = in.speed_z;
        if (static_cast<double>(in.jump_strength) * 0.5 <= fall) {
            anim = AnimationType::JumpStand;
            c = true;
        } else if (-2.25f > fall && in.dword_180 == 0) {
            if (in.stand_state == 0x6e) {
                animate(AnimationType::Stand, false, false, 1.0f, true);
                return res;
            }
            anim = AnimationType::Fall;
            a = false;
            c = true;
        } else if (race_is(0x31) && in.flag) {
            anim = AnimationType::JumpRun;
        } else {
            animate(AnimationType::Stand, false, false, 1.0f, true);
            return res;
        }
        animate(anim, a, false, 1.0f, c);
        return res;
    }

    // 0x4b05d7: the ground rate (x*x first, y*y into its slot, x*x + y*y).
    float speed;
    {
        double xx = x87_mul(f, X87(x), X87(x));
        double yy = x87_mul(f, X87(y), X87(y));
        float sum = store(x87_add(f, X87(yy), X87(xx)));
        double r = x87_mul(f, X87(x87_sqrt(f, X87(sum).v)), X87(0.5f));
        speed = store(x87_add(f, X87(r), X87(1.0f)));
    }
    a = false;
    c = true;
    b = false;
    res.idle_sounds = true;
    if (in.body_wet >= 5) {
        animate(race_is(0x31) && in.flag ? AnimationType::JumpRun : AnimationType::Swimming, false, false, speed, true);
        return res;
    }
    AnimationType anim = AnimationType::None;
    if (in.feet_wet < 5) {
        anim = in.stand_state == 0x6f ? AnimationType::DuckWalk : AnimationType::Walk;
        const float fall = in.speed_z;
        if (in.jump_strength <= fall) {
            speed = 1.0f;
            anim = AnimationType::JumpRun;
            a = true;
        } else if (-3.2f > fall) {
            anim = AnimationType::Fall;
            c = true;
        } else if (below(in.walk_speed, in.speed_run)) {
            if (in.stand_state != 0x6f) anim = AnimationType::Run;
        } else if (!(in.speed_z == 0.0f)) {
            c = false;
        }
    } else if (in.animation != 0x19 && in.animation != 0x25) {
        anim = below(in.walk_speed, in.speed_run) ? AnimationType::Run : AnimationType::Walk;
    }
    if (0.0f > in.speed_run && in.animation != 0x25 && in.animation != 0x19) b = true;
    if (anim != AnimationType::None) animate(anim, a, b, speed, c);
    return res;
}

double old_model_anim_speed(std::int32_t anim, float speed, std::int32_t race, std::int32_t gender, bool new_model,
                            bool display_129, const Fpu& f) {
    switch (old_speed_rule(anim, race, gender, new_model, display_129)) {
    case 1: return x87_add(f, X87(speed), X87(speed)); // speed + speed
    case 2: return x87_mul(f, X87(speed), X87(kThreeQuarters));
    default: return static_cast<double>(speed);
    }
}

float old_action_speed(std::uint8_t anim, float speed, std::int32_t race, std::int32_t gender, bool new_model) {
    // The exe's constants: 0x9c73e0 0.4, 0x9c4998 0.5, 0x9ca690 0.65, 0x9c59f8 0.75.
    constexpr float kMountRaceRun = 0.4f;
    constexpr float kHalf = 0.5f;
    constexpr float kRace330 = 0.65f;
    constexpr float kSocial = 0.75f;
    constexpr std::int32_t kRace330Id = 0x14a;
    constexpr std::int32_t kRace42 = 0x2a, kRace120 = 0x78;
    constexpr std::int32_t kGenderNeutral = 2;
    constexpr std::uint8_t kWalk = 0x11, kRun = 0x12;
    if (!new_model || race == kRace330Id || anim == kWalk || anim == kRun) {
        // 0x8cf970's list is is_mount_race's: their run plays at 0.4, their other animations at 0.5.
        if (game::is_mount_race(race)) return anim == kRun ? speed * kMountRaceRun : kHalf;
        if ((race == kRace42 || race == kRace120) && gender == kGenderNeutral) {
            if (anim != kWalk) return kHalf;
        } else if (race == kRace330Id) {
            return speed * kRace330;
        }
        return speed;
    }
    if (speed == 1.0f) {
        // 0x4b07e0 (the stand / idle) or 0x4b0840 (the idle and O02 / O03): half; a social (an S clip): 0.75.
        auto is = [](AnimationType a) { return static_cast<std::uint8_t>(a); };
        if (anim == is(AnimationType::Stand) || anim == is(AnimationType::Sit) ||
            anim == is(AnimationType::StandAfter) || anim == is(AnimationType::Rider_74) ||
            anim == is(AnimationType::Idle) || anim == is(AnimationType::IdleAfter) ||
            anim == is(AnimationType::SitIdle))
            return kHalf;
        if (old_anim_clip(anim).starts_with('S')) return kSocial;
    }
    return speed;
}

} // namespace hailstone::game::mechanics

namespace hailstone::game::mechanics {

namespace {

// 0x59f750: the old-style models' choice (read from the disassembly; its jump table at 0x59f854 /
// 0x59f87c).
std::uint8_t old_attack_animation(const AttackAnimInput& in) {
    std::uint32_t a;
    bool check_slot = true;
    if (in.item_type == 9) {
        a = 0x2c;
    } else if (in.range != 0) {
        a = in.item_type == 0x1b ? 9 : in.item_type == 0x1c ? 10 : 5;
    } else {
        switch (in.skill) {
        case 0: case 1: case 0x4a: a = 5; break;
        case 2: case 3: a = 3; break;
        case 0xa: a = 7; break;
        case 0x15: case 0x34: a = 0x2e; break;
        case 0x17: a = 0x2f; break;
        case 0x1a: a = 0x2d; break;
        case 0x1c: a = 8; break;
        case 0x1e: case 0x47: a = 1; break;
        case 0x26: a = 0xb; break;
        default: a = in.item_type == 0x23 ? 4 : 2; break;
        }
    }
    // 0x59f81f (every path with skill 0x47 reaches it): a monk's intimidation is a round kick, and skips the
    // secondary hand's swing.
    if (in.skill == 0x47 && in.class_id == 7) {
        a = 0xb;
        check_slot = false;
    }
    if (check_slot && in.slot == 0xe) a = 6;
    if (in.race == 0x80) {
        if (a == 7) return 6;
        if (a == 0x2e && in.skill == 0x15) return 7;
    }
    return static_cast<std::uint8_t>(a);
}

// 0x59f8d0: the new-style models' choice (its jump table at 0x59fa40 / 0x59fa6c).
std::uint8_t new_attack_animation(const AttackAnimInput& in) {
    const bool primary = in.slot == 0xd, secondary = in.slot == 0xe;
    std::uint32_t a = secondary ? 0x55 : 0x52; // STSC / STPR
    enum { kWeapon, kSlotCheck, kRace } next = kWeapon;
    if (in.item_type == 9) {
        a = 0x87; // MCST
    } else if (in.range != 0) {
        if (in.item_type == 0x1b) a = 0x5d;      // BATK
        else if (in.item_type == 0x1c) a = 0x5e; // WATK
        else if (in.body_wet == 0) a = 0x51;     // BLPR
        else return 0x5e;
    } else if (in.body_wet != 0) {
        return 0x5e;
    } else if (in.skill > 0x47) {
        if (in.item_type == 0x23) a = 0x58; // ST2H
    } else {
        switch (in.skill) {
        case 0: // 1H blunt
            if (primary) { a = 0x51; next = kRace; } else { a = 0x54; next = kSlotCheck; }
            break;
        case 1: // 1H slashing
            if (primary) { a = 0x50; next = kRace; } else { a = 0x53; next = kSlotCheck; }
            break;
        case 2: case 3: a = 0x56; break;               // SL2H
        case 0xa: a = 0x5b; next = kSlotCheck; break;  // BASH
        case 0x15: case 0x34: a = 0x66; break;         // MHA1
        case 0x17: a = 0x67; next = kSlotCheck; break; // MHA2
        case 0x1a: a = 0x65; next = kSlotCheck; break; // MKCK
        case 0x1c:                                     // PATK / SATK
            if (primary) { a = 0x5c; next = kRace; } else { a = 0xb6; next = kSlotCheck; }
            break;
        case 0x1e: case 0x47: a = 0x5f; break;         // KICK
        case 0x26: a = 0x60; next = kSlotCheck; break; // RKCK
        default:
            if (in.item_type == 0x23) a = 0x58;
            break;
        }
    }
    if (next == kWeapon) { // 0x59fa0b
        if (in.skill == 0x47 && in.class_id == 7) {
            a = 0x60;
            next = kRace;
        } else {
            next = kSlotCheck;
        }
    }
    if (next == kSlotCheck && secondary) a = 0x53; // 0x59f945
    if (in.race == 0x80) {                          // 0x59f94f
        if (a == 0x5b) return 0x53;
        if (a == 0x66 && in.skill == 0x15) return 0x5b;
    }
    return static_cast<std::uint8_t>(a);
}

} // namespace

std::uint8_t attack_animation(const AttackAnimInput& in) {
    // PlayerZoneClient_PlayAttackAnimation @0x5a19d0: by NpcManager_IsNewStyleModelRace(race).
    return in.new_style ? new_attack_animation(in) : old_attack_animation(in);
}

} // namespace hailstone::game::mechanics
