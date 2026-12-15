#pragma once

// Animation packs: a model's clips read from a binary glTF 2.0 file of the player's own
// (docs/research/animation-packs.md). One file per model, named by its code (`DAM.glb`), each glTF animation a clip.
//
// The file's joints are matched to the model's bones by name and calibrated against the model's rest pose in model
// space, so the file's axes (Y up), bone rolls and rest pose need not be EQ's: each frame, a bone's model-space
// rotation is the file joint's times a fixed per-bone offset taken at rest. Bone lengths stay the model's; the root
// and the hip bone (the root's child) take the file's model-space motion from its rest pose. Scale channels are
// ignored. Every channel is sampled onto one even grid, the clip's smallest key interval in whole milliseconds.

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "assets/character.h"

namespace hailstone::assets {

struct PackClips {
    // Animation name (the part after Blender's last '|') -> clip, its tracks in `model`'s bone order.
    std::map<std::string, AnimationClip, std::less<>> clips;
    std::vector<std::string> log; // what was skipped and why (an unknown joint, an animation no rule names, ...)
    bool refused = false;         // the whole file: it does not parse, is for another skeleton, or is not finite
    // Refused because a bone of the model has no joint in the file: it was made for another skeleton (the Luclin wood
    // elf's ELM.glb met by a classic model that borrows ELM's clips). Normal while Luclin models are switched off
    // per race, so nothing is logged.
    bool other_skeleton = false;
};

// A clip code as an animation name: a letter, two digits, an optional take letter, then optionally a weapon style
// ("L01", "C01B", "L01_2H").
bool pack_clip_code_name(std::string_view name);

// Reads `glb` for `model`. An animation is read when its name is a clip code or `wanted` says so (a manifest's
// rules name it); any other is skipped and logged. `file_code`: the model the file was made for, when it is another
// (a donor's file, ELM.glb, read for the Dark Elf): joint names starting with it are read with `model`'s code.
// The file must name every bone of `model`, or it is refused (other_skeleton).
PackClips read_pack_clips(std::span<const std::byte> glb, const CharacterModel& model,
                          const std::function<bool(std::string_view)>& wanted = {}, std::string_view file_code = {});

// hailstone.ini display.animation_packs: pack folder names under `packs` (the data folder's animations/) or absolute
// paths, comma-separated, first first; "off" or empty: none.
std::vector<std::filesystem::path> animation_pack_setting(std::string_view value, const std::filesystem::path& packs);

// A model's manifest (<MODEL>.ini, docs/research/animation-packs.md "The manifest"), as far as it is read yet: each
// slot's rules in order (`when style=... class=... combat -> clip` and `default -> clip`), its sets and clip
// settings. A rule with a condition not read yet (swimming, mounted, self) is skipped and logged. Of the clip settings, `loop` and `speed` are read.
struct PackClipSettings {
    std::optional<bool> loop; // loop = yes | no
    float speed = 1.0f;       // speed = 1.25
};
struct PackManifest {
    std::map<std::string, std::vector<PackRule>, std::less<>> slots; // "L01" -> its rules
    std::map<std::string, PackClipSettings, std::less<>> clip_settings; // [clip <name>]: loop and speed so far
    std::map<std::string, PackSet, std::less<>> sets;                   // [set <name>]
    std::vector<std::string> log;
};
PackManifest parse_pack_manifest(std::string_view text);

// The packs every model built from now on takes its clips from (thread safe; set from the settings).
void set_animation_packs(std::vector<std::filesystem::path> folders);
std::vector<std::filesystem::path> animation_packs();

// Whether the clips the packs laid over models play (/debug_anipack, for comparing a pack's clip with the game's):
// off, every model plays its own clips as if no pack were set, until switched on again. Models keep what the packs
// gave them (CharacterModel::pack_rules, pack_originals), so no model is rebuilt. Thread safe; on at start.
void set_animation_packs_enabled(bool on);
bool animation_packs_enabled();
// /debug_anipack's word: "enable" or "on" -> true, "disable" or "off" -> false (any case), nothing -> the other of
// `now`; anything else -> none.
std::optional<bool> debug_anipack_switch(std::string_view args, bool now);

// Lays the packs' clips over `model`'s. For each pack in order, the model's own file and manifest
// (<code>.glb/.ini), then its donor's (a donor's file reaches the models that borrow from it); a slot the manifest
// gives an animation, or an animation named by a clip code, replaces the model's clip of that code, unless an
// earlier pack or file already did. Files that cannot be read are logged and skipped. Returns how many clips.
std::size_t apply_animation_packs(CharacterModel& model);

} // namespace hailstone::assets
