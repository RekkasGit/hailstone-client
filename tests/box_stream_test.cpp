// The box-to-display stream (net/box_stream.h, app/box_streamer.h): the messages round trip and refuse what is
// short, long or mangled; the box's batches follow the forwarding table, coalesce positions while unattached, and
// number every message in one sequence.
#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <random>
#include <span>
#include <vector>

#include "app/box_streamer.h"
#include "net/actor_bus.h"
#include "net/box_stream.h"
#include "net/opcodes.h"
#include "net/zone_packets.h"

using namespace hailstone;
using namespace hailstone::net;
using namespace std::chrono_literals;

namespace {

box::Header header(std::uint64_t sequence = 7) {
    box::Header h;
    h.epoch = *box::epoch_from_uuid(actors::new_uuid());
    h.sequence = sequence;
    h.zone_generation = 3;
    return h;
}

box::OwnState own() {
    box::OwnState o;
    o.character = "Gennro";
    o.x = 1.5f;
    o.y = -2.0f;
    o.z = 3.25f;
    o.heading = 128.0f;
    o.velocity_x = 0.5f;
    o.moving = true;
    o.target = 102;
    o.stand_state = 110;
    o.dead = false;
    o.auto_attack = true;
    o.running = false;
    o.hp = 5'000'000'000;
    o.max_hp = 6'000'000'000;
    o.hp_items = 120;
    o.max_hp_items = 150;
    o.mana = 10;
    o.max_mana = 20;
    o.endurance = 30;
    o.max_endurance = 40;
    return o;
}

AppPacket position(std::uint16_t spawn, float x) {
    SpawnPositionUpdate u;
    u.spawn_id = spawn;
    u.motion.x = x;
    return encode(u);
}

AppPacket op(Op o, std::vector<std::byte> body = {std::byte{1}, std::byte{2}}) { return AppPacket(to_wire(o), body); }

struct Sink {
    std::vector<box::Message> got;
    std::function<void(std::vector<std::byte>)> fn() {
        return [this](std::vector<std::byte> b) {
            auto m = box::parse_box_message(b);
            REQUIRE(m);
            got.push_back(std::move(*m));
        };
    }
    std::vector<std::uint16_t> opcodes() const {
        std::vector<std::uint16_t> out;
        for (const auto& m : got)
            for (const auto& p : m.packets) out.push_back(p.packet.opcode);
        return out;
    }
};

// A streamer the display watches for a kept copy, unless `watch` says otherwise.
app::BoxStreamer streamer(Sink& sink, box::Watch watch = box::Watch::Copy) {
    app::BoxStreamer::Options o;
    o.epoch = *box::epoch_from_uuid(actors::new_uuid());
    o.send = sink.fn();
    app::BoxStreamer s(std::move(o));
    s.set_watch(watch);
    return s;
}

} // namespace

TEST_CASE("Box stream: an epoch is a uuid's 16 bytes, dashed or not") {
    const auto e = box::epoch_from_uuid("00112233445566778899aabbccddeeff");
    REQUIRE(e);
    CHECK((*e)[0] == 0x00);
    CHECK((*e)[15] == 0xff);
    CHECK(box::epoch_from_uuid("00112233-4455-6677-8899-AABBCCDDEEFF") == e);
    CHECK_FALSE(box::epoch_from_uuid("0011223344556677889aabbccddeeff"));    // 31 digits
    CHECK_FALSE(box::epoch_from_uuid("00112233445566778899aabbccddeefg"));   // not hex
    CHECK_FALSE(box::epoch_from_uuid("00112233+4455-6677-8899-aabbccddeeff")); // a dash missing
    CHECK(box::epoch_from_uuid(actors::new_uuid()));
}

TEST_CASE("Box stream: a batch of packets and the own state round trip") {
    const box::Header h = header();
    std::vector<box::StreamPacket> packets{{box::Stream::World, op(Op::GuildsList)},
                                           {box::Stream::Zone, position(5, 1.0f)},
                                           {box::Stream::Zone, AppPacket(0x1234)}}; // an empty body
    const auto bytes = box::encode_packets(h, packets);
    CHECK(bytes.size() == box::packets_size(packets));
    const auto m = box::parse_box_message(bytes);
    REQUIRE(m);
    CHECK(m->header.kind == box::Kind::Packets);
    CHECK(m->header.epoch == h.epoch);
    CHECK(m->header.sequence == 7);
    CHECK(m->header.zone_generation == 3);
    REQUIRE(m->packets.size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(m->packets[i].stream == packets[i].stream);
        CHECK(m->packets[i].packet.opcode == packets[i].packet.opcode);
        CHECK(m->packets[i].packet.data == packets[i].packet.data);
    }
    const auto o = box::parse_box_message(box::encode_own_state(h, own()));
    REQUIRE(o);
    CHECK(o->header.kind == box::Kind::OwnState);
    REQUIRE(o->own);
    CHECK(*o->own == own());
}

TEST_CASE("Box stream: a short, long, foreign or mangled message is refused, never misread") {
    const auto good = box::encode_packets(header(), std::vector<box::StreamPacket>{{box::Stream::Zone, op(Op::HPUpdate)}});
    const auto state = box::encode_own_state(header(), own());
    for (const auto* msg : {&good, &state}) {
        for (std::size_t n = 0; n < msg->size(); ++n)
            CHECK_FALSE(box::parse_box_message(std::span(*msg).first(n)));
        auto longer = *msg;
        longer.push_back(std::byte{0});
        CHECK_FALSE(box::parse_box_message(longer));
    }
    auto version = good;
    version[0] = std::byte{2};
    CHECK_FALSE(box::parse_box_message(version));
    auto kind = good;
    kind[2] = std::byte{99};
    CHECK_FALSE(box::parse_box_message(kind));
    auto count = good; // a count no bytes could hold
    count[box::kHeaderSize + 3] = std::byte{0x7f};
    CHECK_FALSE(box::parse_box_message(count));
    auto stream = good;
    stream[box::kHeaderSize + 4] = std::byte{2};
    CHECK_FALSE(box::parse_box_message(stream));
    auto name = state;
    name[box::kHeaderSize] = std::byte{box::kMaxCharacterName + 1};
    CHECK_FALSE(box::parse_box_message(name));
    CHECK_FALSE(box::parse_box_message(std::vector<std::byte>(box::kMaxMessage + 1)));

    // Mangled: random bytes and flipped bits over good messages; parsing may refuse or accept, never fault.
    std::mt19937 rng(1234);
    for (int i = 0; i < 4000; ++i) {
        auto b = i % 2 ? good : state;
        for (int flips = 1 + static_cast<int>(rng() % 4); flips > 0; --flips)
            b[rng() % b.size()] ^= static_cast<std::byte>(1u << (rng() % 8));
        (void)box::parse_box_message(b);
        std::vector<std::byte> noise(rng() % 96);
        for (auto& x : noise) x = static_cast<std::byte>(rng());
        (void)box::parse_box_message(noise);
    }
}

TEST_CASE("Box streamer: what is forwarded follows the table, attached and not") {
    Sink sink;
    auto s = streamer(sink);
    const auto now = app::BoxStreamer::Clock::now();
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);           // state
    s.packet(box::Stream::Zone, op(Op::ChannelMessage), 1);     // presentation
    s.packet(box::Stream::World, op(Op::ZoneServerInfo), 1);    // local
    std::uint16_t free_value = 0xfffe; // a value the table does not know (a server extension's)
    while (from_wire(free_value) != Op::Unknown) --free_value;
    s.packet(box::Stream::Zone, AppPacket(free_value, {}), 1);
    s.flush(now, {});
    CHECK(sink.opcodes() == std::vector<std::uint16_t>{to_wire(Op::HPUpdate), free_value});
    sink.got.clear();
    s.set_watch(box::Watch::Attached);
    s.packet(box::Stream::Zone, op(Op::ChannelMessage), 1);
    s.packet(box::Stream::World, op(Op::ZoneServerInfo), 1);
    s.flush(now, {});
    CHECK(sink.opcodes() == std::vector<std::uint16_t>{to_wire(Op::ChannelMessage)});
}

TEST_CASE("Box streamer: unattached, positions are the latest per spawn, at most every interval") {
    Sink sink;
    auto s = streamer(sink);
    auto now = app::BoxStreamer::Clock::now();
    s.packet(box::Stream::Zone, position(5, 1.0f), 1);
    s.packet(box::Stream::Zone, position(6, 1.0f), 1);
    s.packet(box::Stream::Zone, position(5, 2.0f), 1);
    s.flush(now, {});
    REQUIRE(sink.opcodes().size() == 2); // one per spawn, the newest
    REQUIRE(sink.got.front().header.kind == box::Kind::Packets); // (the own state follows it)
    REQUIRE_FALSE(sink.got.front().packets.empty());
    const auto first = decode_spawn_position_update(sink.got.front().packets[0].packet);
    REQUIRE(first);
    CHECK(first->spawn_id == 5);
    CHECK(first->motion.x == doctest::Approx(2.0f));
    sink.got.clear();
    // Within the interval they wait; a state packet does not.
    s.packet(box::Stream::Zone, position(5, 3.0f), 1);
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);
    s.flush(now + 50ms, {});
    CHECK(sink.opcodes() == std::vector<std::uint16_t>{to_wire(Op::HPUpdate)});
    sink.got.clear();
    s.flush(now + 100ms, {});
    CHECK(sink.opcodes() == std::vector<std::uint16_t>{to_wire(Op::ClientUpdate)});
    sink.got.clear();
    // A spawn gone takes its held position with it.
    s.packet(box::Stream::Zone, position(7, 1.0f), 1);
    s.packet(box::Stream::Zone, encode_delete_spawn(7), 1);
    s.flush(now + 300ms, {});
    CHECK(sink.opcodes() == std::vector<std::uint16_t>{to_wire(Op::DeleteSpawn)});
    sink.got.clear();
    // Attached, every update goes as it came.
    s.set_watch(box::Watch::Attached);
    s.packet(box::Stream::Zone, position(5, 4.0f), 1);
    s.packet(box::Stream::Zone, position(5, 5.0f), 1);
    s.flush(now + 310ms, {});
    CHECK(sink.opcodes().size() == 2);
}

TEST_CASE("Box streamer: one sequence for every message; the own state only when it changes; zones apart") {
    Sink sink;
    auto s = streamer(sink);
    const auto now = app::BoxStreamer::Clock::now();
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);
    s.flush(now, own());
    s.flush(now + 200ms, own()); // nothing new
    box::OwnState moved = own();
    moved.x += 1.0f;
    s.flush(now + 200ms, moved);
    REQUIRE(sink.got.size() == 3);
    CHECK(sink.got[0].header.kind == box::Kind::Packets);
    CHECK(sink.got[1].header.kind == box::Kind::OwnState);
    CHECK(sink.got[2].own->x == doctest::Approx(moved.x));
    for (std::size_t i = 0; i < sink.got.size(); ++i) CHECK(sink.got[i].header.sequence == i);
    sink.got.clear();
    // A packet of the next zone sends the last zone's first, in its own generation.
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);
    s.packet(box::Stream::Zone, op(Op::ManaChange), 2);
    s.flush(now, moved);
    REQUIRE(sink.got.size() == 2);
    CHECK(sink.got[0].header.zone_generation == 1);
    CHECK(sink.got[1].header.zone_generation == 2);
    CHECK(sink.got[1].header.sequence == sink.got[0].header.sequence + 1);
}

TEST_CASE("Box stream: the display's watch round trips; a level past attached is refused") {
    for (const auto w : {box::Watch::None, box::Watch::Copy, box::Watch::Attached}) {
        const auto m = box::parse_box_message(box::encode_watch(header(), w));
        REQUIRE(m);
        CHECK(m->header.kind == box::Kind::Watch);
        CHECK(m->watch == w);
    }
    auto bad = box::encode_watch(header(), box::Watch::Attached);
    bad.back() = std::byte{3};
    CHECK_FALSE(box::parse_box_message(bad));
    bad.pop_back();
    CHECK_FALSE(box::parse_box_message(bad));
}

TEST_CASE("Box streamer: with no watch, the own state alone, at most every interval, in its zone generation") {
    Sink sink;
    auto s = streamer(sink, box::Watch::None);
    const auto now = app::BoxStreamer::Clock::now();
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);
    s.packet(box::Stream::Zone, position(5, 1.0f), 1);
    s.flush(now, own());
    REQUIRE(sink.got.size() == 1);
    CHECK(sink.got[0].header.kind == box::Kind::OwnState);
    CHECK(sink.got[0].header.zone_generation == 1);
    box::OwnState moved = own();
    moved.x += 1.0f;
    s.flush(now + 50ms, moved); // within the interval: waits
    CHECK(sink.got.size() == 1);
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 2);
    s.flush(now + 100ms, moved);
    REQUIRE(sink.got.size() == 2);
    CHECK(sink.got[1].own->x == doctest::Approx(moved.x));
    CHECK(sink.got[1].header.zone_generation == 2);
    CHECK(sink.got[1].header.sequence == 1);
}

TEST_CASE("Box streamer: attached, the own state goes at once; back to no watch, what was gathered is dropped") {
    Sink sink;
    auto s = streamer(sink, box::Watch::Attached);
    const auto now = app::BoxStreamer::Clock::now();
    s.flush(now, own());
    box::OwnState moved = own();
    moved.x += 1.0f;
    s.flush(now + 1ms, moved);
    CHECK(sink.got.size() == 2);
    sink.got.clear();
    s.set_watch(box::Watch::Copy);
    s.packet(box::Stream::Zone, position(5, 1.0f), 1); // held for the interval
    s.packet(box::Stream::Zone, op(Op::HPUpdate), 1);
    s.set_watch(box::Watch::None);
    s.flush(now + 1s, moved);
    CHECK(sink.got.empty());
}

namespace {
box::Possessions possessions(std::uint8_t mark) {
    box::Possessions p;
    p.inventory = {std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}, std::byte{mark}};
    p.carried = {1, 2, 3, 4};
    p.cursor = {5, 6, 7, 8};
    p.bank = {9, 10, 11, 12};
    p.shared_platinum = 13;
    return p;
}
std::size_t count_kind(const Sink& sink, box::Kind k) {
    std::size_t n = 0;
    for (const auto& m : sink.got) n += m.header.kind == k;
    return n;
}
} // namespace

TEST_CASE("Box stream: the possessions round trip; a short one or an inventory past its bytes is refused") {
    const auto bytes = box::encode_possessions(header(), possessions(7));
    const auto m = box::parse_box_message(bytes);
    REQUIRE(m);
    CHECK(m->header.kind == box::Kind::OwnPossessions);
    REQUIRE(m->possessions);
    CHECK(*m->possessions == possessions(7));
    for (std::size_t n = 0; n < bytes.size(); ++n) CHECK_FALSE(box::parse_box_message(std::span(bytes).first(n)));
    auto longer = bytes;
    longer[box::kHeaderSize] = std::byte{0xff}; // the inventory's length, past what follows
    CHECK_FALSE(box::parse_box_message(longer));
}

TEST_CASE("Box streamer: possessions go to a kept copy when they change, at most every interval, and after a catch-up") {
    Sink sink;
    auto s = streamer(sink, box::Watch::None);
    const auto now = app::BoxStreamer::Clock::now();
    s.set_possessions(possessions(1));
    s.flush(now, own());
    CHECK(count_kind(sink, box::Kind::OwnPossessions) == 0); // no copy kept: the own state alone
    s.set_watch(box::Watch::Copy);
    s.flush(now + 200ms, own());
    CHECK(count_kind(sink, box::Kind::OwnPossessions) == 1);
    s.set_possessions(possessions(1)); // the same: nothing new
    s.flush(now + 210ms, own());
    CHECK(count_kind(sink, box::Kind::OwnPossessions) == 1);
    s.set_possessions(possessions(2));
    s.flush(now + 250ms, own()); // within the 100 ms interval of the last (+200 ms)
    CHECK(count_kind(sink, box::Kind::OwnPossessions) == 1);
    s.flush(now + 300ms, own());
    REQUIRE(count_kind(sink, box::Kind::OwnPossessions) == 2);
    CHECK(sink.got.back().possessions == possessions(2));
    // A catch-up: a copy built from nothing has them again, after the catch-up's end.
    sink.got.clear();
    s.send_catchup(now + 510ms, own(), {}, 1);
    REQUIRE_FALSE(sink.got.empty());
    CHECK(sink.got.back().header.kind == box::Kind::OwnPossessions);
    // Attached, a change goes at once.
    s.set_watch(box::Watch::Attached);
    s.set_possessions(possessions(3));
    s.flush(now + 511ms, own());
    CHECK(sink.got.back().possessions == possessions(3));
}

TEST_CASE("Box streamer: an attach request spends no sequence of the stream and changes no watch") {
    Sink sink;
    auto s = streamer(sink, box::Watch::None);
    const auto before = s.next_sequence();
    s.request_attach();
    REQUIRE(sink.got.size() == 1);
    CHECK(sink.got.front().header.kind == box::Kind::AttachRequest);
    CHECK(s.next_sequence() == before);
    CHECK(s.watch() == box::Watch::None); // (what it forwards follows the display's watch)
    CHECK_FALSE(s.attached());
}
