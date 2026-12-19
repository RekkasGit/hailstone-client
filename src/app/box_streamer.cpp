#include "app/box_streamer.h"

#include "net/forwarding.h"
#include "net/opcodes.h"
#include "net/zone_packets.h"

namespace hailstone::app {

namespace {

// The spawn a position update moves, for the opcodes coalesced while unattached.
std::optional<std::uint16_t> position_spawn(const net::AppPacket& p) {
    switch (net::from_wire(p.opcode)) {
    case net::Op::ClientUpdate:
    case net::Op::MobUpdate:
        if (auto u = net::decode_spawn_position_update(p)) return u->spawn_id;
        return std::nullopt;
    case net::Op::NPCMoveUpdate:
        if (auto u = net::decode_npc_move_update(p)) return u->spawn_id;
        return std::nullopt;
    default: return std::nullopt;
    }
}

} // namespace

void BoxStreamer::packet(net::box::Stream stream, const net::AppPacket& p, std::uint32_t zone_generation) {
    if (!opt_.send) return;
    if (!net::forwarded(net::forward_rule_for_wire(p.opcode), attached_)) return;
    // A new zone: what was gathered in the old one goes in its own generation, and its positions are dropped.
    if (zone_generation != generation_) {
        send_batch();
        positions_.clear();
        generation_ = zone_generation;
    }
    if (!attached_) {
        if (const auto spawn = position_spawn(p)) {
            positions_[*spawn] = {stream, p};
            return;
        }
        // A spawn gone (or its id given to a new one) takes its held position with it: a later update of the old
        // spawn must not move the new one.
        if (net::from_wire(p.opcode) == net::Op::DeleteSpawn)
            if (const auto id = net::decode_delete_spawn(p)) positions_.erase(static_cast<std::uint16_t>(*id));
    }
    batch_.push_back({stream, p});
}

void BoxStreamer::set_attached(bool attached) {
    if (attached == attached_) return;
    attached_ = attached;
    // Attaching: the held positions go now, ahead of what comes uncoalesced.
    if (attached_) take_positions();
}

void BoxStreamer::take_positions() {
    for (auto& [spawn, p] : positions_) batch_.push_back(std::move(p));
    positions_.clear();
}

void BoxStreamer::send_batch() {
    if (batch_.empty() || !opt_.send) {
        batch_.clear();
        return;
    }
    net::box::Header h;
    h.epoch = opt_.epoch;
    h.zone_generation = generation_;
    // Split where one message would pass the limit; a packet larger than a whole message cannot arrive (the session
    // refuses payloads that size), but is sent alone rather than lost.
    std::size_t start = 0;
    while (start < batch_.size()) {
        std::size_t end = start;
        std::size_t size = net::box::kHeaderSize + 4;
        while (end < batch_.size()) {
            const std::size_t add = net::box::kPacketOverhead + batch_[end].packet.data.size();
            if (end > start && size + add > net::box::kMaxMessage) break;
            size += add;
            ++end;
        }
        h.sequence = sequence_++;
        opt_.send(net::box::encode_packets(h, std::span(batch_).subspan(start, end - start)));
        start = end;
    }
    batch_.clear();
}

void BoxStreamer::flush(Clock::time_point now, const net::box::OwnState& own) {
    if (!opt_.send) return;
    if (!positions_.empty() && now >= positions_due_) {
        take_positions();
        positions_due_ = now + opt_.position_interval;
    }
    send_batch();
    if (own_sent_ != own) {
        net::box::Header h;
        h.epoch = opt_.epoch;
        h.zone_generation = generation_;
        h.sequence = sequence_++;
        opt_.send(net::box::encode_own_state(h, own));
        own_sent_ = own;
    }
}

} // namespace hailstone::app
