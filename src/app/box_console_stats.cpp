#include "app/box_console_stats.h"

#include <format>

#include "net/box_link.h"
#include "net/box_stream.h"

namespace hailstone::app {

void BoxConsoleStats::sent(std::span<const std::byte> message) {
    ++sent_.messages;
    sent_.bytes += message.size();
    const auto kind = net::box::message_kind(message);
    if (!kind) return;
    using K = net::box::Kind;
    const auto k = static_cast<K>(*kind);
    if (k == K::UiFrame || k == K::UiTexture || k == K::UiNames) {
        ++sent_ui_.messages;
        sent_ui_.bytes += message.size();
    } else if (k == K::CatchupBegin) {
        ++catchups_;
    }
}

void BoxConsoleStats::received(std::span<const std::byte> message) {
    ++received_.messages;
    received_.bytes += message.size();
}

void BoxConsoleStats::pass(Clock::duration took) {
    pass_total_ += took;
    if (took > pass_worst_) pass_worst_ = took;
    ++passes_;
}

std::optional<BoxConsoleStats::Lines> BoxConsoleStats::lines(Clock::time_point now, const Now& state) {
    if (!at_) {
        at_ = now;
        sent_at_ = sent_;
        sent_ui_at_ = sent_ui_;
        received_at_ = received_;
        ui_frames_at_ = state.ui_frames;
        zone_at_ = state.zone;
        pass_total_ = pass_worst_ = {};
        passes_ = 0;
        return std::nullopt;
    }
    if (now - *at_ < kEvery) return std::nullopt;
    const double seconds = std::chrono::duration<double>(now - *at_).count();
    const auto per_s = [&](std::uint64_t now_count, std::uint64_t then) {
        return static_cast<double>(now_count >= then ? now_count - then : 0) / seconds;
    };
    const auto kb_s = [&](std::uint64_t now_bytes, std::uint64_t then) { return per_s(now_bytes, then) / 1024.0; };
    Lines out;
    std::string& link = out[0];
    std::string& game = out[1];
    if (!state.linked) {
        link = "link: no display";
    } else {
        link = std::format("link out {:.0f} msg/s {:.1f} KB/s (ui {:.1f}) in {:.0f} msg/s {:.1f} KB/s",
                           per_s(sent_.messages, sent_at_.messages), kb_s(sent_.bytes, sent_at_.bytes),
                           kb_s(sent_ui_.bytes, sent_ui_at_.bytes), per_s(received_.messages, received_at_.messages),
                           kb_s(received_.bytes, received_at_.bytes));
        link += state.attached ? std::format(" | shown, ui {:.0f} fps", per_s(state.ui_frames, ui_frames_at_))
                               : std::string(" | not shown");
        link += std::format(" | catch-ups {}", catchups_);
    }
    if (state.zone) {
        const net::SessionStats& z = *state.zone;
        const net::SessionStats was = zone_at_.value_or(net::SessionStats{});
        const auto resends = (z.timeout_resends + z.fast_resends) - (was.timeout_resends + was.fast_resends);
        game = std::format("zone out {:.0f}/s {:.1f} KB/s in {:.0f}/s {:.1f} KB/s rtt {} ms resends {}",
                           per_s(z.datagrams_sent, was.datagrams_sent), kb_s(z.bytes_sent, was.bytes_sent),
                           per_s(z.datagrams_received, was.datagrams_received),
                           kb_s(z.bytes_received, was.bytes_received), z.rtt_ms, resends > 0 ? resends : 0);
    } else {
        game = "zone: none";
    }
    if (passes_ > 0) {
        const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
        game += std::format(" | pass {:.1f}/{:.1f} ms", ms(pass_total_) / static_cast<double>(passes_), ms(pass_worst_));
    }
    at_ = now;
    sent_at_ = sent_;
    sent_ui_at_ = sent_ui_;
    received_at_ = received_;
    ui_frames_at_ = state.ui_frames;
    zone_at_ = state.zone;
    pass_total_ = pass_worst_ = {};
    passes_ = 0;
    return out;
}

} // namespace hailstone::app
