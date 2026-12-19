#pragma once

// The display's copies of the headless boxes (docs/research/headless-boxes.md, "The display's copies", step 2e).
//
// BoxCopy is one box's copy: the stream's receiver (net/box_receiver.h) and an observer GameConnection over mirror
// sessions fed what the stream gives, built from the box's character. No copy is drawn yet (attaching is step 3), so
// it applies the stream under a ui_revision::Mute, bumping no HUD revision; its connection keeps no presentation
// cues (ConnectionOptions::presentation off), and it lets go of what the window's UI would take (the chat, the
// server's requests, the zone to load).
//
// BoxCopies is the display's set: the stream link's display end (net/box_link.h) and the copies, on a worker thread
// of their own, so a catch-up is decoded off the frame's thread. It keeps every box's latest own state (a box list
// with vitals, zone and target needs no more) and one copy: the box kept (keep(), the box last attached), watched as
// a kept copy. Every other box is watched as none, and its copy, if it had one, is dropped. The frame gives it the
// boxes from their status files and reads what it gathered; the copy itself only under with_copy's lock, which the
// worker holds while it applies a batch.

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/box_status.h"
#include "net/box_receiver.h"
#include "net/box_stream.h"
#include "net/game_connection.h"
#include "net/mirror_session.h"


namespace hailstone::app {

class BoxCopy {
public:
    using Clock = net::box::StreamReceiver::Clock;

    BoxCopy(const GameDir& game, net::ConnectionOptions options, std::string character);

    // One message of the box's stream: the copy built again, moved to another zone or followed. A message for the
    // box (a resync) when the stream needs one.
    std::optional<std::vector<std::byte>> receive(std::span<const std::byte> bytes, Clock::time_point now);
    // A resync asked again when the last went unanswered.
    std::optional<std::vector<std::byte>> tick(Clock::time_point now) { return receiver_.tick(now); }

    // The copy follows the box's stream (a catch-up applied, no gap since).
    bool valid() const { return receiver_.valid(); }
    // Null until the first catch-up begins.
    const net::GameConnection* connection() const { return conn_.get(); }
    const net::box::StreamReceiver& receiver() const { return receiver_; }
    const std::string& character() const { return character_; }
    int builds() const { return builds_; }

private:
    const GameDir& game_;
    net::ConnectionOptions options_;
    std::string character_;
    net::box::StreamReceiver receiver_;
    std::shared_ptr<net::MirrorSession::Feed> world_feed_, zone_feed_;
    std::unique_ptr<net::GameConnection> conn_;
    int builds_ = 0;

    void drop_requests();
};

namespace detail { struct BoxCopiesWorker; }

class BoxCopies {
public:
    using Clock = std::chrono::steady_clock;

    // A box as its status file says (core/box_status.h).
    struct Box {
        net::box::Epoch epoch{};
        std::uint16_t port = 0;
        std::string character;
        bool operator==(const Box&) const = default;
    };
    // The box a status names, when the display may reach it: it says where its link listens, under an epoch, and runs
    // `build` (the display's: core/build_info.h build_version), since both sides decode the same packets. Otherwise
    // nullopt, and `refused` says why when it is the build.
    static std::optional<Box> box_from_status(const BoxStatus& status, std::string_view build,
                                              std::string* refused = nullptr);
    // The kept copy, as the worker last left it.
    struct CopyState {
        net::box::Epoch epoch{};
        bool valid = false;
        int builds = 0;
        std::uint64_t resyncs = 0;
    };

    // The link opened and the worker started; nullptr (and `error`) when the link cannot open. `game` outlives it.
    // `options.files`: the game files every copy reads (the window's connection's); none: loaded once on the worker.
    static std::unique_ptr<BoxCopies> open(const GameDir& game, net::ConnectionOptions options, std::string& error);
    ~BoxCopies(); // the worker stopped, the copies dropped
    BoxCopies(const BoxCopies&) = delete;
    BoxCopies& operator=(const BoxCopies&) = delete;

    // The port the display's link publishes on (for display.stream).
    std::uint16_t port() const;
    // The boxes as last read: new ones connected to, gone ones left (their own state forgotten, their copy dropped).
    void set_boxes(std::vector<Box> boxes);
    // The box whose copy is built and kept live (none: no copy); any other copy is dropped.
    void keep(std::optional<net::box::Epoch> epoch);

    // Every box's latest own state, by epoch.
    std::map<net::box::Epoch, net::box::OwnState> own_states() const;
    std::optional<CopyState> copy_state() const;
    // The latest box that asked to be attached to (/foreground in it, step 3a) since the last call; a request from a
    // box not added (an old run's epoch) is dropped. Only the latest is kept: a broadcast that reaches several boxes
    // ends on the last request to arrive.
    std::optional<net::box::Epoch> take_attach_request();
    // Calls `read` with the kept copy's connection, between the worker's batches; false (not called) when there is
    // no copy, or it has no connection yet.
    bool with_copy(const std::function<void(const net::GameConnection&)>& read) const;

private:
    explicit BoxCopies(std::unique_ptr<detail::BoxCopiesWorker> worker);
    std::unique_ptr<detail::BoxCopiesWorker> worker_;
};

} // namespace hailstone::app
