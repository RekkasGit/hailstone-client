#pragma once

// A headless box's stream to the display (docs/research/headless-boxes.md, "The stream", step 1d): the packets its
// sessions receive, filtered by the forwarding table (net/forwarding.h), one batch a loop pass, and its own state
// when it changes, numbered in one sequence per epoch (the box run's presence uuid). Unattached, the position
// updates are coalesced: the latest per spawn, sent at most every position_interval.
//
// It builds the messages and hands them to `send`; the transport (the actors' mesh, to the display that asked) is
// the caller's. No display yet (step 2): the box gives it nothing to send to, and nothing is built.

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

#include "net/box_stream.h"
#include "net/packet.h"

namespace hailstone::app {

class BoxStreamer {
public:
    using Clock = std::chrono::steady_clock;

    struct Options {
        net::box::Epoch epoch{};
        // One encoded message (net/box_stream.h). Null: nothing is built.
        std::function<void(std::vector<std::byte>)> send;
        // Unattached, the coalesced position updates go at most this often.
        std::chrono::milliseconds position_interval{100};
    };

    explicit BoxStreamer(Options options) : opt_(std::move(options)) {}

    // A packet a session received (the connection's taps), in the zone generation it came in.
    void packet(net::box::Stream stream, const net::AppPacket& p, std::uint32_t zone_generation);
    // While attached everything forwarded goes, presentation too, and positions are not coalesced.
    void set_attached(bool attached);
    bool attached() const { return attached_; }
    // Once a loop pass: the batch, if anything is in it, then the own state if it changed.
    void flush(Clock::time_point now, const net::box::OwnState& own);

    std::uint64_t next_sequence() const { return sequence_; }

private:
    void send_batch();
    void take_positions();

    Options opt_;
    bool attached_ = false;
    std::uint64_t sequence_ = 0;
    std::uint32_t generation_ = 0; // the batch's and the coalesced positions' zone generation
    std::vector<net::box::StreamPacket> batch_;
    std::map<std::uint16_t, net::box::StreamPacket> positions_; // the latest per spawn, unattached
    Clock::time_point positions_due_{};
    std::optional<net::box::OwnState> own_sent_;
};

} // namespace hailstone::app
