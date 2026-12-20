#include "app/window_commands.h"

#include <cctype>
#include <format>
#include <vector>

#include <imgui.h>

#include "app/chat_tabs_command.h"
#include "app/lua_ui.h"
#include "game/option_commands.h"
#include "game/slash_commands.h"
#include "mq/chat_text_filter.h"
#include "net/game_connection.h"

namespace hailstone::app {

bool run_window_command(WindowCommandContext& ctx, std::string_view h, const std::string& args) {
    net::GameConnection& c = ctx.conn;
    UiApi* ui = ctx.ui;
    UiHost& host = ctx.host;
    if (h == "Hailstone_layoutprofiles") {
        if (args.empty() && ui) ui->show("LayoutProfilesWindow", true);
        else if (!args.empty()) c.show_chat("Usage: /layoutprofiles", 15);
        return true;
    }
    if (h == "Hailstone_chatmanager") {
        if (!args.empty()) c.show_chat("Usage: /chatmanager", 15);
        else if (ui && ui->replaces("ChatWindowManagerWindow")) ui->show("ChatWindowManagerWindow", true);
        else c.show_chat("The current interface does not draw the Chat Window Manager.", 15);
        return true;
    }
    if (h == "Hailstone_abilitybook") {
        // The Ability Book (game/ability_book.h): no argument shows or hides it; "auto" toggles autoskill, "auto on"
        // / "auto off" set it.
        if (!ui) return true;
        std::string_view rest = args;
        std::string word = game::next_cmd_arg(rest);
        for (char& ch : word) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (word.empty()) {
            ui->show("AbilityBookWnd", !ui->shown("AbilityBookWnd"));
        } else if (word == "auto") {
            std::string to = game::next_cmd_arg(rest);
            for (char& ch : to) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            ui->click_child("AbilityBookWnd", to == "on" ? "AutoskillOn" : to == "off" ? "AutoskillOff" : "AutoskillToggle");
        } else {
            c.show_chat("Usage: /abilitybook [auto [on|off]]", 15);
        }
        return true;
    }
    if (h == "Hailstone_finditem") {
        // The Advanced Inventory (/finditem, /advi): no argument shows or hides it; text opens it searching for that
        // (its filters cleared, so the search covers everything the character has).
        if (!ui) return true;
        std::string text = args;
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
        if (text.empty()) {
            ui->toggle("InventoryManagerWnd");
        } else {
            host.item_search = text;
            ui->show("InventoryManagerWnd", true);
        }
        return true;
    }
    if (h == "Cmd_filter") {
        // Hailstone: MacroQuest's /filter name (mq/chat_text_filter.h), the chat lines hidden by their text. MQ
        // replaces /filter with its own, which takes other words too (skills, target, money ...); only name is here.
        {
            std::string_view rest = args;
            std::string word = game::next_cmd_arg(rest);
            for (char& ch : word) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (ctx.text_filters && word == "name") {
                for (const std::string& line : mq::filter_name_command(*ctx.text_filters, rest))
                    c.show_chat_unfiltered(line, 15);
                return true;
            }
        }
        // Cmd_filter @0x4e83a0: the options window shown on its chat filter page (4).
        if (ui) {
            ui->show("OptionsWindow", true);
            ui->set_tab_page("OptionsWindow", "OPTW_OptionsSubwindows", 4);
        }
        return true;
    }
    if (h == "Cmd_note") {
        // Cmd_note @0x4f5e50: no text opens the notes window; text is added to it (13224 when that fails).
        if (!ui) return true;
        if (args.empty()) ui->show("PlayerNotesWindow", true);
        else if (!ui->add_player_note(args)) c.show_eqstr(13224);
        return true;
    }
    if (h == "Cmd_copylayout") {
        // Cmd_copylayout @0x4f33d0: no argument opens the layout copy window
        // (LayoutCopyWindow, app/lua_ui_layout.cpp); not while the give, trade or send-money window is open (3192,
        // colour 0xf); "usage" / "help" print 6335; "restore" is the screen's size as "%dx%d", else the first two
        // words are the size and the ini file (none: the current one; neither: 6335). It prints 6336 and copies
        // (UiHost::copy_layout, the boxes off). The ini file is UI_<name>_<server>.ini, default(s).ini or a
        // character's name here; the posted message's own reading of it (WndProc 0x4646) is not decoded
        // (docs/unknowns.md).
        if (!ui) return true;
        if (args.empty()) {
            ui->show("LayoutCopyWindow", true);
            return true;
        }
        if (ui->shown("GiveWnd") || ui->shown("TradeWnd") || c.trade().has_value()) {
            c.show_eqstr(3192, {}, 0xf);
            return true;
        }
        if (game::same_no_case(args, "usage") || game::same_no_case(args, "help")) {
            c.show_eqstr(6335);
            c.show_chat_unfiltered("To include saved nameplates, use /copylayout <mode> <character> nameplates.");
            return true;
        }
        std::string resolution, ini;
        UiHost::LayoutCopyParts parts;
        if (game::same_no_case(args, "restore")) {
            resolution = std::format("{}x{}", static_cast<int>(ImGui::GetIO().DisplaySize.x), static_cast<int>(ImGui::GetIO().DisplaySize.y));
        } else {
            std::string_view rest = args;
            resolution = game::next_cmd_arg(rest);
            ini = game::next_cmd_arg(rest);
            parts.nameplates = game::same_no_case(game::next_cmd_arg(rest), "nameplates");
        }
        if (resolution.empty()) return c.show_eqstr(6335), true;
        std::vector<UiHost::LayoutSource> sources = host.layout_sources ? host.layout_sources() : std::vector<UiHost::LayoutSource>{};
        auto names = [&](const UiHost::LayoutSource& s) {
            if (ini.empty()) return s.file == ui->layout_file();
            if (s.label == "Defaults.ini") return game::same_no_case(ini, "defaults.ini") || game::same_no_case(ini, "default.ini");
            return game::same_no_case(ini, s.label) || game::same_no_case(ini, "UI_" + s.label + "_" + ctx.server_name + ".ini");
        };
        UiHost::LayoutSource from;
        from.mode = game::same_no_case(resolution, "windowed") ? "Windowed" : resolution;
        from.label = ini.empty() ? "UI.ini" : ini;
        for (const auto& source : sources) {
            if (!names(source)) continue;
            if (!from.file.empty()) {
                if (from.character_dir != source.character_dir) {
                    c.show_chat_unfiltered("More than one character matches. Open /copylayout to select the source's world.");
                    return true;
                }
                continue;
            }
            from.file = source.file;
            from.label = source.label;
            if (!parts.nameplates) break;
            from.character_dir = source.character_dir;
        }
        // An ini no source names is looked for beside the current layout file, by its bare name only: a path (a
        // folder, "..", a drive) is no layout, and copy_layout gives 6338 for the empty file as for a missing one.
        if (from.file.empty()) {
            if (ini.empty()) from.file = ui->layout_file();
            else if (game::bare_file_name(ini) && !ui->layout_file().empty())
                from.file = ui->layout_file().parent_path() / ini;
        }
        c.show_eqstr(6336, {from.label, resolution});
        if (host.copy_layout)
            if (auto refused = host.copy_layout(from, parts)) c.show_eqstr(refused->first, refused->second);
        return true;
    }
    if (h == "Hailstone_chattabs") {
        run_chat_tabs_command(c, args);
        return true;
    }
    return false;
}

} // namespace hailstone::app
