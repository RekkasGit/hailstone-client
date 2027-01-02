// Feed the same zone handlers and snapshot reader as the frame. Device and pattern tests use a fake pad.
#include <doctest/doctest.h>

#include "app/gamepad_alerts.h"
#include "core/byte_io.h"
#include "mock_server/harness.h"
#include "mq_test_world.h"
#include "net/group_packets.h"
#include "net/social_packets.h"
#include "net/spell_packets.h"
#include "net/zone_packets.h"

using namespace hailstone;
using namespace hailstone::net;
using namespace hailstone::test;

namespace {

using A = game::PadAlert;

game::PadAlertSnapshot sample(GameConnection& conn, bool tell = false) {
    game::PadAlertSettings settings;
    settings.preset = game::PadPreset::Immersive;
    return app::read_pad_alerts(conn, true, tell, &settings);
}

bool only(const game::PadAlertSnapshot& frame, A event) {
    return frame.events.count() == 1 && frame.events.test(static_cast<std::size_t>(event));
}

AppPacket formatted(std::uint32_t id) {
    ByteWriter w;
    w.le<std::uint32_t>(0);
    w.le(id);
    w.le<std::uint32_t>(0);
    w.fixed_string("Example", 8);
    w.le<std::uint8_t>(0);
    return AppPacket(to_wire(Op::FormattedMessage), w.take());
}

} // namespace

TEST_CASE("Gamepad events: own pools include equipment, group HP follows known members, hostile control only") {
    Rig rig;
    auto& conn = rig.conn;
    REQUIRE(rig.to_zone());
    const auto me = conn.world().player_id;
    conn.set_own_hp_items(100, 100);
    conn.receive_zone_packet_for_test(encode(HpUpdate{static_cast<std::int16_t>(me), 25, 400}));
    conn.receive_zone_packet_for_test(encode_points_update(false, {30, 150, static_cast<std::uint16_t>(me)}));
    auto frame = sample(conn);
    REQUIRE(frame.ready);
    CHECK(frame.health == 25);
    CHECK(frame.mana == 20);
    CHECK_FALSE(frame.crowd_control);

    auto& ally = conn.world_for_test().spawns[301];
    ally.id = 301;
    ally.name = "Peer";
    ally.is_npc = false;
    GroupUpdateB group;
    group.leader = "Gennro";
    group.members.resize(2);
    group.members[0].name = group.leader;
    group.members[1].name = ally.name;
    group.members[1].slot = 1;
    conn.receive_zone_packet_for_test(encode(group));
    CHECK(sample(conn).group[0].id == 0);
    conn.receive_zone_packet_for_test(encode(HpUpdate{301, 11, 100}));
    frame = sample(conn);
    CHECK(frame.group[0].id == 301);
    CHECK(frame.group[0].health == 11);
    CHECK(frame.group[1].id == 0);
    group.members[1].offline = 1;
    conn.receive_zone_packet_for_test(encode(group));
    CHECK(sample(conn).group[0].id == 0);

    auto spells = std::make_shared<game::SpellTable>();
    REQUIRE(spells->parse(mq_test::spell_line({{0, "401"}, {1, "Test Root"}, {86, "99"}}) + "\n" +
                          mq_test::spell_line({{0, "402"}, {1, "Test Ward"}, {86, "99"}, {83, "1"}})) == 2);
    conn.set_spell_table_for_test(spells);
    BuffPacket buff;
    buff.entity_id = me;
    buff.buff.duration = 5;
    buff.buff.spell_id = 402;
    conn.receive_zone_packet_for_test(encode(buff));
    CHECK_FALSE(sample(conn).crowd_control);
    buff.buff.spell_id = 401;
    conn.receive_zone_packet_for_test(encode(buff));
    CHECK(sample(conn).crowd_control);
    buff.fade = 1;
    conn.receive_zone_packet_for_test(encode(buff));
    CHECK_FALSE(sample(conn).crowd_control);
    ByteWriter stun;
    stun.le<std::uint32_t>(1500);
    conn.receive_zone_packet_for_test(AppPacket(to_wire(Op::Stun), stun.take()));
    CHECK(sample(conn).crowd_control);
}

TEST_CASE("Gamepad events: self-only cast failures and hostile damage, independent of audio") {
    Rig rig;
    auto& conn = rig.conn;
    REQUIRE(rig.to_zone());
    const auto me = conn.world().player_id;
    const auto id = static_cast<std::uint16_t>(me);
    conn.receive_zone_packet_for_test(encode(InterruptCast{me + 1, 439, {}}));
    conn.receive_zone_packet_for_test(encode(InterruptCast{me, 12686, {}}));
    conn.receive_zone_packet_for_test(encode(SimpleMessage{1218}));
    conn.receive_zone_packet_for_test(encode(CombatDamage{id, id, 1, 0, 1}));
    conn.receive_zone_packet_for_test(encode(CombatDamage{id, 301, 0xfc, 0, 1}));
    conn.receive_zone_packet_for_test(encode(CombatDamage{id, 301, 231, 0, -1}));
    CHECK(sample(conn).events.none());
    conn.receive_zone_packet_for_test(encode(InterruptCast{me, 439, {}}));
    conn.take_sound_cues();
    CHECK(only(sample(conn), A::Interrupt));
    conn.receive_zone_packet_for_test(encode(InterruptCast{me, 173, {}}));
    CHECK(only(sample(conn), A::Fizzle));
    conn.receive_zone_packet_for_test(encode(SimpleMessage{180}));
    CHECK(only(sample(conn), A::Fizzle));
    conn.receive_zone_packet_for_test(formatted(173));
    CHECK(only(sample(conn), A::Fizzle));
    conn.receive_zone_packet_for_test(encode(CombatDamage{id, 301, 1, 0, 1}));
    conn.receive_zone_packet_for_test(encode(CombatDamage{id, 302, 231, 0, 1}));
    CHECK(only(sample(conn), A::Attacked));
    CHECK(sample(conn).events.none());
}

TEST_CASE("Gamepad events: new pending invitations and incoming player tells only") {
    Rig rig;
    auto& conn = rig.conn;
    REQUIRE(rig.to_zone());
    conn.receive_zone_packet_for_test(encode(GroupInvite{"Gennro", "First"}));
    CHECK(only(sample(conn), A::GroupInvite));
    conn.receive_zone_packet_for_test(encode(GroupInvite{"Gennro", "Second"}));
    CHECK(sample(conn).events.none());
    conn.decline_group_invite();
    RaidUpdate raid;
    raid.general.action = kRaidInviteSent;
    raid.general.player_name = "Gennro";
    raid.general.leader_name = "Leader";
    conn.receive_zone_packet_for_test(encode_raid_update(raid));
    CHECK(only(sample(conn), A::RaidInvite));
    conn.receive_zone_packet_for_test(encode_raid_update(raid));
    CHECK(sample(conn).events.none());

    rig.chat();
    conn.set_chat_speech_enabled(false);
    ChannelMessage tell;
    tell.channel = 7;
    tell.language_skill = 100;
    tell.target = "Gennro";
    tell.sender = "Friend";
    tell.message = "Ready?";
    conn.receive_zone_packet_for_test(encode(tell));
    auto lines = rig.chat();
    REQUIRE(lines.size() == 1);
    auto& e = lines.front();
    CHECK(only(sample(conn, app::is_pad_tell(e, conn.character_name())), A::Tell));
    e.kind = ChatEvent::Kind::Other; // UCS
    CHECK(app::is_pad_tell(e, conn.character_name()));
    e.presentation.channel = 20;
    CHECK_FALSE(app::is_pad_tell(e, conn.character_name()));
    e.kind = ChatEvent::Kind::Tell;
    e.from_code = true;
    CHECK_FALSE(app::is_pad_tell(e, conn.character_name()));
    e.from_code = false;
    e.presentation.speaker = "gennro";
    CHECK_FALSE(app::is_pad_tell(e, conn.character_name()));
}

TEST_CASE("Gamepad events: actual level gains, fishing success and suppression without replay") {
    Rig rig;
    auto& conn = rig.conn;
    REQUIRE(rig.to_zone());
    const std::uint32_t level = conn.player_status().level;
    const auto gain = encode(LevelUpdate{level + 1, level, 0});
    conn.receive_zone_packet_for_test(gain);
    CHECK(only(sample(conn), A::Level));
    conn.receive_zone_packet_for_test(gain);
    conn.receive_zone_packet_for_test(encode(LevelUpdate{level, level + 1, 0}));
    conn.receive_zone_packet_for_test(encode(SimpleMessage{168}));
    CHECK(sample(conn).events.none());
    const auto caught = encode(SimpleMessage{170});
    conn.receive_zone_packet_for_test(caught);
    CHECK(only(sample(conn), A::Fishing));
    conn.receive_zone_packet_for_test(formatted(421));
    CHECK(only(sample(conn), A::Fishing));
    conn.receive_zone_packet_for_test(caught);
    CHECK(app::read_pad_alerts(conn, true, false, nullptr).ready);
    CHECK(sample(conn).events.none());
    conn.receive_zone_packet_for_test(caught);
    CHECK_FALSE(app::read_pad_alerts(conn, false, false, nullptr).ready);
    CHECK(sample(conn).events.none());
    conn.receive_zone_packet_for_test(caught);
    conn.set_presentation(false);
    CHECK(sample(conn).events.none());
}
