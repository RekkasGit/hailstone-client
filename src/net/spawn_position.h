#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "core/fpu.h"

namespace hailstone::game::mechanics {

// A spawn's physics block (PlayerBase +0x64..), the fields an update sets,
// with the original's Y/X naming (game/coords.h swaps them for the world).
struct SpawnPhysics {
    float y = 0.0f, x = 0.0f, z = 0.0f;                   // +0..+8
    float speed_y = 0.0f, speed_x = 0.0f, speed_z = 0.0f; // +0xc..+0x14: units per physics tick
    float speed_run = 0.0f;      // +0x18: the animation field x 0.025
    float heading = 0.0f;        // +0x1c, 512ths (signed: -256..256)
    float speed_heading = 0.0f;  // +0x28: the turn rate
    float pitch = 0.0f;          // +0x2c CameraAngle
};

// The five packed dwords after the u16 spawn id and u16 vehicle id.
using PackedPosition = std::array<std::uint32_t, 5>;

// What the unpack does with the z (only with a spawn).
struct UnpackZ {
    bool spawn = true;          // a spawn: without one the z is not stored
    bool levitating = false;    // its physics mode (vf78 +0xc) is 2 or 5: z follows only moves of more than 5
    bool keep_level = false;    // the caller's flag (Handle_OP_ClientUpdate passes 0)
    bool vf54 = false;          // PlayerClient +0x54: the old z is restored and vz cleared
    bool keep_z_global = false; // 0xdcf224: with vf54 only vz is cleared
};

// unpack_physics @0x4ee6c0: each field is the signed integer times its unit
// (0.125 positions, 1/64 deltas, 0.25 heading and pitch, 0.025 SpeedRun,
// 0.05 the turn rate), rounded to float. A vehicle's transform (0x8d0130)
// is the caller's.
void unpack_spawn_position(SpawnPhysics& physics, const PackedPosition& packed, const UnpackZ& z,
                           const Fpu& fpu = Fpu{});

// Animation 66 in both the animation and the turn-rate fields: a stop
// (Handle_OP_ClientUpdate clears both and the deltas before the unpack, and
// sets the spawn's motion state +0x270 to 6). Returns whether it was one.
bool clear_stopped_motion(PackedPosition& packed);

// Handle_OP_NPCMoveUpdate @0x4b3ef0: the bit stream
// unpacked into the 0x18-byte OP_ClientUpdate record that it hands to
// Handle_OP_ClientUpdate. Fields are read high bit first (BitStream::ReadUInt
// @0x80d380); the signed ones (BitStream::ReadInt @0x80d460) are a sign bit
// then n-1 bits of magnitude. A value that runs past the end reads as 0.
// Layout: spawn id and vehicle id (16 bits each), six flag bits, y, x and z
// (19 bits), the heading (12), then by flag: 1 pitch (12), 2 animation (10),
// 4 the turn rate (10), 8 delta z (13), 0x10 delta x (13), 0x20 delta y (13).
// record[0] is the two ids; record[k + 1] is PackedPosition[k].
std::array<std::uint32_t, 6> unpack_npc_move_update(std::span<const std::uint8_t> data);

} // namespace hailstone::game::mechanics
