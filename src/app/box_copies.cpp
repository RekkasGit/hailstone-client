#include "app/box_copies.h"

#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include "core/log.h"
#include "core/loop_wake.h"
#include "core/ui_revision.h"
#include "net/box_link.h"

namespace hailstone::app {

namespace {

// The worker wakes at least this often when nothing comes: a resync to ask again, the watches to repeat.
constexpr auto kWorkerTick = std::chrono::milliseconds(100);

} // namespace

BoxCopy::BoxCopy(const GameDir& game, net::ConnectionOptions options, std::string character)
    : game_(game), options_(std::move(options)), character_(std::move(character)) {
    options_.presentation = false; // (not drawn)
}

std::optional<std::vector<std::byte>> BoxCopy::receive(std::span<const std::byte> bytes, Clock::time_point now) {
    // Not drawn: what it changes is no HUD's (a drawn copy, attached, is step 3's).
    const core::ui_revision::Mute mute;
    auto r = receiver_.receive(bytes, now);
    if (r.reset) {
        world_feed_ = std::make_shared<net::MirrorSession::Feed>();
        zone_feed_ = std::make_shared<net::MirrorSession::Feed>();
        conn_ = std::make_unique<net::GameConnection>(game_, options_);
        conn_->start_observe(std::make_unique<net::MirrorSession>(world_feed_),
                             std::make_unique<net::MirrorSession>(zone_feed_), character_);
        ++builds_;
    } else if (conn_ && r.zone_changed) {
        conn_->observe_zone_change();
    }
    if (conn_) {
        for (auto& p : r.packets)
            (p.stream == net::box::Stream::World ? world_feed_ : zone_feed_)->in.push_back(std::move(p.packet));
        conn_->update();
        if (r.own) conn_->apply_own_state(*r.own);
        if (r.possessions) conn_->apply_own_possessions(*r.possessions);
        drop_requests();
    }
    return std::move(r.resync);
}

void BoxCopy::drop_requests() {
    // What the window or its stock windows take from a connection, which a copy has none of yet: the chat, the
    // journal's lines, the server's window requests, links and tips, and the zone to load.
    while (conn_->poll_chat()) {
    }
    (void)conn_->take_journal_lines();
    (void)conn_->take_server_window_requests();
    (void)conn_->take_web_links();
    (void)conn_->take_context_tips();
    (void)conn_->take_zone_to_load();
}

namespace detail {

struct BoxCopiesWorker {
    using Box = BoxCopies::Box;
    using Clock = BoxCopies::Clock;

    BoxCopiesWorker(const GameDir& g, net::ConnectionOptions o) : game(g), options(std::move(o)) {}

    const GameDir& game;
    net::ConnectionOptions options; // (its game files loaded on the worker with the first copy, when none were given)
    core::LoopWake wake; // (before the link, which notifies it)
    std::unique_ptr<net::box::DisplayLink> link; // the worker's alone, but for its port
    std::thread thread;

    // Between the threads.
    mutable std::mutex mutex;
    std::optional<std::vector<Box>> boxes_in;
    std::optional<std::optional<net::box::Epoch>> keep_in;
    bool stop = false;
    std::map<net::box::Epoch, net::box::OwnState> own;
    std::optional<BoxCopies::CopyState> state;
    std::optional<net::box::Epoch> attach_request;

    // The copy, under its own lock: the worker holds it while it applies a batch, with_copy while it reads.
    mutable std::mutex copy_mutex;
    std::unique_ptr<BoxCopy> copy;
    net::box::Epoch copy_epoch{};

    // The worker's own.
    std::map<net::box::Epoch, Box> boxes;
    std::optional<net::box::Epoch> kept;

    void run();
    void take_boxes(std::vector<Box> in, Clock::time_point now);
    void take_keep(std::optional<net::box::Epoch> epoch, Clock::time_point now);
    void make_copy(Clock::time_point now); // the kept box's, when it is known and has none
    void drop_copy();
};

void BoxCopiesWorker::drop_copy() {
    std::lock_guard g(copy_mutex);
    copy.reset();
}

void BoxCopiesWorker::make_copy(Clock::time_point now) {
    if (!kept) return;
    const auto it = boxes.find(*kept);
    if (it == boxes.end()) return; // (made once its status is read)
    // Every copy reads the same game files: the window's connection's when it gave them, else one load here.
    if (!options.files) options.files = net::GameFiles::load(game);
    {
        std::lock_guard g(copy_mutex);
        if (copy && copy_epoch == *kept) return;
        copy = std::make_unique<BoxCopy>(game, options, it->second.character);
        copy_epoch = *kept;
    }
    // A watch from none to a copy: the box answers with the catch-up unasked.
    link->set_watch(*kept, net::box::Watch::Copy, now);
}

void BoxCopiesWorker::take_boxes(std::vector<Box> in, Clock::time_point now) {
    std::map<net::box::Epoch, Box> next;
    for (auto& b : in) next[b.epoch] = std::move(b);
    for (const auto& [epoch, b] : boxes) {
        if (next.contains(epoch)) continue;
        link->remove_box(epoch);
        {
            std::lock_guard g(mutex);
            own.erase(epoch);
            if (attach_request == epoch) attach_request.reset();
        }
        if (kept == epoch) drop_copy();
    }
    for (const auto& [epoch, b] : next) link->add_box(epoch, b.port); // (again for a new port; nothing for the same)
    boxes = std::move(next);
    make_copy(now);
}

void BoxCopiesWorker::take_keep(std::optional<net::box::Epoch> epoch, Clock::time_point now) {
    if (epoch == kept) return;
    if (kept) {
        // The copy dropped, and the box's stream with it: back to its own state alone.
        if (boxes.contains(*kept)) link->set_watch(*kept, net::box::Watch::None, now);
        drop_copy();
    }
    kept = epoch;
    make_copy(now);
}

void BoxCopiesWorker::run() {
    // Nothing on this thread is drawn: whatever it changes bumps no HUD revision.
    const core::ui_revision::Mute mute;
    for (;;) {
        std::optional<std::vector<Box>> new_boxes;
        std::optional<std::optional<net::box::Epoch>> new_keep;
        {
            std::lock_guard g(mutex);
            if (stop) break;
            new_boxes.swap(boxes_in);
            new_keep.swap(keep_in);
        }
        auto now = Clock::now();
        if (new_boxes) take_boxes(std::move(*new_boxes), now);
        if (new_keep) take_keep(*new_keep, now);

        auto messages = link->receive();
        now = Clock::now();
        std::vector<std::pair<net::box::Epoch, net::box::OwnState>> owns;
        std::vector<std::vector<std::byte>> to_box;
        {
            std::lock_guard g(copy_mutex);
            for (auto& in : messages) {
                const auto kind = net::box::message_kind(in.message);
                if (kind == static_cast<std::uint16_t>(net::box::Kind::AttachRequest)) {
                    // (from a box added: DisplayLink drops the rest; not the stream's, so not the copy's)
                    std::lock_guard g2(mutex);
                    attach_request = in.box;
                    continue;
                }
                if (kind == static_cast<std::uint16_t>(net::box::Kind::OwnState))
                    if (auto m = net::box::parse_box_message(in.message); m && m->own) owns.emplace_back(in.box, *m->own);
                if (copy && in.box == copy_epoch)
                    if (auto r = copy->receive(in.message, now)) to_box.push_back(std::move(*r));
            }
            if (copy)
                if (auto r = copy->tick(now)) to_box.push_back(std::move(*r));
            std::optional<BoxCopies::CopyState> s;
            if (copy) s = BoxCopies::CopyState{copy_epoch, copy->valid(), copy->builds(), copy->receiver().resyncs_asked()};
            std::lock_guard g2(mutex);
            for (auto& [epoch, o] : owns)
                if (boxes.contains(epoch)) own[epoch] = std::move(o);
            state = s;
        }
        for (auto& m : to_box) link->send(copy_epoch, std::move(m));
        link->tick(now);
        wake.wait_until(Clock::now() + kWorkerTick);
    }
}

} // namespace detail

BoxCopies::BoxCopies(std::unique_ptr<detail::BoxCopiesWorker> worker) : worker_(std::move(worker)) {}

std::unique_ptr<BoxCopies> BoxCopies::open(const GameDir& game, net::ConnectionOptions options, std::string& error) {
    auto w = std::make_unique<detail::BoxCopiesWorker>(game, std::move(options));
    w->link = net::box::DisplayLink::open(&w->wake, error);
    if (!w->link) return nullptr;
    detail::BoxCopiesWorker& worker = *w;
    worker.thread = std::thread([&worker] {
        try {
            worker.run();
        } catch (const std::exception& e) {
            log::warn("box copies: the worker stopped: {}", e.what());
        }
    });
    return std::unique_ptr<BoxCopies>(new BoxCopies(std::move(w)));
}

BoxCopies::~BoxCopies() {
    {
        std::lock_guard g(worker_->mutex);
        worker_->stop = true;
    }
    worker_->wake.notify();
    if (worker_->thread.joinable()) worker_->thread.join();
}

std::uint16_t BoxCopies::port() const { return worker_->link->port(); }

void BoxCopies::set_boxes(std::vector<Box> boxes) {
    {
        std::lock_guard g(worker_->mutex);
        worker_->boxes_in = std::move(boxes);
    }
    worker_->wake.notify();
}

void BoxCopies::keep(std::optional<net::box::Epoch> epoch) {
    {
        std::lock_guard g(worker_->mutex);
        worker_->keep_in = epoch;
    }
    worker_->wake.notify();
}

std::map<net::box::Epoch, net::box::OwnState> BoxCopies::own_states() const {
    std::lock_guard g(worker_->mutex);
    return worker_->own;
}

std::optional<net::box::Epoch> BoxCopies::take_attach_request() {
    std::lock_guard g(worker_->mutex);
    return std::exchange(worker_->attach_request, std::nullopt); // (the worker clears one whose box went)
}

std::optional<BoxCopies::Box> BoxCopies::box_from_status(const BoxStatus& status, std::string_view build,
                                                         std::string* refused) {
    if (status.stream_port == 0) return std::nullopt;
    const auto epoch = net::box::epoch_from_uuid(status.epoch);
    if (!epoch) return std::nullopt;
    if (status.build != build) {
        if (refused) *refused = "it runs " + (status.build.empty() ? std::string("an older build") : status.build) +
                                ", the display " + std::string(build);
        return std::nullopt;
    }
    return Box{*epoch, status.stream_port, status.character};
}

std::optional<BoxCopies::CopyState> BoxCopies::copy_state() const {
    std::lock_guard g(worker_->mutex);
    return worker_->state;
}

bool BoxCopies::with_copy(const std::function<void(const net::GameConnection&)>& read) const {
    std::lock_guard g(worker_->copy_mutex);
    if (!worker_->copy || !worker_->copy->connection()) return false;
    read(*worker_->copy->connection());
    return true;
}

} // namespace hailstone::app
