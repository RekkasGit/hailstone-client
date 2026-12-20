// The display's windows acting on a shown box's character (app/box_ui_call.h): which calls go to the box, and a call's
// encoding, which round trips and refuses what is damaged.
#include <doctest/doctest.h>

#include <random>
#include <string>
#include <vector>

#include "app/box_ui_call.h"

using namespace hailstone;
using app::UiCall;
using app::UiCallArg;

namespace {
UiCallArg text(std::string s) { return {UiCallArg::Kind::String, 0.0, std::move(s)}; }
UiCallArg number(double n) { return {UiCallArg::Kind::Number, n, {}}; }
} // namespace

TEST_CASE("Box UI call: the character's clicks go to the box, the display's own do not") {
    const std::vector<UiCallArg> target{text("TargetWindow"), text("Target_HP"), text("rightup")};
    CHECK(app::box_forwarded_call("ClickChild", target));
    CHECK(app::box_forwarded_call("ListClick", std::vector{text("GroupWindow"), number(1)}));
    CHECK_FALSE(app::box_forwarded_call("ClickChild", std::vector{text("OptionsWindow"), text("OK")}));
    CHECK_FALSE(app::box_forwarded_call("ClickChild", std::vector{number(3)}));
    CHECK(app::box_forwarded_call("SpellGemClick", std::vector{text("CSPW_Spell0")}));
    CHECK(app::box_forwarded_call("WalkTo", std::vector{number(102)}));
    CHECK(app::box_forwarded_call("WalkToPoint", std::vector{number(1), number(2), number(3)}));
    CHECK_FALSE(app::box_forwarded_call("WalkToPoint", std::vector{number(1), number(2)}));
    CHECK_FALSE(app::box_forwarded_call("ChatSubmit", std::vector{text("/camp")})); // (not one: a line goes as 4a's)
    // The box's managers opened from the display's EQ menu, and no other window.
    CHECK(app::box_forwarded_call("ShowWindow", std::vector{text("ChatWindowManagerWindow")}));
    CHECK(app::box_forwarded_call("ShowWindow", std::vector{text("HotbarManagerWindow")}));
    CHECK_FALSE(app::box_forwarded_call("ShowWindow", std::vector{text("OptionsWindow")}));
    // A character's UI setting set on the display (a HUD window moved), not a shared one.
    CHECK(app::box_forwarded_call("SetSetting", std::vector{text("hud.pos.GroupWindow"), text("10,10")}));
    CHECK_FALSE(app::box_forwarded_call("SetSetting", std::vector{text("palette"), text("Ember")}));
}

TEST_CASE("Box UI call: a call round trips; a damaged one is refused, never misread") {
    const UiCall call{"ClickChild", {text("BuffWindow"), text("BW_Buff3_Button"), number(1.5),
                                     {UiCallArg::Kind::Bool, 1.0, {}}, {}}};
    const std::string bytes = app::encode_ui_call(call);
    const auto back = app::decode_ui_call(bytes);
    REQUIRE(back);
    CHECK(*back == call);
    for (std::size_t n = 0; n < bytes.size(); ++n) CHECK_FALSE(app::decode_ui_call(bytes.substr(0, n)));
    CHECK_FALSE(app::decode_ui_call(bytes + "x"));
    std::mt19937 rng(11);
    for (int i = 0; i < 2000; ++i) {
        std::string damaged = bytes;
        damaged[rng() % damaged.size()] = static_cast<char>(rng() & 0xff);
        (void)app::decode_ui_call(damaged); // (refused, or read inside its bounds)
    }
}
