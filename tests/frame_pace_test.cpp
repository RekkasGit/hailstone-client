// The main loop's frame cap and drawn frames (app/frame_pace.h): display.max_fps, and display.background_fps while
// another window has the focus, plus the 240 cap on login/loading screens when max_fps is unlimited. The loop itself
// (app/client_app.cpp) is not driven here; RepaintLead and the frame tick are, with a simulated capped loop.

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <limits>

#include "app/frame_pace.h"
#include "manual_clock.h"
#include "platform/precise_sleep.h"
#include "ui/refresh_schedule.h"

using namespace hailstone;
using std::chrono::milliseconds;

TEST_CASE("Frame pace: focused, or a background rate of 0, keeps the frame limit and draws every frame") {
    for (int bg : {0, app::kBackgroundNoDraw, 1, 5, 30}) {
        auto p = app::frame_pace(144, bg, true);
        CHECK(p.cap == 144);
        CHECK(p.draw_fps == 0);
    }
    auto p = app::frame_pace(0, 0, false);
    CHECK(p.cap == 0);
    CHECK(p.draw_fps == 0);
}

TEST_CASE("Frame pace: a background rate of 30 or more caps the loop and draws every frame") {
    CHECK(app::kBackgroundTickHz == 30);
    CHECK(app::frame_pace(0, 30, false).cap == 30);
    CHECK(app::frame_pace(144, 60, false).cap == 60);
    CHECK(app::frame_pace(30, 60, false).cap == 30); // the lower of the two
    CHECK(app::frame_pace(0, 30, false).draw_fps == 0);
}

TEST_CASE("Frame pace: below 30 in the background the loop runs at 30 and draws that many frames a second") {
    for (int bg : {1, 5, 10, 15, app::kBackgroundNoDraw})
        CHECK(app::frame_pace(0, bg, false).cap == 30);
    // A loop capped lower than the floor keeps its own cap.
    CHECK(app::frame_pace(20, 5, false).cap == 20);
    CHECK(app::frame_pace(20, 24, false).draw_fps == 0); // no skips when the update cap is already lower
}

TEST_CASE("Frame pace: the loop checks the background deadline after its sleep and carries fractional ticks") {
    using namespace std::chrono;
    for (int rate : {app::kBackgroundNoDraw, 1, 5, 10, 15, 24, 29, 30}) {
        for (const auto work : {milliseconds(2), milliseconds(18)}) {
            CAPTURE(rate);
            CAPTURE(work.count());
            app::DrawCadence cadence;
            steady_clock::time_point now{}, deadline{};
            const auto pace = app::frame_pace(0, rate, false);
            int draws = 0;
            for (int tick = 0; tick < 1800; ++tick) {
                now += work;
                deadline = app::next_frame_deadline(deadline, now, microseconds(1000000 / pace.cap));
                now = deadline;
                if (!cadence.due(pace, now)) continue;
                cadence.acquired(now);
                ++draws;
            }
            CHECK(draws == 60 * std::max(rate, 0));
        }
    }
}

TEST_CASE("Frame pace: after an unavailable image retry on the next tick, dropping stale temporal history") {
    test::ManualClock clock;
    clock.hold();
    const auto now = clock.source();
    const auto pace = app::frame_pace(0, 5, false);
    app::DrawCadence cadence;
    REQUIRE(cadence.due(pace, now()));
    CHECK_FALSE(cadence.acquired(now()));
    clock.advance(milliseconds(166));
    CHECK_FALSE(cadence.due(pace, now()));
    clock.advance(milliseconds(34));
    CHECK(cadence.due(pace, now())); // no image, no acquired()
    clock.advance(milliseconds(33));
    REQUIRE(cadence.due(pace, now()));
    CHECK_FALSE(cadence.acquired(now()));
    clock.advance(milliseconds(167));
    CHECK(cadence.due(pace, now()));
    clock.advance(milliseconds(3600));
    CHECK(cadence.acquired(now()));
    clock.advance(milliseconds(33));
    CHECK_FALSE(cadence.due(pace, now())); // no catch-up burst
    CHECK_FALSE(cadence.due(app::frame_pace(0, 0, true, false, true), now()));
    clock.advance(milliseconds(1000));
    CHECK(cadence.due(app::frame_pace(0, 0, true), now()));
    CHECK(cadence.acquired(now()));
}

TEST_CASE("Frame pace: the background default is 30 drawn frames a second") {
    CHECK(app::background_fps_setting(app::kBackgroundFpsDefault) == 30);
    // Unfocused with the defaults (max_fps 0, background_fps 30): capped at 30, every frame drawn.
    const app::FramePace pace = app::frame_pace(0, app::kBackgroundFpsDefault, false, false, false);
    CHECK(pace.cap == 30);
    CHECK(pace.draw_fps == 0);
    // Focused: the foreground stays unlimited.
    CHECK(app::frame_pace(0, app::kBackgroundFpsDefault, true, false, false).cap == 0);
}

TEST_CASE("Frame pace: display.background_fps as it is kept") {
    CHECK(app::background_fps_setting(0) == 0);
    CHECK(app::background_fps_setting(-1) == app::kBackgroundNoDraw);
    CHECK(app::background_fps_setting(-50) == app::kBackgroundNoDraw);
    CHECK(app::background_fps_setting(1) == 1);
    CHECK(app::background_fps_setting(5) == 5);
    CHECK(app::background_fps_setting(5000) == 1000);
}

TEST_CASE("Frame pace: the auto cap sits just under the display's refresh rate") {
    CHECK(app::auto_frame_cap(60.0f) == 59);
    CHECK(app::auto_frame_cap(59.94f) == 58);
    CHECK(app::auto_frame_cap(120.0f) == 116);
    CHECK(app::auto_frame_cap(144.0f) == 138);
    CHECK(app::auto_frame_cap(165.0f) == 157);
    CHECK(app::auto_frame_cap(240.0f) == 224);
    CHECK(app::auto_frame_cap(360.0f) == 324);
    // A refresh the system does not give (0) or nonsense: no cap.
    CHECK(app::auto_frame_cap(0.0f) == 0);
    CHECK(app::auto_frame_cap(-60.0f) == 0);
    CHECK(app::auto_frame_cap(5000.0f) == 0);
    CHECK(app::auto_frame_cap(std::numeric_limits<float>::quiet_NaN()) == 0);

    // display.max_fps as kept, and the cap a frame takes from it.
    CHECK(app::max_fps_setting(app::kMaxFpsAuto) == app::kMaxFpsAuto);
    CHECK(app::max_fps_setting(0) == 0);
    CHECK(app::max_fps_setting(-7) == 0);
    CHECK(app::max_fps_setting(5) == 10);
    CHECK(app::max_fps_setting(144) == 144);
    CHECK(app::max_fps_setting(5000) == 1000);
    CHECK(app::effective_max_fps(app::kMaxFpsAuto, 144.0f) == 138);
    CHECK(app::effective_max_fps(app::kMaxFpsAuto, 0.0f) == 0);
    CHECK(app::effective_max_fps(144, 60.0f) == 144); // a number is taken as it is, whatever the display
    CHECK(app::effective_max_fps(0, 144.0f) == 0);
}

TEST_CASE("Frame pace: only a valid --max-fps argument can override the saved cap") {
    CHECK(app::parse_max_fps("auto") == app::kMaxFpsAuto);
    CHECK(app::parse_max_fps("-1") == app::kMaxFpsAuto);
    CHECK(app::parse_max_fps("144") == 144);
    CHECK(app::max_fps_in_use(app::parse_max_fps("0"), 60) == 0);
    for (const char* invalid : {"", "typo", "-2", "-0", "0fps", "60.5", "60 ", "99999999999999999999"}) {
        CAPTURE(invalid);
        CHECK_FALSE(app::parse_max_fps(invalid).has_value());
    }
}

TEST_CASE("Frame pace: --max-fps given wins over display.max_fps, 0 too") {
    CHECK(app::max_fps_in_use(std::nullopt, 144) == 144);      // no flag: the saved cap
    CHECK(app::max_fps_in_use(0, 144) == 0);                   // --max-fps 0: no cap for the run
    CHECK(app::max_fps_in_use(60, 144) == 60);
    CHECK(app::max_fps_in_use(app::kMaxFpsAuto, 144) == app::kMaxFpsAuto);
    CHECK(app::max_fps_in_use(std::nullopt, app::kMaxFpsAuto) == app::kMaxFpsAuto);
    CHECK(app::max_fps_in_use(-7, 144) == 0);
    CHECK(app::max_fps_in_use(std::nullopt, -7) == 0);
}

TEST_CASE("Frame pace: the cap's schedule runs from the last deadline, and from now after a long frame") {
    using std::chrono::microseconds;
    using T = std::chrono::steady_clock::time_point;
    const T start{};
    const microseconds period(6944); // 144 a second
    // On time: one period after the last deadline, not after the moment the frame began its work.
    CHECK(app::next_frame_deadline(start, start + microseconds(100), period) == start + period);
    // A frame that ran past its deadline starts at once, and the schedule goes on from then: no catch-up burst.
    const T late = start + period + microseconds(10);
    CHECK(app::next_frame_deadline(start, late, period) == late);
    const T hitch = start + 5 * period;
    CHECK(app::next_frame_deadline(start, hitch, period) == hitch);
    CHECK(app::next_frame_deadline(hitch, hitch + microseconds(500), period) == hitch + period);
    // A wait that ends a little late is not carried into the next frame: the deadlines stay on the period's grid
    // as long as each frame's work fits in its period.
    T deadline = start;
    for (int i = 1; i <= 1000; ++i) {
        deadline = app::next_frame_deadline(deadline, deadline + microseconds(300), period);
        REQUIRE(deadline == start + i * period);
    }
}

TEST_CASE("Frame pace: an unlimited cap on a light screen counts as 240") {
    auto p = app::frame_pace(0, 0, true, true);
    CHECK(p.cap == 240);
    CHECK(p.draw_fps == 0);
}

TEST_CASE("Frame pace: a set max_fps on a light screen is followed exactly") {
    CHECK(app::frame_pace(60, 0, true, true).cap == 60);
    CHECK(app::frame_pace(144, 0, true, true).cap == 144);
    CHECK(app::frame_pace(500, 0, true, true).cap == 500); // not capped at 240
}

TEST_CASE("Frame pace: outside a light screen max_fps 0 stays unlimited and set caps are followed") {
    CHECK(app::frame_pace(0, 0, true, true).cap == 240); // for contrast
    CHECK(app::frame_pace(0, 0, true, false).cap == 0);
    CHECK(app::frame_pace(144, 0, true, false).cap == 144);
    CHECK(app::frame_pace(1000, 0, true, false).cap == 1000);
}

TEST_CASE("Frame pace: the background limit still works on a light screen") {
    CHECK(app::frame_pace(0, 30, false, true).cap == 30);
    CHECK(app::frame_pace(0, 5, false, true).cap == app::kBackgroundTickHz);
    CHECK(app::frame_pace(0, 5, false, true).draw_fps == 5);
    CHECK(app::frame_pace(0, app::kBackgroundNoDraw, false, true).draw_fps == app::kBackgroundNoDraw);
    CHECK(app::frame_pace(60, 144, false, true).cap == 60); // min of all three
}

TEST_CASE("Frame pace: an unlimited cap on a light screen stays capped in the background") {
    // background_fps 0 follows max_fps (the 240 light-screen cap); a high background rate cannot raise it.
    CHECK(app::frame_pace(0, 0, false, true).cap == 240);
    CHECK(app::frame_pace(0, 1000, false, true).cap == 240);
    CHECK(app::frame_pace(500, 1000, false, true).cap == 500); // a set max_fps is still followed
}

TEST_CASE("Frame pace: the light-screen condition keeps the zone-in settle light") {
    CHECK_FALSE(app::is_light_screen(true, false)); // InGame without settle: normal play
    CHECK(app::is_light_screen(true, true));        // InGame while settling: the loading overlay is still drawn
    CHECK(app::is_light_screen(false, false));      // a pre-game screen
    CHECK(app::is_light_screen(false, true));
}

TEST_CASE("Frame pace: the light-screen cap holds through the deadline schedule and the precise wait") {
    // As the loop takes it: display.max_fps through effective_max_fps, then frame_pace on a light screen.
    CHECK(app::frame_pace(app::effective_max_fps(0, 144.0f), 0, true, true).cap == 240);
    // Auto with no refresh rate from the system is unlimited, so a light screen holds it at 240 too.
    CHECK(app::frame_pace(app::effective_max_fps(app::kMaxFpsAuto, 0.0f), 0, true, true).cap == 240);
    // Auto with a refresh rate is a set cap, followed as it is.
    CHECK(app::frame_pace(app::effective_max_fps(app::kMaxFpsAuto, 144.0f), 0, true, true).cap ==
          138);
    // A few frames of the loop's wait at that cap take at least their periods: the light screen does not spin.
    const auto pace = app::frame_pace(app::effective_max_fps(0, 0.0f), 0, true, true);
    REQUIRE(pace.cap == app::kLightScreenCap);
    const std::chrono::microseconds period(1000000 / pace.cap);
    const auto start = std::chrono::steady_clock::now();
    auto deadline = start;
    constexpr int kFrames = 12;
    for (int i = 0; i < kFrames; ++i) {
        deadline = app::next_frame_deadline(deadline, std::chrono::steady_clock::now(), period);
        platform::precise_sleep_until(deadline);
    }
    // Only the lower bound: how late a busy machine wakes is not this test's business.
    CHECK(std::chrono::steady_clock::now() - start >= kFrames * period);
}

TEST_CASE("Frame pace: a minimised window runs at the background tick whatever the settings") {
    // max_fps 0 and background_fps 0 would be unlimited; minimised they are held at 30.
    CHECK(app::frame_pace(0, 0, false, false, true).cap == app::kBackgroundTickHz);
    CHECK(app::frame_pace(0, 0, true, false, true).cap == app::kBackgroundTickHz);
    CHECK(app::frame_pace(0, 1000, false, false, true).cap == app::kBackgroundTickHz);
    CHECK(app::frame_pace(240, 144, false, true, true).cap == app::kBackgroundTickHz);
    CHECK(app::frame_pace(0, app::kBackgroundNoDraw, false, false, true).cap ==
          app::kBackgroundTickHz);
    // Not minimised: unchanged.
    CHECK(app::frame_pace(0, 0, false, false, false).cap == 0);
}

TEST_CASE("Frame pace: a repaint lead waits for 8 frames of both kinds and takes their difference") {
    using std::chrono::microseconds;
    const microseconds period(1000000 / 144);
    app::RepaintLead lead;
    CHECK(lead.lead(period) == microseconds(0));
    // 7 frames of each kind and other-reason frames: still no lead.
    for (int i = 0; i < 7; ++i) {
        lead.add(app::RepaintLeadFrame::Reused, microseconds(2500));
        lead.add(app::RepaintLeadFrame::Routine, microseconds(4000));
    }
    for (int i = 0; i < 100; ++i) lead.add(app::RepaintLeadFrame::Other, microseconds(50000));
    CHECK(lead.lead(period) == microseconds(0));
    lead.add(app::RepaintLeadFrame::Reused, microseconds(2500)); // the 8th frame without a repaint
    CHECK(lead.lead(period) == microseconds(0));
    lead.add(app::RepaintLeadFrame::Routine, microseconds(4000)); // the 8th routine repaint
    CHECK(lead.lead(period) == microseconds(1500));
}

TEST_CASE("Frame pace: a repaint lead clamps a long frame and counts other repaints for neither") {
    using std::chrono::microseconds;
    using std::chrono::milliseconds;
    const microseconds period(1000000 / 144);
    for (const bool long_repaint : {false, true}) {
        CAPTURE(long_repaint);
        app::RepaintLead lead;
        for (int i = 0; i < 8; ++i) {
            lead.add(app::RepaintLeadFrame::Reused, microseconds(2500));
            lead.add(app::RepaintLeadFrame::Routine, microseconds(4000));
        }
        REQUIRE(lead.lead(period) == microseconds(1500));
        // One 200 ms frame is clamped to kRepaintLeadSampleMax and moves the average only a little.
        lead.add(long_repaint ? app::RepaintLeadFrame::Routine : app::RepaintLeadFrame::Reused, milliseconds(200));
        const auto after_long = lead.lead(period);
        CHECK(after_long >= microseconds(1300));
        CHECK(after_long <= microseconds(1700));
        CHECK(after_long != microseconds(1500));
        // Many other-reason repaints, long ones too, change nothing.
        for (int i = 0; i < 50; ++i) lead.add(app::RepaintLeadFrame::Other, milliseconds(80));
        CHECK(lead.lead(period) == after_long);
    }
}

TEST_CASE("Frame pace: a repaint lead is never negative, at most 3 ms and at most half the period") {
    using std::chrono::microseconds;
    using std::chrono::milliseconds;
    app::RepaintLead lead;
    for (int i = 0; i < 8; ++i) {
        lead.add(app::RepaintLeadFrame::Reused, microseconds(2000));
        lead.add(app::RepaintLeadFrame::Routine, microseconds(9000)); // 7 ms more: clamped to 3 ms
    }
    CHECK(lead.lead(microseconds(1000000 / 144)) == milliseconds(3));
    CHECK(lead.lead(microseconds(4000)) == milliseconds(2)); // half a 4 ms period
    CHECK(lead.lead(microseconds(1000000 / 240)) <= microseconds(1000000 / 240 / 2));
    CHECK(lead.lead(microseconds(0)) == microseconds(0));
    CHECK(lead.lead(microseconds(-1000)) == microseconds(0));
    app::RepaintLead reverse;
    for (int i = 0; i < 8; ++i) {
        reverse.add(app::RepaintLeadFrame::Reused, microseconds(5000));
        reverse.add(app::RepaintLeadFrame::Routine, microseconds(3000));
    }
    CHECK(reverse.lead(microseconds(6944)) == microseconds(0));
}

TEST_CASE("Frame pace: equal work of both kinds gives no lead, as when a GPU wait takes the repaint's extra work") {
    using std::chrono::microseconds;
    const microseconds period(1000000 / 144);
    app::RepaintLead lead;
    for (int i = 0; i < 100; ++i) {
        lead.add(app::RepaintLeadFrame::Reused, microseconds(5000)); // e.g. 2.5 ms work and a 2.5 ms wait
        lead.add(app::RepaintLeadFrame::Routine, microseconds(5000));
    }
    CHECK(lead.lead(period) == microseconds(0));
}

TEST_CASE("Frame pace: the game tick is the deadline on an early wake and never goes back") {
    using namespace std::chrono;
    using Clock = std::chrono::steady_clock;
    const Clock::time_point deadline{milliseconds(10)};
    const Clock::time_point now = deadline - microseconds(2500);
    const Clock::time_point last = deadline - milliseconds(7);
    CHECK(app::frame_tick(true, deadline, now, last) == deadline);
    CHECK(app::frame_tick(false, deadline, now, last) == now);
    // Cap turned off or focus lost right after an early frame: the next frame's now can be before the last tick.
    const auto after_early = app::frame_tick(false, deadline, deadline - microseconds(1500), deadline);
    CHECK(after_early > deadline);
    CHECK(app::frame_tick(true, deadline, now, deadline) > deadline);
    CHECK(app::frame_tick(false, deadline, deadline + microseconds(200), deadline) ==
          deadline + microseconds(200));
}

TEST_CASE("Frame pace: a routine HUD repaint starts early and every frame end stays even") {
    using namespace std::chrono;
    using Clock = std::chrono::steady_clock;
    constexpr int kCap = 144, kRefreshFps = 30;
    const microseconds period(1000000 / kCap); // 6944 us
    const microseconds base_work(2500), repaint_extra(3500);
    app::RepaintLead lead;
    ui::RefreshSchedule schedule;
    Clock::time_point real{};           // loop top's real now
    Clock::time_point frame_deadline{}; // the cap's schedule
    Clock::time_point last{};           // the game tick of the previous frame
    Clock::time_point previous_end{};   // the previous frame's end (after warmup)
    bool have_previous_end = false;
    bool cached_hud_last = false;
    double dt_sum = 0.0;
    microseconds min_offset = microseconds::max(), max_offset = microseconds::min();
    microseconds worst_spacing = microseconds::zero(); // largest |spacing - period| after warmup
    microseconds worst_dt_error = microseconds::zero(); // largest |dt - period| after the lead settled
    constexpr int kFrames = 1440; // 10 seconds
    for (int frame = 0; frame < kFrames; ++frame) {
        frame_deadline = app::next_frame_deadline(frame_deadline, real, period);
        const bool early_frame = cached_hud_last && schedule.due(frame_deadline, kRefreshFps, false);
        const auto lead_time = early_frame ? lead.lead(period) : microseconds(0);
        // The loop's sleep: nothing runs between this frame's end and the wake.
        const auto wake = std::max(real, frame_deadline - lead_time);
        real = wake;
        const bool early_wake = lead_time > microseconds(0) && wake < frame_deadline;
        const auto tick = app::frame_tick(early_wake, frame_deadline, wake, last);
        const auto dt_interval = duration_cast<microseconds>(tick - last);
        const double dt = duration<double>(tick - last).count();
        REQUIRE(dt > 0.0);
        dt_sum += dt;
        if (frame >= 200) {
            const auto dt_error = dt_interval - period;
            worst_dt_error = std::max(worst_dt_error, dt_error < microseconds::zero() ? -dt_error : dt_error);
        }
        last = tick;
        // The cached HUD's routine refresh is due at the even tick; skipping is off, so it paints.
        const bool repaint = schedule.due(tick, kRefreshFps, false);
        if (repaint) schedule.painted(tick, kRefreshFps);
        const auto work = base_work + (repaint ? repaint_extra : microseconds(0));
        cached_hud_last = true;
        lead.add(repaint ? app::RepaintLeadFrame::Routine : app::RepaintLeadFrame::Reused, work);
        const auto end = wake + work;
        real = end;
        if (frame >= 200) {
            const auto offset = duration_cast<microseconds>(end - frame_deadline);
            min_offset = std::min(min_offset, offset);
            max_offset = std::max(max_offset, offset);
            if (have_previous_end) {
                const auto spacing = duration_cast<microseconds>((end - previous_end) - period);
                worst_spacing = std::max(worst_spacing, spacing < microseconds::zero() ? -spacing : spacing);
            }
            previous_end = end;
            have_previous_end = true;
        }
    }
    // The repaint's 3.5 ms extra is cut to the 3 ms lead: every frame ends within 0.5 ms of the others' deadlines.
    CHECK(max_offset - min_offset <= microseconds(500));
    CHECK(worst_spacing <= microseconds(500));
    CHECK(worst_dt_error <= microseconds(100));
    // dt adds up to the real time: the game clock stays on the deadlines and only the frame's own work follows it.
    const auto game_elapsed = last - Clock::time_point{};
    const auto real_elapsed = real - Clock::time_point{};
    CHECK(game_elapsed <= real_elapsed);
    CHECK(real_elapsed - game_elapsed <= period);
    CHECK(std::abs(dt_sum - duration<double>(game_elapsed).count()) < 1e-6);
}
