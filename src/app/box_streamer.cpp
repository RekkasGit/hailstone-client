#include "app/box_streamer.h"

#include <limits>

#include "game/spells.h"
#include "net/aa_packets.h"
#include "net/forwarding.h"
#include "net/game_connection.h"
#include "net/opcodes.h"
#include "net/spell_packets.h"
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
    // A new zone: what was gathered in the old one goes in its own generation, and its positions are dropped. (Kept
    // with no watch too: the own state's header carries it.)
    if (zone_generation != generation_) {
        send_batch();
        positions_.clear();
        generation_ = zone_generation;
    }
    if (watch_ == net::box::Watch::None) return;
    if (!net::forwarded(net::forward_rule_for_wire(p.opcode), attached())) return;
    if (!attached()) {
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

void BoxStreamer::set_watch(net::box::Watch watch) {
    if (watch == watch_) return;
    watch_ = watch;
    if (watch_ == net::box::Watch::None) {
        batch_.clear();
        positions_.clear();
    }
    // Attaching: the held positions go now, ahead of what comes uncoalesced.
    if (attached()) take_positions();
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

void BoxStreamer::send_catchup(Clock::time_point now, const net::box::OwnState& own,
                               std::span<const net::box::StreamPacket> packets, std::uint32_t zone_generation) {
    if (!opt_.send) return;
    // What was gathered before it goes first, numbered before the catch-up's end; nothing is held back after it.
    take_positions();
    flush(now, own);
    net::box::Header h;
    h.epoch = opt_.epoch;
    h.zone_generation = zone_generation;
    for (auto& m : net::box::encode_catchup(h, packets, sequence_)) opt_.send(std::move(m));
    generation_ = zone_generation;
    own_sent_.reset(); // a copy built from nothing has none, and has it at once
    own_due_ = {};
    flush(now, own);
}

void BoxStreamer::flush(Clock::time_point now, const net::box::OwnState& own) {
    if (!opt_.send) return;
    if (!positions_.empty() && now >= positions_due_) {
        take_positions();
        positions_due_ = now + opt_.position_interval;
    }
    send_batch();
    if (own_sent_ != own && (attached() || now >= own_due_)) {
        net::box::Header h;
        h.epoch = opt_.epoch;
        h.zone_generation = generation_;
        h.sequence = sequence_++;
        opt_.send(net::box::encode_own_state(h, own));
        own_sent_ = own;
        own_due_ = now + opt_.own_interval;
    }
}

std::vector<net::box::StreamPacket> live_catchup_packets(const net::GameConnection& conn, std::int64_t unix_now,
                                                         std::int64_t now_ms) {
    std::vector<net::box::StreamPacket> out;
    auto add = [&](net::AppPacket p) { out.push_back({net::box::Stream::Zone, std::move(p)}); };
    if (const auto tod = conn.current_time_of_day()) add(net::encode(*tod));
    const game::AltAdvState& aa = conn.alt_adv();
    for (const auto& [id, ability] : aa.table) add(net::encode_send_aa_table(ability));
    if (!aa.owned.empty() || aa.spent != 0) {
        net::RespondAA r;
        r.spent = aa.spent;
        r.assigned = aa.assigned;
        r.owned = aa.owned;
        add(net::encode(r));
    }
    if (!aa.table.empty() || aa.points != 0 || aa.exp != 0 || aa.percent != 0) {
        net::AAExpUpdate u;
        u.exp = aa.exp;
        u.points = aa.points;
        u.percent = aa.percent;
        add(net::encode(u));
    }
    // A timer's start on our clock, as AltAdvState::set_timer reads it back: begin + (the copy's now - server_now).
    if (aa.timers_seen && unix_now >= 0 && unix_now <= std::numeric_limits<std::uint32_t>::max()) {
        for (std::size_t i = 0; i < aa.timers.size(); ++i) {
            const std::int64_t started = aa.timers[i];
            if (started <= 0 || started > std::numeric_limits<std::uint32_t>::max()) continue;
            net::AATimer t;
            t.timer = static_cast<std::uint32_t>(i);
            t.begin = static_cast<std::uint32_t>(started);
            t.server_now = static_cast<std::uint32_t>(unix_now);
            add(net::encode(t));
        }
    }
    // Every buff slot: the copy's profile may hold buffs that have since faded, so an empty slot is removed.
    const std::uint32_t me = conn.world().player_id;
    if (me != 0) {
        const auto& buffs = conn.spell_state().buffs;
        for (std::size_t slot = 0; slot < buffs.size(); ++slot) {
            const game::BuffSlot& b = buffs[slot];
            net::BuffPacket p;
            p.entity_id = me;
            p.slot = static_cast<std::uint32_t>(slot);
            if (b.empty()) {
                p.fade = 1;
                p.buff.spell_id = 0xffffffffu;
            } else {
                p.fade = 0;
                p.buff.effect_type = b.effect_type;
                p.buff.level = b.level;
                p.buff.bard_modifier = b.modifier;
                p.buff.spell_id = b.spell;
                p.buff.duration = game::buff_tics_left(b.tics, b.received_ms, now_ms);
                p.buff.caster_id = b.caster_id;
                p.buff.num_hits = b.num_hits;
                for (std::size_t k = 0; k < b.slot_data.size(); ++k) p.buff.slot_data[k] = b.slot_data[k];
            }
            add(net::encode(p));
        }
    }
    return out;
}

} // namespace hailstone::app
