// A headless box's console status line (app/box_console_stats.h): the stream link's traffic both ways, the remote
// windows' share, the catch-ups, the zone session's traffic and the box's pass time, as rates over each second; and
// the VT text that keeps it on the console's last row (log::console_status).
#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

#include "app/box_console_stats.h"
#include "core/log.h"
#include "net/box_stream.h"

using namespace hailstone;
using namespace std::chrono_literals;

TEST_CASE("Box console stats: the link's and the zone's traffic each second, and the pass time") {
    app::BoxConsoleStats stats;
    const auto t0 = app::BoxConsoleStats::Clock::time_point{} + 1h;
    app::BoxConsoleStats::Now state;
    state.linked = true;
    state.attached = true;
    net::SessionStats zone;
    state.zone = zone;
    CHECK_FALSE(stats.lines(t0, state)); // (the first call starts the clock)
    // A second's traffic: 10 messages out of 1024 bytes each; 5 in of 100 bytes.
    for (int i = 0; i < 10; ++i) stats.sent(std::vector<std::byte>(1024));
    for (int i = 0; i < 5; ++i) stats.received(std::vector<std::byte>(100));
    stats.pass(2ms);
    stats.pass(4ms);
    state.ui_frames = 30;
    zone.datagrams_sent = 9;
    zone.bytes_sent = 2048;
    zone.datagrams_received = 24;
    zone.bytes_received = 3072;
    zone.rtt_ms = 42;
    zone.timeout_resends = 1;
    state.zone = zone;
    CHECK_FALSE(stats.lines(t0 + 500ms, state)); // (not a second yet)
    const auto lines = stats.lines(t0 + 1s, state);
    REQUIRE(lines);
    const std::string& link = (*lines)[0];
    const std::string& game = (*lines)[1];
    CHECK(link.find("link out 10 msg/s 10.0 KB/s") != std::string::npos);
    CHECK(link.find("in 5 msg/s 0.5 KB/s") != std::string::npos);
    CHECK(link.find("shown, ui 30 fps") != std::string::npos);
    CHECK(link.find("catch-ups 0") != std::string::npos);
    CHECK(game.find("zone out 9/s 2.0 KB/s in 24/s 3.0 KB/s rtt 42 ms resends 1") != std::string::npos);
    CHECK(game.find("pass 3.0/4.0 ms") != std::string::npos);
    // The next second: rates over it alone.
    const auto quiet = stats.lines(t0 + 2s, state);
    REQUIRE(quiet);
    CHECK((*quiet)[0].find("link out 0 msg/s 0.0 KB/s") != std::string::npos);
    CHECK((*quiet)[1].find("resends 0") != std::string::npos);
    // No display, no zone.
    state.linked = false;
    state.zone.reset();
    const auto alone = stats.lines(t0 + 3s, state);
    REQUIRE(alone);
    CHECK((*alone)[0] == "link: no display");
    CHECK((*alone)[1].starts_with("zone: none"));
}

TEST_CASE("Box console stats: the remote windows' messages and the catch-ups are told apart by their kind") {
    app::BoxConsoleStats stats;
    const auto t0 = app::BoxConsoleStats::Clock::time_point{} + 1h;
    app::BoxConsoleStats::Now state;
    state.linked = true;
    (void)stats.lines(t0, state);
    const std::vector<net::box::UiName> names = {{1, std::string(2000, 'a')}};
    stats.sent(net::box::encode_ui_names({}, names));
    stats.sent(net::box::encode_catchup_begin({}, 1));
    const auto lines = stats.lines(t0 + 1s, state);
    REQUIRE(lines);
    CHECK((*lines)[0].find("(ui 2.0)") != std::string::npos); // (the names message counted as the windows')
    CHECK((*lines)[0].find("catch-ups 1") != std::string::npos);
}

TEST_CASE("Box console stats: the status lines' VT text keeps them on the last rows") {
    log::ConsoleStatusRegion region;
    const std::vector<std::string> two = {"link", "zone"};
    // First: two rows made free, the region every row above them, then each line on its row.
    CHECK(log::console_status_text(two, 80, 25, region) ==
          "\n\n\033[2A\0337\033[1;23r\0338\0337\033[24;1H\033[2Klink\033[25;1H\033[2Kzone\0338");
    CHECK(region.rows == 25);
    CHECK(region.lines == 2);
    // Again at the same size: the lines alone, cut to the width, control characters left out.
    const std::vector<std::string> odd = {"a\tb\nc", std::string(100, 'x')};
    CHECK(log::console_status_text(odd, 20, 25, region) ==
          "\0337\033[24;1H\033[2Kabc\033[25;1H\033[2K" + std::string(19, 'x') + "\0338");
    // Resized: the region set again.
    CHECK(log::console_status_text(two, 80, 30, region).starts_with("\n\n\033[2A\0337\033[1;28r\0338"));
    // Taken away: the region reset, both rows cleared; once only.
    CHECK(log::console_status_text({}, 80, 30, region) == "\0337\033[r\033[29;1H\033[2K\033[30;1H\033[2K\0338");
    CHECK(region.rows == 0);
    CHECK(log::console_status_text({}, 80, 30, region).empty());
}
