// /hsbox (app/hsbox_command.h): its words, and which of the launch's windows a name picks.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/box_view_input.h"
#include "app/hsbox_command.h"

using namespace hailstone;
using namespace hailstone::app;
using K = HsboxCommand::Kind;

TEST_CASE("/hsbox: its forms, ignoring case and spacing; anything else is its usage") {
    CHECK(parse_hsbox("attach toon01").kind == K::Attach);
    CHECK(parse_hsbox("attach toon01").name == "toon01");
    CHECK(parse_hsbox("  ATTACH   Toon01 ").name == "Toon01");
    CHECK(parse_hsbox("detach").kind == K::Detach);
    CHECK(parse_hsbox("Camp toon02").kind == K::Camp);
    CHECK(parse_hsbox("camp toon02").name == "toon02");
    CHECK(parse_hsbox("close toon03").kind == K::Close);
    CHECK(parse_hsbox("close-all").kind == K::CloseAll);
    CHECK(parse_hsbox("closeall").kind == K::CloseAll);
    CHECK(parse_hsbox("Camp-All").kind == K::CampAll);
    CHECK(parse_hsbox("campall").kind == K::CampAll);
    // camp-all and close-all take a set, its name as typed
    CHECK(parse_hsbox("camp-all").name.empty());
    CHECK(parse_hsbox("camp-all Tank").kind == K::CampAll);
    CHECK(parse_hsbox("camp-all Tank").name == "Tank");
    CHECK(parse_hsbox("  CampAll   Caster Group  ").name == "Caster Group");
    CHECK(parse_hsbox("close-all \"Buff group\"").kind == K::CloseAll);
    CHECK(parse_hsbox("close-all \"Buff group\"").name == "Buff group");
    CHECK(parse_hsbox("close-all \"\"").kind == K::Usage); // (names none: never the picked set's)

    CHECK(parse_hsbox("").kind == K::Usage);
    CHECK(parse_hsbox("attach").kind == K::Usage);           // no name
    CHECK(parse_hsbox("attach a b").kind == K::Usage);       // two
    CHECK(parse_hsbox("detach toon01").kind == K::Usage);    // detach takes none
    CHECK(parse_hsbox("dance toon01").kind == K::Usage);
    CHECK(kHsboxUsage.starts_with("Usage: /hsbox"));
}

TEST_CASE("/hsbox: a name picks its character's window, else its account's; a character wins") {
    // (a view row's character: as it plays, else its set's entry's: app/box_view.h)
    std::vector<BoxViewRow> ws(3);
    ws[0].entry.username = "acct0";
    ws[0].entry.character = ws[0].character = "Setname"; // (not played yet: the set's)
    ws[1].entry.username = "acct1";
    ws[1].entry.character = "Old";
    ws[1].character = "Toon01"; // as it plays now
    ws[2].entry.username = "toon01"; // an account named as another's character
    ws[2].entry.character = ws[2].character = "Other";

    CHECK(find_box_window(ws, "TOON01") == std::size_t{1}); // the character, before the account of that name
    CHECK(find_box_window(ws, "setname") == std::size_t{0});
    CHECK_FALSE(find_box_window(ws, "old")); // the set's name no longer: it plays Toon01
    CHECK(find_box_window(ws, "acct0") == std::size_t{0});
    CHECK(find_box_window(ws, "other") == std::size_t{2});
    CHECK_FALSE(find_box_window(ws, "nobody"));
    CHECK_FALSE(find_box_window(ws, ""));
}

TEST_CASE("/hsbox: camp-all and close-all mean the set named, whichever set its characters started from") {
    std::vector<BoxViewRow> ws(4);
    const char* accounts[] = {"main", "healer", "tank", "buffer"};
    for (std::size_t i = 0; i < ws.size(); ++i) ws[i].entry.username = accounts[i];
    ws[2].other_set = ws[3].other_set = true;
    BoxSet buffs;
    buffs.name = "Buff group";
    for (const char* a : {"Healer", "buffer", "asleep"}) buffs.entries.push_back({a, "W", a, {}, true, false});
    // (the healer, started from the viewed set, is in both bags)
    CHECK(box_set_rows(ws, &buffs) == std::vector<std::size_t>{1, 3});
    CHECK(box_set_rows(ws, nullptr) == std::vector<std::size_t>{0, 1}); // none named: the viewed set's
    const BoxSet empty;
    CHECK(box_set_rows(ws, &empty).empty());
}

TEST_CASE("/hsbox stays the window's while it shows a box") {
    CHECK(box_line_home("/hsbox detach", false, nullptr) == BoxLineHome::Display);
    CHECK(box_line_home("/HSBOX attach toon01", false, nullptr) == BoxLineHome::Display);
}
