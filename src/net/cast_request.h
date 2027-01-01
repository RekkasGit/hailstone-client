#pragma once

#include <array>
#include <cstdint>

namespace hailstone::game::mechanics::cast {

// The OP_CastSpell payload (0x2c bytes after the opcode), as built at the
// frame's +0x3c. Bytes +0x1d..+0x1f are never written; the position is
// written when there is one, else zeroed by LaunchSpellData_Init on an item
// cast or a spell cast of at most 100 ms, else left unset (`position_set`).
struct Packet {
    std::uint32_t slot = 0;           // +0x00 (the gem byte)
    std::int32_t spell_id = 0;        // +0x04
    std::array<std::uint32_t, 3> item_location{}; // +0x08
    std::uint32_t target_id = 0;      // +0x14
    std::uint32_t crc = 0;            // +0x18
    std::uint8_t has_position = 0;    // +0x1c
    bool position_set = false;
    std::array<std::uint32_t, 3> position{}; // +0x20 y, x, z (floats, the argument's order)
    // The 44 payload bytes (unset bytes are 0).
    std::array<std::uint8_t, 0x2c> bytes() const;
};

} // namespace hailstone::game::mechanics::cast
