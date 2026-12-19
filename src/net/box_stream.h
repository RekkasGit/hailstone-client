#pragma once

// The messages between a headless box and the display (Hailstone's own; docs/research/headless-boxes.md,
// "Messages"). Every one starts with the same header; written with ByteWriter and read with ByteReader. A message
// that is short, past its limits, of another format version or with bytes left over is refused (nullopt), which
// the display treats as a gap in the stream.
//
// Built so far (step 1d): the box's forwarded packets, one batch a tick, and its own state. The catch-up log, the
// chat snapshot, the lockstep frames, remote windows and the display's commands come with the steps that use them.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "net/packet.h"

namespace hailstone::net::box {

inline constexpr std::uint16_t kFormatVersion = 1;
// From the previous work until measured: a message at most 8 MiB.
inline constexpr std::size_t kMaxMessage = std::size_t{8} << 20;
inline constexpr std::size_t kMaxCharacterName = 64;

enum class Kind : std::uint16_t {
    Packets = 1,  // a batch of one tick's forwarded packets
    OwnState = 2, // the box's own state, the whole record each time it changes
};

// A box run's presence uuid as 16 bytes: a new epoch is a new copy.
using Epoch = std::array<std::uint8_t, 16>;
// 32 hexadecimal digits (net::actors::new_uuid's), with or without the usual dashes; nullopt for anything else.
std::optional<Epoch> epoch_from_uuid(std::string_view uuid);

struct Header {
    std::uint16_t version = kFormatVersion;
    Kind kind = Kind::Packets;
    Epoch epoch{};
    std::uint64_t sequence = 0;        // per box and epoch
    std::uint32_t zone_generation = 0; // GameConnection::xtargets().zone: anything of an older one is dropped
    bool operator==(const Header&) const = default;
};
inline constexpr std::size_t kHeaderSize = 2 + 2 + 16 + 8 + 4;

// The session a forwarded packet came in on.
enum class Stream : std::uint8_t { World = 0, Zone = 1 };

struct StreamPacket {
    Stream stream = Stream::Zone;
    AppPacket packet; // the opcode as received, and its body
};
// Each packet's share of a batch: stream, opcode and the body's length.
inline constexpr std::size_t kPacketOverhead = 1 + 2 + 4;

// The box's own state: what the server does not echo back to it (the previous work's field list, "Prior work").
// Not yet: the position report's sequence counters, the extended target slots, the inventory's revision and open
// dialogs, which the attached box's control needs (steps 3 and 4).
struct OwnState {
    std::string character;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float heading = 0.0f; // 0..512
    float velocity_x = 0.0f, velocity_y = 0.0f, velocity_z = 0.0f;
    bool moving = false;
    std::uint32_t target = 0; // the spawn targeted, 0 none
    std::uint8_t stand_state = 100;
    std::int8_t owner_status = 0;
    bool dead = false, auto_attack = false, auto_fire = false, running = true;
    std::int64_t hp = 0, max_hp = 0;
    std::uint32_t mana = 0, max_mana = 0, endurance = 0, max_endurance = 0;
    bool operator==(const OwnState&) const = default;
};

struct Message {
    Header header;
    std::vector<StreamPacket> packets; // Kind::Packets
    std::optional<OwnState> own;       // Kind::OwnState
};

// header.kind is set by each. A batch whose encoding would pass kMaxMessage is the caller's to split
// (packets_size gives a batch's size).
std::vector<std::byte> encode_packets(Header header, std::span<const StreamPacket> packets);
std::vector<std::byte> encode_own_state(Header header, const OwnState& own);
std::size_t packets_size(std::span<const StreamPacket> packets);

std::optional<Message> parse_box_message(std::span<const std::byte> bytes);

} // namespace hailstone::net::box
