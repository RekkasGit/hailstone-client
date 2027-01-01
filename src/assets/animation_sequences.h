#pragma once

// Animation sequence metadata shared by EQG import and animation playback.

#include <cstdint>
#include <string_view>

namespace hailstone::game::mechanics {

// The sequence table at 0xaae3d8 (codes 0x4f..0xb6). The tag of a code
// ("WALK"), or empty (0x4f is "XXXX", no sequence).
std::string_view new_style_tag(std::uint8_t code);
// The old-style number the new-to-old map (0xaaf428) gives a code (WALK 0x68
// -> 0x11; 0 for the sheathe and stun codes), or 0.
std::uint8_t new_to_old_anim(std::uint8_t code);
// The code the old-to-new map (0xaaf5c8, the new-style object's slot 0x14)
// gives an old-style number (C05 5 -> SLPR 0x50; 0x4f for none); a code of
// 0x4f or above is returned as it is.
std::uint8_t old_to_new_anim(std::uint8_t old);
// A sequence's fallback (-8: SLSC -> SLPR -> STND; 0x4f ends the chain).
std::uint8_t new_style_fallback(std::uint8_t code);
// A sequence's flags: +0x19 (the attacks) and +0x1a.
bool new_style_attack_flag(std::uint8_t code);
bool new_style_mount_fallback_flag(std::uint8_t code);
// A sequence's layer kind (-0xc): 1 the attacks, sheathing and casting, 2
// the walk / run / turn sequences, 0 the rest.
std::uint8_t new_style_layer_kind(std::uint8_t code);
// A sequence's priority (-4; 0x58ac90 keeps a looping sequence of higher
// priority playing). 0 for codes outside the table.
std::int32_t new_style_priority(std::uint8_t code);
// The cross-fade the bone groups use when `to` replaces `from`:
// (to.blend_in + from.blend_out) / 2 ms from the table (100 ms each, 250 ms
// into STND/IDLE).
float new_style_blend_ms(std::uint8_t from, std::uint8_t to);

// The classic clip code of an old-style number ("L01"): the names table at
// 0xb787a0 (C01..C11, D01..D05, L01..L12, O01..O03, P01..P09, S01..S29,
// T01..T09), or empty for 0 and numbers from 0x4f.
std::string_view old_anim_clip(std::uint8_t old);

} // namespace hailstone::game::mechanics
