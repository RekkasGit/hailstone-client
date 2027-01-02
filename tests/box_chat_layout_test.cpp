// A box's chat settings on its display (docs/research/headless-boxes.md "Which windows are the box's"): the box owns
// the chat windows' layout and sends it whole ([ChatManager] as the character's UI ini keeps it); the display's chat
// windows take it in place of their own, kept apart; a chat tab's menu opens where the settings are.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <imgui.h>

#include "app/chat_tabs.h"
#include "app/chat_tabs_command.h"
#include "app/lua_ui.h"
#include "core/atomic_file.h"
#include "core/character_files.h"
#include "core/file_writer.h"
#include "core/game_dir.h"
#include "game/chat_windows.h"
#include "connection/game_connection.h"
#include "scratch_dir.h"
#include "ui/dev_screens.h"

using namespace hailstone;
namespace tabs = app::chat_tabs;

TEST_CASE("Box chat layout: sent whole as the ini keeps it, taken back in place of the display's own, menus opened") {
    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> ctx(ImGui::CreateContext(), ImGui::DestroyContext);
    test::ScratchDir dir("box_chat_layout");
    GameDir game_dir(dir.path());
    net::GameConnection conn(game_dir);
    ui::ChatView view;
    app::UiHost host;
    host.in_game = host.ui_ready = true;
    host.game = &game_dir;
    host.conn = &conn;
    host.chat = &view;
    app::UiApi api(host);
    api.load_layout(dir.path() / "defaults.ini", dir.path() / "UI.ini", {});
    auto run = [&](std::string_view args) { app::run_chat_tabs_command(conn, args); };

    // The box's side: a tab made, the layout's revision moved, and the layout has it.
    const std::uint64_t before = api.chat_layout_revision();
    run("new Loot messages");
    const int loot = tabs::active_tab();
    REQUIRE(loot > 1);
    CHECK(api.chat_layout_revision() != before);
    const auto layout = api.chat_layout();
    const auto has = [&](std::string_view key, std::string_view value) {
        for (const auto& [k, v] : layout)
            if (k == key && v == value) return true;
        return false;
    };
    CHECK(std::ranges::any_of(layout, [](const auto& kv) { return kv.first == "NumWindows"; }));
    CHECK(has("ChatWindow" + std::to_string(loot - 1) + "_Name", "Loot messages"));

    // The display's side: what it changed itself goes, the box's layout stands.
    run("rename Not the box's");
    CHECK(tabs::tab(loot).title == "Not the box's");
    api.take_chat_layout(layout);
    CHECK(tabs::tab(loot).title == "Loot messages");
    CHECK(api.chat_layout() == layout);

    // A chat tab's menu, opened where it was asked (in a box, for the display's right click).
    host.menus.clear();
    api.open_chat_menu(1, false, 30.0f, 40.0f);
    REQUIRE(host.menus.size() == 1);
    CHECK(host.menus.front().x == 30.0f);
    CHECK_FALSE(host.menus.front().rows.empty());
}

TEST_CASE("Box chat layout: lines held before the box's layout came are routed again by it") {
    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> ctx(ImGui::CreateContext(), ImGui::DestroyContext);
    test::ScratchDir dir("box_chat_reroute");
    GameDir game_dir(dir.path());
    net::GameConnection conn(game_dir);
    ui::ChatView view;
    app::UiHost host;
    host.in_game = host.ui_ready = true;
    host.game = &game_dir;
    host.conn = &conn;
    host.chat = &view;
    app::UiApi api(host);
    api.load_layout(dir.path() / "defaults.ini", dir.path() / "UI.ini", {});
    auto run = [&](std::string_view args) { app::run_chat_tabs_command(conn, args); };

    // The box's layout: a tab that takes the plugins' and scripts' output (their channel moved to it).
    const auto display_own = api.chat_layout();
    run("new Plugins");
    const int plugins = tabs::active_tab();
    REQUIRE(plugins > 1);
    auto box_layout = api.chat_layout();
    bool mapped = false;
    for (auto& [k, v] : box_layout)
        if (k == "ChannelMap" + std::to_string(game::kChatChannelCode)) {
            v = std::to_string(plugins - 1);
            mapped = true;
        }
    REQUIRE(mapped);

    // The display's own layout (no such tab) routes a plugin's line, come with the box's backlog, to its main window.
    api.take_chat_layout(display_own);
    view.add(ui::ChatChannel::System, "[E3] loaded", 0, 0, {}, true);
    (void)app::chat_visible_text(); // (routes what is pending)
    REQUIRE(view.lines.size() == 1);
    CHECK(view.lines.front().window == tabs::tab(1).serial);

    // The box's layout comes: the line is in its plugin tab now, not left where the display's layout put it.
    api.take_chat_layout(box_layout);
    REQUIRE(view.lines.size() == 1);
    CHECK(view.lines.front().text == "[E3] loaded");
    CHECK(view.lines.front().window == tabs::tab(plugins).serial);
}

TEST_CASE("Box chat layout: taken again after the character's own layout loaded, it routes the backlog and history") {
    // A box shown while its zone still loads: its layout and its lines come first, then the zone-in loads the
    // character's UI.ini and chat_history.txt, whose chat windows take the box's place. The window takes the box's
    // layout again then (ClientApp's enter_zone); the backlog was left in the main window, or in no tab.
    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> ctx(ImGui::CreateContext(), ImGui::DestroyContext);
    test::ScratchDir dir("box_chat_zone_in");
    GameDir game_dir(dir.path());
    net::GameConnection conn(game_dir);
    ui::ChatView view;
    app::UiHost host;
    host.in_game = host.ui_ready = true;
    host.game = &game_dir;
    host.conn = &conn;
    host.chat = &view;
    app::UiApi api(host);
    api.load_layout(dir.path() / "defaults.ini", dir.path() / "UI.ini", {});
    app::run_chat_tabs_command(conn, "new Plugins");
    const int plugins = tabs::active_tab();
    REQUIRE(plugins > 1);
    auto box_layout = api.chat_layout();
    for (auto& [k, v] : box_layout) {
        if (k == "ChannelMap" + std::to_string(game::kChatChannelCode)) v = std::to_string(plugins - 1);
        if (k == "TellWindows") v = "1"; // (a tell of the history makes no window for all that)
    }

    // The box's layout, then its backlog: waiting for the chat windows, or routed by them already.
    api.take_chat_layout(box_layout);
    view.add(ui::ChatChannel::System, "[E3] backlog", 0, 0, {}, true);
    SUBCASE("the lines not routed yet") {}
    SUBCASE("the lines routed by the box's layout") { (void)app::chat_visible_text(); }

    // The zone-in: the character's own files, which have no such tab.
    const CharacterFiles files{dir.path() / "character"};
    std::filesystem::create_directories(files.dir);
    {
        std::ofstream out(files.chat_history(), std::ios::binary);
        out << "# Hailstone chat history 2\n"
            << "2\tffffff\t257\t1700000000\tBob\tBob tells you, 'before'\n";
    }
    api.load_layout(dir.path() / "defaults.ini", files.ui_ini(), {});

    // The box's layout again: every line in its tab, and no tab but the box's two.
    api.take_chat_layout(box_layout);
    (void)app::chat_visible_text();
    REQUIRE(view.lines.size() == 3); // (the history's line, its mark, the backlog)
    CHECK(view.lines[0].text == "Bob tells you, 'before'");
    CHECK(view.lines[0].window == tabs::tab(1).serial);
    CHECK(view.lines[1].window == tabs::tab(1).serial);
    CHECK(view.lines[2].text == "[E3] backlog");
    CHECK(view.lines[2].window == tabs::tab(plugins).serial);
    int used = 0;
    for (int slot = 1; slot <= tabs::kMaxSlots; ++slot) used += tabs::tab(slot).serial != 0 ? 1 : 0;
    CHECK(used == 2);
}

TEST_CASE("Box chat layout: a box let go of and shown again has its character's chat history again") {
    std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> ctx(ImGui::CreateContext(), ImGui::DestroyContext);
    test::ScratchDir dir("box_chat_shown_again");
    GameDir game_dir(dir.path());
    net::GameConnection conn(game_dir);
    ui::ChatView view;
    app::UiHost host;
    host.in_game = host.ui_ready = true;
    host.game = &game_dir;
    host.conn = &conn;
    host.chat = &view;
    app::UiApi api(host);
    const CharacterFiles files{dir.path() / "character"};
    std::filesystem::create_directories(files.dir);
    const std::string saved = "# Hailstone chat history 2\n0\tffffff\t0\t1700000000\t\tkept from before\n";
    {
        std::ofstream out(files.chat_history(), std::ios::binary);
        out << saved;
    }
    const auto show = [&] { api.load_layout(dir.path() / "defaults.ini", files.ui_ini(), {}); };
    show();
    REQUIRE(view.lines.size() == 2); // (the line and its mark)

    // Let go of (ClientApp::hide_box): the chat emptied, nothing saved.
    view.lines.clear();
    app::forget_chat_history();
    // What the login screen says after it is no character's: the file stands.
    view.add(ui::ChatChannel::System, "a login line");
    app::save_chat_history(true);
    core::file_writer().flush();
    CHECK(read_text_file(files.chat_history()) == saved);
    view.lines.clear();

    show();
    REQUIRE(view.lines.size() == 2);
    CHECK(view.lines.front().text == "kept from before");
}
