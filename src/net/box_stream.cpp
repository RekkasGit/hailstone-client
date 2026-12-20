#include "net/box_stream.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>

#include "core/byte_io.h"

namespace hailstone::net::box {

std::int64_t clock_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

namespace {

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void put_header(ByteWriter& w, const Header& h) {
    w.le(h.version);
    w.le(static_cast<std::uint16_t>(h.kind));
    for (const std::uint8_t b : h.epoch) w.le(b);
    w.le(h.sequence);
    w.le(h.zone_generation);
}

constexpr std::uint8_t kMoving = 1, kDead = 2, kAutoAttack = 4, kAutoFire = 8, kRunning = 16, kBoxMoves = 32;
constexpr std::uint8_t kMotionDrives = 1, kMotionPlayerMoved = 2, kMotionMoving = 4;

} // namespace

std::optional<Epoch> epoch_from_uuid(std::string_view uuid) {
    const bool dashed = uuid.size() == 36;
    if (!dashed && uuid.size() != 32) return std::nullopt;
    Epoch e{};
    std::size_t at = 0;
    int hi = -1;
    for (std::size_t i = 0; i < uuid.size(); ++i) {
        if (dashed && (i == 8 || i == 13 || i == 18 || i == 23)) {
            if (uuid[i] != '-') return std::nullopt;
            continue;
        }
        const int v = hex_value(uuid[i]);
        if (v < 0) return std::nullopt;
        if (hi < 0) {
            hi = v;
            continue;
        }
        e[at++] = static_cast<std::uint8_t>(hi * 16 + v);
        hi = -1;
    }
    return e;
}

std::size_t packets_size(std::span<const StreamPacket> packets) {
    std::size_t n = kHeaderSize + 4;
    for (const auto& p : packets) n += kPacketOverhead + p.packet.data.size();
    return n;
}

namespace {

void put_packets(ByteWriter& w, std::span<const StreamPacket> packets) {
    w.le(static_cast<std::uint32_t>(packets.size()));
    for (const auto& p : packets) {
        w.le(static_cast<std::uint8_t>(p.stream));
        w.le(p.packet.opcode);
        w.le(static_cast<std::uint32_t>(p.packet.data.size()));
        w.bytes(p.packet.data);
    }
}

std::string_view chat_text(const std::string& s) { return std::string_view(s).substr(0, kMaxChatText); }

void put_text(ByteWriter& w, const std::string& s) {
    const auto t = chat_text(s);
    w.le(static_cast<std::uint32_t>(t.size()));
    w.bytes({reinterpret_cast<const std::byte*>(t.data()), t.size()});
}

std::string get_text(ByteReader& r) {
    const auto size = r.le<std::uint32_t>();
    if (size > kMaxChatText || size > r.remaining()) throw std::out_of_range("chat text");
    const auto b = r.bytes(size);
    return std::string(reinterpret_cast<const char*>(b.data()), b.size());
}

constexpr std::uint8_t kChatFromCode = 1, kChatUnfiltered = 2, kChatSpeechLine = 4, kChatWhoClass = 8;

void put_chat_line(ByteWriter& w, const ChatLine& line) {
    const ChatEvent& e = line.event;
    w.le(line.number);
    w.le(static_cast<std::uint8_t>(e.kind));
    put_text(w, e.text);
    w.le(e.rgb);
    w.le(e.color);
    put_text(w, e.peer);
    const std::size_t rows = std::min(e.group.size(), kChatGroupMaxRows);
    w.le(static_cast<std::uint8_t>(rows));
    for (std::size_t i = 0; i < rows; ++i) put_text(w, e.group[i]);
    std::uint8_t flags = 0;
    if (e.from_code) flags |= kChatFromCode;
    if (e.unfiltered) flags |= kChatUnfiltered;
    if (e.speech.use_line) flags |= kChatSpeechLine;
    if (e.presentation.who_class) flags |= kChatWhoClass;
    w.le(flags);
    w.le(e.string_id);
    const ChatPresentation& p = e.presentation;
    w.le(static_cast<std::int32_t>(p.channel));
    w.le(static_cast<std::int32_t>(p.channel_number));
    put_text(w, p.channel_name);
    put_text(w, p.speaker);
    put_text(w, p.body);
    w.le(p.class_id);
    w.le(p.level);
    put_text(w, p.mention);
    if (p.who_class) {
        w.le(p.who_class->class_id);
        constexpr std::size_t kMax = std::numeric_limits<std::uint32_t>::max();
        w.le(static_cast<std::uint32_t>(std::min(p.who_class->offset, kMax)));
        w.le(static_cast<std::uint32_t>(std::min(p.who_class->length, kMax)));
    }
    w.le(e.speech.speaker);
    w.le(static_cast<std::uint8_t>(e.speech.channel));
    put_text(w, e.speech.body);
    w.le(e.speech.incarnation);
}

std::optional<ChatEvent::Kind> chat_kind(std::uint8_t k) {
    if (k > static_cast<std::uint8_t>(ChatEvent::Kind::Other)) return std::nullopt;
    return static_cast<ChatEvent::Kind>(k);
}

// Throws std::out_of_range (as ByteReader does) for anything refused.
ChatLine get_chat_line(ByteReader& r) {
    ChatLine line;
    ChatEvent& e = line.event;
    line.number = r.le<std::uint64_t>();
    const auto kind = chat_kind(r.le<std::uint8_t>());
    if (!kind) throw std::out_of_range("chat kind");
    e.kind = *kind;
    e.text = get_text(r);
    e.rgb = r.le<std::uint32_t>();
    e.color = r.le<std::uint32_t>();
    e.peer = get_text(r);
    const auto rows = r.le<std::uint8_t>();
    if (rows > kChatGroupMaxRows) throw std::out_of_range("chat group");
    for (std::uint8_t i = 0; i < rows; ++i) e.group.push_back(get_text(r));
    const auto flags = r.le<std::uint8_t>();
    if ((flags & ~(kChatFromCode | kChatUnfiltered | kChatSpeechLine | kChatWhoClass)) != 0)
        throw std::out_of_range("chat flags");
    e.from_code = (flags & kChatFromCode) != 0;
    e.unfiltered = (flags & kChatUnfiltered) != 0;
    e.speech.use_line = (flags & kChatSpeechLine) != 0;
    e.string_id = r.le<std::uint32_t>();
    ChatPresentation& p = e.presentation;
    p.channel = r.le<std::int32_t>();
    p.channel_number = r.le<std::int32_t>();
    p.channel_name = get_text(r);
    p.speaker = get_text(r);
    p.body = get_text(r);
    p.class_id = r.le<std::uint8_t>();
    p.level = r.le<std::uint8_t>();
    p.mention = get_text(r);
    if ((flags & kChatWhoClass) != 0) {
        WhoClassSpan span;
        span.class_id = r.le<std::uint32_t>();
        span.offset = r.le<std::uint32_t>();
        span.length = r.le<std::uint32_t>();
        p.who_class = span;
    }
    e.speech.speaker = r.le<std::uint32_t>();
    const auto channel = chat_kind(r.le<std::uint8_t>());
    if (!channel) throw std::out_of_range("chat speech channel");
    e.speech.channel = *channel;
    e.speech.body = get_text(r);
    e.speech.incarnation = r.le<std::uint64_t>();
    return line;
}

// The least a line takes: number, kind, the text's length, rgb, color, the peer's length, rows, flags, string id,
// channel, number, three lengths, class, level, the mention's length, speaker, channel, the body's length, incarnation.
constexpr std::size_t kChatLineMin = 8 + 1 + 4 + 4 + 4 + 4 + 1 + 1 + 4 + 4 + 4 + 12 + 1 + 1 + 4 + 4 + 1 + 4 + 8;

} // namespace

std::size_t chat_line_size(const ChatLine& line) {
    const ChatEvent& e = line.event;
    std::size_t size = kChatLineMin + 12;
    for (const std::string* s : {&e.text, &e.peer, &e.presentation.channel_name, &e.presentation.speaker,
                                 &e.presentation.body, &e.presentation.mention, &e.speech.body})
        size += chat_text(*s).size();
    for (std::size_t i = 0; i < std::min(e.group.size(), kChatGroupMaxRows); ++i)
        size += 4 + chat_text(e.group[i]).size();
    return size;
}

std::vector<std::byte> encode_chat_lines(Header header, std::span<const ChatLine> lines) {
    header.kind = Kind::ChatLines;
    ByteWriter w;
    std::size_t size = kHeaderSize + 4;
    for (const auto& l : lines) size += chat_line_size(l);
    w.reserve(size);
    put_header(w, header);
    w.le(static_cast<std::uint32_t>(lines.size()));
    for (const auto& l : lines) put_chat_line(w, l);
    return w.take();
}

std::vector<std::byte> encode_catchup_begin(Header header, std::uint32_t parts) {
    header.kind = Kind::CatchupBegin;
    ByteWriter w;
    put_header(w, header);
    w.le(parts);
    return w.take();
}

std::vector<std::byte> encode_catchup_part(Header header, std::span<const StreamPacket> packets) {
    header.kind = Kind::CatchupPart;
    ByteWriter w;
    w.reserve(packets_size(packets));
    put_header(w, header);
    put_packets(w, packets);
    return w.take();
}

std::vector<std::byte> encode_catchup_end(Header header, std::uint32_t parts, std::uint64_t live_sequence) {
    header.kind = Kind::CatchupEnd;
    ByteWriter w;
    put_header(w, header);
    w.le(parts);
    w.le(live_sequence);
    return w.take();
}

std::vector<std::byte> encode_resync(Header header) {
    header.kind = Kind::Resync;
    ByteWriter w;
    put_header(w, header);
    return w.take();
}

std::vector<std::byte> encode_watch(Header header, Watch watch) {
    header.kind = Kind::Watch;
    ByteWriter w;
    put_header(w, header);
    w.le(static_cast<std::uint8_t>(watch));
    return w.take();
}

std::vector<std::byte> encode_command(Header header, const Command& command) {
    header.kind = Kind::Command;
    const std::string_view text = std::string_view(command.text).substr(0, kMaxCommandText);
    ByteWriter w;
    put_header(w, header);
    w.le(static_cast<std::uint8_t>(command.kind));
    for (const std::int32_t v : command.values) w.le(v);
    w.le(static_cast<std::uint16_t>(text.size()));
    w.bytes({reinterpret_cast<const std::byte*>(text.data()), text.size()});
    return w.take();
}

std::vector<std::byte> encode_attach_request(Header header) {
    header.kind = Kind::AttachRequest;
    ByteWriter w;
    put_header(w, header);
    return w.take();
}

std::vector<std::vector<std::byte>> encode_catchup(Header header, std::span<const StreamPacket> packets,
                                                   std::uint64_t live_sequence) {
    // The parts first (each at most kMaxCatchupPart; a packet larger alone goes in a part of its own).
    std::vector<std::span<const StreamPacket>> parts;
    std::size_t start = 0;
    while (start < packets.size()) {
        std::size_t end = start;
        std::size_t size = kHeaderSize + 4;
        while (end < packets.size()) {
            const std::size_t add = kPacketOverhead + packets[end].packet.data.size();
            if (end > start && size + add > kMaxCatchupPart) break;
            size += add;
            ++end;
        }
        parts.push_back(packets.subspan(start, end - start));
        start = end;
    }
    const auto count = static_cast<std::uint32_t>(parts.size());
    std::vector<std::vector<std::byte>> out;
    out.reserve(parts.size() + 2);
    header.sequence = 0;
    out.push_back(encode_catchup_begin(header, count));
    for (std::uint32_t i = 0; i < count; ++i) {
        header.sequence = i;
        out.push_back(encode_catchup_part(header, parts[i]));
    }
    header.sequence = 0;
    out.push_back(encode_catchup_end(header, count, live_sequence));
    return out;
}

std::vector<std::byte> encode_packets(Header header, std::span<const StreamPacket> packets) {
    header.kind = Kind::Packets;
    ByteWriter w;
    w.reserve(packets_size(packets));
    put_header(w, header);
    put_packets(w, packets);
    return w.take();
}

std::vector<std::byte> encode_own_state(Header header, const OwnState& own) {
    header.kind = Kind::OwnState;
    ByteWriter w;
    put_header(w, header);
    const std::string_view name = std::string_view(own.character).substr(0, kMaxCharacterName);
    w.le(static_cast<std::uint8_t>(name.size()));
    w.bytes({reinterpret_cast<const std::byte*>(name.data()), name.size()});
    for (const float f : {own.x, own.y, own.z, own.heading, own.velocity_x, own.velocity_y, own.velocity_z}) w.f32(f);
    w.le(own.target);
    w.le(own.stand_state);
    w.le(own.owner_status);
    std::uint8_t flags = 0;
    if (own.moving) flags |= kMoving;
    if (own.dead) flags |= kDead;
    if (own.auto_attack) flags |= kAutoAttack;
    if (own.auto_fire) flags |= kAutoFire;
    if (own.running) flags |= kRunning;
    if (own.box_moves) flags |= kBoxMoves;
    w.le(flags);
    w.le(own.hp);
    w.le(own.max_hp);
    w.le(own.hp_items);
    w.le(own.max_hp_items);
    for (const std::uint32_t v : {own.mana, own.max_mana, own.endurance, own.max_endurance}) w.le(v);
    // The cast and the timers as what is left of each (OwnState): a bar's end (flag set while one runs), then the
    // gems' and the recovery's, 0 when ready.
    const std::int64_t now = clock_ms();
    const auto now32 = static_cast<std::uint32_t>(now);
    const auto left = [](std::int64_t until, std::int64_t from) {
        return static_cast<std::int32_t>(std::clamp<std::int64_t>(until - from, 0, std::numeric_limits<std::int32_t>::max()));
    };
    const auto left32 = [&](std::uint32_t ready) {
        // (eq_time wraps at 2^32 ms: the difference read as signed)
        return ready == 0 ? 0 : left(static_cast<std::int32_t>(ready - now32), 0);
    };
    w.le(own.cast_spell);
    w.le(own.cast_slot);
    w.le(own.cast_target);
    w.le(own.cast_time);
    w.le(static_cast<std::uint8_t>(own.cast_eta_ms != 0));
    w.le(own.cast_eta_ms != 0 ? left(own.cast_eta_ms, now) : std::int32_t{0});
    for (const std::uint32_t ready : own.gem_ready) w.le(left32(ready));
    w.le(left32(own.recovery_ready));
    w.le(own.body_resets);
    w.f32(own.speed_run);
    w.f32(own.speed_heading);
    for (const std::uint8_t b : {own.feet_wet, own.body_wet, own.colliding_type}) w.le(b);
    return w.take();
}

std::vector<std::byte> encode_motion(Header header, const Motion& m) {
    header.kind = Kind::Motion;
    ByteWriter w;
    put_header(w, header);
    std::uint8_t flags = 0;
    if (m.drives) flags |= kMotionDrives;
    if (m.player_moved) flags |= kMotionPlayerMoved;
    if (m.moving) flags |= kMotionMoving;
    w.le(flags);
    for (const float f : {m.x, m.y, m.z, m.heading, m.velocity_x, m.velocity_y, m.velocity_z, m.speed_run,
                          m.speed_heading})
        w.f32(f);
    for (const std::uint8_t b : {m.body_wet, m.feet_wet, m.head_wet, m.fly_mode, m.colliding_type}) w.le(b);
    w.le(m.standing_on);
    w.le(m.touching_switch);
    w.le(m.air_supply);
    const std::size_t events = std::min(m.events.size(), kMaxMotionEvents);
    w.le(static_cast<std::uint16_t>(events));
    for (std::size_t i = 0; i < events; ++i) {
        const MotionEvent& e = m.events[i];
        w.le(static_cast<std::uint8_t>(e.kind));
        w.le(e.a);
        w.le(e.b);
        for (const float f : {e.x, e.y, e.z}) w.f32(f);
    }
    return w.take();
}

std::vector<std::byte> encode_possessions(Header header, const Possessions& p) {
    header.kind = Kind::OwnPossessions;
    ByteWriter w;
    put_header(w, header);
    w.le(static_cast<std::uint32_t>(p.inventory.size()));
    w.bytes(p.inventory);
    for (const auto* coins : {&p.carried, &p.cursor, &p.bank})
        for (const std::uint32_t v : *coins) w.le(v);
    w.le(p.shared_platinum);
    return w.take();
}

std::optional<Message> parse_box_message(std::span<const std::byte> bytes) {
    if (bytes.size() > kMaxMessage) return std::nullopt;
    try {
        ByteReader r(bytes);
        Message m;
        Header& h = m.header;
        h.version = r.le<std::uint16_t>();
        if (h.version != kFormatVersion) return std::nullopt;
        const auto kind = r.le<std::uint16_t>();
        for (auto& b : h.epoch) b = r.le<std::uint8_t>();
        h.sequence = r.le<std::uint64_t>();
        h.zone_generation = r.le<std::uint32_t>();
        if (kind == static_cast<std::uint16_t>(Kind::Packets) || kind == static_cast<std::uint16_t>(Kind::CatchupPart)) {
            h.kind = static_cast<Kind>(kind); // (a part over 1 MiB holds one large packet; kMaxMessage bounds it)
            const auto count = r.le<std::uint32_t>();
            // Each packet takes at least its overhead: a count past what the bytes can hold is refused before
            // anything is reserved for it.
            if (count > r.remaining() / kPacketOverhead) return std::nullopt;
            m.packets.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                StreamPacket p;
                const auto stream = r.le<std::uint8_t>();
                if (stream > static_cast<std::uint8_t>(Stream::Zone)) return std::nullopt;
                p.stream = static_cast<Stream>(stream);
                p.packet.opcode = r.le<std::uint16_t>();
                const auto size = r.le<std::uint32_t>();
                if (size > r.remaining()) return std::nullopt;
                const auto body = r.bytes(size);
                p.packet.data.assign(body.begin(), body.end());
                m.packets.push_back(std::move(p));
            }
        } else if (kind == static_cast<std::uint16_t>(Kind::OwnState)) {
            h.kind = Kind::OwnState;
            OwnState o;
            const auto name_size = r.le<std::uint8_t>();
            if (name_size > kMaxCharacterName) return std::nullopt;
            const auto name = r.bytes(name_size);
            o.character.assign(reinterpret_cast<const char*>(name.data()), name.size());
            o.x = r.f32();
            o.y = r.f32();
            o.z = r.f32();
            o.heading = r.f32();
            o.velocity_x = r.f32();
            o.velocity_y = r.f32();
            o.velocity_z = r.f32();
            o.target = r.le<std::uint32_t>();
            o.stand_state = r.le<std::uint8_t>();
            o.owner_status = r.le<std::int8_t>();
            const auto flags = r.le<std::uint8_t>();
            o.moving = (flags & kMoving) != 0;
            o.dead = (flags & kDead) != 0;
            o.auto_attack = (flags & kAutoAttack) != 0;
            o.auto_fire = (flags & kAutoFire) != 0;
            o.running = (flags & kRunning) != 0;
            o.box_moves = (flags & kBoxMoves) != 0;
            o.hp = r.le<std::int64_t>();
            o.max_hp = r.le<std::int64_t>();
            o.hp_items = r.le<std::int64_t>();
            o.max_hp_items = r.le<std::int64_t>();
            o.mana = r.le<std::uint32_t>();
            o.max_mana = r.le<std::uint32_t>();
            o.endurance = r.le<std::uint32_t>();
            o.max_endurance = r.le<std::uint32_t>();
            const std::int64_t now = clock_ms();
            const auto now32 = static_cast<std::uint32_t>(now);
            const auto ready_at = [&](std::int32_t left) {
                return left <= 0 ? 0u : static_cast<std::uint32_t>(now32 + static_cast<std::uint32_t>(left));
            };
            o.cast_spell = r.le<std::uint32_t>();
            o.cast_slot = r.le<std::uint8_t>();
            o.cast_target = r.le<std::uint32_t>();
            o.cast_time = r.le<std::uint32_t>();
            const bool bar = r.le<std::uint8_t>() != 0;
            const auto bar_left = r.le<std::int32_t>();
            o.cast_eta_ms = bar ? now + std::max(0, bar_left) : 0;
            for (auto& ready : o.gem_ready) ready = ready_at(r.le<std::int32_t>());
            o.recovery_ready = ready_at(r.le<std::int32_t>());
            o.body_resets = r.le<std::uint32_t>();
            o.speed_run = r.f32();
            o.speed_heading = r.f32();
            o.feet_wet = r.le<std::uint8_t>();
            o.body_wet = r.le<std::uint8_t>();
            o.colliding_type = r.le<std::uint8_t>();
            m.own = std::move(o);
        } else if (kind == static_cast<std::uint16_t>(Kind::OwnPossessions)) {
            h.kind = Kind::OwnPossessions;
            Possessions p;
            const auto size = r.le<std::uint32_t>();
            if (size > r.remaining()) return std::nullopt;
            const auto body = r.bytes(size);
            p.inventory.assign(body.begin(), body.end());
            for (auto* coins : {&p.carried, &p.cursor, &p.bank})
                for (auto& v : *coins) v = r.le<std::uint32_t>();
            p.shared_platinum = r.le<std::uint32_t>();
            m.possessions = std::move(p);
        } else if (kind == static_cast<std::uint16_t>(Kind::CatchupBegin)) {
            h.kind = Kind::CatchupBegin;
            m.catchup_parts = r.le<std::uint32_t>();
            if (m.catchup_parts > kMaxCatchupParts) return std::nullopt;
        } else if (kind == static_cast<std::uint16_t>(Kind::CatchupEnd)) {
            h.kind = Kind::CatchupEnd;
            m.catchup_parts = r.le<std::uint32_t>();
            if (m.catchup_parts > kMaxCatchupParts) return std::nullopt;
            m.live_sequence = r.le<std::uint64_t>();
        } else if (kind == static_cast<std::uint16_t>(Kind::Resync)) {
            h.kind = Kind::Resync;
        } else if (kind == static_cast<std::uint16_t>(Kind::ChatLines)) {
            h.kind = Kind::ChatLines;
            const auto count = r.le<std::uint32_t>();
            if (count > r.remaining() / kChatLineMin) return std::nullopt; // (before anything is reserved)
            m.chat.reserve(count);
            for (std::uint32_t i = 0; i < count; ++i) m.chat.push_back(get_chat_line(r));
        } else if (kind == static_cast<std::uint16_t>(Kind::AttachRequest)) {
            h.kind = Kind::AttachRequest; // (the header alone)
        } else if (kind == static_cast<std::uint16_t>(Kind::Watch)) {
            h.kind = Kind::Watch;
            const auto watch = r.le<std::uint8_t>();
            if (watch > static_cast<std::uint8_t>(Watch::Attached)) return std::nullopt;
            m.watch = static_cast<Watch>(watch);
        } else if (kind == static_cast<std::uint16_t>(Kind::Command)) {
            h.kind = Kind::Command;
            Command c;
            const auto what = r.le<std::uint8_t>();
            if (what < static_cast<std::uint8_t>(CommandKind::Line) ||
                what > static_cast<std::uint8_t>(CommandKind::HotButton))
                return std::nullopt;
            c.kind = static_cast<CommandKind>(what);
            for (std::int32_t& v : c.values) v = r.le<std::int32_t>();
            const auto size = r.le<std::uint16_t>();
            if (size > kMaxCommandText || size > r.remaining()) return std::nullopt;
            const auto text = r.bytes(size);
            c.text.assign(reinterpret_cast<const char*>(text.data()), text.size());
            m.command = std::move(c);
        } else if (kind == static_cast<std::uint16_t>(Kind::Motion)) {
            h.kind = Kind::Motion;
            Motion mo;
            const auto flags = r.le<std::uint8_t>();
            mo.drives = (flags & kMotionDrives) != 0;
            mo.player_moved = (flags & kMotionPlayerMoved) != 0;
            mo.moving = (flags & kMotionMoving) != 0;
            for (float* f : {&mo.x, &mo.y, &mo.z, &mo.heading, &mo.velocity_x, &mo.velocity_y, &mo.velocity_z,
                             &mo.speed_run, &mo.speed_heading})
                *f = r.f32();
            for (std::uint8_t* b : {&mo.body_wet, &mo.feet_wet, &mo.head_wet, &mo.fly_mode, &mo.colliding_type})
                *b = r.le<std::uint8_t>();
            mo.standing_on = r.le<std::uint32_t>();
            mo.touching_switch = r.le<std::int32_t>();
            mo.air_supply = r.le<std::int32_t>();
            const auto events = r.le<std::uint16_t>();
            if (events > kMaxMotionEvents) return std::nullopt;
            for (std::uint16_t i = 0; i < events; ++i) {
                MotionEvent e;
                const auto what = r.le<std::uint8_t>();
                if (what < static_cast<std::uint8_t>(MotionEventKind::Jump) ||
                    what > static_cast<std::uint8_t>(MotionEventKind::Attack))
                    return std::nullopt;
                e.kind = static_cast<MotionEventKind>(what);
                e.a = r.le<std::int32_t>();
                e.b = r.le<std::int32_t>();
                e.x = r.f32();
                e.y = r.f32();
                e.z = r.f32();
                mo.events.push_back(e);
            }
            m.motion = std::move(mo);
        } else {
            return std::nullopt;
        }
        if (!r.empty()) return std::nullopt;
        return m;
    } catch (const std::out_of_range&) {
        return std::nullopt;
    }
}

} // namespace hailstone::net::box
