#include "assets/animation_sequences.h"

#include <iterator>

#include "core/animation_types.h"

namespace hailstone::game::mechanics {
namespace {

// The sequence table at 0xaae3d8 (0x28-byte rows for codes 0x4f..0xb6; read
// from the exe): the tag (+0x10 from 0xaae3dc), the fallback sequence (-8),
// the priority (-4), blend in / out (+0 / +4, ms), the layer kind (-0xc,
// 0x58afa0's choice of layers) and the flags +0x19 (0x5885e0: the
// stand after it may be the combat stand) and +0x1a (0x589770: column 5
// may fall back to column 0);
// with the new-to-old map at 0xaaf428 (the old-style number of each code).
struct Sequence {
    std::string_view tag;
    std::uint8_t old, fallback, priority;
    float blend_in, blend_out;
    std::uint8_t layer_kind, flag19, flag1a;
};
constexpr Sequence kSequences[] = {
    {"XXXX", 0x00, 0x4f, 0, 100, 100, 0, 0, 1}, {"SLPR", 0x05, 0x6e, 100, 100, 100, 1, 1, 0},
    {"BLPR", 0x05, 0x50, 100, 100, 100, 1, 1, 0}, {"STPR", 0x02, 0x50, 100, 100, 100, 1, 1, 0},
    {"SLSC", 0x06, 0x50, 100, 100, 100, 1, 1, 0}, {"BLSC", 0x06, 0x53, 100, 100, 100, 1, 1, 0},
    {"STSC", 0x06, 0x53, 100, 100, 100, 1, 1, 0}, {"SL2H", 0x03, 0x50, 100, 100, 100, 1, 1, 0},
    {"BL2H", 0x03, 0x51, 100, 100, 100, 1, 1, 0}, {"ST2H", 0x04, 0x52, 100, 100, 100, 1, 1, 0},
    {"BSTB", 0x02, 0x52, 100, 100, 100, 1, 1, 0}, {"TOSS", 0x05, 0x50, 100, 100, 100, 1, 1, 0},
    {"BASH", 0x07, 0x50, 100, 100, 100, 1, 1, 0}, {"PATK", 0x08, 0x50, 100, 100, 100, 1, 1, 0},
    {"BATK", 0x09, 0x50, 100, 100, 100, 1, 1, 1}, {"WATK", 0x0a, 0x50, 100, 100, 100, 0, 1, 0},
    {"KICK", 0x01, 0x6e, 100, 100, 100, 0, 1, 0}, {"RKCK", 0x0b, 0x5f, 100, 100, 100, 0, 1, 0},
    {"SHTH", 0x00, 0x6e, 100, 100, 100, 1, 0, 0}, {"UNSH", 0x00, 0x6e, 100, 100, 100, 1, 0, 0},
    {"SHTF", 0x00, 0x61, 100, 100, 100, 1, 0, 0}, {"UNSF", 0x00, 0x62, 100, 100, 100, 1, 0, 0},
    {"MKCK", 0x2d, 0x5f, 100, 100, 100, 0, 1, 0}, {"MHA1", 0x2e, 0x50, 100, 100, 100, 0, 1, 0},
    {"MHA2", 0x2f, 0x50, 100, 100, 100, 0, 1, 0}, {"WALK", 0x11, 0x6e, 100, 100, 100, 2, 0, 0},
    {"BWLK", 0x11, 0x68, 100, 100, 100, 2, 0, 0}, {"NRUN", 0x12, 0x68, 100, 100, 100, 2, 0, 0},
    {"TURN", 0x22, 0x6e, 100, 100, 100, 2, 0, 0}, {"LTRN", 0x22, 0x6b, 100, 100, 100, 2, 0, 0},
    {"KNEL", 0x24, 0x6e, 100, 100, 100, 0, 0, 0}, {"STND", 0x20, 0x4f, 25, 250, 100, 0, 0, 0},
    {"IDLE", 0x1a, 0x6e, 50, 250, 100, 0, 0, 0}, {"STDA", 0x20, 0x6e, 25, 100, 100, 0, 1, 0},
    {"IDLA", 0x1a, 0x6f, 50, 100, 100, 0, 0, 0}, {"STDB", 0x20, 0x6e, 25, 100, 100, 0, 0, 0},
    {"IDLB", 0x1a, 0x6f, 50, 100, 100, 0, 0, 0}, {"STDC", 0x20, 0x6e, 25, 100, 100, 0, 0, 0},
    {"IDLC", 0x1a, 0x6f, 50, 100, 100, 0, 0, 0}, {"NSIT", 0x26, 0x6e, 25, 100, 100, 0, 0, 0},
    {"SIDL", 0x49, 0x76, 100, 100, 100, 0, 0, 0}, {"STDG", 0x21, 0x6e, 50, 100, 100, 0, 0, 0},
    {"STNG", 0x21, 0x6e, 50, 100, 100, 0, 0, 0}, {"CRCH", 0x18, 0x6e, 25, 100, 100, 0, 0, 0},
    {"JMPA", 0x13, 0x7c, 100, 100, 100, 0, 0, 0}, {"JMPU", 0x14, 0x6e, 100, 100, 100, 0, 0, 0},
    {"CWLK", 0x16, 0x68, 100, 100, 100, 0, 0, 0}, {"CLMB", 0x17, 0x68, 100, 100, 100, 0, 0, 0},
    {"TWTR", 0x19, 0x80, 25, 100, 100, 0, 0, 0}, {"SWIM", 0x25, 0x68, 100, 100, 100, 0, 0, 0},
    {"STUN", 0x00, 0x6e, 100, 100, 100, 0, 0, 0}, {"DRUM", 0x27, 0x6e, 100, 100, 100, 1, 0, 1},
    {"LUTE", 0x28, 0x6e, 100, 100, 100, 1, 0, 1}, {"HORN", 0x29, 0x6e, 100, 100, 100, 1, 0, 1},
    {"GCST", 0x2b, 0x6e, 100, 100, 100, 1, 0, 1}, {"DCST", 0x2a, 0x85, 100, 100, 100, 1, 0, 1},
    {"MCST", 0x2c, 0x85, 100, 100, 100, 1, 0, 1}, {"GAPO", 0x2a, 0x6e, 100, 100, 100, 1, 0, 1},
    {"OFSM", 0x2b, 0x85, 100, 100, 100, 1, 0, 1}, {"OFLG", 0x2b, 0x85, 100, 100, 100, 1, 0, 1},
    {"HESM", 0x2a, 0x85, 100, 100, 100, 1, 0, 1}, {"HELG", 0x2a, 0x85, 100, 100, 100, 1, 0, 1},
    {"OFAE", 0x2c, 0x85, 100, 100, 100, 1, 0, 1}, {"OFPB", 0x2c, 0x85, 100, 100, 100, 1, 0, 1},
    {"FLCH", 0x0c, 0x6e, 100, 100, 100, 1, 0, 1}, {"MSHT", 0x0d, 0x8f, 100, 100, 100, 1, 0, 1},
    {"SPAS", 0x0f, 0x8f, 100, 100, 100, 0, 0, 1}, {"CRMP", 0x10, 0x8f, 255, 100, 100, 0, 0, 1},
    {"DODG", 0x0c, 0x8f, 100, 100, 100, 1, 0, 1}, {"PRRY", 0x0c, 0x8f, 100, 100, 100, 1, 0, 1},
    {"RPST", 0x0c, 0x8f, 100, 100, 100, 1, 0, 1}, {"FLDM", 0x0e, 0x8f, 100, 100, 100, 0, 0, 1},
    {"FALL", 0x15, 0x8f, 100, 100, 100, 0, 0, 1}, {"NBOW", 0x46, 0x6e, 50, 100, 100, 0, 0, 1},
    {"SLTE", 0x43, 0x6e, 50, 100, 100, 0, 0, 1}, {"WAVE", 0x1d, 0x6e, 50, 100, 100, 0, 0, 1},
    {"HNOD", 0x30, 0x6e, 50, 100, 100, 0, 0, 1}, {"CLAP", 0x33, 0x6e, 50, 100, 100, 0, 0, 1},
    {"DOVR", 0x34, 0x6e, 50, 100, 100, 0, 0, 1}, {"NPNT", 0x40, 0x6e, 50, 100, 100, 0, 0, 1},
    {"LAGH", 0x36, 0x6e, 50, 100, 100, 0, 0, 1}, {"SHRG", 0x41, 0x6e, 50, 100, 100, 0, 0, 1},
    {"TRIU", 0x1b, 0x6e, 50, 100, 100, 0, 0, 1}, {"AGNY", 0x1c, 0x6e, 50, 100, 100, 0, 0, 1},
    {"NGTV", 0x1e, 0x6e, 50, 100, 100, 0, 0, 1}, {"BORD", 0x1f, 0x6e, 50, 100, 100, 0, 0, 1},
    {"PRAY", 0x32, 0x6e, 50, 100, 100, 0, 0, 1}, {"BLSH", 0x41, 0x6e, 50, 100, 100, 0, 0, 1},
    {"COGH", 0x37, 0x6e, 50, 100, 100, 0, 0, 1}, {"CRNG", 0x38, 0x6e, 50, 100, 100, 0, 0, 1},
    {"DNCE", 0x3a, 0x6e, 50, 100, 100, 0, 0, 1}, {"HSHK", 0x3b, 0x6e, 50, 100, 100, 0, 0, 1},
    {"STRE", 0x3d, 0x6e, 50, 100, 100, 0, 0, 1}, {"SHVR", 0x44, 0x6e, 50, 100, 100, 0, 0, 1},
    {"HLGH", 0x3f, 0x6e, 50, 100, 100, 0, 0, 1}, {"IMPT", 0x45, 0x6e, 50, 100, 100, 0, 0, 1},
    {"SKNL", 0x3e, 0x6e, 50, 100, 100, 0, 0, 1}, {"CATK", 0x09, 0x5d, 100, 100, 100, 1, 1, 0},
    {"HIPS", 0x3c, 0x6e, 50, 100, 100, 0, 0, 0}, {"RAIS", 0x42, 0x6e, 50, 100, 100, 0, 0, 0},
    {"SMLE", 0x4d, 0x6e, 50, 100, 100, 0, 0, 0}, {"TILT", 0x39, 0x6e, 50, 100, 100, 0, 0, 0},
    {"KBEG", 0x3e, 0x6e, 50, 100, 100, 0, 0, 0}, {"SATK", 0x06, 0x50, 100, 100, 100, 1, 1, 0},
};
static_assert(std::size(kSequences) == 0x68);
const Sequence* sequence(std::uint8_t code) {
    return code >= 0x4f && code <= 0xb6 ? &kSequences[code - 0x4f] : nullptr;
}

// The old-to-new map at 0xaaf5c8 (the new-style object's slot 0x14 for an
// old-style number).
constexpr std::uint8_t kOldToNew[0x4f] = {
    0x4f, 0x5f, 0x52, 0x56, 0x58, 0x50, 0x53, 0x5b, 0x5c, 0x5d, 0x5e, 0x60, 0x8f, 0x90, 0x96, 0x91,
    0x92, 0x68, 0x6a, 0x7b, 0x7c, 0x97, 0x7d, 0x7e, 0x7a, 0x7f, 0x6f, 0xa1, 0xa2, 0x9a, 0xa3, 0xa4,
    0x6e, 0x79, 0x6b, 0x4f, 0x6d, 0x80, 0x76, 0x82, 0x83, 0x84, 0x86, 0x85, 0x87, 0x65, 0x66, 0x67,
    0x9b, 0x4f, 0xa5, 0x9c, 0x9d, 0xa6, 0x9f, 0xa7, 0xa8, 0xb4, 0xa9, 0xaa, 0xb1, 0xab, 0xaf, 0xad,
    0x9e, 0xa0, 0xb2, 0x99, 0xac, 0xae, 0x98, 0x6e, 0x6f, 0x77, 0x6e, 0x4f, 0x4f, 0xb3, 0x6a,
};

// The old-style names at 0xb787a0 (0x14 bytes each), as CreateActorDefinition fills them.
constexpr std::string_view kOldNames[0x4f] = {
    "", "C01", "C02", "C03", "C04", "C05", "C06", "C07", "C08", "C09", "C10", "C11", "D01",
    "D02", "D03", "D04", "D05", "L01", "L02", "L03", "L04", "L05", "L06", "L07", "L08", "L09",
    "O01", "S01", "S02", "S03", "S04", "S05", "P01", "P02", "P03", "P04", "P05", "P06", "P07",
    "T01", "T02", "T03", "T04", "T05", "T06", "T07", "T08", "T09", "S06", "S07", "S08", "S09",
    "S10", "S11", "S12", "S13", "S14", "S15", "S16", "S17", "S18", "S19", "S20", "S21", "S22",
    "S23", "S24", "S25", "S26", "S27", "S28", "P08", "O02", "O03", "P09", "L11", "L12", "S29",
    "L10",
};

} // namespace

std::string_view new_style_tag(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s && code != 0x4f ? s->tag : std::string_view{};
}

std::uint8_t new_to_old_anim(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s ? s->old : 0;
}

std::uint8_t old_to_new_anim(std::uint8_t old) {
    return old < static_cast<std::uint8_t>(AnimationType::End) ? kOldToNew[old] : old;
}

std::uint8_t new_style_fallback(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s ? s->fallback : 0x4f;
}

bool new_style_attack_flag(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s && s->flag19 != 0;
}

bool new_style_mount_fallback_flag(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s && s->flag1a != 0;
}

std::uint8_t new_style_layer_kind(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s ? s->layer_kind : 0;
}

std::int32_t new_style_priority(std::uint8_t code) {
    const Sequence* s = sequence(code);
    return s ? s->priority : 0;
}

float new_style_blend_ms(std::uint8_t from, std::uint8_t to) {
    const Sequence* a = sequence(from);
    const Sequence* b = sequence(to);
    return ((b ? b->blend_in : 100.0f) + (a ? a->blend_out : 100.0f)) / 2.0f;
}

std::string_view old_anim_clip(std::uint8_t old) {
    return old > 0 && old < static_cast<std::uint8_t>(AnimationType::End) ? kOldNames[old] : std::string_view{};
}

} // namespace hailstone::game::mechanics
